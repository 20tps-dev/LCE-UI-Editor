#include "Panels.h"

#include "../app/Commands.h"
#include "../app/Editor.h"
#include "../ui/Dialogs.h"
#include "../ui/Theme.h"

#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>

namespace
{

struct ToolButton
{
	Tool tool;
	theme::Glyph glyph;
	const wchar_t *tip;
};

const ToolButton kTools[] = {
	{ Tool::Selection, theme::Glyph::Arrow, L"Selection Tool (V)" },
	{ Tool::Transform, theme::Glyph::Transform, L"Free Transform Tool (Q)" },
	{ Tool::Subselection, theme::Glyph::Subselect, L"Subselection Tool (A)" },
	{ Tool::Lasso, theme::Glyph::Lasso, L"Lasso Tool (L)" },
	{ Tool::Pen, theme::Glyph::Pen, L"Pen Tool (P)" },
	{ Tool::Text, theme::Glyph::Text, L"Text Tool (T)" },
	{ Tool::Line, theme::Glyph::Line, L"Line Tool (N)" },
	{ Tool::Rectangle, theme::Glyph::Rectangle, L"Rectangle Tool (R)" },
	{ Tool::Oval, theme::Glyph::Oval, L"Oval Tool (O)" },
	{ Tool::Pencil, theme::Glyph::Pencil, L"Pencil Tool (Y)" },
	{ Tool::Brush, theme::Glyph::Brush, L"Brush Tool (B)" },
	{ Tool::PaintBucket, theme::Glyph::Bucket, L"Paint Bucket Tool (K)" },
	{ Tool::Eyedropper, theme::Glyph::Eyedropper, L"Eyedropper Tool (I)" },
	{ Tool::Eraser, theme::Glyph::Eraser, L"Eraser Tool (E)" },
	{ Tool::Hand, theme::Glyph::Hand, L"Hand Tool (H)" },
	{ Tool::Zoom, theme::Glyph::Zoom, L"Zoom Tool (Z)" },
};

enum Extra
{
	Extra_Stroke,
	Extra_Fill,
	Extra_Swap,
	Extra_Width,
	Extra_Size,
	Extra_Count,
};

const wchar_t *kExtraTips[Extra_Count] = { L"Stroke Color\nRight-click for none", L"Fill Color\nRight-click for none",
	L"Swap Colors (X)\nRight-click for Black and White (D)", L"Stroke Width\nClick to change", L"Brush / Eraser Size\nClick to change" };

const int kToolCount = sizeof(kTools) / sizeof(kTools[0]);

class ToolsPanel : public Panel
{
public:
	ToolsPanel() : Panel(L"tools", L"Tools"), m_hot(-1), m_tooltip(nullptr) {}

	void refresh(int changes) override
	{
		if (changes == Change_Frame)
			return;
		invalidate();
	}

	SIZE preferredSize() const override { return { 64, 330 }; }

protected:
	void onCreate() override
	{
		m_tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP, CW_USEDEFAULT, CW_USEDEFAULT,
			CW_USEDEFAULT, CW_USEDEFAULT, m_hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
		SendMessageW(m_tooltip, TTM_SETMAXTIPWIDTH, 0, theme::scale(300));
		for (int i = 0; i < kToolCount + Extra_Count; ++i)
		{
			TOOLINFOW info = { sizeof(info) };
			info.uFlags = TTF_SUBCLASS;
			info.hwnd = m_hwnd;
			info.uId = i + 1;
			info.lpszText = const_cast<wchar_t *>(i < kToolCount ? kTools[i].tip : kExtraTips[i - kToolCount]);
			SendMessageW(m_tooltip, TTM_ADDTOOLW, 0, (LPARAM)&info);
		}
	}

