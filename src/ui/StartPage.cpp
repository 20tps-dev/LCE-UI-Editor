#include "StartPage.h"

#include "Theme.h"
#include "Tooltip.h"
#include "resource.h"

#include <windowsx.h>

#include <algorithm>

namespace startpage
{

namespace
{

const wchar_t *kStartClass = L"LceUiEditorStartPage";
const int kMaxRecent = 9;

enum class Icon
{
	Document,
	Folder,
	Archive,
	Help,
	Info,
	Swf,
};

struct Entry
{
	RECT rect;
	std::wstring text;
	std::wstring tip;
	Icon icon;
	Choice choice;
	std::wstring path;
};

struct Heading
{
	RECT rect;
	std::wstring text;
};

struct State
{
	HWND hwnd;
	std::vector<Entry> entries;
	std::vector<Heading> headings;
	HFONT title;
	HFONT heading;
	int hot;
	int closeHot;
	bool checkHot;
	bool dontShow;
	bool done;
	Choice choice;
	std::wstring path;
};

State *g_state;

int bannerHeight() { return theme::scale(96); }
int footerHeight() { return theme::scale(40); }

RECT closeRect(const RECT &client)
{
	return { client.right - theme::scale(40), 0, client.right, theme::scale(28) };
}

RECT checkRect(const RECT &client)
{
	int size = theme::scale(13);
	int top = client.bottom - footerHeight() + (footerHeight() - size) / 2;
	return { theme::scale(24), top, theme::scale(24) + size + theme::scale(110), top + size };
}

std::wstring fileName(const std::wstring &path)
{
	size_t slash = path.find_last_of(L"\\/");
	return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

void build(State &state, const RECT &client, const std::vector<std::wstring> &recent)
{
	int row = theme::scale(24);
	int top = bannerHeight() + theme::scale(22);
	auto column = [&](int left, int right, const std::wstring &title, int &y) {
		state.headings.push_back({ { left, y, right, y + theme::scale(26) }, title });
		y += theme::scale(32);
	};
	auto add = [&](int left, int right, int &y, const std::wstring &text, const std::wstring &tip, Icon icon, Choice choice,
				   const std::wstring &path = std::wstring()) {
		state.entries.push_back({ { left, y, right, y + row }, text, tip, icon, choice, path });
		y += row;
	};

	int width = client.right - client.left;
	int gap = theme::scale(28);
	int first = theme::scale(24);
	int firstRight = first + (width - first * 2 - gap * 2) * 44 / 100;
	int second = firstRight + gap;
	int secondRight = second + (width - first * 2 - gap * 2) * 28 / 100;
	int third = secondRight + gap;
	int thirdRight = client.right - first;

	int y = top;
#ifdef __EMSCRIPTEN__
	column(first, firstRight, L"Open", y);
	add(first, firstRight, y, L"FUI or SWF File...", L"Open a .fui or .swf movie from disk", Icon::Folder, Choice::Open);
	add(first, firstRight, y, L"Archive...", L"Open a .fui or .swf movie stored inside an .arc archive", Icon::Archive, Choice::OpenArchive);
#else
	column(first, firstRight, L"Open a Recent Item", y);
	for (size_t i = 0; i < recent.size() && (int)i < kMaxRecent; ++i)
		{
		const std::wstring &file = recent[i];
		bool swf = file.size() > 4 && _wcsicmp(file.c_str() + file.size() - 4, L".swf") == 0;
		add(first, firstRight, y, fileName(file), file, swf ? Icon::Swf : Icon::Document, Choice::Recent, file);
	}
	add(first, firstRight, y, L"Open...", L"Browse for a .fui or .swf file to open (Ctrl+O)", Icon::Folder, Choice::Open);
#endif

	y = top;
	column(second, secondRight, L"Create New", y);
	add(second, secondRight, y, L"FUI Document", L"Create a new, empty FUI document (Ctrl+N)", Icon::Document, Choice::New);
	add(second, secondRight, y, L"SWF Document", L"Create a new, empty SWF document", Icon::Swf, Choice::NewSwf);

	y = top;
#ifndef __EMSCRIPTEN__
	column(third, thirdRight, L"Open", y);
	add(third, thirdRight, y, L"FUI or SWF File...", L"Open a .fui or .swf movie from disk", Icon::Folder, Choice::Open);
	add(third, thirdRight, y, L"Archive...", L"Open a .fui or .swf movie stored inside an .arc archive", Icon::Archive, Choice::OpenArchive);
	y += theme::scale(14);
#endif
	column(third, thirdRight, L"Help", y);
	add(third, thirdRight, y, L"Keyboard Shortcuts", L"List every keyboard shortcut (F1)", Icon::Help, Choice::Shortcuts);
	add(third, thirdRight, y, L"About LCE UI Editor", L"Version and credits", Icon::Info, Choice::About);
}

void drawIcon(HDC hdc, Icon icon, const RECT &rect)
{
	int size = theme::scale(16);
	RECT box = { rect.left, rect.top + (rect.bottom - rect.top - size) / 2, rect.left + size, rect.top + (rect.bottom - rect.top - size) / 2 + size };
	if (icon == Icon::Document || icon == Icon::Swf)
	{
		theme::picture(hdc, icon == Icon::Swf ? IDR_SWF : IDR_DOCUMENT, box);
		return;
	}
	theme::glyph(hdc, icon == Icon::Folder ? theme::Glyph::Folder : icon == Icon::Archive ? theme::Glyph::Archive : icon == Icon::Help ? theme::Glyph::Help : theme::Glyph::Info,
		box, theme::Text);
}

void paint(State &state, HDC hdc, const RECT &client)
{
	RECT banner = { client.left, client.top, client.right, client.top + bannerHeight() };
	theme::gradient(hdc, banner, RGB(52, 54, 60), RGB(24, 25, 29));
	theme::line(hdc, banner.left, banner.bottom - 1, banner.right, banner.bottom - 1, RGB(58, 120, 200));
	int logo = theme::scale(64);
	RECT picture = { theme::scale(24), (bannerHeight() - logo) / 2, theme::scale(24) + logo, (bannerHeight() - logo) / 2 + logo };
	theme::picture(hdc, IDR_LOGO, picture);
	RECT title = { picture.right + theme::scale(18), picture.top + theme::scale(4), client.right - theme::scale(50), picture.top + theme::scale(42) };
	theme::text(hdc, L"LCE UI Editor", title, RGB(240, 242, 246), DT_LEFT | DT_TOP | DT_SINGLELINE, state.title);
	RECT subtitle = { title.left, title.bottom, title.right, picture.bottom };
	theme::text(hdc, L"FUI and SWF editor for Legacy Console Edition", subtitle, RGB(140, 180, 230), DT_LEFT | DT_TOP | DT_SINGLELINE, theme::uiFont());

	RECT close = closeRect(client);
	if (state.closeHot)
		theme::gradient(hdc, close, RGB(214, 56, 56), RGB(176, 32, 32));
	int cx = (close.left + close.right) / 2;
	int cy = (close.top + close.bottom) / 2;
	int half = theme::scale(5);
	theme::line(hdc, cx - half, cy - half, cx + half + 1, cy + half + 1, RGB(230, 230, 230));
	theme::line(hdc, cx + half, cy - half, cx - half - 1, cy + half + 1, RGB(230, 230, 230));

	RECT body = { client.left, banner.bottom, client.right, client.bottom - footerHeight() };
	theme::gradient(hdc, body, RGB(244, 244, 244), RGB(226, 226, 226));

	for (const Heading &heading : state.headings)
	{
		theme::text(hdc, heading.text, heading.rect, RGB(60, 60, 60), DT_LEFT | DT_VCENTER | DT_SINGLELINE, state.heading);
		theme::line(hdc, heading.rect.left, heading.rect.bottom, heading.rect.right, heading.rect.bottom, RGB(190, 190, 190));
		theme::line(hdc, heading.rect.left, heading.rect.bottom + 1, heading.rect.right, heading.rect.bottom + 1, RGB(255, 255, 255));
	}

	for (size_t i = 0; i < state.entries.size(); ++i)
	{
		const Entry &entry = state.entries[i];
		bool hot = (int)i == state.hot;
		if (hot)
		{
			theme::gradient(hdc, entry.rect, RGB(222, 234, 250), RGB(200, 218, 244));
			theme::frame(hdc, entry.rect, RGB(150, 182, 226));
		}
		RECT icon = { entry.rect.left + theme::scale(4), entry.rect.top, entry.rect.left + theme::scale(20), entry.rect.bottom };
		drawIcon(hdc, entry.icon, icon);
		RECT label = { icon.right + theme::scale(6), entry.rect.top, entry.rect.right - theme::scale(4), entry.rect.bottom };
		COLORREF color = hot ? theme::HotText : RGB(34, 34, 34);
		theme::text(hdc, entry.text, label, color, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, theme::uiFont());
		if (hot)
		{
			int textRight = std::min<int>(label.right, label.left + theme::textWidth(hdc, entry.text, theme::uiFont()));
			int underline = (label.top + label.bottom) / 2 + theme::scale(7);
			theme::line(hdc, label.left, underline, textRight, underline, color);
		}
	}

	RECT footer = { client.left, client.bottom - footerHeight(), client.right, client.bottom };
	theme::gradient(hdc, footer, RGB(214, 214, 214), RGB(196, 196, 196));
	theme::line(hdc, footer.left, footer.top, footer.right, footer.top, RGB(170, 170, 170));
	RECT check = checkRect(client);
	RECT box = { check.left, check.top, check.left + (check.bottom - check.top), check.bottom };
	theme::fill(hdc, box, theme::FieldBack);
	theme::frame(hdc, box, state.checkHot ? theme::Selection : theme::FieldBorder);
	if (state.dontShow)
	{
		int unit = (box.right - box.left) / 6;
		for (int t = 0; t < 2; ++t)
		{
			theme::line(hdc, box.left + unit, box.top + unit * 3 + t, box.left + unit * 2 + 1, box.top + unit * 4 + 1 + t, theme::Text);
			theme::line(hdc, box.left + unit * 2 + 1, box.top + unit * 4 + 1 + t, box.right - unit, box.top + unit + t, theme::Text);
		}
	}
	RECT checkLabel = { box.right + theme::scale(6), footer.top, check.right + theme::scale(40), footer.bottom };
	theme::text(hdc, L"Don't show again", checkLabel, state.checkHot ? theme::HotText : theme::Text, DT_LEFT | DT_VCENTER | DT_SINGLELINE, theme::uiFont());
	RECT hint = { checkLabel.right, footer.top, footer.right - theme::scale(24), footer.bottom };
	theme::text(hdc, L"Created by ByteBukkit", hint, theme::TextDim, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS,
		theme::uiFont());

	theme::frame(hdc, client, RGB(40, 40, 40));
}

int entryAt(State &state, POINT point)
{
	for (size_t i = 0; i < state.entries.size(); ++i)
	{
		if (PtInRect(&state.entries[i].rect, point))
			return (int)i;
	}
	return -1;
}

void finish(State &state, Choice choice, const std::wstring &path = std::wstring())
{
	state.choice = choice;
	state.path = path;
	state.done = true;
	tooltip::hide();
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	State *state = g_state;
	if (!state)
		return DefWindowProcW(hwnd, message, wParam, lParam);
	switch (message)
	{
	case WM_DROPFILES:
		// The editor opens the files once this page is out of the way.
		PostMessageW(GetWindow(hwnd, GW_OWNER), WM_DROPFILES, wParam, 0);
		SendMessageW(hwnd, WM_CLOSE, 0, 0);
		return 0;
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		HDC hdc = BeginPaint(hwnd, &ps);
		RECT client;
		GetClientRect(hwnd, &client);
		{
			theme::Buffer buffer(hdc, client);
			paint(*state, buffer.dc(), client);
		}
		EndPaint(hwnd, &ps);
		return 0;
	}
	case WM_NCHITTEST:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		ScreenToClient(hwnd, &point);
		RECT client;
		GetClientRect(hwnd, &client);
		RECT close = closeRect(client);
		if (point.y < bannerHeight() && !PtInRect(&close, point))
			return HTCAPTION;
		return HTCLIENT;
	}
	case WM_MOUSEMOVE:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		RECT client;
		GetClientRect(hwnd, &client);
		RECT close = closeRect(client);
		RECT check = checkRect(client);
		int hot = entryAt(*state, point);
		int closeHot = PtInRect(&close, point) ? 1 : 0;
		bool checkHot = PtInRect(&check, point) != FALSE;
		if (hot >= 0)
			tooltip::hover(hwnd, state->entries[hot].tip);
		else if (closeHot)
			tooltip::hover(hwnd, L"Close");
		else if (checkHot)
			tooltip::hover(hwnd, L"Skip this screen at startup (Help > Welcome Screen brings it back)");
		else
			tooltip::hover(hwnd, L"");
		if (hot != state->hot || closeHot != state->closeHot || checkHot != state->checkHot)
		{
			state->hot = hot;
			state->closeHot = closeHot;
			state->checkHot = checkHot;
			SetCursor(LoadCursorW(nullptr, hot >= 0 || checkHot ? IDC_HAND : IDC_ARROW));
			TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, hwnd, 0 };
			TrackMouseEvent(&track);
			InvalidateRect(hwnd, nullptr, FALSE);
		}
		return 0;
	}
	case WM_SETCURSOR:
		if (LOWORD(lParam) == HTCLIENT)
		{
			SetCursor(LoadCursorW(nullptr, state->hot >= 0 || state->checkHot ? IDC_HAND : IDC_ARROW));
			return TRUE;
		}
		break;
	case WM_MOUSELEAVE:
		state->hot = -1;
		state->closeHot = 0;
		state->checkHot = false;
		tooltip::hover(hwnd, L"");
		InvalidateRect(hwnd, nullptr, FALSE);
		return 0;
	case WM_LBUTTONUP:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		RECT client;
		GetClientRect(hwnd, &client);
		RECT close = closeRect(client);
		RECT check = checkRect(client);
		int hit = entryAt(*state, point);
		if (hit >= 0)
			finish(*state, state->entries[hit].choice, state->entries[hit].path);
		else if (PtInRect(&close, point))
			finish(*state, Choice::None);
		else if (PtInRect(&check, point))
		{
			state->dontShow = !state->dontShow;
			InvalidateRect(hwnd, nullptr, FALSE);
		}
		return 0;
	}
	case WM_CLOSE:
		finish(*state, Choice::None);
		return 0;
	default:
		break;
	}
	return DefWindowProcW(hwnd, message, wParam, lParam);
}

}

