#include "Panels.h"

#include "../app/Commands.h"
#include "../app/Editor.h"
#include "../app/Util.h"
#include "../fui/TimelineEdit.h"
#include "../ui/Dialogs.h"
#include "../ui/Theme.h"
#include "../ui/Tooltip.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace
{

enum FooterButton
{
	Footer_NewLayer,
	Footer_DeleteLayer,
	Footer_First,
	Footer_Previous,
	Footer_Play,
	Footer_Next,
	Footer_Last,
	Footer_Loop,
	Footer_FrameRate,
	Footer_Count,
};

void dot(HDC hdc, int cx, int cy, int radius, bool filled, COLORREF color)
{
	HBRUSH brush = CreateSolidBrush(filled ? color : RGB(255, 255, 255));
	HPEN pen = CreatePen(PS_SOLID, 1, color);
	HGDIOBJ oldBrush = SelectObject(hdc, brush);
	HGDIOBJ oldPen = SelectObject(hdc, pen);
	Ellipse(hdc, cx - radius, cy - radius, cx + radius + 1, cy + radius + 1);
	SelectObject(hdc, oldPen);
	SelectObject(hdc, oldBrush);
	DeleteObject(pen);
	DeleteObject(brush);
}

std::wstring layerName(Document &doc, int depth)
{
	fui::Instance *child = doc.childAtDepth(depth);
	if (child)
	{
		if (!child->name.empty())
			return widen(child->name);
		if (child->isMissing())
			return widen(child->missingName.empty() ? "Missing" : child->missingName);
		return widen(child->object.file->objectDisplayName(child->object.type, child->object.index));
	}
	for (const fui::Frame &frame : doc.timeline().frames)
	{
		for (const fui::TimelineEvent &event : frame.events)
		{
			if (event.depth != depth || !(event.flags & fui::Event_Place))
				continue;
			if (event.nameIndex >= 0)
			{
				std::string name = doc.file.eventName(event.nameIndex);
				if (!name.empty())
					return widen(name);
			}
			return widen(doc.file.objectDisplayName((fui::ObjectType)event.objectType, event.index));
		}
	}
	return L"Layer " + std::to_wstring(depth);
}

int layerClipDepth(Document &doc, int depth)
{
	if (fui::Instance *child = doc.childAtDepth(depth))
		return child->clipDepth;
	return 0;
}

class TimelinePanel : public Panel
{
public:
	TimelinePanel() : Panel(L"timeline", L"Timeline"), m_scrollX(0), m_scrollY(0), m_drag(Drag::None), m_dragDepth(-1), m_dragFrame(-1),
		m_dropDepth(-1), m_dropFrame(-1), m_lastFrame(-1), m_footerHot(-1)
	{
	}

	void refresh(int changes) override
	{
		Document *doc = app().document();
		if (changes == Change_Frame && doc && doc->frame == m_lastFrame)
			return;
		if (doc && (changes & Change_Frame) && doc->frame != m_lastFrame)
		{
			m_lastFrame = doc->frame;
			follow(doc->frame);
		}
		invalidate();
	}

	SIZE preferredSize() const override { return { 900, 220 }; }

protected:
	void paint(HDC hdc, const RECT &client) override
	{
		theme::fill(hdc, client, theme::PanelBody);
		Document *doc = app().document();
		paintFooter(hdc, doc);
		if (!doc)
			return;
		clampScroll();
		paintRuler(hdc, *doc);
		paintRows(hdc, *doc);
	}

	LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam) override
	{
		switch (message)
		{
		case WM_LBUTTONDOWN:
		case WM_LBUTTONDBLCLK:
			SetFocus(m_hwnd);
			mouseDown({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) }, message == WM_LBUTTONDBLCLK);
			return 0;
		case WM_MOUSEMOVE:
			hover({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
			mouseMove({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
			return 0;
		case WM_MOUSELEAVE:
			tooltip::hide();
			if (m_footerHot >= 0)
			{
				m_footerHot = -1;
				invalidate();
			}
			return 0;
		case WM_LBUTTONUP:
			mouseUp();
			return 0;
		case WM_CAPTURECHANGED:
			if ((HWND)lParam != m_hwnd && m_drag != Drag::None)
			{
				m_drag = Drag::None;
				invalidate();
			}
			return 0;
		case WM_RBUTTONDOWN:
			contextMenu({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
			return 0;
		case WM_MOUSEWHEEL:
		{
			int delta = GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
			if (GET_KEYSTATE_WPARAM(wParam) & MK_SHIFT)
				m_scrollX -= delta * cellWidth() * 5;
			else
				m_scrollY -= delta * rowHeight() * 2;
			clampScroll();
			invalidate();
			return 0;
		}
		case WM_MOUSEHWHEEL:
			m_scrollX += GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA * cellWidth() * 5;
			clampScroll();
			invalidate();
			return 0;
		case WM_KEYDOWN:
			if (wParam == VK_LEFT || wParam == VK_OEM_COMMA)
			{
				app().command(Cmd_StepBackward);
				return 0;
			}
			if (wParam == VK_RIGHT || wParam == VK_OEM_PERIOD)
			{
				app().command(Cmd_StepForward);
				return 0;
			}
			if (wParam == VK_HOME || wParam == VK_END)
			{
				app().command(wParam == VK_HOME ? Cmd_Rewind : Cmd_GotoEnd);
				return 0;
			}
			if (wParam == VK_UP || wParam == VK_DOWN)
			{
				if (Document *doc = app().document())
				{
					std::vector<int> depths = doc->layers();
					auto it = std::find(depths.begin(), depths.end(), doc->activeDepth);
					int index = it == depths.end() ? 0 : (int)(it - depths.begin()) + (wParam == VK_UP ? -1 : 1);
					if (!depths.empty() && index >= 0 && index < (int)depths.size())
					{
						doc->selectFrame(doc->frame, depths[index], GetKeyState(VK_SHIFT) < 0);
						app().notify(Change_Selection | Change_Frame);
					}
				}
				return 0;
			}
			break;
		case WM_GETDLGCODE:
			return DLGC_WANTARROWS;
		default:
			break;
		}
		return Panel::handle(message, wParam, lParam);
	}

private:
	enum class Drag
	{
		None,
		Scrub,
		Cell,
		Keyframe,
		Layer,
	};

	int nameWidth() const { return theme::scale(200); }
	int rowHeight() const { return theme::scale(20); }
	int cellWidth() const { return theme::scale(9); }
	int footerHeight() const { return theme::scale(24); }

	RECT rulerRect() const
	{
		RECT client = clientRect();
		return { nameWidth(), 0, client.right, rowHeight() };
	}

	RECT rowsRect() const
	{
		RECT client = clientRect();
		return { 0, rowHeight(), client.right, std::max((int)rowHeight(), (int)client.bottom - footerHeight()) };
	}

	RECT footerRect() const
	{
		RECT client = clientRect();
		return { 0, std::max(0, (int)client.bottom - footerHeight()), client.right, client.bottom };
	}

	int eyeColumn() const { return nameWidth() - theme::scale(44); }
	int lockColumn() const { return nameWidth() - theme::scale(22); }

	int frameAt(int x) const { return (x - nameWidth() + m_scrollX) / cellWidth(); }
	int cellLeft(int frame) const { return nameWidth() + frame * cellWidth() - m_scrollX; }

	int rowAt(int y) const
	{
		RECT rows = rowsRect();
		if (y < rows.top)
			return -2;
		return (y - rows.top + m_scrollY) / rowHeight() - 1;
	}

	int rowTop(int row) const { return rowsRect().top + (row + 1) * rowHeight() - m_scrollY; }

	void clampScroll()
	{
		Document *doc = app().document();
		RECT rows = rowsRect();
		int contentHeight = doc ? ((int)doc->layers().size() + 1) * rowHeight() : 0;
		m_scrollY = std::max(0, std::min(m_scrollY, contentHeight - (int)(rows.bottom - rows.top)));
		int frames = doc ? doc->frameCount() : 0;
		int contentWidth = (frames + 20) * cellWidth();
		int visible = rows.right - nameWidth();
		m_scrollX = std::max(0, std::min(m_scrollX, contentWidth - visible));
	}

	void follow(int frame)
	{
		RECT rows = rowsRect();
		int left = cellLeft(frame);
		if (left < nameWidth())
			m_scrollX -= nameWidth() - left;
		else if (left + cellWidth() > rows.right)
			m_scrollX += left + cellWidth() - rows.right;
		clampScroll();
	}

	RECT footerButton(int which) const
	{
		RECT footer = footerRect();
		int size = theme::scale(22);
		int top = footer.top + (footer.bottom - footer.top - size) / 2;
		if (which == Footer_NewLayer || which == Footer_DeleteLayer)
		{
			int left = theme::scale(4) + which * (size + theme::scale(2));
			return { left, top, left + size, top + size };
		}
		if (which == Footer_FrameRate)
		{
			int left = nameWidth() + theme::scale(8) + 6 * (size + theme::scale(2)) + theme::scale(64);
			return { left, top, left + theme::scale(64), top + size };
		}
		int left = nameWidth() + theme::scale(8) + (which - Footer_First) * (size + theme::scale(2));
		return { left, top, left + size, top + size };
	}

	void paintFooter(HDC hdc, Document *doc)
	{
		RECT footer = footerRect();
		theme::gradient(hdc, footer, theme::shade(theme::SectionBack, 22), theme::shade(theme::SectionBack, -10));
		theme::line(hdc, footer.left, footer.top, footer.right, footer.top, theme::PanelBorder);
		const theme::Glyph glyphs[Footer_FrameRate] = { theme::Glyph::Plus, theme::Glyph::Trash, theme::Glyph::First, theme::Glyph::Previous,
			app().playing() ? theme::Glyph::Pause : theme::Glyph::Play, theme::Glyph::Next, theme::Glyph::Last, theme::Glyph::Loop };
		const int commands[Footer_FrameRate] = { Cmd_NewLayer, Cmd_DeleteLayer, Cmd_Rewind, Cmd_StepBackward, Cmd_Play, Cmd_StepForward, Cmd_GotoEnd, Cmd_LoopPlayback };
		for (int i = 0; i < Footer_FrameRate; ++i)
		{
			RECT button = footerButton(i);
			bool enabled = doc && app().enabled(commands[i]);
			if (i == Footer_Loop && app().checked(Cmd_LoopPlayback))
			{
				theme::fill(hdc, button, theme::ButtonPressed);
				theme::bevel(hdc, button, false);
			}
			else if (i == m_footerHot && enabled)
			{
				theme::gradient(hdc, button, theme::shade(theme::TabHot, 24), theme::shade(theme::TabHot, -4));
				theme::bevel(hdc, button, true);
			}
			theme::glyph(hdc, glyphs[i], button, enabled ? theme::Text : theme::TextDim);
		}
		if (!doc)
			return;

		RECT frameText = footerButton(Footer_Last + 1);
		frameText.left = footerButton(Footer_Loop).right + theme::scale(8);
		frameText.right = footerButton(Footer_FrameRate).left - theme::scale(4);
		theme::text(hdc, std::to_wstring(doc->frame + 1), frameText, theme::HotText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

		RECT rate = footerButton(Footer_FrameRate);
		wchar_t text[64];
		swprintf(text, 64, L"%.2f fps", app().frameRate());
		theme::text(hdc, text, rate, theme::HotText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
		theme::dottedUnderline(hdc, rate.left, rate.left + theme::textWidth(hdc, text), rate.bottom - theme::scale(5), theme::HotText);

		RECT time = rate;
		time.left = rate.right + theme::scale(8);
		time.right = time.left + theme::scale(80);
		swprintf(text, 64, L"%.1fs", doc->frame / std::max(1.0, app().frameRate()));
		theme::text(hdc, text, time, theme::HotText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

		RECT info = { time.right + theme::scale(8), footer.top, footer.right - theme::scale(8), footer.bottom };
		std::wstring summary = std::to_wstring(doc->frameCount()) + L" frames, " + std::to_wstring(doc->timeline().actions.size()) + L" actions";
		theme::text(hdc, summary, info, theme::TextDim, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
	}

	void paintRuler(HDC hdc, Document &doc)
	{
		RECT client = clientRect();
		RECT corner = { 0, 0, nameWidth(), rowHeight() };
		theme::gradient(hdc, corner, theme::shade(theme::SectionBack, 22), theme::shade(theme::SectionBack, -10));
		RECT eye = { eyeColumn(), 0, eyeColumn() + theme::scale(20), rowHeight() };
		RECT lock = { lockColumn(), 0, lockColumn() + theme::scale(20), rowHeight() };
		theme::glyph(hdc, theme::Glyph::Eye, eye, theme::Text);
		theme::glyph(hdc, theme::Glyph::Lock, lock, theme::Text);
		theme::line(hdc, 0, rowHeight() - 1, client.right, rowHeight() - 1, theme::PanelBorder);

		RECT ruler = rulerRect();
		ruler.bottom -= 1;
		theme::fill(hdc, ruler, theme::CellBack);
		int saved = SaveDC(hdc);
		IntersectClipRect(hdc, ruler.left, ruler.top, ruler.right, ruler.bottom + 1);
		int first = std::max(0, frameAt(ruler.left));
		int last = frameAt(ruler.right) + 1;
		for (int f = first; f <= last; ++f)
		{
			int x = cellLeft(f);
			bool major = f == 0 || (f + 1) % 5 == 0;
			theme::line(hdc, x + cellWidth() - 1, ruler.bottom - (major ? theme::scale(5) : theme::scale(3)), x + cellWidth() - 1, ruler.bottom, theme::PanelBorder);
			if (major)
			{
				RECT number = { x - theme::scale(10), ruler.top, x + cellWidth() + theme::scale(10), ruler.bottom - theme::scale(4) };
				theme::text(hdc, std::to_wstring(f + 1), number, theme::TextDim, DT_CENTER | DT_VCENTER | DT_SINGLELINE, theme::smallFont());
			}
		}
		RECT head = { cellLeft(doc.frame), ruler.top, cellLeft(doc.frame) + cellWidth(), ruler.bottom };
		theme::fill(hdc, head, theme::Playhead);
		theme::frame(hdc, head, RGB(150, 20, 20));
		RestoreDC(hdc, saved);
	}

	void paintCell(HDC hdc, const fui::Timeline &timeline, int depth, int frame, const RECT &cell, bool selected)
	{
		int count = (int)timeline.frames.size();
		fui::CellState state = frame < count ? fui::cellState(timeline, depth, frame) : fui::CellState::Empty;
		COLORREF back = (frame + 1) % 5 == 0 ? theme::CellFifth : theme::CellBack;
		if (state == fui::CellState::Keyframe || state == fui::CellState::Span)
			back = theme::CellSpan;
		if (frame >= count)
			back = (frame + 1) % 5 == 0 ? theme::CellFifth : theme::CellBack;
		if (selected)
			back = theme::CellSelected;
		theme::fill(hdc, cell, back);
		COLORREF ink = selected ? RGB(255, 255, 255) : RGB(0, 0, 0);
		int cx = (cell.left + cell.right - 1) / 2;
		int cy = cell.bottom - theme::scale(6);
		int radius = std::max(2, theme::scale(3));
		if (state == fui::CellState::Keyframe)
			dot(hdc, cx, cy, radius, true, ink);
		else if (state == fui::CellState::BlankKeyframe)
			dot(hdc, cx, cy, radius, false, ink);
		if (state != fui::CellState::Empty && frame < count)
		{
			bool ends = frame + 1 >= count;
			if (!ends)
			{
				fui::CellState next = fui::cellState(timeline, depth, frame + 1);
				ends = next != fui::CellState::Span;
			}
			if (ends && state == fui::CellState::Span)
			{
				RECT marker = { cx - radius + 1, cell.top + theme::scale(4), cx + radius, cell.bottom - theme::scale(4) };
				theme::fill(hdc, marker, selected ? theme::CellSelected : RGB(255, 255, 255));
				theme::frame(hdc, marker, ink);
			}
			if (ends || state == fui::CellState::Keyframe || state == fui::CellState::BlankKeyframe)
				theme::line(hdc, cell.right - 1, cell.top, cell.right - 1, cell.bottom, RGB(0, 0, 0));
		}
	}

	void paintRows(HDC hdc, Document &doc)
	{
		RECT rows = rowsRect();
		int saved = SaveDC(hdc);
		IntersectClipRect(hdc, rows.left, rows.top, rows.right, rows.bottom);
		const fui::Timeline &timeline = doc.timeline();
		std::vector<int> depths = doc.layers();
		int first = std::max(0, frameAt(nameWidth()));
		int last = frameAt(rows.right) + 1;

		int labelsTop = rowTop(-1);
		RECT labelName = { 0, labelsTop, nameWidth(), labelsTop + rowHeight() };
		theme::gradient(hdc, labelName, theme::shade(theme::SectionBack, 16), theme::shade(theme::SectionBack, -6));
		RECT labelText = labelName;
		labelText.left += theme::scale(24);
		RECT flag = { theme::scale(4), labelsTop, theme::scale(20), labelsTop + rowHeight() };
		theme::glyph(hdc, theme::Glyph::Flag, flag, theme::TextDim);
		theme::text(hdc, L"Labels / Actions", labelText, theme::TextDim, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
		for (int f = first; f <= last; ++f)
		{
			RECT cell = { cellLeft(f), labelsTop, cellLeft(f) + cellWidth(), labelsTop + rowHeight() - 1 };
			if (cell.right <= nameWidth())
				continue;
			theme::fill(hdc, cell, (f + 1) % 5 == 0 ? theme::CellFifth : theme::CellBack);
		}
		for (int f = 0; f < (int)timeline.frames.size(); ++f)
		{
			int x = cellLeft(f);
			if (x > rows.right)
				break;
			std::string label = timeline.frames[f].label();
			bool action = false;
			for (const fui::TimelineAction &entry : timeline.actions)
			{
				if (entry.frameIndex == f)
					action = true;
			}
			if (label.empty() && !action)
				continue;
			int textLeft = x;
			if (action)
			{
				RECT mark = { x, labelsTop, x + cellWidth(), labelsTop + rowHeight() / 2 };
				theme::text(hdc, L"a", mark, theme::Text, DT_CENTER | DT_VCENTER | DT_SINGLELINE, theme::smallFont());
			}
			if (!label.empty())
			{
				RECT flagCell = { textLeft, labelsTop + rowHeight() / 2 - theme::scale(1), textLeft + cellWidth(), labelsTop + rowHeight() - 1 };
				theme::glyph(hdc, theme::Glyph::Flag, flagCell, RGB(200, 40, 40));
				RECT text = { textLeft + cellWidth(), labelsTop, textLeft + cellWidth() + theme::scale(200), labelsTop + rowHeight() };
				int next = f + 1;
				while (next < (int)timeline.frames.size() && timeline.frames[next].label().empty())
					++next;
				text.right = std::min(text.right, (LONG)cellLeft(next));
				int clip = SaveDC(hdc);
				IntersectClipRect(hdc, nameWidth(), labelsTop, rows.right, labelsTop + rowHeight());
				theme::text(hdc, widen(label), text, theme::Text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, theme::smallFont());
				RestoreDC(hdc, clip);
			}
		}
		theme::line(hdc, 0, labelsTop + rowHeight() - 1, rows.right, labelsTop + rowHeight() - 1, theme::PanelBorder);

		bool frameSelected = doc.selectionKind == SelectionKind::Frame;
		std::vector<int> rangeDepths = doc.rangeDepths();
		int rangeFirst = doc.rangeFirst();
		int rangeLast = doc.rangeLast();
		for (int row = 0; row < (int)depths.size(); ++row)
		{
			int top = rowTop(row);
			if (top + rowHeight() < rows.top || top > rows.bottom)
				continue;
			int depth = depths[row];
			bool active = depth == doc.activeDepth;
			bool inRange = frameSelected && std::find(rangeDepths.begin(), rangeDepths.end(), depth) != rangeDepths.end();
			bool hidden = doc.hiddenLayers().count(depth) != 0;
			bool locked = doc.lockedLayers().count(depth) != 0;
			RECT name = { 0, top, nameWidth(), top + rowHeight() - 1 };
			theme::fill(hdc, name, active ? theme::Selection : theme::PanelBody);
			if (m_drag == Drag::Layer && m_dropDepth == depth && m_dragDepth != depth)
				theme::fill(hdc, { 0, top, nameWidth(), top + theme::scale(2) }, theme::DockPreview);
			COLORREF ink = active ? theme::SelectionText : theme::Text;
			int clipDepth = layerClipDepth(doc, depth);
			RECT icon = { theme::scale(4), top, theme::scale(20), top + rowHeight() };
			theme::glyph(hdc, clipDepth > 0 ? theme::Glyph::Shape : theme::Glyph::Layer, icon, ink);
			RECT text = { theme::scale(24), top, eyeColumn() - theme::scale(4), top + rowHeight() };
			std::wstring caption = layerName(doc, depth);
			if (clipDepth > 0)
				caption += L" (mask)";
			theme::text(hdc, caption, text, ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
			RECT eye = { eyeColumn(), top, eyeColumn() + theme::scale(20), top + rowHeight() };
			RECT lock = { lockColumn(), top, lockColumn() + theme::scale(20), top + rowHeight() };
			if (hidden)
				theme::glyph(hdc, theme::Glyph::Close, eye, active ? ink : RGB(200, 40, 40));
			else
				dot(hdc, (eye.left + eye.right) / 2, (eye.top + eye.bottom) / 2, std::max(1, theme::scale(2)), true, active ? ink : theme::TextDim);
			if (locked)
				theme::glyph(hdc, theme::Glyph::Lock, lock, ink);
			else
				dot(hdc, (lock.left + lock.right) / 2, (lock.top + lock.bottom) / 2, std::max(1, theme::scale(2)), true, active ? ink : theme::TextDim);

			for (int f = first; f <= last; ++f)
			{
				RECT cell = { cellLeft(f), top, cellLeft(f) + cellWidth(), top + rowHeight() - 1 };
				if (cell.right <= nameWidth())
					continue;
				bool selected = inRange && f >= rangeFirst && f <= rangeLast;
				if (m_drag == Drag::Keyframe && depth == m_dragDepth && f == m_dropFrame && m_dropFrame != m_dragFrame)
					selected = true;
				int clip = SaveDC(hdc);
				IntersectClipRect(hdc, nameWidth(), top, rows.right, top + rowHeight());
				paintCell(hdc, timeline, depth, f, cell, selected);
				RestoreDC(hdc, clip);
			}
			theme::line(hdc, 0, top + rowHeight() - 1, rows.right, top + rowHeight() - 1, theme::CellGrid);
		}

		int x = cellLeft(doc.frame) + cellWidth() / 2;
		if (x >= nameWidth())
			theme::line(hdc, x, rows.top, x, rows.bottom, theme::Playhead);
		theme::line(hdc, nameWidth() - 1, rows.top, nameWidth() - 1, rows.bottom, theme::PanelBorder);
		RestoreDC(hdc, saved);
	}

	void toggleAll(std::set<int> &set, Document &doc)
	{
		std::vector<int> depths = doc.layers();
		bool all = true;
		for (int depth : depths)
		{
			if (!set.count(depth))
				all = false;
		}
		if (all)
			set.clear();
		else
			set.insert(depths.begin(), depths.end());
	}

	void selectLayer(Document &doc, int depth)
	{
		fui::Instance *child = doc.childAtDepth(depth);
		if (child && !doc.lockedLayers().count(depth))
			doc.select({ depth });
		else
			doc.clearSelection();
		doc.activeDepth = depth;
	}

	void mouseDown(POINT point, bool doubleClick)
	{
		for (int i = 0; i < Footer_Count; ++i)
		{
			RECT button = footerButton(i);
			if (!PtInRect(&button, point))
				continue;
			footerClick(i);
			return;
		}
		Document *doc = app().document();
		if (!doc)
			return;
		RECT footer = footerRect();
		if (point.y >= footer.top)
			return;

		if (point.y < rowHeight())
		{
			if (point.x >= nameWidth())
			{
				app().stopPlayback();
				m_drag = Drag::Scrub;
				SetCapture(m_hwnd);
				scrub(*doc, point.x);
			}
			else if (point.x >= eyeColumn() && point.x < eyeColumn() + theme::scale(20))
			{
				toggleAll(doc->hiddenLayers(), *doc);
				app().notify(Change_View);
			}
			else if (point.x >= lockColumn() && point.x < lockColumn() + theme::scale(20))
			{
				toggleAll(doc->lockedLayers(), *doc);
				app().notify(Change_View);
			}
			return;
		}

		std::vector<int> depths = doc->layers();
		int row = rowAt(point.y);
		int frame = frameAt(point.x);
		app().stopPlayback();
		if (row == -1)
		{
			if (point.x < nameWidth())
				return;
			doc->setFrame(frame);
			doc->clearSelection();
			app().notify(Change_Frame | Change_Selection);
			if (doubleClick && frame < doc->frameCount())
				app().command(Cmd_FrameLabel);
			return;
		}
		if (row < 0 || row >= (int)depths.size())
		{
			if (doc->selectionKind != SelectionKind::None)
			{
				doc->clearSelection();
				app().notify(Change_Selection);
			}
			return;
		}
		int depth = depths[row];
		if (point.x < nameWidth())
		{
			if (point.x >= eyeColumn() && point.x < eyeColumn() + theme::scale(20))
			{
				std::set<int> &hidden = doc->hiddenLayers();
				if (!hidden.erase(depth))
					hidden.insert(depth);
				app().notify(Change_View);
				return;
			}
			if (point.x >= lockColumn() && point.x < lockColumn() + theme::scale(20))
			{
				std::set<int> &locked = doc->lockedLayers();
				if (!locked.erase(depth))
				{
					locked.insert(depth);
					if (doc->isSelected(depth))
						doc->clearSelection();
				}
				app().notify(Change_View | Change_Selection);
				return;
			}
			selectLayer(*doc, depth);
			app().notify(Change_Selection);
			if (doubleClick && doc->childAtDepth(depth) && app().enabled(Cmd_InstanceName))
			{
				app().command(Cmd_InstanceName);
				return;
			}
			m_drag = Drag::Layer;
			m_dragDepth = depth;
			m_dropDepth = depth;
			SetCapture(m_hwnd);
			return;
		}

		frame = std::max(0, frame);
		bool extend = GetKeyState(VK_SHIFT) < 0 && doc->selectionKind == SelectionKind::Frame;
		doc->selectFrame(frame, depth, extend);
		app().notify(Change_Selection | Change_Frame);
		if (extend)
		{
			m_drag = Drag::Cell;
			m_dragDepth = depth;
			m_dragFrame = frame;
			m_dropFrame = frame;
			SetCapture(m_hwnd);
			return;
		}
		if (doubleClick)
		{
			if (frame < doc->frameCount())
				app().command(Cmd_AddAction);
			return;
		}
		fui::CellState state = frame < doc->frameCount() ? fui::cellState(doc->timeline(), depth, frame) : fui::CellState::Empty;
		m_drag = state == fui::CellState::Keyframe || state == fui::CellState::BlankKeyframe ? Drag::Keyframe : Drag::Cell;
		m_dragDepth = depth;
		m_dragFrame = frame;
		m_dropFrame = frame;
		SetCapture(m_hwnd);
	}

	void scrub(Document &doc, int x)
	{
		int frame = std::max(0, std::min(frameAt(x), doc.frameCount() - 1));
		if (frame == doc.frame)
			return;
		doc.setFrame(frame);
		app().notify(Change_Frame);
	}

	void hover(POINT point)
	{
		static const wchar_t *tips[Footer_Count] = { L"New Layer", L"Delete Layer", L"Go to First Frame", L"Step Back One Frame", L"Play / Pause",
			L"Step Forward One Frame", L"Go to Last Frame", L"Loop Playback", L"Frame Rate\nClick to change" };
		int hot = -1;
		if (m_drag == Drag::None)
			for (int i = 0; i < Footer_Count; ++i)
			{
				RECT button = footerButton(i);
				if (PtInRect(&button, point))
					hot = i;
			}
		if (hot != m_footerHot)
		{
			m_footerHot = hot;
			invalidate();
			TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, m_hwnd, 0 };
			TrackMouseEvent(&track);
		}
		std::wstring tip;
		if (hot >= 0)
			tip = tips[hot];
		else if (m_drag == Drag::None && point.y < rowHeight() && point.x >= nameWidth())
			tip = L"Click or drag to move the playhead";
		tooltip::hover(m_hwnd, tip);
	}

	void mouseMove(POINT point)
	{
		Document *doc = app().document();
		if (!doc || m_drag == Drag::None)
			return;
		switch (m_drag)
		{
		case Drag::Scrub:
			scrub(*doc, point.x);
			break;
		case Drag::Cell:
		{
			int frame = std::max(0, frameAt(point.x));
			std::vector<int> depths = doc->layers();
			int row = std::max(0, std::min(rowAt(point.y), (int)depths.size() - 1));
			int depth = depths.empty() ? m_dragDepth : depths[row];
			if (frame != doc->targetFrame || depth != doc->activeDepth)
			{
				doc->selectFrame(frame, depth, true);
				app().notify(Change_Selection | Change_Frame);
			}
			break;
		}
		case Drag::Keyframe:
		{
			int frame = std::max(0, frameAt(point.x));
			if (frame != m_dropFrame)
			{
				m_dropFrame = frame;
				invalidate();
			}
			break;
		}
		case Drag::Layer:
		{
			std::vector<int> depths = doc->layers();
			int row = std::max(0, std::min(rowAt(point.y), (int)depths.size() - 1));
			int depth = depths.empty() ? -1 : depths[row];
			if (depth != m_dropDepth)
			{
				m_dropDepth = depth;
				invalidate();
			}
			break;
		}
		default:
			break;
		}
	}

	void mouseUp()
	{
		Drag drag = m_drag;
		m_drag = Drag::None;
		if (GetCapture() == m_hwnd)
			ReleaseCapture();
		Document *doc = app().document();
		if (!doc)
			return;
		if (drag == Drag::Keyframe && m_dropFrame != m_dragFrame && m_dropFrame >= 0)
		{
			fui::CellState target = m_dropFrame < doc->frameCount() ? fui::cellState(doc->timeline(), m_dragDepth, m_dropFrame) : fui::CellState::Empty;
			if (target == fui::CellState::Keyframe || target == fui::CellState::BlankKeyframe)
			{
				MessageBeep(MB_OK);
			}
			else
			{
				app().beginEdit();
				if (fui::moveKeyframe(doc->timeline(), m_dragDepth, m_dragFrame, m_dropFrame))
				{
					doc->selectFrame(m_dropFrame, m_dragDepth);
					app().edited(Change_Frame | Change_Selection);
				}
				else
				{
					MessageBeep(MB_OK);
				}
			}
		}
		else if (drag == Drag::Layer && m_dropDepth >= 0 && m_dropDepth != m_dragDepth)
		{
			app().beginEdit();
			fui::moveLayer(doc->timeline(), m_dragDepth, m_dropDepth);
			doc->activeDepth = m_dropDepth;
			doc->clearSelection();
			app().edited(Change_Frame | Change_Selection);
		}
		invalidate();
	}

	void footerClick(int which)
	{
		static const int commands[Footer_FrameRate] = { Cmd_NewLayer, Cmd_DeleteLayer, Cmd_Rewind, Cmd_StepBackward, Cmd_Play, Cmd_StepForward, Cmd_GotoEnd, Cmd_LoopPlayback };
		if (!app().document())
			return;
		if (which < Footer_FrameRate)
		{
			if (app().enabled(commands[which]))
				app().command(commands[which]);
			return;
		}
		wchar_t text[32];
		swprintf(text, 32, L"%g", app().frameRate());
		std::wstring value = text;
		if (!dialogs::input(GetAncestor(m_hwnd, GA_ROOT), L"Frame Rate", L"Preview frame rate (frames per second):", value))
			return;
		double fps = _wtof(value.c_str());
		if (fps > 0.0)
		{
			app().setFrameRate(fps);
			app().notify(Change_View);
		}
	}

	void contextMenu(POINT point)
	{
		Document *doc = app().document();
		if (!doc || point.y < rowHeight() || point.y >= footerRect().top)
			return;
		std::vector<int> depths = doc->layers();
		int row = rowAt(point.y);
		HMENU menu = CreatePopupMenu();
		auto add = [&](int command, const wchar_t *text) {
			AppendMenuW(menu, MF_STRING | (app().enabled(command) ? 0 : MF_GRAYED), command, text);
		};
		if (row >= 0 && row < (int)depths.size())
		{
			int depth = depths[row];
			if (point.x < nameWidth())
			{
				selectLayer(*doc, depth);
				app().notify(Change_Selection);
				add(Cmd_NewLayer, L"Insert Layer");
				add(Cmd_DeleteLayer, L"Delete Layer");
				AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
				add(Cmd_InstanceName, L"Instance Name...");
				add(Cmd_EditSymbol, L"Edit Symbol");
				AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
				AppendMenuW(menu, MF_STRING, 1, L"Hide Others");
				AppendMenuW(menu, MF_STRING, 2, L"Lock Others");
				AppendMenuW(menu, MF_STRING, 3, L"Show All Layers");
			}
			else
			{
				int frame = std::max(0, frameAt(point.x));
				std::vector<int> range = doc->rangeDepths();
				bool inside = doc->selectionKind == SelectionKind::Frame && frame >= doc->rangeFirst() && frame <= doc->rangeLast()
					&& std::find(range.begin(), range.end(), depth) != range.end();
				if (!inside)
					doc->selectFrame(frame, depth);
				app().notify(Change_Selection | Change_Frame);
				add(Cmd_InsertFrame, L"Insert Frame");
				add(Cmd_RemoveFrames, L"Remove Frames");
				AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
				add(Cmd_InsertKeyframe, L"Insert Keyframe");
				add(Cmd_InsertBlankKeyframe, L"Insert Blank Keyframe");
				add(Cmd_ClearKeyframe, L"Clear Keyframe");
				AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
				add(Cmd_CutFrames, L"Cut Frames");
				add(Cmd_CopyFrames, L"Copy Frames");
				add(Cmd_PasteFrames, L"Paste Frames");
				add(Cmd_SelectAllFrames, L"Select All Frames");
				AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
				add(Cmd_FrameLabel, L"Frame Label...");
				add(Cmd_AddAction, L"Actions");
			}
		}
		else if (row == -1 && point.x >= nameWidth())
		{
			doc->setFrame(std::max(0, frameAt(point.x)));
			app().notify(Change_Frame);
			add(Cmd_FrameLabel, L"Frame Label...");
			add(Cmd_AddAction, L"Actions");
			add(Cmd_InsertFrame, L"Insert Frame");
			add(Cmd_RemoveFrames, L"Remove Frames");
		}
		else
		{
			add(Cmd_NewLayer, L"Insert Layer");
		}
		POINT screen = point;
		ClientToScreen(m_hwnd, &screen);
		int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, m_hwnd, nullptr);
		DestroyMenu(menu);
		if (chosen >= 1 && chosen <= 3 && row >= 0 && row < (int)depths.size())
		{
			int depth = depths[row];
			std::set<int> &target = chosen == 2 ? doc->lockedLayers() : doc->hiddenLayers();
			if (chosen == 3)
			{
				doc->hiddenLayers().clear();
			}
			else
			{
				target.clear();
				for (int other : depths)
				{
					if (other != depth)
						target.insert(other);
				}
			}
			app().notify(Change_View | Change_Selection);
		}
		else if (chosen > 3)
		{
			app().command(chosen);
		}
	}

	int m_scrollX;
	int m_scrollY;
	Drag m_drag;
	int m_dragDepth;
	int m_dragFrame;
	int m_dropDepth;
	int m_dropFrame;
	int m_lastFrame;
	int m_footerHot;
};

}

std::unique_ptr<Panel> createTimelinePanel()
{
	return std::unique_ptr<Panel>(new TimelinePanel());
}
