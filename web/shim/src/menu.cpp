// Menus and the loop that tracks them.
#include "window.h"

#include <algorithm>

namespace
{

struct Item { UINT flags; UINT id; HMENU popup; std::wstring text, shortcut; };
struct Menu { std::vector<Item> items; };

Menu *toMenu(HMENU menu) { return reinterpret_cast<Menu *>(menu); }

Item *find(Menu *menu, UINT item, UINT flags, Menu **owner = nullptr)
{
	if (!menu)
		return nullptr;
	if (flags & MF_BYPOSITION)
	{
		if (owner)
			*owner = menu;
		return item < menu->items.size() ? &menu->items[item] : nullptr;
	}
	for (Item &i : menu->items)
	{
		if (!i.popup && i.id == item && !(i.flags & MF_SEPARATOR))
		{
			if (owner)
				*owner = menu;
			return &i;
		}
	}
	for (Item &i : menu->items)
	{
		if (Item *found = i.popup ? find(toMenu(i.popup), item, flags, owner) : nullptr)
			return found;
	}
	return nullptr;
}

// One open popup.
struct Popup
{
	HMENU menu;
	Window *window;
	std::vector<RECT> rows;
	int hot = -1;
	int parentItem = -1;
};

struct Tracker
{
	HWND owner;
	UINT flags;
	std::vector<Popup> open;
	int command = 0;
	bool done = false, underline = false;
	UINT_PTR timer = 0;
	int pendingLevel = -1, pendingItem = -1;
};

Tracker *g_tracker;
const wchar_t *kMenuClass = L"#32768";

int prefixWidth(const std::wstring &text)
{
	std::wstring plain;
	for (size_t i = 0; i < text.size(); ++i)
	{
		if (text[i] == L'&' && i + 1 < text.size())
			++i;
		plain += text[i];
	}
	return textWidth(guiFont(), plain.c_str(), (int)plain.size());
}

wchar_t mnemonic(const std::wstring &text)
{
	size_t amp = text.find(L'&');
	return amp != std::wstring::npos && amp + 1 < text.size() ? (wchar_t)towlower(text[amp + 1]) : 0;
}

bool selectable(const Item &item) { return !(item.flags & MF_SEPARATOR); }
bool usable(const Item &item) { return selectable(item) && !(item.flags & (MF_GRAYED | MF_DISABLED)); }

void notifySelect(int level)
{
	if (g_tracker->flags & TPM_NONOTIFY)
		return;
	if (level < 0)
	{
		SendMessageW(g_tracker->owner, WM_MENUSELECT, MAKEWPARAM(0, 0xffff), 0);
		return;
	}
	const Popup &p = g_tracker->open[level];
	UINT flags = MF_HILITE, id = 0;
	if (p.hot >= 0)
	{
		const Item &item = toMenu(p.menu)->items[p.hot];
		flags |= item.flags | (item.popup ? MF_POPUP : 0);
		id = item.popup ? (UINT)p.hot : item.id;
	}
	SendMessageW(g_tracker->owner, WM_MENUSELECT, MAKEWPARAM(id, flags), (LPARAM)p.menu);
}

void paintMenu(HWND hwnd, const Popup &p)
{
	PAINTSTRUCT ps;
	HDC hdc = BeginPaint(hwnd, &ps);
	DcObject *dc = toDc(hdc);
	dc->state.backMode = TRANSPARENT;
	RECT client;
	GetClientRect(hwnd, &client);
	fillPixels(dc, client, 0xffe5e5e5);
	fillPixels(dc, { 1, 1, client.right - 1, client.bottom - 1 }, 0xfff9f9f9);
	// The border follows the rounded corners.
	int radius = dpiScale(8);
	for (int y = 0; y < radius; ++y)
	{
		int inset = (int)(radius - sqrtf((float)radius * radius - (radius - y - 0.5f) * (radius - y - 0.5f)) + 0.5f) + 1;
		for (int row : { y, (int)client.bottom - 1 - y })
		{
			fillPixels(dc, { 0, row, inset, row + 1 }, 0xffe5e5e5);
			fillPixels(dc, { client.right - inset, row, client.right, row + 1 }, 0xffe5e5e5);
		}
	}
	const std::vector<Item> &items = toMenu(p.menu)->items;
	for (size_t i = 0; i < items.size(); ++i)
	{
		const Item &item = items[i];
		RECT r = p.rows[i];
		if (item.flags & MF_SEPARATOR)
		{
			int y = r.top + (r.bottom - r.top) / 2;
			fillPixels(dc, { dpiScale(9), y, client.right - dpiScale(9), y + 1 }, 0xffd7d7d7);
			continue;
		}
		if ((int)i == p.hot)
		{
			RECT hot = { r.left + dpiScale(1), r.top, r.right - dpiScale(1), r.bottom };
			fillPixels(dc, { hot.left + 1, hot.top, hot.right - 1, hot.bottom }, 0xfff0f0f0);
			fillPixels(dc, { hot.left, hot.top + 1, hot.right, hot.bottom - 1 }, 0xfff0f0f0);
		}
		COLORREF ink = usable(item) ? RGB(0, 0, 0) : RGB(160, 160, 160);
		dc->state.textColor = ink;
		RECT label = { dpiScale(38), r.top - 1, r.right, r.bottom };
		DrawTextW(hdc, item.text.c_str(), -1, &label, DT_SINGLELINE | DT_VCENTER | (g_tracker && g_tracker->underline ? 0 : DT_HIDEPREFIX));
		if (!item.shortcut.empty())
		{
			RECT shortcut = { label.left, label.top, client.right - dpiScale(26), label.bottom };
			DrawTextW(hdc, item.shortcut.c_str(), -1, &shortcut, DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
		}
		int cy = (r.top + r.bottom) / 2;
		HPEN pen = CreatePen(PS_SOLID, 1, ink);
		SelectObject(hdc, pen);
		if (item.flags & MF_CHECKED)
		{
			for (int k = 0; k < 2; ++k)
			{
				POINT check[3] = { { dpiScale(13), cy + k }, { dpiScale(16), cy + dpiScale(3) + k }, { dpiScale(23), cy - dpiScale(4) + k } };
				Polyline(hdc, check, 3);
			}
		}
		if (item.popup)
		{
			HPEN light = CreatePen(PS_SOLID, 1, usable(item) ? RGB(60, 60, 60) : ink);
			DeleteObject(SelectObject(hdc, light));
			pen = light;
			int x = client.right - dpiScale(19), size = dpiScale(4);
			for (int k = 0; k < 2; ++k)
			{
				POINT chevron[3] = { { x + k, cy - size }, { x + size + k, cy }, { x - 1 + k, cy + size + 1 } };
				Polyline(hdc, chevron, 3);
			}
		}
		DeleteObject(pen);
	}
	EndPaint(hwnd, &ps);
}

LRESULT CALLBACK menuProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	if (message == WM_ERASEBKGND)
		return 1;
	if (message == WM_PAINT && g_tracker)
	{
		for (const Popup &p : g_tracker->open)
		{
			if (toHandle(p.window) == hwnd)
			{
				paintMenu(hwnd, p);
				return 0;
			}
		}
	}
	return DefWindowProcW(hwnd, message, wParam, lParam);
}

void closeFrom(size_t level)
{
	while (g_tracker->open.size() > level)
	{
		HWND hwnd = toHandle(g_tracker->open.back().window);
		g_tracker->open.pop_back();
		DestroyWindow(hwnd);
	}
}

void openPopup(HMENU menu, int x, int y, const RECT *exclude, bool vertical, int parentItem)
{
	static bool registered = false;
	if (!registered)
	{
		WNDCLASSEXW wc = { sizeof(wc) };
		wc.lpfnWndProc = menuProc;
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		wc.lpszClassName = kMenuClass;
		RegisterClassExW(&wc);
		registered = true;
	}
	if (!(g_tracker->flags & TPM_NONOTIFY))
		SendMessageW(g_tracker->owner, WM_INITMENUPOPUP, (WPARAM)menu, std::max(0, parentItem));

	Popup p;
	p.menu = menu;
	p.parentItem = parentItem;
	const std::vector<Item> &items = toMenu(menu)->items;
	int text = 0, shortcut = 0, height = dpiScale(3);
	for (const Item &item : items)
	{
		text = std::max(text, prefixWidth(item.text));
		if (!item.shortcut.empty())
			shortcut = std::max(shortcut, textWidth(guiFont(), item.shortcut.c_str(), (int)item.shortcut.size()));
	}
	int width = dpiScale(38) + text + (shortcut ? dpiScale(32) + shortcut : dpiScale(14)) + dpiScale(26);
	for (const Item &item : items)
	{
		int row = item.flags & MF_SEPARATOR ? dpiScale(9) : dpiScale(22);
		p.rows.push_back({ dpiScale(3), height, width - dpiScale(3), height + row });
		height += row;
	}
	height += dpiScale(3);
	RECT screen = screenRect();
	if (g_tracker->flags & TPM_RIGHTALIGN && parentItem < 0)
		x -= width;
	if (y + height > screen.bottom)
	{
		int above = exclude && vertical ? exclude->top - height : exclude ? exclude->bottom - height + dpiScale(3) : y - height;
		y = above >= 0 ? above : std::max<int>(0, screen.bottom - height);
	}
	if (x + width > screen.right)
		x = exclude && !vertical ? exclude->left - width + dpiScale(3) : screen.right - width;
	x = std::max(0, x);
	p.window = toWindow(CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kMenuClass, L"", WS_POPUP, x, y, width, height, g_tracker->owner, nullptr, nullptr, nullptr));
	p.window->popupLook = true;
	g_tracker->open.push_back(p);
	ShowWindow(toHandle(p.window), SW_SHOWNOACTIVATE);
}

