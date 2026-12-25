#include "Splash.h"

#include "Theme.h"
#include "resource.h"

namespace splash
{

namespace
{

const wchar_t *kSplashClass = L"LceUiEditorSplash";
const DWORD kMinimumTime = 1200;

HWND g_window;
HFONT g_title;
DWORD g_shownAt;

void paint(HDC hdc, const RECT &client)
{
	theme::fill(hdc, client, RGB(30, 33, 48));
	theme::frame(hdc, client, RGB(13, 84, 236));

	int logo = theme::scale(112);
	int top = (client.bottom - logo) / 2;
	RECT picture = { theme::scale(32), top, theme::scale(32) + logo, top + logo };
	theme::picture(hdc, IDR_LOGO, picture);

	RECT title = { picture.right + theme::scale(24), top + theme::scale(14), client.right - theme::scale(16), top + theme::scale(52) };
	theme::text(hdc, L"LCE UI Editor", title, RGB(240, 242, 246), DT_LEFT | DT_TOP | DT_SINGLELINE, g_title);
	RECT formats = { title.left, title.bottom, title.right, title.bottom + theme::scale(20) };
	theme::text(hdc, L"Supports FUI and SWF", formats, RGB(176, 182, 200), DT_LEFT | DT_TOP | DT_SINGLELINE, theme::uiFont());
	RECT credit = { title.left, formats.bottom, title.right, formats.bottom + theme::scale(20) };
	theme::text(hdc, L"Version 1.1 by ByteBukkit", credit, RGB(176, 182, 200), DT_LEFT | DT_TOP | DT_SINGLELINE, theme::uiFont());
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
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
			paint(buffer.dc(), client);
		}
		EndPaint(hwnd, &ps);
		return 0;
	}
	case WM_NCHITTEST:
		return HTCAPTION;
	default:
		break;
	}
	return DefWindowProcW(hwnd, message, wParam, lParam);
}

void pump()
{
	MSG msg;
	while (g_window && PeekMessageW(&msg, g_window, 0, 0, PM_REMOVE))
		DispatchMessageW(&msg);
}

}

void show()
{
	WNDCLASSEXW wc = { sizeof(wc) };
	wc.lpfnWndProc = windowProc;
	wc.hInstance = GetModuleHandleW(nullptr);
	wc.hCursor = LoadCursorW(nullptr, IDC_APPSTARTING);
	wc.lpszClassName = kSplashClass;
	RegisterClassExW(&wc);

	g_title = CreateFontW(-theme::scale(30), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
		CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");

	int width = theme::scale(460);
	int height = theme::scale(190);
	POINT cursor;
	GetCursorPos(&cursor);
	MONITORINFO monitor = { sizeof(monitor) };
	GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &monitor);
	RECT work = monitor.rcWork;
	int x = work.left + (work.right - work.left - width) / 2;
	int y = work.top + (work.bottom - work.top - height) / 2;
	g_window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kSplashClass, L"LCE UI Editor", WS_POPUP, x, y, width, height, nullptr, nullptr,
		GetModuleHandleW(nullptr), nullptr);
	if (!g_window)
		return;
	ShowWindow(g_window, SW_SHOWNOACTIVATE);
	UpdateWindow(g_window);
	g_shownAt = GetTickCount();
	pump();
}

void close()
{
	if (!g_window)
		return;
	while (GetTickCount() - g_shownAt < kMinimumTime)
	{
		pump();
		Sleep(15);
	}
	DestroyWindow(g_window);
	g_window = nullptr;
	DeleteObject(g_title);
	g_title = nullptr;
}

}
