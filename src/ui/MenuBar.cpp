#include "MenuBar.h"

#include "Theme.h"
#include "Tooltip.h"
#include "resource.h"

#include <commctrl.h>

#include <algorithm>

namespace
{

const wchar_t *kMenuBarClass = L"LceUiEditorMenuBar";
MenuBar *g_tracking = nullptr;

}

MenuBar::MenuBar()
	: m_hwnd(nullptr), m_search(nullptr), m_searchDefault(nullptr), m_menu(nullptr), m_hot(-1), m_open(-1), m_pending(-1),
	  m_pendingKeyboard(false), m_workspaceHot(false), m_tracking(false), m_inSubmenu(false), m_onPopupItem(false), m_captionHot(-1),
	  m_captionPressed(-1), m_hook(nullptr)
{
}

MenuBar::~MenuBar()
{
	if (m_hook)
		UnhookWindowsHookEx(m_hook);
}

HWND MenuBar::create(HWND parent, HMENU menu)
{
	static bool registered = false;
	if (!registered)
	{
		WNDCLASSEXW wc = { sizeof(wc) };
		wc.lpfnWndProc = windowProc;
		wc.hInstance = GetModuleHandleW(nullptr);
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		wc.lpszClassName = kMenuBarClass;
		RegisterClassExW(&wc);
		registered = true;
	}
	m_menu = menu;
	m_hwnd = CreateWindowExW(0, kMenuBarClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 10, height(), parent, nullptr,
		GetModuleHandleW(nullptr), this);
	m_search = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10, m_hwnd, nullptr,
		GetModuleHandleW(nullptr), nullptr);
	SendMessageW(m_search, WM_SETFONT, (WPARAM)theme::uiFont(), FALSE);
	SendMessageW(m_search, EM_SETCUEBANNER, TRUE, (LPARAM)L"Search library");
	SetWindowLongPtrW(m_search, GWLP_USERDATA, (LONG_PTR)this);
	m_searchDefault = (WNDPROC)SetWindowLongPtrW(m_search, GWLP_WNDPROC, (LONG_PTR)searchProc);
	measure();
	return m_hwnd;
}

int MenuBar::height() const
{
	return theme::scale(34);
}

void MenuBar::setWorkspace(const std::wstring &name)
{
	m_workspace = name;
	if (m_hwnd)
	{
		RECT client;
		GetClientRect(m_hwnd, &client);
		SendMessageW(m_hwnd, WM_SIZE, 0, MAKELPARAM(client.right, client.bottom));
		InvalidateRect(m_hwnd, nullptr, FALSE);
	}
}