	void paint(HDC hdc, const RECT &client) override
	{
		theme::fill(hdc, client, theme::PanelBody);
		layoutTips();
		for (int i = 0; i < kToolCount; ++i)
		{
			RECT button = buttonRect(i);
			bool active = app().tool() == kTools[i].tool;
			if (active)
			{
				theme::gradient(hdc, button, theme::shade(theme::ButtonPressed, -14), theme::shade(theme::ButtonPressed, 10));
				theme::bevel(hdc, button, false);
			}
			else if (i == m_hot)
			{
				theme::gradient(hdc, button, theme::shade(theme::ButtonFace, 24), theme::shade(theme::ButtonFace, -18));
				theme::bevel(hdc, button, true);
			}
			theme::glyph(hdc, kTools[i].glyph, button, active ? theme::HotText : theme::Text);
		}
		RECT first = buttonRect(kToolCount);
		theme::line(hdc, theme::scale(4), first.top - theme::scale(4), client.right - theme::scale(4), first.top - theme::scale(4), theme::PanelBorder);
		Editor &editor = app();
		for (int i = 0; i < Extra_Count; ++i)
		{
			RECT button = buttonRect(kToolCount + i);
			if (kToolCount + i == m_hot)
			{
				theme::gradient(hdc, button, theme::shade(theme::ButtonFace, 24), theme::shade(theme::ButtonFace, -18));
				theme::bevel(hdc, button, true);
			}
			RECT inner = button;
			InflateRect(&inner, -theme::scale(5), -theme::scale(5));
			switch (i)
			{
			case Extra_Stroke:
			case Extra_Fill:
			{
				bool stroke = i == Extra_Stroke;
				bool enabled = stroke ? editor.strokeEnabled() : editor.fillEnabled();
				COLORREF color = stroke ? editor.strokeColor() : editor.fillColor();
				theme::fill(hdc, inner, enabled ? color : RGB(255, 255, 255));
				if (stroke && enabled)
				{
					RECT hole = inner;
					InflateRect(&hole, -theme::scale(4), -theme::scale(4));
					theme::fill(hdc, hole, theme::PanelBody);
				}
				outline(hdc, inner);
				if (!enabled)
				{
					HPEN pen = CreatePen(PS_SOLID, std::max(1, theme::scale(2)), RGB(220, 30, 30));
					HGDIOBJ old = SelectObject(hdc, pen);
					MoveToEx(hdc, inner.left, inner.bottom - 1, nullptr);
					LineTo(hdc, inner.right - 1, inner.top);
					SelectObject(hdc, old);
					DeleteObject(pen);
				}
				break;
			}
			case Extra_Swap:
				theme::glyph(hdc, theme::Glyph::Swap, button, theme::Text);
				break;
			default:
			{
				wchar_t text[32];
				swprintf(text, 32, L"%g", i == Extra_Width ? editor.strokeWidth() : editor.brushSize());
				RECT label = button;
				label.bottom -= theme::scale(7);
				theme::text(hdc, text, label, theme::Text, DT_CENTER | DT_VCENTER | DT_SINGLELINE, theme::smallFont());
				int y = button.bottom - theme::scale(6);
				if (i == Extra_Width)
					theme::fill(hdc, { button.left + theme::scale(5), y, button.right - theme::scale(5), y + std::max(1, theme::scale(2)) }, theme::Text);
				else
					dot(hdc, (button.left + button.right) / 2, y, std::max(2, theme::scale(3)));
				break;
			}
			}
		}
	}

	LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam) override
	{
		switch (message)
		{
		case WM_LBUTTONDOWN:
		{
			int index = hit({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
			if (index >= kToolCount)
				extraClick(index - kToolCount, false);
			else if (index >= 0)
				app().setTool(kTools[index].tool);
			invalidate();
			return 0;
		}
		case WM_RBUTTONUP:
		{
			int index = hit({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
			if (index >= kToolCount)
			{
				extraClick(index - kToolCount, true);
				invalidate();
			}
			return 0;
		}
		case WM_MOUSEMOVE:
		{
			int index = hit({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
			if (index != m_hot)
			{
				m_hot = index;
				TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, m_hwnd, 0 };
				TrackMouseEvent(&track);
				invalidate();
			}
			return 0;
		}
		case WM_MOUSELEAVE:
			m_hot = -1;
			invalidate();
			return 0;
		default:
			break;
		}
		return Panel::handle(message, wParam, lParam);
	}

private:
	int columns() const
	{
		RECT client = clientRect();
		int size = theme::scale(28);
		return std::max(1, (int)(client.right - theme::scale(4)) / size);
	}

	RECT buttonRect(int index) const
	{
		int size = theme::scale(28);
		int perRow = columns();
		if (index >= kToolCount)
		{
			int rows = (kToolCount + perRow - 1) / perRow;
			int extra = index - kToolCount;
			int left = theme::scale(4) + (extra % perRow) * size;
			int top = theme::scale(12) + (rows + extra / perRow) * size;
			return { left, top, left + size - theme::scale(2), top + size - theme::scale(2) };
		}
		int left = theme::scale(4) + (index % perRow) * size;
		int top = theme::scale(4) + (index / perRow) * size;
		return { left, top, left + size - theme::scale(2), top + size - theme::scale(2) };
	}

	static void outline(HDC hdc, const RECT &rect)
	{
		HPEN pen = CreatePen(PS_SOLID, 1, theme::Text);
		HGDIOBJ oldPen = SelectObject(hdc, pen);
		HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
		Rectangle(hdc, rect.left, rect.top, rect.right, rect.bottom);
		SelectObject(hdc, oldBrush);
		SelectObject(hdc, oldPen);
		DeleteObject(pen);
	}

	static void dot(HDC hdc, int x, int y, int radius)
	{
		HBRUSH brush = CreateSolidBrush(theme::Text);
		HGDIOBJ oldBrush = SelectObject(hdc, brush);
		HGDIOBJ oldPen = SelectObject(hdc, GetStockObject(NULL_PEN));
		Ellipse(hdc, x - radius, y - radius, x + radius + 1, y + radius + 1);
		SelectObject(hdc, oldPen);
		SelectObject(hdc, oldBrush);
		DeleteObject(brush);
	}

	void extraClick(int which, bool right)
	{
		Editor &editor = app();
		HWND owner = GetAncestor(m_hwnd, GA_ROOT);
		switch (which)
		{
		case Extra_Stroke:
		case Extra_Fill:
		{
			bool stroke = which == Extra_Stroke;
			COLORREF color = stroke ? editor.strokeColor() : editor.fillColor();
			bool enabled = stroke ? editor.strokeEnabled() : editor.fillEnabled();
			if (right)
				enabled = !enabled;
			else if (dialogs::pickColor(owner, color))
				enabled = true;
			else
				return;
			if (stroke)
				editor.setStrokeColor(color, enabled);
			else
				editor.setFillColor(color, enabled);
			break;
		}
		case Extra_Swap:
			editor.command(right ? Cmd_DefaultColors : Cmd_SwapColors);
			break;
		default:
		{
			if (right)
				return;
			bool width = which == Extra_Width;
			wchar_t text[32];
			swprintf(text, 32, L"%g", width ? editor.strokeWidth() : editor.brushSize());
			std::wstring value = text;
			if (!dialogs::input(owner, width ? L"Stroke Width" : L"Brush Size", width ? L"Stroke width in pixels:" : L"Brush and eraser size in pixels:", value))
				return;
			float number = (float)_wtof(value.c_str());
			if (number <= 0.0f)
				return;
			if (width)
				editor.setStrokeWidth(number);
			else
				editor.setBrushSize(number);
			break;
		}
		}
	}

	int hit(POINT point) const
	{
		for (int i = 0; i < kToolCount + Extra_Count; ++i)
		{
			RECT button = buttonRect(i);
			if (PtInRect(&button, point))
				return i;
		}
		return -1;
	}

	void layoutTips()
	{
		if (!m_tooltip)
			return;
		for (int i = 0; i < kToolCount + Extra_Count; ++i)
		{
			TOOLINFOW info = { sizeof(info) };
			info.hwnd = m_hwnd;
			info.uId = i + 1;
			info.rect = buttonRect(i);
			SendMessageW(m_tooltip, TTM_NEWTOOLRECTW, 0, (LPARAM)&info);
		}
	}

	int m_hot;
	HWND m_tooltip;
};

}

std::unique_ptr<Panel> createToolsPanel()
{
	return std::unique_ptr<Panel>(new ToolsPanel());
}
