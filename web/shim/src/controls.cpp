// EDIT, BUTTON, STATIC, LISTBOX and tooltips, drawn the way Windows 11 draws them.
#include "window.h"

#include <algorithm>

namespace
{

const DWORD kFace = 0xfff0f0f0, kWhite = 0xffffffff, kHighlight = 0xff0078d7, kAccent = 0xff0067c0;

FontObject *fontOf(Window *w)
{
	return w->font ? static_cast<FontObject *>(reinterpret_cast<GdiObject *>(w->font)) : guiFont();
}

void notifyParent(Window *w, int code)
{
	if (w->parent)
		SendMessageW(toHandle(w->parent), WM_COMMAND, MAKEWPARAM(w->id, code), (LPARAM)toHandle(w));
}

RECT clientRect(Window *w) { return { 0, 0, w->width(), w->height() }; }
bool focused(Window *w) { return focusWindow() == w; }
void redraw(Window *w) { InvalidateRect(toHandle(w), nullptr, FALSE); }
bool down(int key) { return GetKeyState(key) < 0; }
POINT pointOf(LPARAM lParam) { return { (short)LOWORD(lParam), (short)HIWORD(lParam) }; }

// Paints through an off-screen copy so that nothing flickers.
template <typename Draw>
void paintBuffered(Window *w, Draw draw)
{
	PAINTSTRUCT ps;
	HDC hdc = BeginPaint(toHandle(w), &ps);
	DcObject *dc = toDc(hdc);
	dc->state.backMode = TRANSPARENT;
	dc->state.font = fontOf(w);
	draw(hdc, dc);
	EndPaint(toHandle(w), &ps);
}

void roundBox(DcObject *dc, const RECT &r, int radius, DWORD border, DWORD bottom, DWORD face, DWORD outside)
{
	fillPixels(dc, r, outside);
	int height = r.bottom - r.top;
	for (int y = 0; y < height; ++y)
	{
		int inset = 0;
		int dy = y < radius ? radius - y : y >= height - radius ? y - (height - radius) + 1 : 0;
		if (dy > 0)
			inset = (int)(radius - sqrtf(std::max(0.0f, (float)radius * radius - (dy - 0.5f) * (dy - 0.5f))) + 0.3f);
		bool edge = y == 0 || y == height - 1;
		DWORD line = y >= height - 1 ? bottom : border;
		if (edge)
		{
			fillPixels(dc, { r.left + inset, r.top + y, r.right - inset, r.top + y + 1 }, line);
			continue;
		}
		int previous = inset;
		int side = dy > 0 ? std::max(1, (int)(dy > radius - 2 ? 2 : 1)) : 1;
		fillPixels(dc, { r.left + previous, r.top + y, r.right - previous, r.top + y + 1 }, border);
		fillPixels(dc, { r.left + previous + side, r.top + y, r.right - previous - side, r.top + y + 1 }, face);
	}
}

// Scroll bars

struct Bar
{
	bool vertical = true, used = false, hot = false, dragging = false;
	int position = 0, total = 0, page = 1, grab = 0;
	RECT rect = { 0, 0, 0, 0 };

	int limit() const { return std::max(0, total - page); }

	RECT thumb() const
	{
		int arrow = dpiScale(17), length = (vertical ? rect.bottom - rect.top : rect.right - rect.left) - arrow * 2;
		int size = std::max(dpiScale(17), total > 0 ? (int)((long long)length * page / total) : length);
		int at = limit() ? (int)((long long)(length - size) * position / limit()) : 0;
		if (vertical)
			return { rect.left, rect.top + arrow + at, rect.right, rect.top + arrow + at + size };
		return { rect.left + arrow + at, rect.top, rect.left + arrow + at + size, rect.bottom };
	}

	void paint(DcObject *dc) const
	{
		if (!used)
			return;
		fillPixels(dc, rect, kFace);
		if (!limit())
			return;
		RECT t = thumb();
		bool wide = hot || dragging;
		int thin = wide ? dpiScale(6) : dpiScale(2);
		if (vertical)
		{
			int right = rect.right - (wide ? dpiScale(5) : dpiScale(8));
			t.left = right - thin;
			t.right = right;
		}
		else
		{
			int bottom = rect.bottom - (wide ? dpiScale(5) : dpiScale(8));
			t.top = bottom - thin;
			t.bottom = bottom;
		}
		fillPixels(dc, t, 0xff858585);
		if (!wide)
			return;
		int size = dpiScale(3), cx = vertical ? (rect.left + rect.right) / 2 : rect.left + dpiScale(8), cy = vertical ? rect.top + dpiScale(8) : (rect.top + rect.bottom) / 2;
		for (int i = 0; i <= size; ++i)
		{
			if (vertical)
			{
				fillPixels(dc, { cx - i, cy - size / 2 + i, cx + i + 1, cy - size / 2 + i + 1 }, 0xff858585);
				int by = rect.bottom - dpiScale(8);
				fillPixels(dc, { cx - i, by + size / 2 - i, cx + i + 1, by + size / 2 - i + 1 }, 0xff858585);
			}
			else
			{
				fillPixels(dc, { cx - size / 2 + i, cy - i, cx - size / 2 + i + 1, cy + i + 1 }, 0xff858585);
				int bx = rect.right - dpiScale(8);
				fillPixels(dc, { bx + size / 2 - i, cy - i, bx + size / 2 - i + 1, cy + i + 1 }, 0xff858585);
			}
		}
	}

	bool scrollTo(int value)
	{
		value = std::max(0, std::min(limit(), value));
		if (value == position)
			return false;
		position = value;
		return true;
	}

	// Returns true when the press was on the bar.
	bool press(POINT p, int line)
	{
		if (!used || !PtInRect(&rect, p))
			return false;
		RECT t = thumb();
		int at = vertical ? p.y : p.x, first = vertical ? rect.top : rect.left, last = vertical ? rect.bottom : rect.right;
		int from = vertical ? t.top : t.left, to = vertical ? t.bottom : t.right;
		if (at < first + dpiScale(17))
			scrollTo(position - line);
		else if (at >= last - dpiScale(17))
			scrollTo(position + line);
		else if (at < from)
			scrollTo(position - page);
		else if (at >= to)
			scrollTo(position + page);
		else
		{
			dragging = true;
			grab = at - from;
		}
		return true;
	}

	bool drag(POINT p)
	{
		RECT t = thumb();
		int length = (vertical ? rect.bottom - rect.top : rect.right - rect.left) - dpiScale(17) * 2 - (vertical ? t.bottom - t.top : t.right - t.left);
		int at = (vertical ? p.y - rect.top : p.x - rect.left) - dpiScale(17) - grab;
		return length > 0 && scrollTo((int)(((long long)at * limit() + length / 2) / length));
	}
};

// EDIT

struct EditState
{
	std::wstring text, undo, cue;
	int caret = 0, anchor = 0, undoCaret = 0;
	int scrollX = 0;
	int limit = 30000;
	bool modified = false, typing = false;
	int tab = 0;
	int wantedX = -1;
	std::vector<int> lines; // where each line starts
	std::vector<int> ends; // where it ends, before any line break
	int layoutWidth = -1;
	Bar vertical, horizontal;
};

class Edit
{
public:
	Edit(Window *window) : w(window), s(*static_cast<EditState *>(window->state.get())), font(fontOf(window)) {}