void MenuBar::setTitle(const std::wstring &title)
{
	if (title == m_title)
		return;
	m_title = title;
	if (m_hwnd)
		InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MenuBar::focusSearch()
{
	SetFocus(m_search);
	SendMessageW(m_search, EM_SETSEL, 0, -1);
}

void MenuBar::measure()
{
	m_items.clear();
	HDC hdc = GetDC(m_hwnd);
	int x = theme::scale(44);
	int count = GetMenuItemCount(m_menu);
	for (int i = 0; i < count; ++i)
	{
		wchar_t buffer[128] = {};
		GetMenuStringW(m_menu, i, buffer, 128, MF_BYPOSITION);
		Item item;
		item.text = buffer;
		item.mnemonic = 0;
		size_t amp = item.text.find(L'&');
		if (amp != std::wstring::npos && amp + 1 < item.text.size())
			item.mnemonic = (wchar_t)towlower(item.text[amp + 1]);
		item.popup = GetSubMenu(m_menu, i);
		std::wstring plain = item.text;
		if (amp != std::wstring::npos)
			plain.erase(amp, 1);
		int width = theme::textWidth(hdc, plain, theme::uiFont()) + theme::scale(14);
		item.rect = { x, 0, x + width, height() };
		x += width;
		m_items.push_back(item);
	}
	ReleaseDC(m_hwnd, hdc);
}

int MenuBar::itemAt(POINT point) const
{
	for (size_t i = 0; i < m_items.size(); ++i)
	{
		if (PtInRect(&m_items[i].rect, point))
			return (int)i;
	}
	return -1;
}

RECT MenuBar::searchRect() const
{
	RECT client;
	GetClientRect(m_hwnd, &client);
	int width = theme::scale(170);
	int inset = theme::scale(7);
#ifdef __EMSCRIPTEN__
	int right = captionRect(1).left - theme::scale(10);
#else
	int right = captionRect(0).left - theme::scale(10);
#endif
	return { right - width, inset, right, client.bottom - inset };
}

RECT MenuBar::captionRect(int index) const
{
	RECT client;
	GetClientRect(m_hwnd, &client);
	int width = theme::scale(40);
#ifdef __EMSCRIPTEN__
	int right = client.right;
#else
	int right = client.right - (2 - index) * width;
#endif
	return { right - width, 0, right, theme::scale(26) };
}

int MenuBar::captionAt(POINT point) const
{
#ifdef __EMSCRIPTEN__
	for (int i = 1; i < 2; ++i)
#else
	for (int i = 0; i < 3; ++i)
#endif
	{
		RECT rect = captionRect(i);
		if (PtInRect(&rect, point))
			return i;
	}
	return -1;
}

RECT MenuBar::workspaceRect() const
{
	RECT search = searchRect();
	HDC hdc = GetDC(m_hwnd);
	int width = theme::textWidth(hdc, m_workspace, theme::uiFont()) + theme::scale(28);
	ReleaseDC(m_hwnd, hdc);
	return { search.left - theme::scale(10) - width, search.top, search.left - theme::scale(10), search.bottom };
}

void MenuBar::paint(HDC hdc, const RECT &client)
{
	theme::gradient(hdc, client, theme::shade(theme::MenuBar, 16), theme::shade(theme::MenuBar, -12));
	theme::line(hdc, client.left, client.bottom - 1, client.right, client.bottom - 1, theme::AppBack);

	int logo = theme::scale(28);
	RECT badge = { theme::scale(8), (client.bottom - logo) / 2, theme::scale(8) + logo, (client.bottom - logo) / 2 + logo };
	theme::picture(hdc, IDR_LOGO, badge);

	for (size_t i = 0; i < m_items.size(); ++i)
	{
		const Item &item = m_items[i];
		bool active = (int)i == m_open || (m_open < 0 && (int)i == m_hot);
		if (active)
		{
			RECT hot = item.rect;
			InflateRect(&hot, 0, -theme::scale(5));
			theme::fill(hdc, hot, (int)i == m_open ? theme::Selection : theme::MenuHot);
		}
		theme::text(hdc, item.text, item.rect, theme::MenuText, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_HIDEPREFIX, theme::uiFont());
	}

	RECT area = { m_items.empty() ? 0 : m_items.back().rect.right + theme::scale(16), 0,
		(m_workspace.empty() ? searchRect().left : workspaceRect().left) - theme::scale(16), client.bottom };
	if (area.right > area.left)
	{
		int width = theme::textWidth(hdc, m_title, theme::uiFont());
		int left = (client.right - width) / 2;
		left = std::max<int>(area.left, std::min<int>(left, area.right - width));
		RECT title = { left, area.top, area.right, area.bottom };
		theme::text(hdc, m_title, title, theme::MenuText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, theme::uiFont());
	}

	if (!m_workspace.empty())
	{
		RECT button = workspaceRect();
		COLORREF face = m_workspaceHot ? theme::MenuHot : theme::MenuBar;
		theme::gradient(hdc, button, theme::shade(face, 20), theme::shade(face, -14));
		theme::frame(hdc, button, m_workspaceHot ? theme::PanelHeaderText : theme::PanelBorder);
		RECT label = button;
		label.left += theme::scale(6);
		label.right -= theme::scale(16);
		theme::text(hdc, m_workspace, label, theme::MenuText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, theme::uiFont());
		RECT arrow = { button.right - theme::scale(16), button.top, button.right - theme::scale(2), button.bottom };
		theme::glyph(hdc, theme::Glyph::Expanded, arrow, theme::MenuText);
	}

	RECT search = searchRect();
	RECT box = search;
	theme::fill(hdc, box, theme::FieldBack);
	theme::frame(hdc, box, theme::FieldBorder);
	RECT icon = { box.left + theme::scale(2), box.top, box.left + theme::scale(18), box.bottom };
	theme::glyph(hdc, theme::Glyph::Search, icon, theme::TextDim);

#ifdef __EMSCRIPTEN__
	bool zoomed = IsFullscreen() != FALSE;
	for (int i = 1; i < 2; ++i)
#else
	bool zoomed = IsZoomed(GetParent(m_hwnd)) != FALSE;
	for (int i = 0; i < 3; ++i)
#endif
	{
		RECT button = captionRect(i);
		bool pressed = i == m_captionPressed && i == m_captionHot;
		if (i == m_captionHot || pressed)
		{
			COLORREF face = i == 2 ? RGB(200, 40, 40) : theme::MenuHot;
			if (pressed)
				face = theme::shade(face, -24);
			theme::gradient(hdc, button, theme::shade(face, 14), theme::shade(face, -10));
		}
		int cx = (button.left + button.right) / 2;
		int cy = (button.top + button.bottom) / 2;
		int half = theme::scale(5);
		COLORREF ink = theme::MenuText;
		if (i == 0)
			theme::fill(hdc, { cx - half, cy, cx + half, cy + 1 }, ink);
		else if (i == 1 && !zoomed)
			theme::frame(hdc, { cx - half, cy - half, cx + half, cy + half }, ink);
		else if (i == 1)
		{
			int step = theme::scale(2);
			theme::frame(hdc, { cx - half, cy - half + step, cx + half - step, cy + half }, ink);
			theme::line(hdc, cx - half + step, cy - half, cx + half, cy - half, ink);
			theme::line(hdc, cx + half - 1, cy - half, cx + half - 1, cy + half - step, ink);
		}
		else
		{
			theme::line(hdc, cx - half, cy - half, cx + half + 1, cy + half + 1, ink);
			theme::line(hdc, cx + half, cy - half, cx - half - 1, cy + half + 1, ink);
		}
	}
}

void MenuBar::openMenu(int index, bool keyboard)
{
	if (index >= 0 && index < (int)m_items.size() && !m_tracking)
		track(index, keyboard);
}

bool MenuBar::openMnemonic(wchar_t key)
{
	key = (wchar_t)towlower(key);
	for (size_t i = 0; i < m_items.size(); ++i)
	{
		if (m_items[i].mnemonic == key)
		{
			openMenu((int)i, true);
			return true;
		}
	}
	return false;
}

void MenuBar::track(int index, bool keyboard)
{
	m_tracking = true;
	g_tracking = this;
	m_hook = SetWindowsHookExW(WH_MSGFILTER, filterHook, nullptr, GetCurrentThreadId());
	m_pending = index;
	m_pendingKeyboard = keyboard;
	UINT command = 0;
	while (m_pending >= 0 && !command)
	{
		int current = m_pending;
		bool fromKeyboard = m_pendingKeyboard;
		m_pending = -1;
		m_open = current;
		m_inSubmenu = false;
		m_onPopupItem = false;
		InvalidateRect(m_hwnd, nullptr, FALSE);
		UpdateWindow(m_hwnd);

		RECT rect = m_items[current].rect;
		MapWindowPoints(m_hwnd, nullptr, (POINT *)&rect, 2);
		TPMPARAMS params = { sizeof(params) };
		params.rcExclude = rect;
		if (fromKeyboard)
			PostMessageW(m_hwnd, WM_KEYDOWN, VK_DOWN, 0);
		command = TrackPopupMenuEx(m_items[current].popup, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_VERTICAL | TPM_RETURNCMD | TPM_NOANIMATION,
			rect.left, rect.bottom, m_hwnd, &params);
	}
	UnhookWindowsHookEx(m_hook);
	m_hook = nullptr;
	g_tracking = nullptr;
	m_tracking = false;
	m_open = -1;

	POINT cursor;
	GetCursorPos(&cursor);
	ScreenToClient(m_hwnd, &cursor);
	m_hot = itemAt(cursor);
	if (m_hot >= 0)
	{
		TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, m_hwnd, 0 };
		TrackMouseEvent(&tme);
	}
	InvalidateRect(m_hwnd, nullptr, FALSE);
	if (command)
		SendMessageW(GetParent(m_hwnd), WM_COMMAND, MAKEWPARAM(command, 0), 0);
}