void setHot(int level, int item)
{
	Popup &p = g_tracker->open[level];
	if (p.hot == item)
		return;
	p.hot = item;
	InvalidateRect(toHandle(p.window), nullptr, FALSE);
	notifySelect(level);
}

void openChild(int level, bool keyboard)
{
	Popup &p = g_tracker->open[level];
	if (p.hot < 0)
		return;
	const Item item = toMenu(p.menu)->items[p.hot];
	if (!item.popup || !usable(item))
		return;
	if ((int)g_tracker->open.size() > level + 1 && g_tracker->open[level + 1].parentItem == p.hot)
		return;
	closeFrom(level + 1);
	RECT r = p.rows[p.hot];
	RECT window = p.window->rect;
	OffsetRect(&r, window.left, window.top);
	RECT exclude = { window.left, r.top, window.right, r.bottom };
	openPopup(item.popup, window.right - dpiScale(3), r.top - dpiScale(3), &exclude, false, p.hot);
	if (keyboard && !toMenu(item.popup)->items.empty())
	{
		for (size_t i = 0; i < toMenu(item.popup)->items.size(); ++i)
		{
			if (selectable(toMenu(item.popup)->items[i]))
			{
				setHot(level + 1, (int)i);
				break;
			}
		}
	}
}

void accept(int level)
{
	Popup &p = g_tracker->open[level];
	if (p.hot < 0)
		return;
	const Item item = toMenu(p.menu)->items[p.hot];
	if (!usable(item))
		return;
	if (item.popup)
	{
		openChild(level, true);
		return;
	}
	g_tracker->command = (int)item.id;
	g_tracker->done = true;
}