	bool multiline() const { return (w->style & ES_MULTILINE) != 0; }
	bool bordered() const { return (w->style & WS_BORDER) != 0; }
	bool wraps() const { return multiline() && !(w->style & ES_AUTOHSCROLL); }

	RECT area() const
	{
		RECT r = clientRect(w);
		if (bordered())
			r = { r.left + dpiScale(6), r.top + dpiScale(multiline() ? 2 : 4), r.right - dpiScale(5), r.bottom - dpiScale(2) };
		if (s.vertical.used)
			r.right = s.vertical.rect.left - dpiScale(2);
		if (s.horizontal.used)
			r.bottom = s.horizontal.rect.top;
		return r;
	}

	int advance(int x, wchar_t c) const
	{
		if (c == L'\t')
		{
			int stop = s.tab > 0 ? std::max(1, MulDiv(s.tab, font->average, 4)) : font->average * 8;
			return (x / stop + 1) * stop - x;
		}
		return font->advance(c);
	}

	int span(int from, int to) const
	{
		int x = 0;
		for (int i = from; i < to; ++i)
			x += advance(x, s.text[i]);
		return x;
	}

	void layout()
	{
		RECT c = clientRect(w);
		int bar = dpiScale(17), edge = bordered() ? 1 : 0;
		s.vertical.used = multiline() && (w->style & WS_VSCROLL);
		s.horizontal.used = multiline() && (w->style & WS_HSCROLL);
		s.horizontal.vertical = false;
		s.vertical.rect = { c.right - edge - bar, c.top + edge, c.right - edge, c.bottom - edge - (s.horizontal.used ? bar : 0) };
		s.horizontal.rect = { c.left + edge, c.bottom - edge - bar, c.right - edge - (s.vertical.used ? bar : 0), c.bottom - edge };
		s.lines.assign(1, 0);
		s.ends.clear();
		RECT a = area();
		int width = std::max<int>(1, a.right - a.left);
		int widest = 0;
		if (multiline())
		{
			int x = 0, space = -1, start = 0;
			for (int i = 0; i < (int)s.text.size(); ++i)
			{
				wchar_t ch = s.text[i];
				if (ch == L'\n')
				{
					s.ends.push_back(i > start && s.text[i - 1] == L'\r' ? i - 1 : i);
					widest = std::max(widest, x);
					start = i + 1;
					s.lines.push_back(start);
					x = 0;
					space = -1;
					continue;
				}
				if (ch == L'\r')
					continue;
				x += advance(x, ch);
				if (wraps() && x > width && ch != L' ' && i > start)
				{
					int cut = space >= start ? space + 1 : i;
					s.ends.push_back(cut);
					start = cut;
					s.lines.push_back(start);
					x = span(start, i + 1);
					space = -1;
				}
				if (ch == L' ')
					space = i;
			}
			widest = std::max(widest, x);
		}
		s.ends.push_back((int)s.text.size());
		s.vertical.total = (int)s.lines.size();
		s.vertical.page = std::max(1, (int)(a.bottom - a.top) / font->height);
		s.vertical.scrollTo(s.vertical.position);
		s.horizontal.total = widest + dpiScale(8);
		s.horizontal.page = width;
		s.horizontal.scrollTo(s.horizontal.position);
	}

	int lineOf(int index) const { return (int)(std::upper_bound(s.lines.begin(), s.lines.end(), index) - s.lines.begin()) - 1; }

	int left() const
	{
		RECT a = area();
		return a.left - (multiline() ? s.horizontal.position : s.scrollX);
	}

	POINT place(int index) const
	{
		int line = lineOf(index);
		RECT a = area();
		return { left() + span(s.lines[line], index), a.top + (line - s.vertical.position) * font->height };
	}

	int hit(POINT p) const
	{
		RECT a = area();
		int line = multiline() ? s.vertical.position + (int)floorf((float)(p.y - a.top) / font->height) : 0;
		line = std::max(0, std::min((int)s.lines.size() - 1, line));
		int x = left(), i = s.lines[line];
		for (int used = 0; i < s.ends[line]; ++i)
		{
			int step = advance(used, s.text[i]);
			if (p.x < x + used + step / 2)
				break;
			used += step;
		}
		return i;
	}

	void reveal()
	{
		RECT a = area();
		int line = lineOf(s.caret), x = span(s.lines[line], s.caret), width = std::max<int>(1, a.right - a.left);
		if (multiline())
		{
			if (line < s.vertical.position)
				s.vertical.scrollTo(line);
			else if (line >= s.vertical.position + s.vertical.page)
				s.vertical.scrollTo(line - s.vertical.page + 1);
			if (!wraps())
			{
				if (x < s.horizontal.position)
					s.horizontal.scrollTo(x - width / 4);
				else if (x >= s.horizontal.position + width)
					s.horizontal.scrollTo(x - width * 3 / 4);
			}
			return;
		}
		int total = span(0, (int)s.text.size());
		if (x < s.scrollX)
			s.scrollX = std::max(0, x - width / 4);
		else if (x >= s.scrollX + width)
			s.scrollX = x - width + 1;
		s.scrollX = std::max(0, std::min(s.scrollX, std::max(0, total - width + 1)));
	}

	void caret()
	{
		if (!focused(w))
			return;
		POINT p = place(s.caret);
		showCaret(w, { p.x, p.y, p.x + 1, p.y + font->height });
	}

	void select(int anchor, int position, bool scroll = true)
	{
		int size = (int)s.text.size();
		s.anchor = std::max(0, std::min(size, anchor));
		s.caret = std::max(0, std::min(size, position));
		if (scroll)
			reveal();
		caret();
		redraw(w);
	}

	void changed()
	{
		layout();
		notifyParent(w, EN_CHANGE);
	}

	void replace(std::wstring with, bool typing = false)
	{
		if (w->style & ES_READONLY)
			return;
		if (!multiline())
			with.erase(std::min(with.find_first_of(L"\r\n"), with.size()));
		if (w->style & ES_UPPERCASE)
			std::transform(with.begin(), with.end(), with.begin(), towupper);
		if (w->style & ES_NUMBER)
		{
			if (std::any_of(with.begin(), with.end(), [](wchar_t c) { return c < L'0' || c > L'9'; }))
			{
				MessageBeep(MB_OK);
				return;
			}
		}
		int from = std::min(s.anchor, s.caret), to = std::max(s.anchor, s.caret);
		int room = s.limit - ((int)s.text.size() - (to - from));
		if ((int)with.size() > room)
			with.resize(std::max(0, room));
		if (from == to && with.empty())
			return;
		if (!typing || !s.typing)
		{
			s.undo = s.text;
			s.undoCaret = to;
		}
		s.typing = typing;
		s.text.replace(from, to - from, with);
		s.caret = s.anchor = from + (int)with.size();
		s.modified = true;
		s.wantedX = -1;
		changed();
		if (!alive(w))
			return;
		select(s.caret, s.caret);
	}