LRESULT CALLBACK MenuBar::filterHook(int code, WPARAM wParam, LPARAM lParam)
{
	MenuBar *bar = g_tracking;
	if (code == MSGF_MENU && bar)
	{
		MSG *msg = reinterpret_cast<MSG *>(lParam);
		int count = (int)bar->m_items.size();
		switch (msg->message)
		{
		case WM_MOUSEMOVE:
		{
			POINT point = msg->pt;
			ScreenToClient(bar->m_hwnd, &point);
			int index = bar->itemAt(point);
			if (index >= 0 && index != bar->m_open)
			{
				bar->m_pending = index;
				bar->m_pendingKeyboard = false;
				EndMenu();
				return TRUE;
			}
			break;
		}
		case WM_LBUTTONDOWN:
		{
			POINT point = msg->pt;
			ScreenToClient(bar->m_hwnd, &point);
			if (bar->itemAt(point) == bar->m_open)
			{
				bar->m_pending = -1;
				EndMenu();
				return TRUE;
			}
			break;
		}
		case WM_KEYDOWN:
			if (msg->wParam == VK_LEFT && !bar->m_inSubmenu)
			{
				bar->m_pending = (bar->m_open + count - 1) % count;
				bar->m_pendingKeyboard = true;
				EndMenu();
				return TRUE;
			}
			if (msg->wParam == VK_RIGHT && !bar->m_onPopupItem)
			{
				bar->m_pending = (bar->m_open + 1) % count;
				bar->m_pendingKeyboard = true;
				EndMenu();
				return TRUE;
			}
			break;
		default:
			break;
		}
	}
	return CallNextHookEx(nullptr, code, wParam, lParam);
}