void stepHot(int direction)
{
	int level = (int)g_tracker->open.size() - 1;
	const std::vector<Item> &items = toMenu(g_tracker->open[level].menu)->items;
	int count = (int)items.size(), at = g_tracker->open[level].hot;
	for (int i = 0; i < count; ++i)
	{
		at = at < 0 ? (direction > 0 ? 0 : count - 1) : (at + direction + count) % count;
		if (selectable(items[at]))
		{
			setHot(level, at);
			return;
		}
	}
}

bool locate(POINT p, int &level, int &item)
{
	for (level = (int)g_tracker->open.size() - 1; level >= 0; --level)
	{
		const Popup &popup = g_tracker->open[level];
		if (!PtInRect(&popup.window->rect, p))
			continue;
		POINT local = { p.x - popup.window->rect.left, p.y - popup.window->rect.top };
		item = -1;
		for (size_t i = 0; i < popup.rows.size(); ++i)
		{
			if (PtInRect(&popup.rows[i], local) && selectable(toMenu(popup.menu)->items[i]))
				item = (int)i;
		}
		return true;
	}
	return false;
}

void keyInMenu(int key)
{
	int level = (int)g_tracker->open.size() - 1;
	if (!g_tracker->underline)
	{
		g_tracker->underline = true;
		for (const Popup &p : g_tracker->open)
			InvalidateRect(toHandle(p.window), nullptr, FALSE);
	}
	switch (key)
	{
	case VK_UP: stepHot(-1); break;
	case VK_DOWN: stepHot(1); break;
	case VK_HOME:
		g_tracker->open[level].hot = -1;
		stepHot(1);
		break;
	case VK_END:
		g_tracker->open[level].hot = -1;
		stepHot(-1);
		break;
	case VK_LEFT:
		if (level > 0)
			closeFrom(level);
		if (level > 0)
			notifySelect(level - 1);
		break;
	case VK_RIGHT: openChild(level, true); break;
	case VK_ESCAPE:
		if (level > 0)
			closeFrom(level);
		else
			g_tracker->done = true;
		break;
	case VK_RETURN: accept(level); break;
	case VK_MENU:
	case VK_F10: g_tracker->done = true; break;
	default:
	{
		const std::vector<Item> &items = toMenu(g_tracker->open[level].menu)->items;
		wchar_t c = (wchar_t)towlower((wint_t)key);
		for (size_t i = 0; i < items.size(); ++i)
		{
			if (iswalnum(c) && mnemonic(items[i].text) == c && selectable(items[i]))
			{
				setHot(level, (int)i);
				accept(level);
				return;
			}
		}
		break;
	}
	}
}

}