	int step(int index, int direction) const
	{
		index += direction;
		if (index > 0 && index < (int)s.text.size() && s.text[index] == L'\n' && s.text[index - 1] == L'\r')
			index += direction;
		return std::max(0, std::min((int)s.text.size(), index));
	}

	int word(int index, int direction) const
	{
		auto kind = [&](int i) { return iswspace(s.text[i]) ? 0 : iswalnum(s.text[i]) || s.text[i] == L'_' ? 1 : 2; };
		int size = (int)s.text.size();
		if (direction > 0)
		{
			if (index < size)
				for (int k = kind(index); index < size && k && kind(index) == k; ++index) {}
			while (index < size && !kind(index))
				++index;
			return index;
		}
		while (index > 0 && !kind(index - 1))
			--index;
		if (index > 0)
			for (int k = kind(index - 1); index > 0 && kind(index - 1) == k; --index) {}
		return index;
	}

	std::wstring selection() const { return s.text.substr(std::min(s.anchor, s.caret), abs(s.anchor - s.caret)); }

	void undo()
	{
		if (s.undo == s.text && !s.modified)
			return;
		std::swap(s.text, s.undo);
		s.typing = false;
		changed();
		select(std::min(s.undoCaret, (int)s.text.size()), std::min(s.undoCaret, (int)s.text.size()));
	}

	void vertical(int lines, bool extend)
	{
		POINT p = place(s.caret);
		if (s.wantedX < 0)
			s.wantedX = p.x - left();
		int wanted = s.wantedX;
		int line = std::max(0, std::min((int)s.lines.size() - 1, lineOf(s.caret) + lines));
		RECT a = area();
		int target = hit({ left() + wanted, a.top + (line - s.vertical.position) * font->height + 1 });
		select(extend ? s.anchor : target, target);
		s.wantedX = wanted;
	}

	void key(int code)
	{
		bool shift = down(VK_SHIFT), control = down(VK_CONTROL);
		int line = lineOf(s.caret), size = (int)s.text.size();
		auto move = [&](int target) {
			s.typing = false;
			s.wantedX = -1;
			select(shift ? s.anchor : target, target);
		};
		switch (code)
		{
		case VK_LEFT:
			move(control ? word(s.caret, -1) : !shift && s.anchor != s.caret ? std::min(s.anchor, s.caret) : step(s.caret, -1));
			break;
		case VK_RIGHT:
			move(control ? word(s.caret, 1) : !shift && s.anchor != s.caret ? std::max(s.anchor, s.caret) : step(s.caret, 1));
			break;
		case VK_HOME: move(control ? 0 : s.lines[line]); break;
		case VK_END: move(control ? size : s.ends[line]); break;
		case VK_UP: multiline() ? vertical(-1, shift) : move(step(s.caret, -1)); break;
		case VK_DOWN: multiline() ? vertical(1, shift) : move(step(s.caret, 1)); break;
		case VK_PRIOR: if (multiline()) vertical(-s.vertical.page, shift); break;
		case VK_NEXT: if (multiline()) vertical(s.vertical.page, shift); break;
		case VK_DELETE:
			if (shift)
				SendMessageW(toHandle(w), WM_CUT, 0, 0);
			else
				erase(control ? word(s.caret, 1) : step(s.caret, 1));
			break;
		case VK_INSERT:
			if (shift || control)
				SendMessageW(toHandle(w), shift ? WM_PASTE : WM_COPY, 0, 0);
			break;
		case 'A':
			if (control)
				select(0, size, false);
			break;
		default:
			break;
		}
	}

	void erase(int to)
	{
		if (s.anchor == s.caret)
			s.anchor = to;
		if (s.anchor != s.caret)
			replace(L"");
	}

	void character(wchar_t c)
	{
		switch (c)
		{
		case 3: SendMessageW(toHandle(w), WM_COPY, 0, 0); return;
		case 22: SendMessageW(toHandle(w), WM_PASTE, 0, 0); return;
		case 24: SendMessageW(toHandle(w), WM_CUT, 0, 0); return;
		case 26: undo(); return;
		case 8: erase(step(s.caret, -1)); return;
		case 127: erase(word(s.caret, -1)); return;
		case 13:
			if (multiline())
				replace(L"\r\n");
			return;
		case 9:
			if (multiline())
				replace(L"\t", true);
			return;
		default:
			if (c >= 32)
				replace(std::wstring(1, c), true);
			return;
		}
	}

	void paint(HDC hdc, DcObject *dc)
	{
		RECT c = clientRect(w);
		bool enabled = w->enabled;
		COLORREF custom = 0;
		bool colored = false;
		dc->state.textColor = RGB(0, 0, 0);
		dc->state.backColor = RGB(255, 255, 255);
		if (w->parent)
		{
			// The owner can pick the colours, as with a real edit control.
			HBRUSH brush = (HBRUSH)SendMessageW(toHandle(w->parent), WM_CTLCOLOREDIT, (WPARAM)hdc, (LPARAM)toHandle(w));
			dc->state.backMode = TRANSPARENT;
			if (brush)
			{
				custom = static_cast<BrushObject *>(reinterpret_cast<GdiObject *>(brush))->color;
				colored = true;
			}
		}
		DWORD back = !enabled ? kFace : colored ? toPixel(custom) : kWhite;
		COLORREF ink = enabled ? dc->state.textColor : RGB(109, 109, 109);
		dc->state.font = font;
		if (bordered())
		{
			bool focus = focused(w);
			if (multiline())
			{
				fillPixels(dc, c, 0xff828790);
				fillPixels(dc, { c.left + 1, c.top + 1, c.right - 1, c.bottom - 1 }, back);
			}
			else
			{
				roundBox(dc, c, dpiScale(3), 0xffececec, focus ? kAccent : enabled ? 0xff838383 : 0xffececec, back, kFace);
				if (focus)
					fillPixels(dc, { c.left + 1, c.bottom - 2, c.right - 1, c.bottom - 1 }, kAccent);
			}
		}
		else
		{
			fillPixels(dc, c, back);
		}
		RECT a = area();
		Region keep = dc->state.clip;
		IntersectClipRect(hdc, bordered() ? a.left - dpiScale(1) : c.left, bordered() ? a.top - 1 : c.top, a.right + 1, bordered() ? a.bottom + 1 : a.bottom);
		if (s.text.empty() && !s.cue.empty() && !focused(w))
		{
			dc->state.textColor = RGB(109, 109, 109);
			drawText(hdc, a.left, a.top, s.cue.c_str(), (int)s.cue.size());
		}
		int from = std::min(s.anchor, s.caret), to = std::max(s.anchor, s.caret);
		bool showSelection = from != to && (focused(w) || (w->style & ES_NOHIDESEL));
		bool active = focused(w);
		int first = multiline() ? s.vertical.position : 0;
		for (int line = first; line < (int)s.lines.size(); ++line)
		{
			int y = a.top + (line - first) * font->height;
			if (y >= a.bottom)
				break;
			int x = left(), used = 0, begin = s.lines[line], end = s.ends[line];
			for (int i = begin; i < end;)
			{
				bool selected = showSelection && i >= from && i < to;
				int start = i, startX = used;
				for (; i < end && (showSelection && i >= from && i < to) == selected; ++i)
				{
					if (s.text[i] == L'\t')
					{
						if (i > start)
							break;
						used += advance(used, s.text[i]);
						++i;
						break;
					}
					used += advance(used, s.text[i]);
				}
				if (selected)
					fillPixels(dc, { x + startX, y, x + used, y + font->height }, active ? kHighlight : 0xffd9d9d9);
				dc->state.textColor = selected && active ? RGB(255, 255, 255) : ink;
				if (s.text[start] != L'\t')
					drawText(hdc, x + startX, y, &s.text[start], i - start);
			}
			if (showSelection && end >= from && end < to && line + 1 < (int)s.lines.size())
				fillPixels(dc, { x + used, y, x + used + font->average, y + font->height }, active ? kHighlight : 0xffd9d9d9);
		}
		dc->state.clip = keep;
		s.vertical.paint(dc);
		s.horizontal.paint(dc);
		if (s.vertical.used && s.horizontal.used)
			fillPixels(dc, { s.vertical.rect.left, s.horizontal.rect.top, s.vertical.rect.right, s.horizontal.rect.bottom }, kFace);
	}

