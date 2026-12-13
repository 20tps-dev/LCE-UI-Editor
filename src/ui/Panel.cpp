#include "Panel.h"

#include "Theme.h"

namespace
{

const wchar_t *kPanelClass = L"LceUiEditorPanel";

void registerClass()
{
	static bool registered = false;
	if (registered)
		return;
	WNDCLASSEXW wc = { sizeof(wc) };
	wc.style = CS_DBLCLKS;
	wc.lpfnWndProc = DefWindowProcW;
	wc.hInstance = GetModuleHandleW(nullptr);
	wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	wc.lpszClassName = kPanelClass;
	RegisterClassExW(&wc);
	registered = true;
}

}

Panel::Panel(const std::wstring &id, const std::wstring &title) : m_hwnd(nullptr), m_id(id), m_title(title)
{
}

Panel::~Panel()
{
	if (m_hwnd)
	{
		SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, 0);
		DestroyWindow(m_hwnd);
	}
}

HWND Panel::create(HWND parent)
{
	registerClass();
	m_hwnd = CreateWindowExW(0, kPanelClass, m_title.c_str(), WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
		0, 0, 10, 10, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
	SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, (LONG_PTR)this);
	SetWindowLongPtrW(m_hwnd, GWLP_WNDPROC, (LONG_PTR)windowProc);
	onCreate();
	return m_hwnd;
}

void Panel::invalidate() const
{
	if (m_hwnd)
		InvalidateRect(m_hwnd, nullptr, FALSE);
}

RECT Panel::clientRect() const
{
	RECT rect = {};
	GetClientRect(m_hwnd, &rect);
	return rect;
}

void Panel::paint(HDC hdc, const RECT &client)
{
	theme::fill(hdc, client, theme::PanelBody);
}

LRESULT Panel::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		HDC hdc = BeginPaint(m_hwnd, &ps);
		RECT client = clientRect();
		{
			theme::Buffer buffer(hdc, client);
			paint(buffer.dc(), client);
		}
		EndPaint(m_hwnd, &ps);
		return 0;
	}
	case WM_SIZE:
		InvalidateRect(m_hwnd, nullptr, FALSE);
		break;
	case WM_MOUSEACTIVATE:
		if (GetFocus() == nullptr || !IsChild(m_hwnd, GetFocus()))
			SetFocus(m_hwnd);
		return MA_ACTIVATE;
	default:
		break;
	}
	return DefWindowProcW(m_hwnd, message, wParam, lParam);
}

LRESULT CALLBACK Panel::windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Panel *panel = reinterpret_cast<Panel *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	if (!panel)
		return DefWindowProcW(hwnd, message, wParam, lParam);
	return panel->handle(message, wParam, lParam);
}