int trackMenu(HMENU menu, UINT flags, int x, int y, HWND hwnd, const RECT *exclude)
{
	if (g_tracker || !toMenu(menu))
		return 0;
	Tracker tracker;
	tracker.owner = hwnd;
	tracker.flags = flags;
	tracker.underline = GetKeyState(VK_MENU) < 0;
	g_tracker = &tracker;
	auto keep = g_inputFilter;
	g_inputFilter = [](MSG &) { return true; };
	openPopup(menu, x, y, exclude, (flags & TPM_VERTICAL) != 0, -1);
	SetCursor(LoadCursorW(nullptr, IDC_ARROW));
	const UINT_PTR kOpenTimer = 0x6d6e;
	bool pressedInside = false;
	POINT opened;
	GetCursorPos(&opened);
	while (!tracker.done)
	{
		MSG msg;
		nextMessage(msg, true);
		if (msg.message == WM_QUIT)
		{
			PostQuitMessage((int)msg.wParam);
			break;
		}
		bool mouse = msg.message >= WM_MOUSEFIRST && msg.message <= WM_MOUSELAST && !msg.hwnd;
		bool key = msg.message >= WM_KEYFIRST && msg.message <= WM_KEYLAST;
		if ((mouse || key) && g_hookProc)
		{
			if (g_hookProc(MSGF_MENU, 0, (LPARAM)&msg))
				continue;
			if (tracker.done)
				break;
		}
		if (msg.message == WM_TIMER && msg.hwnd == hwnd && msg.wParam == kOpenTimer)
		{
			KillTimer(hwnd, kOpenTimer);
			int level = tracker.pendingLevel;
			if (level >= 0 && level < (int)tracker.open.size() && tracker.open[level].hot == tracker.pendingItem)
			{
				closeFrom(level + 1);
				openChild(level, false);
			}
			continue;
		}
		if (mouse)
		{
			int level, item;
			bool inside = locate(msg.pt, level, item);
			switch (msg.message)
			{
			case WM_MOUSEMOVE:
				if (!inside)
				{
					int last = (int)tracker.open.size() - 1;
					if (tracker.open[last].hot >= 0)
						setHot(last, -1);
					break;
				}
				if (item != tracker.open[level].hot || (int)tracker.open.size() > level + 1)
				{
					// Moving on to an item's own submenu leaves the item lit.
					for (int i = 0; i < level; ++i)
						setHot(i, tracker.open[i + 1].parentItem);
					if (item >= 0 || (int)tracker.open.size() == level + 1)
						setHot(level, item);
					if (item >= 0 && (tracker.pendingLevel != level || tracker.pendingItem != item || (int)tracker.open.size() == level + 1))
					{
						tracker.pendingLevel = level;
						tracker.pendingItem = item;
						SetTimer(hwnd, kOpenTimer, 250, nullptr);
					}
				}
				break;
			case WM_LBUTTONDOWN:
			case WM_RBUTTONDOWN:
				if (!inside)
				{
					tracker.done = true;
					break;
				}
				pressedInside = true;
				if (item >= 0)
				{
					setHot(level, item);
					openChild(level, false);
				}
				break;
			case WM_LBUTTONUP:
			case WM_RBUTTONUP:
			{
				bool dragged = abs(msg.pt.x - opened.x) > dpiScale(4) || abs(msg.pt.y - opened.y) > dpiScale(4);
				if (inside && item >= 0 && (pressedInside || dragged))
				{
					setHot(level, item);
					if (!toMenu(tracker.open[level].menu)->items[item].popup)
						accept(level);
				}
				break;
			}
			case WM_MOUSEWHEEL:
			default:
				break;
			}
			continue;
		}
		if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN)
		{
			keyInMenu((int)msg.wParam);
			continue;
		}
		if (key)
			continue;
		DispatchMessageW(&msg);
	}
	KillTimer(hwnd, kOpenTimer);
	closeFrom(0);
	g_inputFilter = keep;
	notifySelect(-1);
	g_tracker = nullptr;
	return tracker.command;
}