	void menu(POINT screen)
	{
		std::wstring clipboard;
		bool any = s.anchor != s.caret;
		HMENU popup = CreatePopupMenu();
		AppendMenuW(popup, MF_STRING | (s.undo == s.text ? MF_GRAYED : 0), 1, L"&Undo");
		AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
		AppendMenuW(popup, MF_STRING | (any ? 0 : MF_GRAYED), 2, L"Cu&t");
		AppendMenuW(popup, MF_STRING | (any ? 0 : MF_GRAYED), 3, L"&Copy");
		AppendMenuW(popup, MF_STRING, 4, L"&Paste");
		AppendMenuW(popup, MF_STRING | (any ? 0 : MF_GRAYED), 5, L"&Delete");
		AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
		AppendMenuW(popup, MF_STRING | (s.text.empty() ? MF_GRAYED : 0), 6, L"Select &All");
		HWND hwnd = toHandle(w);
		int command = trackMenu(popup, TPM_RETURNCMD | TPM_NONOTIFY, screen.x, screen.y, hwnd, nullptr);
		DestroyMenu(popup);
		if (!alive(w))
			return;
		switch (command)
		{
		case 1: undo(); break;
		case 2: SendMessageW(hwnd, WM_CUT, 0, 0); break;
		case 3: SendMessageW(hwnd, WM_COPY, 0, 0); break;
		case 4: SendMessageW(hwnd, WM_PASTE, 0, 0); break;
		case 5: replace(L""); break;
		case 6: select(0, (int)s.text.size(), false); break;
		default: break;
		}
	}

