#include "Panels.h"

#include "../app/Commands.h"
#include "../app/Editor.h"
#include "../ui/Theme.h"

#include <windowsx.h>

#include <algorithm>

namespace
{

class OutputPanel : public Panel
{
public:
	OutputPanel() : Panel(L"output", L"Output"), m_scroll(0), m_follow(true), m_lines(0) {}

	void refresh(int changes) override
	{
		if (changes == Change_Frame)
			return;
		int lines = (int)app().logLines().size();
		if (lines != m_lines)
		{
			m_lines = lines;
			if (m_follow)
				m_scroll = maxScroll();
			clampScroll();
		}
		invalidate();
	}

	SIZE preferredSize() const override { return { 520, 180 }; }

protected:
	void paint(HDC hdc, const RECT &client) override
	{
		theme::fill(hdc, client, theme::FieldBack);
		const std::vector<std::wstring> &lines = app().logLines();
		int height = lineHeight();
		int first = m_scroll / height;
		for (int i = first; i < (int)lines.size(); ++i)
		{
			int top = theme::scale(4) + i * height - m_scroll;
			if (top > client.bottom)
				break;
			RECT line = { theme::scale(6), top, client.right - theme::scale(6), top + height };
			theme::text(hdc, lines[i], line, theme::Text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_EXPANDTABS, theme::monoFont());
		}
	}

	LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam) override
	{
		switch (message)
		{
		case WM_MOUSEWHEEL:
			m_scroll -= GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA * lineHeight() * 3;
			clampScroll();
			m_follow = m_scroll >= maxScroll();
			invalidate();
			return 0;
		case WM_SIZE:
			if (m_follow)
				m_scroll = maxScroll();
			clampScroll();
			break;
		case WM_RBUTTONUP:
		{
			POINT screen = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
			ClientToScreen(m_hwnd, &screen);
			contextMenu(screen);
			return 0;
		}
		case WM_KEYDOWN:
			if (wParam == 'C' && (GetKeyState(VK_CONTROL) & 0x8000))
			{
				copyAll();
				return 0;
			}
			break;
		case WM_LBUTTONDOWN:
			SetFocus(m_hwnd);
			return 0;
		default:
			break;
		}
		return Panel::handle(message, wParam, lParam);
	}

private:
	int lineHeight() const { return theme::scale(15); }

	int maxScroll() const
	{
		RECT client = clientRect();
		int content = (int)app().logLines().size() * lineHeight() + theme::scale(8);
		return std::max(0, content - (int)client.bottom);
	}

	void clampScroll() { m_scroll = std::max(0, std::min(m_scroll, maxScroll())); }

	void contextMenu(POINT screen)
	{
		enum
		{
			Menu_Copy = 1,
			Menu_Clear,
		};
		HMENU menu = CreatePopupMenu();
		AppendMenuW(menu, MF_STRING | (app().logLines().empty() ? MF_GRAYED : 0), Menu_Copy, L"Copy");
		AppendMenuW(menu, MF_STRING, Menu_Clear, L"Clear");
		int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, m_hwnd, nullptr);
		DestroyMenu(menu);
		if (chosen == Menu_Copy)
			copyAll();
		else if (chosen == Menu_Clear)
			app().command(Cmd_ClearOutput);
	}

	void copyAll()
	{
		std::wstring text;
		for (const std::wstring &line : app().logLines())
			text += line + L"\r\n";
		if (!OpenClipboard(m_hwnd))
			return;
		EmptyClipboard();
		size_t bytes = (text.size() + 1) * sizeof(wchar_t);
		HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
		if (memory)
		{
			memcpy(GlobalLock(memory), text.c_str(), bytes);
			GlobalUnlock(memory);
			if (!SetClipboardData(CF_UNICODETEXT, memory))
				GlobalFree(memory);
		}
		CloseClipboard();
	}

	int m_scroll;
	bool m_follow;
	int m_lines;
};

}

std::unique_ptr<Panel> createOutputPanel()
{
	return std::unique_ptr<Panel>(new OutputPanel());
}