HMENU CreateMenu() { return reinterpret_cast<HMENU>(new Menu()); }
HMENU CreatePopupMenu() { return CreateMenu(); }

BOOL DestroyMenu(HMENU menu)
{
	if (!menu)
		return FALSE;
	for (Item &item : toMenu(menu)->items)
	{
		if (item.popup)
			DestroyMenu(item.popup);
	}
	delete toMenu(menu);
	return TRUE;
}

BOOL AppendMenuW(HMENU menu, UINT flags, UINT_PTR id, LPCWSTR text)
{
	Item item = { flags & ~(UINT)MF_POPUP, (UINT)id, flags & MF_POPUP ? (HMENU)id : nullptr, text && !(flags & MF_SEPARATOR) ? text : L"", L"" };
	size_t tab = item.text.find(L'\t');
	if (tab != std::wstring::npos)
	{
		item.shortcut = item.text.substr(tab + 1);
		item.text.resize(tab);
	}
	toMenu(menu)->items.push_back(item);
	return TRUE;
}

BOOL DeleteMenu(HMENU menu, UINT index, UINT flags)
{
	Menu *owner = nullptr;
	Item *item = find(toMenu(menu), index, flags, &owner);
	if (!item)
		return FALSE;
	if (item->popup)
		DestroyMenu(item->popup);
	owner->items.erase(owner->items.begin() + (item - owner->items.data()));
	return TRUE;
}

int GetMenuItemCount(HMENU menu) { return menu ? (int)toMenu(menu)->items.size() : -1; }

UINT GetMenuItemID(HMENU menu, int position)
{
	const Item *item = find(toMenu(menu), position, MF_BYPOSITION);
	return !item || item->popup ? (UINT)-1 : item->id;
}

HMENU GetSubMenu(HMENU menu, int position)
{
	const Item *item = find(toMenu(menu), position, MF_BYPOSITION);
	return item ? item->popup : nullptr;
}

int GetMenuStringW(HMENU menu, UINT index, LPWSTR buffer, int count, UINT flags)
{
	const Item *item = find(toMenu(menu), index, flags);
	if (!item)
		return 0;
	std::wstring text = item->shortcut.empty() ? item->text : item->text + L"\t" + item->shortcut;
	int length = std::min<int>(count - 1, text.size());
	wmemcpy(buffer, text.c_str(), length);
	buffer[length] = 0;
	return length;
}

DWORD CheckMenuItem(HMENU menu, UINT index, UINT flags)
{
	Item *item = find(toMenu(menu), index, flags);
	if (!item)
		return (DWORD)-1;
	DWORD old = item->flags & MF_CHECKED;
	item->flags = (item->flags & ~(UINT)MF_CHECKED) | (flags & MF_CHECKED);
	return old;
}

BOOL EnableMenuItem(HMENU menu, UINT index, UINT flags)
{
	Item *item = find(toMenu(menu), index, flags);
	if (!item)
		return -1;
	BOOL old = item->flags & (MF_GRAYED | MF_DISABLED);
	item->flags = (item->flags & ~(UINT)(MF_GRAYED | MF_DISABLED)) | (flags & (MF_GRAYED | MF_DISABLED));
	return old;
}

BOOL TrackPopupMenu(HMENU menu, UINT flags, int x, int y, int, HWND hwnd, const RECT *)
{
	return TrackPopupMenuEx(menu, flags, x, y, hwnd, nullptr);
}

BOOL TrackPopupMenuEx(HMENU menu, UINT flags, int x, int y, HWND hwnd, TPMPARAMS *params)
{
	int command = trackMenu(menu, flags, x, y, hwnd, params ? &params->rcExclude : nullptr);
	if (flags & TPM_RETURNCMD)
		return command;
	if (command)
		PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(command, 0), 0);
	return TRUE;
}

BOOL EndMenu()
{
	if (g_tracker)
		g_tracker->done = true;
	return TRUE;
}