Choice show(HWND owner, const std::vector<std::wstring> &recent, bool &dontShow, std::wstring &path)
{
	static bool registered = false;
	if (!registered)
	{
		WNDCLASSEXW wc = { sizeof(wc) };
		wc.style = CS_DROPSHADOW;
		wc.lpfnWndProc = windowProc;
		wc.hInstance = GetModuleHandleW(nullptr);
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		wc.lpszClassName = kStartClass;
		RegisterClassExW(&wc);
		registered = true;
	}

	State state = {};
	state.hot = -1;
	state.dontShow = dontShow;
	state.title = CreateFontW(-theme::scale(30), 0, 0, 0, FW_LIGHT, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
		CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI Light");
	state.heading = CreateFontW(-theme::scale(15), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
		CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");

	int width = theme::scale(720);
	int height = theme::scale(470);
	RECT frame;
	GetWindowRect(owner, &frame);
	MONITORINFO monitor = { sizeof(monitor) };
	GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor);
	if (!IsWindowVisible(owner) || IsIconic(owner))
		frame = monitor.rcWork;
	int x = std::max<int>(monitor.rcWork.left, frame.left + (frame.right - frame.left - width) / 2);
	int y = std::max<int>(monitor.rcWork.top, frame.top + (frame.bottom - frame.top - height) / 2);

	g_state = &state;
	RECT client = { 0, 0, width, height };
	build(state, client, recent);
	state.hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, kStartClass, L"Welcome to LCE UI Editor", WS_POPUP | WS_CLIPCHILDREN, x, y, width, height, owner, nullptr,
		GetModuleHandleW(nullptr), nullptr);
	if (state.hwnd)
	{
		EnableWindow(owner, FALSE);
		ShowWindow(state.hwnd, SW_SHOW);
		SetForegroundWindow(state.hwnd);
		MSG msg;
		bool quit = false;
		while (!state.done)
		{
			if (GetMessageW(&msg, nullptr, 0, 0) <= 0)
			{
				quit = true;
				break;
			}
			if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE)
			{
				finish(state, Choice::None);
				continue;
			}
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
		EnableWindow(owner, TRUE);
		DestroyWindow(state.hwnd);
		SetForegroundWindow(owner);
		if (quit)
			PostQuitMessage((int)msg.wParam);
	}
	g_state = nullptr;
	DeleteObject(state.title);
	DeleteObject(state.heading);
	dontShow = state.dontShow;
	path = state.path;
	return state.choice;
}

}