	Window *w;
	EditState &s;
	FontObject *font;
};

LRESULT CALLBACK editProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Window *w = toWindow(hwnd);
	if (message == WM_NCCREATE)
	{
		w->state = std::make_shared<EditState>();
		EditState &s = *static_cast<EditState *>(w->state.get());
		s.text = w->title;
		s.lines.assign(1, 0);
		s.ends.assign(1, 0);
		return TRUE;
	}
	if (!w->state)
		return DefWindowProcW(hwnd, message, wParam, lParam);
	Edit e(w);
	EditState &s = e.s;
	switch (message)
	{
	case WM_CREATE:
	case WM_SIZE:
		e.layout();
		redraw(w);
		return 0;
	case WM_SETFONT:
		w->font = (HFONT)wParam;
		Edit(w).layout();
		redraw(w);
		return 0;
	case WM_SETTEXT:
		s.text = lParam ? (LPCWSTR)lParam : L"";
		s.undo = s.text;
		s.caret = s.anchor = s.scrollX = 0;
		s.vertical.position = s.horizontal.position = 0;
		s.modified = false;
		e.layout();
		if (!e.multiline())
			notifyParent(w, EN_CHANGE);
		if (alive(w))
			e.select(0, 0);
		return TRUE;
	case WM_GETTEXTLENGTH:
		return (LRESULT)s.text.size();
	case WM_GETTEXT:
	{
		if (!wParam)
			return 0;
		size_t length = std::min<size_t>(wParam - 1, s.text.size());
		wmemcpy((wchar_t *)lParam, s.text.c_str(), length);
		((wchar_t *)lParam)[length] = 0;
		return (LRESULT)length;
	}
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
		paintBuffered(w, [&](HDC hdc, DcObject *dc) { e.paint(hdc, dc); });
		return 0;
	case WM_SETFOCUS:
		e.caret();
		redraw(w);
		notifyParent(w, EN_SETFOCUS);
		return 0;
	case WM_KILLFOCUS:
		hideCaret(w);
		s.typing = false;
		redraw(w);
		notifyParent(w, EN_KILLFOCUS);
		return 0;
	case WM_ENABLE:
		redraw(w);
		return 0;
	case WM_GETDLGCODE:
		return DLGC_WANTCHARS | DLGC_HASSETSEL | DLGC_WANTARROWS | (e.multiline() ? DLGC_WANTALLKEYS : 0);
	case WM_KEYDOWN:
		if (e.multiline() && wParam == VK_ESCAPE && w->parent)
			break;
		e.key((int)wParam);
		return 0;
	case WM_CHAR:
		e.character((wchar_t)wParam);
		return 0;
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK:
	{
		POINT p = pointOf(lParam);
		SetFocus(hwnd);
		if (!alive(w))
			return 0;
		SetCapture(hwnd);
		if (s.vertical.press(p, 1) || s.horizontal.press(p, dpiScale(24)))
		{
			e.caret();
			redraw(w);
			return 0;
		}
		s.typing = false;
		s.wantedX = -1;
		int at = e.hit(p);
		if (message == WM_LBUTTONDBLCLK)
		{
			ReleaseCapture();
			int end = e.word(at, 1), begin = at < (int)s.text.size() ? e.word(std::min(at + 1, (int)s.text.size()), -1) : e.word(at, -1);
			e.select(begin, end);
			return 0;
		}
		e.select(down(VK_SHIFT) ? s.anchor : at, at);
		return 0;
	}
	case WM_MOUSEMOVE:
	{
		POINT p = pointOf(lParam);
		if (GetCapture() == hwnd)
		{
			if (s.vertical.dragging || s.horizontal.dragging)
			{
				if (s.vertical.dragging ? s.vertical.drag(p) : s.horizontal.drag(p))
				{
					e.caret();
					redraw(w);
				}
			}
			else if (wParam & MK_LBUTTON)
			{
				e.select(s.anchor, e.hit(p));
			}
			return 0;
		}
		bool hotV = s.vertical.used && PtInRect(&s.vertical.rect, p), hotH = s.horizontal.used && PtInRect(&s.horizontal.rect, p);
		if (hotV != s.vertical.hot || hotH != s.horizontal.hot)
		{
			s.vertical.hot = hotV;
			s.horizontal.hot = hotH;
			TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, hwnd, 0 };
			TrackMouseEvent(&track);
			redraw(w);
		}
		return 0;
	}
	case WM_MOUSELEAVE:
		s.vertical.hot = s.horizontal.hot = false;
		redraw(w);
		return 0;
	case WM_LBUTTONUP:
		if (GetCapture() == hwnd)
			ReleaseCapture();
		return 0;
	case WM_CAPTURECHANGED:
		s.vertical.dragging = s.horizontal.dragging = false;
		redraw(w);
		return 0;
	case WM_SETCURSOR:
	{
		POINT p;
		GetCursorPos(&p);
		ScreenToClient(hwnd, &p);
		bool bar = (s.vertical.used && PtInRect(&s.vertical.rect, p)) || (s.horizontal.used && PtInRect(&s.horizontal.rect, p));
		if (LOWORD(lParam) == HTCLIENT && !bar)
		{
			SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
			return TRUE;
		}
		break;
	}
	case WM_MOUSEWHEEL:
		if (!e.multiline())
			break;
		if (s.vertical.scrollTo(s.vertical.position - GET_WHEEL_DELTA_WPARAM(wParam) * 3 / WHEEL_DELTA))
		{
			e.caret();
			redraw(w);
		}
		return 0;
	case WM_RBUTTONDOWN:
		SetFocus(hwnd);
		return 0;
	case WM_RBUTTONUP:
	{
		POINT p = pointOf(lParam);
		ClientToScreen(hwnd, &p);
		e.menu(p);
		return 0;
	}
	case WM_COPY:
	case WM_CUT:
		if (s.anchor != s.caret)
		{
			setClipboardText(e.selection());
			if (message == WM_CUT)
				e.replace(L"");
		}
		return 0;
	case WM_PASTE:
	{
		std::wstring text;
		if (!clipboardText(text) || !alive(w))
			return 0;
		std::wstring clean;
		for (size_t i = 0; i < text.size(); ++i)
		{
			if (text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r'))
				clean += L'\r';
			clean += text[i];
		}
		e.replace(clean);
		return 0;
	}
	case WM_CLEAR:
		e.replace(L"");
		return 0;
	case WM_UNDO:
		e.undo();
		return 0;
	case EM_GETSEL:
	{
		int from = std::min(s.anchor, s.caret), to = std::max(s.anchor, s.caret);
		if (wParam)
			*(DWORD *)wParam = from;
		if (lParam)
			*(DWORD *)lParam = to;
		return MAKELONG(from, to);
	}
	case EM_SETSEL:
		if ((int)wParam < 0)
			e.select(s.caret, s.caret, false);
		else
			e.select((int)wParam, lParam < 0 ? (int)s.text.size() : (int)lParam, !(wParam == 0 && lParam < 0));
		return 0;
	case EM_SCROLLCARET:
		e.reveal();
		e.caret();
		redraw(w);
		return 0;
	case EM_REPLACESEL:
		e.replace((LPCWSTR)lParam);
		return 0;
	case EM_GETMODIFY: return s.modified;
	case EM_SETMODIFY: s.modified = wParam != 0; return 0;
	case EM_SETLIMITTEXT: s.limit = wParam ? (int)std::min<WPARAM>(wParam, 0x7ffffffe) : 0x7ffffffe; return 0;
	case EM_SETTABSTOPS:
		s.tab = wParam ? *(const DWORD *)lParam : 0;
		redraw(w);
		return TRUE;
	case EM_SETCUEBANNER:
		s.cue = (LPCWSTR)lParam;
		redraw(w);
		return TRUE;
	case EM_GETLINECOUNT: return (LRESULT)s.lines.size();
	case EM_LINEFROMCHAR: return e.lineOf((int)wParam < 0 ? std::min(s.anchor, s.caret) : (int)wParam);
	case EM_LINEINDEX:
	{
		int line = (int)wParam < 0 ? e.lineOf(s.caret) : (int)wParam;
		return line < (int)s.lines.size() ? s.lines[line] : -1;
	}
	case EM_LINELENGTH:
	{
		int line = e.lineOf((int)wParam < 0 ? s.caret : (int)wParam);
		return s.ends[line] - s.lines[line];
	}
	default:
		break;
	}
	return DefWindowProcW(hwnd, message, wParam, lParam);
}

// BUTTON

struct ButtonState { bool pressed = false, hot = false, tracking = false; };