LRESULT MenuBar::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		HDC hdc = BeginPaint(m_hwnd, &ps);
		RECT client;
		GetClientRect(m_hwnd, &client);
		{
			theme::Buffer buffer(hdc, client);
			paint(buffer.dc(), client);
		}
		EndPaint(m_hwnd, &ps);
		return 0;
	}
	case WM_SIZE:
	{
		RECT search = searchRect();
		int inset = theme::scale(2);
		int textHeight = theme::scale(15);
		int top = search.top + (search.bottom - search.top - textHeight) / 2;
		MoveWindow(m_search, search.left + theme::scale(20), top, search.right - search.left - theme::scale(20) - inset, textHeight, TRUE);
		InvalidateRect(m_hwnd, nullptr, FALSE);
		return 0;
	}
	case WM_NCHITTEST:
	{
		POINT point = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
		ScreenToClient(m_hwnd, &point);
		RECT workspace = workspaceRect();
		RECT search = searchRect();
		if (itemAt(point) >= 0 || captionAt(point) >= 0 || PtInRect(&search, point) || (!m_workspace.empty() && PtInRect(&workspace, point)) ||
			GetCapture() == m_hwnd)
			return HTCLIENT;
		return HTTRANSPARENT;
	}
	case WM_MOUSEMOVE:
	{
		POINT point = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
		int hot = itemAt(point);
		RECT workspace = workspaceRect();
		bool workspaceHot = !m_workspace.empty() && PtInRect(&workspace, point);
		int captionHot = captionAt(point);
		static const wchar_t *kCaptionTips[] = { L"Minimize", L"Maximize", L"Close" };
		if (captionHot >= 0)
#ifdef __EMSCRIPTEN__
			tooltip::hover(m_hwnd, IsFullscreen() ? L"Exit Full Screen" : L"Full Screen");
#else
			tooltip::hover(m_hwnd, captionHot == 1 && IsZoomed(GetParent(m_hwnd)) ? L"Restore Down" : kCaptionTips[captionHot]);
#endif
		else if (workspaceHot)
			tooltip::hover(m_hwnd, L"Workspace: " + m_workspace);
		else
			tooltip::hover(m_hwnd, L"");
		if (hot != m_hot || workspaceHot != m_workspaceHot || captionHot != m_captionHot)
		{
			m_hot = hot;
			m_workspaceHot = workspaceHot;
			m_captionHot = captionHot;
			InvalidateRect(m_hwnd, nullptr, FALSE);
			TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, m_hwnd, 0 };
			TrackMouseEvent(&tme);
		}
		return 0;
	}
	case WM_MOUSELEAVE:
		m_hot = -1;
		m_workspaceHot = false;
		m_captionHot = -1;
		tooltip::hover(m_hwnd, L"");
		InvalidateRect(m_hwnd, nullptr, FALSE);
		return 0;
	case WM_LBUTTONDOWN:
	{
		POINT point = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
		tooltip::hide();
		int caption = captionAt(point);
		if (caption >= 0)
		{
			m_captionPressed = caption;
			m_captionHot = caption;
			SetCapture(m_hwnd);
			InvalidateRect(m_hwnd, nullptr, FALSE);
			return 0;
		}
		int index = itemAt(point);
		if (index >= 0)
		{
			track(index, false);
			return 0;
		}
		RECT workspace = workspaceRect();
		if (!m_workspace.empty() && PtInRect(&workspace, point) && onWorkspace)
		{
			POINT anchor = { workspace.left, workspace.bottom };
			ClientToScreen(m_hwnd, &anchor);
			onWorkspace(anchor);
			return 0;
		}
		RECT search = searchRect();
		if (PtInRect(&search, point))
			focusSearch();
		return 0;
	}
	case WM_LBUTTONUP:
		if (m_captionPressed >= 0)
		{
			POINT point = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
			int caption = m_captionPressed;
			m_captionPressed = -1;
			ReleaseCapture();
			InvalidateRect(m_hwnd, nullptr, FALSE);
			if (captionAt(point) == caption)
			{
				HWND parent = GetParent(m_hwnd);
				WPARAM command = caption == 0 ? SC_MINIMIZE : caption == 2 ? SC_CLOSE : IsZoomed(parent) ? SC_RESTORE : SC_MAXIMIZE;
				m_captionHot = -1;
#ifdef __EMSCRIPTEN__
				ToggleFullscreen();
#else
				PostMessageW(parent, WM_SYSCOMMAND, command, 0);
#endif
			}
		}
		return 0;
	case WM_CAPTURECHANGED:
		if (m_captionPressed >= 0)
		{
			m_captionPressed = -1;
			InvalidateRect(m_hwnd, nullptr, FALSE);
		}
		return 0;
	case WM_MENUSELECT:
	{
		HMENU menu = (HMENU)lParam;
		UINT flags = HIWORD(wParam);
		m_inSubmenu = m_open >= 0 && menu != m_items[m_open].popup;
		m_onPopupItem = flags != 0xffff && (flags & MF_POPUP) != 0;
		return 0;
	}
	case WM_INITMENUPOPUP:
		return SendMessageW(GetParent(m_hwnd), WM_INITMENUPOPUP, wParam, lParam);
	case WM_COMMAND:
		if (HIWORD(wParam) == EN_CHANGE && (HWND)lParam == m_search && onSearch)
		{
			int length = GetWindowTextLengthW(m_search);
			std::wstring text(length, L'\0');
			if (length)
				GetWindowTextW(m_search, &text[0], length + 1);
			onSearch(text);
		}
		return 0;
	default:
		break;
	}
	return DefWindowProcW(m_hwnd, message, wParam, lParam);
}

LRESULT CALLBACK MenuBar::searchProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	MenuBar *bar = reinterpret_cast<MenuBar *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	if (message == WM_KEYDOWN && wParam == VK_ESCAPE)
	{
		SetWindowTextW(hwnd, L"");
		SetFocus(GetParent(GetParent(hwnd)));
		return 0;
	}
	if (message == WM_CHAR && (wParam == VK_RETURN || wParam == VK_ESCAPE))
		return 0;
	return CallWindowProcW(bar->m_searchDefault, hwnd, message, wParam, lParam);
}

LRESULT CALLBACK MenuBar::windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	if (message == WM_NCCREATE)
	{
		CREATESTRUCTW *create = reinterpret_cast<CREATESTRUCTW *>(lParam);
		MenuBar *bar = reinterpret_cast<MenuBar *>(create->lpCreateParams);
		bar->m_hwnd = hwnd;
		SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)bar);
	}
	MenuBar *bar = reinterpret_cast<MenuBar *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	if (!bar)
		return DefWindowProcW(hwnd, message, wParam, lParam);
	return bar->handle(message, wParam, lParam);
}