LRESULT CALLBACK buttonProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Window *w = toWindow(hwnd);
	if (message == WM_NCCREATE)
	{
		w->state = std::make_shared<ButtonState>();
		return TRUE;
	}
	ButtonState *s = static_cast<ButtonState *>(w->state.get());
	switch (message)
	{
	case WM_ERASEBKGND:
		return 1;
	case WM_GETDLGCODE:
		return DLGC_BUTTON | ((w->style & 0xf) == BS_DEFPUSHBUTTON ? DLGC_DEFPUSHBUTTON : DLGC_UNDEFPUSHBUTTON);
	case WM_PAINT:
		paintBuffered(w, [&](HDC hdc, DcObject *dc) {
			RECT r = clientRect(w);
			bool standard = (w->style & 0xf) == BS_DEFPUSHBUTTON, showPressed = s->pressed && s->hot;
			DWORD border = !w->enabled ? 0xffe0e0e0 : showPressed ? 0xff005499 : s->hot || standard ? 0xff0078d4 : 0xffd0d0d0;
			DWORD face = !w->enabled ? 0xfff5f5f5 : showPressed ? 0xffcce4f7 : s->hot ? 0xffe0eef9 : 0xfffdfdfd;
			roundBox(dc, r, dpiScale(4), border, border == 0xffd0d0d0 ? 0xffbababa : border, face, kFace);
			dc->state.textColor = w->enabled ? RGB(0, 0, 0) : RGB(131, 131, 131);
			DrawTextW(hdc, w->title.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | (w->root()->longs.count(1000) ? 0 : DT_HIDEPREFIX));
			if (focused(w) && w->root()->longs.count(1000))
			{
				for (int x = r.left + 3; x < r.right - 3; x += 2)
				{
					fillPixels(dc, { x, r.top + 3, x + 1, r.top + 4 }, 0xff000000);
					fillPixels(dc, { x, r.bottom - 4, x + 1, r.bottom - 3 }, 0xff000000);
				}
				for (int y = r.top + 3; y < r.bottom - 3; y += 2)
				{
					fillPixels(dc, { r.left + 3, y, r.left + 4, y + 1 }, 0xff000000);
					fillPixels(dc, { r.right - 4, y, r.right - 3, y + 1 }, 0xff000000);
				}
			}
		});
		return 0;
	case WM_SETTEXT:
		DefWindowProcW(hwnd, message, wParam, lParam);
		redraw(w);
		return TRUE;
	case WM_SETFONT:
		w->font = (HFONT)wParam;
		redraw(w);
		return 0;
	case WM_SETFOCUS:
	case WM_KILLFOCUS:
	case WM_ENABLE:
		redraw(w);
		return 0;
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK:
		SetFocus(hwnd);
		SetCapture(hwnd);
		s->pressed = s->hot = true;
		redraw(w);
		return 0;
	case WM_MOUSEMOVE:
	{
		RECT r = clientRect(w);
		bool hot = PtInRect(&r, pointOf(lParam));
		if (hot != s->hot)
		{
			s->hot = hot;
			redraw(w);
		}
		TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, hwnd, 0 };
		TrackMouseEvent(&track);
		return 0;
	}
	case WM_MOUSELEAVE:
		s->hot = false;
		redraw(w);
		return 0;
	case WM_LBUTTONUP:
	{
		bool fire = s->pressed && s->hot;
		s->pressed = false;
		if (GetCapture() == hwnd)
			ReleaseCapture();
		redraw(w);
		if (fire)
			notifyParent(w, BN_CLICKED);
		return 0;
	}
	case WM_CAPTURECHANGED:
		s->pressed = false;
		redraw(w);
		return 0;
	case WM_KEYDOWN:
		if (wParam == VK_SPACE)
		{
			s->pressed = s->hot = true;
			redraw(w);
			return 0;
		}
		break;
	case WM_KEYUP:
		if (wParam == VK_SPACE && s->pressed)
		{
			s->pressed = s->hot = false;
			redraw(w);
			notifyParent(w, BN_CLICKED);
			return 0;
		}
		break;
	case BM_CLICK:
		notifyParent(w, BN_CLICKED);
		return 0;
	case BM_SETSTYLE:
		w->style = (w->style & ~0xfUL) | (wParam & 0xf);
		redraw(w);
		return 0;
	default:
		break;
	}
	return DefWindowProcW(hwnd, message, wParam, lParam);
}

// STATIC

LRESULT CALLBACK staticProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Window *w = toWindow(hwnd);
	switch (message)
	{
	case WM_NCHITTEST:
		return w->style & SS_NOTIFY ? HTCLIENT : HTTRANSPARENT;
	case WM_GETDLGCODE:
		return DLGC_STATIC;
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
		paintBuffered(w, [&](HDC hdc, DcObject *dc) {
			RECT r = clientRect(w);
			fillPixels(dc, r, kFace);
			dc->state.textColor = w->enabled ? RGB(0, 0, 0) : RGB(109, 109, 109);
			DrawTextW(hdc, w->title.c_str(), -1, &r, DT_WORDBREAK | DT_EXPANDTABS | (w->style & SS_NOPREFIX ? DT_NOPREFIX : w->root()->longs.count(1000) ? 0 : DT_HIDEPREFIX));
		});
		return 0;
	case WM_SETTEXT:
		DefWindowProcW(hwnd, message, wParam, lParam);
		redraw(w);
		return TRUE;
	case WM_SETFONT:
		w->font = (HFONT)wParam;
		redraw(w);
		return 0;
	default:
		return DefWindowProcW(hwnd, message, wParam, lParam);
	}
}

// LISTBOX

struct ListState
{
	std::vector<std::wstring> items;
	int selected = -1, extent = 0;
	Bar vertical, horizontal;
	std::wstring typed;
	DWORD typedAt = 0;
};

class List
{
public:
	List(Window *window) : w(window), s(*static_cast<ListState *>(window->state.get())), font(fontOf(window)) {}

	void layout()
	{
		RECT c = clientRect(w);
		int bar = dpiScale(17);
		RECT inner = { 1, 1, c.right - 1, c.bottom - 1 };
		s.horizontal.vertical = false;
		s.horizontal.used = (w->style & WS_HSCROLL) && s.extent > inner.right - inner.left - bar;
		int height = inner.bottom - inner.top - (s.horizontal.used ? bar : 0);
		s.vertical.used = (w->style & WS_VSCROLL) && (int)s.items.size() * font->height > height;
		s.vertical.rect = { inner.right - bar, inner.top, inner.right, inner.bottom - (s.horizontal.used ? bar : 0) };
		s.horizontal.rect = { inner.left, inner.bottom - bar, inner.right - (s.vertical.used ? bar : 0), inner.bottom };
		s.vertical.total = (int)s.items.size();
		s.vertical.page = std::max(1, height / font->height);
		s.vertical.scrollTo(s.vertical.position);
		s.horizontal.total = s.extent;
		s.horizontal.page = std::max<int>(1, s.horizontal.rect.right - s.horizontal.rect.left);
		s.horizontal.scrollTo(s.horizontal.position);
		redraw(w);
	}

	void reveal()
	{
		if (s.selected < 0)
			return;
		if (s.selected < s.vertical.position)
			s.vertical.scrollTo(s.selected);
		else if (s.selected >= s.vertical.position + s.vertical.page)
			s.vertical.scrollTo(s.selected - s.vertical.page + 1);
	}

	void choose(int index)
	{
		if (s.items.empty())
			return;
		index = std::max(0, std::min((int)s.items.size() - 1, index));
		bool changed = index != s.selected;
		s.selected = index;
		reveal();
		redraw(w);
		if (changed && (w->style & LBS_NOTIFY))
			notifyParent(w, LBN_SELCHANGE);
	}

	int hit(POINT p) const { return s.vertical.position + (int)floorf((float)(p.y - 2) / font->height); }

	void paint(HDC hdc, DcObject *dc)
	{
		RECT c = clientRect(w);
		fillPixels(dc, c, 0xff828790);
		fillPixels(dc, { 1, 1, c.right - 1, c.bottom - 1 }, kWhite);
		RECT inner = { 2, 2, s.vertical.used ? s.vertical.rect.left : c.right - 2, s.horizontal.used ? s.horizontal.rect.top : c.bottom - 2 };
		Region keep = dc->state.clip;
		IntersectClipRect(hdc, inner.left, inner.top, inner.right, inner.bottom);
		for (int i = s.vertical.position; i < (int)s.items.size(); ++i)
		{
			int y = 2 + (i - s.vertical.position) * font->height;
			if (y >= inner.bottom)
				break;
			bool selected = i == s.selected;
			RECT row = { inner.left, y, inner.right, y + font->height };
			if (selected)
				fillPixels(dc, row, kHighlight);
			dc->state.textColor = selected ? RGB(255, 255, 255) : w->enabled ? RGB(0, 0, 0) : RGB(109, 109, 109);
			drawText(hdc, inner.left + dpiScale(2) - s.horizontal.position, y, s.items[i].c_str(), (int)s.items[i].size());
			if (selected && focused(w))
			{
				const DWORD ink = 0xffff8728;
				for (int x = row.left; x < row.right; x += 2)
				{
					fillPixels(dc, { x, row.top, x + 1, row.top + 1 }, ink);
					fillPixels(dc, { x, row.bottom - 1, x + 1, row.bottom }, ink);
				}
				for (int v = row.top; v < row.bottom; v += 2)
				{
					fillPixels(dc, { row.left, v, row.left + 1, v + 1 }, ink);
					fillPixels(dc, { row.right - 1, v, row.right, v + 1 }, ink);
				}
			}
		}
		dc->state.clip = keep;
		s.vertical.paint(dc);
		s.horizontal.paint(dc);
	}

	Window *w;
	ListState &s;
	FontObject *font;
};

LRESULT CALLBACK listProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Window *w = toWindow(hwnd);
	if (message == WM_NCCREATE)
	{
		w->state = std::make_shared<ListState>();
		return TRUE;
	}
	if (!w->state)
		return DefWindowProcW(hwnd, message, wParam, lParam);
	List l(w);
	ListState &s = l.s;
	int count = (int)s.items.size(), index = (int)wParam;
	switch (message)
	{
	case WM_SIZE:
		l.layout();
		return 0;
	case WM_SETFONT:
		w->font = (HFONT)wParam;
		List(w).layout();
		return 0;
	case WM_ERASEBKGND:
		return 1;
	case WM_GETDLGCODE:
		return DLGC_WANTARROWS | DLGC_WANTCHARS;
	case WM_PAINT:
		paintBuffered(w, [&](HDC hdc, DcObject *dc) { l.paint(hdc, dc); });
		return 0;
	case WM_SETFOCUS:
	case WM_KILLFOCUS:
	case WM_ENABLE:
		redraw(w);
		return 0;
	case LB_ADDSTRING:
		s.items.push_back((LPCWSTR)lParam);
		l.layout();
		return count;
	case LB_INSERTSTRING:
		if (index < 0 || index > count)
			index = count;
		s.items.insert(s.items.begin() + index, (LPCWSTR)lParam);
		if (s.selected >= index)
			++s.selected;
		l.layout();
		return index;
	case LB_DELETESTRING:
		if (index < 0 || index >= count)
			return LB_ERR;
		s.items.erase(s.items.begin() + index);
		s.selected = s.selected == index ? -1 : s.selected > index ? s.selected - 1 : s.selected;
		l.layout();
		return count - 1;
	case LB_RESETCONTENT:
		s.items.clear();
		s.selected = -1;
		s.vertical.position = 0;
		l.layout();
		return 0;
	case LB_SETCURSEL:
		s.selected = index >= 0 && index < count ? index : -1;
		l.reveal();
		redraw(w);
		return s.selected;
	case LB_GETCURSEL: return s.selected;
	case LB_GETCOUNT: return count;
	case LB_GETTEXTLEN: return index >= 0 && index < count ? (LRESULT)s.items[index].size() : LB_ERR;
	case LB_GETTEXT:
		if (index < 0 || index >= count)
			return LB_ERR;
		wcscpy((wchar_t *)lParam, s.items[index].c_str());
		return (LRESULT)s.items[index].size();
	case LB_SETHORIZONTALEXTENT:
		s.extent = index;
		l.layout();
		return 0;
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK:
	{
		POINT p = pointOf(lParam);
		SetFocus(hwnd);
		SetCapture(hwnd);
		if (s.vertical.press(p, 1) || s.horizontal.press(p, dpiScale(24)))
		{
			redraw(w);
			return 0;
		}
		if (l.hit(p) < count)
		{
			l.choose(l.hit(p));
			if (message == WM_LBUTTONDBLCLK && alive(w) && (w->style & LBS_NOTIFY))
			{
				ReleaseCapture();
				notifyParent(w, LBN_DBLCLK);
			}
		}
		return 0;
	}
	case WM_MOUSEMOVE:
	{
		POINT p = pointOf(lParam);
		if (GetCapture() == hwnd)
		{
			if (s.vertical.dragging || s.horizontal.dragging)
			{
				if (s.vertical.dragging ? s.vertical.drag(p) : s.horizontal.drag(p))
					redraw(w);
			}
			else if (wParam & MK_LBUTTON)
			{
				l.choose(l.hit(p));
			}
			return 0;
		}
		bool hotV = s.vertical.used && PtInRect(&s.vertical.rect, p), hotH = s.horizontal.used && PtInRect(&s.horizontal.rect, p);
		if (hotV != s.vertical.hot || hotH != s.horizontal.hot)
		{
			s.vertical.hot = hotV;
			s.horizontal.hot = hotH;
			TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, hwnd, 0 };
			TrackMouseEvent(&track);
			redraw(w);
		}
		return 0;
	}
	case WM_MOUSELEAVE:
		s.vertical.hot = s.horizontal.hot = false;
		redraw(w);
		return 0;
	case WM_LBUTTONUP:
		if (GetCapture() == hwnd)
			ReleaseCapture();
		return 0;
	case WM_CAPTURECHANGED:
		s.vertical.dragging = s.horizontal.dragging = false;
		redraw(w);
		return 0;
	case WM_MOUSEWHEEL:
		if (s.vertical.scrollTo(s.vertical.position - GET_WHEEL_DELTA_WPARAM(wParam) * 3 / WHEEL_DELTA))
			redraw(w);
		return 0;
	case WM_KEYDOWN:
		switch (wParam)
		{
		case VK_UP:
		case VK_LEFT: l.choose(s.selected - 1); return 0;
		case VK_DOWN:
		case VK_RIGHT: l.choose(s.selected + 1); return 0;
		case VK_PRIOR: l.choose(s.selected - s.vertical.page + 1); return 0;
		case VK_NEXT: l.choose(s.selected + s.vertical.page - 1); return 0;
		case VK_HOME: l.choose(0); return 0;
		case VK_END: l.choose(count - 1); return 0;
		default: break;
		}
		break;
	case WM_CHAR:
	{
		if (wParam < 32)
			return 0;
		DWORD now = GetTickCount();
		if (now - s.typedAt > 1000)
			s.typed.clear();
		s.typedAt = now;
		s.typed += (wchar_t)towlower((wint_t)wParam);
		for (int i = 0; i < count; ++i)
		{
			int at = (std::max(0, s.selected) + i + (s.typed.size() == 1 ? 1 : 0)) % count;
			std::wstring head = s.items[at].substr(0, s.typed.size());
			std::transform(head.begin(), head.end(), head.begin(), towlower);
			if (head == s.typed)
			{
				l.choose(at);
				break;
			}
		}
		return 0;
	}
	default:
		break;
	}
	return DefWindowProcW(hwnd, message, wParam, lParam);
}

// Tooltips

struct Tool { HWND hwnd; UINT_PTR id; UINT flags; RECT rect; std::wstring text; };

struct TipState
{
	std::vector<Tool> tools;
	int maxWidth = -1;
	std::wstring text;
	POINT position = { 0, 0 };
};

std::vector<Window *> g_tips; // tooltips that watch another window

void showTip(Window *w, const std::wstring &text, POINT at)
{
	TipState &s = *static_cast<TipState *>(w->state.get());
	s.text = text;
	HDC hdc = GetDC(nullptr);
	RECT r = { 0, 0, s.maxWidth > 0 ? s.maxWidth : 10000, 0 };
	DrawTextW(hdc, text.c_str(), -1, &r, DT_CALCRECT | DT_NOPREFIX | DT_EXPANDTABS | (s.maxWidth > 0 ? DT_WORDBREAK : 0));
	ReleaseDC(nullptr, hdc);
	int width = r.right + dpiScale(14), height = r.bottom + dpiScale(9);
	RECT screen = screenRect();
	if (at.x + width > screen.right)
		at.x = std::max(0L, screen.right - width);
	if (at.y + height > screen.bottom)
		at.y = std::max(0L, at.y - height - dpiScale(24));
	SetWindowPos(toHandle(w), HWND_TOPMOST, at.x, at.y, width, height, SWP_NOACTIVATE);
	ShowWindow(toHandle(w), SW_SHOWNOACTIVATE);
	redraw(w);
}

LRESULT CALLBACK tipProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

// Watches a window for a tooltip added with TTF_SUBCLASS.
LRESULT CALLBACK watchProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data)
{
	Window *tip = reinterpret_cast<Window *>(data);
	if (alive(tip) && (message == WM_MOUSEMOVE || message == WM_MOUSELEAVE || message == WM_LBUTTONDOWN || message == WM_KEYDOWN))
	{
		TipState &s = *static_cast<TipState *>(tip->state.get());
		const Tool *over = nullptr;
		POINT p = pointOf(lParam);
		for (const Tool &tool : s.tools)
		{
			if (tool.hwnd == hwnd && message == WM_MOUSEMOVE && PtInRect(&tool.rect, p))
				over = &tool;
		}
		LONG_PTR wanted = over ? (LONG_PTR)over->id + 1 : 0;
		if (tip->longs[2000] != wanted)
		{
			tip->longs[2000] = wanted;
			KillTimer(toHandle(tip), 1);
			bool quick = tip->visible;
			ShowWindow(toHandle(tip), SW_HIDE);
			if (over)
				SetTimer(toHandle(tip), 1, quick ? 100 : 500, nullptr);
		}
	}
	return DefSubclassProc(hwnd, message, wParam, lParam);
}

LRESULT CALLBACK tipProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Window *w = toWindow(hwnd);
	if (message == WM_NCCREATE)
	{
		w->state = std::make_shared<TipState>();
		w->popupLook = true;
		return TRUE;
	}
	if (!w->state)
		return DefWindowProcW(hwnd, message, wParam, lParam);
	TipState &s = *static_cast<TipState *>(w->state.get());
	const TOOLINFOW *info = reinterpret_cast<const TOOLINFOW *>(lParam);
	auto find = [&]() -> Tool * {
		for (Tool &tool : s.tools)
		{
			if (tool.hwnd == info->hwnd && tool.id == info->uId)
				return &tool;
		}
		return nullptr;
	};
	switch (message)
	{
	case WM_NCHITTEST:
		return HTTRANSPARENT;
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
		paintBuffered(w, [&](HDC hdc, DcObject *dc) {
			RECT r = clientRect(w);
			roundBox(dc, r, dpiScale(4), 0xffe5e5e5, 0xffd6d6d6, 0xfff9f9f9, 0xffe5e5e5);
			dc->state.textColor = RGB(87, 87, 87);
			RECT text = { r.left + dpiScale(7), r.top + dpiScale(4), r.right - dpiScale(5), r.bottom };
			DrawTextW(hdc, s.text.c_str(), -1, &text, DT_NOPREFIX | DT_EXPANDTABS | DT_NOCLIP | (s.maxWidth > 0 ? DT_WORDBREAK : 0));
		});
		return 0;
	case WM_TIMER:
		KillTimer(hwnd, 1);
		for (const Tool &tool : s.tools)
		{
			if ((LONG_PTR)tool.id + 1 != w->longs[2000] || tool.text.empty())
				continue;
			POINT p;
			GetCursorPos(&p);
			showTip(w, tool.text, { p.x, p.y + dpiScale(20) });
			break;
		}
		return 0;
	case TTM_SETMAXTIPWIDTH:
		s.maxWidth = (int)lParam;
		return 0;
	case TTM_ADDTOOLW:
		s.tools.push_back({ info->hwnd, info->uId, info->uFlags, info->rect, info->lpszText ? info->lpszText : L"" });
		if (info->uFlags & TTF_SUBCLASS)
			SetWindowSubclass(info->hwnd, watchProc, (UINT_PTR)w, (DWORD_PTR)w);
		return TRUE;
	case TTM_NEWTOOLRECTW:
		if (Tool *tool = find())
			tool->rect = info->rect;
		return 0;
	case TTM_UPDATETIPTEXTW:
		if (Tool *tool = find())
			tool->text = info->lpszText ? info->lpszText : L"";
		return 0;
	case TTM_TRACKPOSITION:
		s.position = pointOf(lParam);
		return 0;
	case TTM_TRACKACTIVATE:
		if (!wParam)
			ShowWindow(hwnd, SW_HIDE);
		else if (Tool *tool = find())
			showTip(w, tool->text, s.position);
		return 0;
	default:
		return DefWindowProcW(hwnd, message, wParam, lParam);
	}
}

}

void registerControls()
{
	static bool done = false;
	if (done)
		return;
	done = true;
	auto add = [](LPCWSTR name, WNDPROC proc, UINT style, LPCWSTR cursor) {
		WNDCLASSEXW wc = { sizeof(wc) };
		wc.style = style;
		wc.lpfnWndProc = proc;
		wc.hCursor = LoadCursorW(nullptr, cursor);
		wc.lpszClassName = name;
		RegisterClassExW(&wc);
	};
	add(L"EDIT", editProc, CS_DBLCLKS, IDC_ARROW);
	add(L"BUTTON", buttonProc, CS_DBLCLKS, IDC_ARROW);
	add(L"STATIC", staticProc, CS_DBLCLKS, IDC_ARROW);
	add(L"LISTBOX", listProc, CS_DBLCLKS, IDC_ARROW);
	add(TOOLTIPS_CLASSW, tipProc, 0, IDC_ARROW);
}
