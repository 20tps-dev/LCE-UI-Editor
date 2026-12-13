#include "Theme.h"

#include <gdiplus.h>
#include <shlwapi.h>

#include <algorithm>
#include <map>
#include <memory>

namespace theme
{

const COLORREF AppBack = RGB(40, 40, 40);
const COLORREF MenuBar = RGB(72, 72, 72);
const COLORREF MenuHot = RGB(104, 104, 104);
const COLORREF MenuText = RGB(232, 232, 232);
const COLORREF PanelHeader = RGB(66, 66, 66);
const COLORREF PanelHeaderText = RGB(206, 206, 206);
const COLORREF TabHot = RGB(88, 88, 88);
const COLORREF PanelBody = RGB(214, 214, 214);
const COLORREF PanelBorder = RGB(120, 120, 120);
const COLORREF BevelLight = RGB(238, 238, 238);
const COLORREF BevelDark = RGB(150, 150, 150);
const COLORREF Text = RGB(28, 28, 28);
const COLORREF TextDim = RGB(105, 105, 105);
const COLORREF HotText = RGB(24, 92, 196);
const COLORREF FieldBack = RGB(255, 255, 255);
const COLORREF FieldBorder = RGB(140, 140, 140);
const COLORREF SectionBack = RGB(198, 198, 198);
const COLORREF ButtonFace = RGB(226, 226, 226);
const COLORREF ButtonPressed = RGB(176, 176, 176);
const COLORREF Selection = RGB(51, 122, 214);
const COLORREF SelectionText = RGB(255, 255, 255);
const COLORREF Pasteboard = RGB(204, 204, 204);
const COLORREF CellBack = RGB(255, 255, 255);
const COLORREF CellFifth = RGB(238, 238, 238);
const COLORREF CellGrid = RGB(218, 218, 218);
const COLORREF CellSpan = RGB(212, 212, 212);
const COLORREF CellSelected = RGB(40, 40, 120);
const COLORREF Playhead = RGB(214, 30, 30);
const COLORREF DockPreview = RGB(60, 130, 230);

namespace
{

int g_dpi = 96;
std::map<int, std::unique_ptr<Gdiplus::Bitmap>> g_pictures;
HFONT g_ui;
HFONT g_bold;
HFONT g_small;
HFONT g_mono;

HFONT makeFont(int height, int weight, const wchar_t *face)
{
	return CreateFontW(-scale(height), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
		OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}

Gdiplus::Bitmap *loadPicture(int resource)
{
	auto found = g_pictures.find(resource);
	if (found != g_pictures.end())
		return found->second.get();
	Gdiplus::Bitmap *result = nullptr;
	HMODULE module = GetModuleHandleW(nullptr);
	HRSRC info = FindResourceW(module, MAKEINTRESOURCEW(resource), RT_RCDATA);
	HGLOBAL data = info ? LoadResource(module, info) : nullptr;
	if (data)
	{
		IStream *stream = SHCreateMemStream((const BYTE *)LockResource(data), SizeofResource(module, info));
		if (stream)
		{
			result = Gdiplus::Bitmap::FromStream(stream);
			stream->Release();
			if (result && result->GetLastStatus() != Gdiplus::Ok)
			{
				delete result;
				result = nullptr;
			}
		}
	}
	g_pictures[resource].reset(result);
	return result;
}

class Painter
{
public:
	Painter(HDC hdc, const RECT &rect, COLORREF color) : m_hdc(hdc), m_color(color)
	{
		int size = std::min(rect.right - rect.left, rect.bottom - rect.top);
		m_unit = size / 16.0f;
		m_x = rect.left + ((rect.right - rect.left) - size) / 2;
		m_y = rect.top + ((rect.bottom - rect.top) - size) / 2;
		m_pen = CreatePen(PS_SOLID, std::max(1, (int)(m_unit + 0.25f)), color);
		m_brush = CreateSolidBrush(color);
		m_oldPen = SelectObject(hdc, m_pen);
		m_oldBrush = SelectObject(hdc, m_brush);
	}

	~Painter()
	{
		SelectObject(m_hdc, m_oldPen);
		SelectObject(m_hdc, m_oldBrush);
		DeleteObject(m_pen);
		DeleteObject(m_brush);
	}

	POINT at(float x, float y) const
	{
		return { m_x + (int)(x * m_unit + 0.5f), m_y + (int)(y * m_unit + 0.5f) };
	}

	void line(float x0, float y0, float x1, float y1)
	{
		POINT a = at(x0, y0);
		POINT b = at(x1, y1);
		MoveToEx(m_hdc, a.x, a.y, nullptr);
		LineTo(m_hdc, b.x, b.y);
	}

	void polygon(std::initializer_list<float> coords, bool filled = true)
	{
		POINT points[16];
		int count = 0;
		for (auto it = coords.begin(); it != coords.end() && count < 16; it += 2)
			points[count++] = at(*it, *(it + 1));
		if (filled)
		{
			Polygon(m_hdc, points, count);
		}
		else
		{
			points[count] = points[0];
			Polyline(m_hdc, points, count + 1);
		}
	}

	void box(float x0, float y0, float x1, float y1, bool filled)
	{
		POINT a = at(x0, y0);
		POINT b = at(x1, y1);
		if (filled)
		{
			RECT r = { a.x, a.y, b.x, b.y };
			FillRect(m_hdc, &r, m_brush);
		}
		else
		{
			HGDIOBJ old = SelectObject(m_hdc, GetStockObject(NULL_BRUSH));
			Rectangle(m_hdc, a.x, a.y, b.x, b.y);
			SelectObject(m_hdc, old);
		}
	}

	void ellipse(float x0, float y0, float x1, float y1, bool filled)
	{
		POINT a = at(x0, y0);
		POINT b = at(x1, y1);
		HGDIOBJ old = filled ? nullptr : SelectObject(m_hdc, GetStockObject(NULL_BRUSH));
		Ellipse(m_hdc, a.x, a.y, b.x, b.y);
		if (old)
			SelectObject(m_hdc, old);
	}

private:
	HDC m_hdc;
	COLORREF m_color;
	float m_unit;
	int m_x;
	int m_y;
	HPEN m_pen;
	HBRUSH m_brush;
	HGDIOBJ m_oldPen;
	HGDIOBJ m_oldBrush;
};

}

void initialize()
{
	HDC screen = GetDC(nullptr);
	g_dpi = GetDeviceCaps(screen, LOGPIXELSY);
	ReleaseDC(nullptr, screen);
	g_ui = makeFont(12, FW_NORMAL, L"Segoe UI");
	g_bold = makeFont(11, FW_BOLD, L"Segoe UI");
	g_small = makeFont(10, FW_NORMAL, L"Segoe UI");
	g_mono = makeFont(12, FW_NORMAL, L"Consolas");
}

void shutdown()
{
	g_pictures.clear();
	DeleteObject(g_ui);
	DeleteObject(g_bold);
	DeleteObject(g_small);
	DeleteObject(g_mono);
}

int scale(int pixels)
{
	return MulDiv(pixels, g_dpi, 96);
}

HFONT uiFont() { return g_ui; }
HFONT boldFont() { return g_bold; }
HFONT smallFont() { return g_small; }
HFONT monoFont() { return g_mono; }

void fill(HDC hdc, const RECT &rect, COLORREF color)
{
	COLORREF old = SetBkColor(hdc, color);
	ExtTextOutW(hdc, 0, 0, ETO_OPAQUE, &rect, nullptr, 0, nullptr);
	SetBkColor(hdc, old);
}

void gradient(HDC hdc, const RECT &rect, COLORREF top, COLORREF bottom)
{
	int rows = rect.bottom - rect.top;
	if (rows <= 1)
	{
		fill(hdc, rect, top);
		return;
	}
	for (int y = 0; y < rows; ++y)
	{
		int r = GetRValue(top) + (GetRValue(bottom) - GetRValue(top)) * y / (rows - 1);
		int g = GetGValue(top) + (GetGValue(bottom) - GetGValue(top)) * y / (rows - 1);
		int b = GetBValue(top) + (GetBValue(bottom) - GetBValue(top)) * y / (rows - 1);
		fill(hdc, { rect.left, rect.top + y, rect.right, rect.top + y + 1 }, RGB(r, g, b));
	}
}

COLORREF shade(COLORREF color, int delta)
{
	auto channel = [delta](int value) { return std::max(0, std::min(255, value + delta)); };
	return RGB(channel(GetRValue(color)), channel(GetGValue(color)), channel(GetBValue(color)));
}

void frame(HDC hdc, const RECT &rect, COLORREF color)
{
	fill(hdc, { rect.left, rect.top, rect.right, rect.top + 1 }, color);
	fill(hdc, { rect.left, rect.bottom - 1, rect.right, rect.bottom }, color);
	fill(hdc, { rect.left, rect.top, rect.left + 1, rect.bottom }, color);
	fill(hdc, { rect.right - 1, rect.top, rect.right, rect.bottom }, color);
}

void line(HDC hdc, int x0, int y0, int x1, int y1, COLORREF color)
{
	if (x0 == x1)
		fill(hdc, { x0, std::min(y0, y1), x0 + 1, std::max(y0, y1) }, color);
	else if (y0 == y1)
		fill(hdc, { std::min(x0, x1), y0, std::max(x0, x1), y0 + 1 }, color);
	else
	{
		HPEN pen = CreatePen(PS_SOLID, 1, color);
		HGDIOBJ old = SelectObject(hdc, pen);
		MoveToEx(hdc, x0, y0, nullptr);
		LineTo(hdc, x1, y1);
		SelectObject(hdc, old);
		DeleteObject(pen);
	}
}

void bevel(HDC hdc, const RECT &rect, bool raised)
{
	COLORREF topLeft = raised ? BevelLight : BevelDark;
	COLORREF bottomRight = raised ? BevelDark : BevelLight;
	fill(hdc, { rect.left, rect.top, rect.right, rect.top + 1 }, topLeft);
	fill(hdc, { rect.left, rect.top, rect.left + 1, rect.bottom }, topLeft);
	fill(hdc, { rect.left, rect.bottom - 1, rect.right, rect.bottom }, bottomRight);
	fill(hdc, { rect.right - 1, rect.top, rect.right, rect.bottom }, bottomRight);
}

void text(HDC hdc, const std::wstring &value, RECT rect, COLORREF color, UINT format, HFONT font)
{
	HGDIOBJ old = SelectObject(hdc, font ? font : g_ui);
	SetBkMode(hdc, TRANSPARENT);
	SetTextColor(hdc, color);
	DrawTextW(hdc, value.c_str(), (int)value.size(), &rect, (format & DT_HIDEPREFIX) ? format : format | DT_NOPREFIX);
	SelectObject(hdc, old);
}

int textWidth(HDC hdc, const std::wstring &value, HFONT font)
{
	HGDIOBJ old = SelectObject(hdc, font ? font : g_ui);
	SIZE size = {};
	GetTextExtentPoint32W(hdc, value.c_str(), (int)value.size(), &size);
	SelectObject(hdc, old);
	return size.cx;
}

void dottedUnderline(HDC hdc, int x0, int x1, int y, COLORREF color)
{
	for (int x = x0; x < x1; x += 2)
		SetPixel(hdc, x, y, color);
}

void picture(HDC hdc, int resource, const RECT &rect, BYTE alpha)
{
	Gdiplus::Bitmap *bitmap = loadPicture(resource);
	if (!bitmap)
		return;
	Gdiplus::Graphics graphics(hdc);
	graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
	graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
	Gdiplus::Rect target(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
	if (alpha == 255)
	{
		graphics.DrawImage(bitmap, target);
		return;
	}
	Gdiplus::ColorMatrix matrix = { { { 1, 0, 0, 0, 0 }, { 0, 1, 0, 0, 0 }, { 0, 0, 1, 0, 0 }, { 0, 0, 0, alpha / 255.0f, 0 }, { 0, 0, 0, 0, 1 } } };
	Gdiplus::ImageAttributes attributes;
	attributes.SetColorMatrix(&matrix);
	graphics.DrawImage(bitmap, target, 0, 0, (INT)bitmap->GetWidth(), (INT)bitmap->GetHeight(), Gdiplus::UnitPixel, &attributes);
}

SIZE pictureSize(int resource)
{
	Gdiplus::Bitmap *bitmap = loadPicture(resource);
	if (!bitmap)
		return { 0, 0 };
	return { (LONG)bitmap->GetWidth(), (LONG)bitmap->GetHeight() };
}

void glyph(HDC hdc, Glyph which, const RECT &rect, COLORREF color)
{
	Painter p(hdc, rect, color);
	switch (which)
	{
	case Glyph::Arrow:
		p.polygon({ 4, 2, 4, 14, 7, 11, 9, 15, 11, 14, 9, 10, 13, 10 });
		break;
	case Glyph::Transform:
		p.box(3, 3, 13, 13, false);
		p.box(2, 2, 5, 5, true);
		p.box(11, 2, 14, 5, true);
		p.box(2, 11, 5, 14, true);
		p.box(11, 11, 14, 14, true);
		break;
	case Glyph::Hand:
		p.polygon({ 4, 8, 4, 5, 6, 5, 6, 3, 8, 3, 8, 2, 10, 2, 10, 3, 12, 3, 12, 6, 13, 6, 13, 11, 11, 14, 6, 14 }, false);
		break;
	case Glyph::Zoom:
		p.ellipse(2, 2, 11, 11, false);
		p.line(10, 10, 14, 14);
		p.line(4, 6.5f, 9, 6.5f);
		p.line(6.5f, 4, 6.5f, 9);
		break;
	case Glyph::Eyedropper:
		p.line(3, 13, 9, 7);
		p.polygon({ 8, 5, 11, 2, 14, 5, 11, 8 });
		break;
	case Glyph::Play:
		p.polygon({ 5, 3, 13, 8, 5, 13 });
		break;
	case Glyph::Pause:
		p.box(4, 3, 7, 13, true);
		p.box(9, 3, 12, 13, true);
		break;
	case Glyph::First:
		p.box(3, 3, 5, 13, true);
		p.polygon({ 13, 3, 6, 8, 13, 13 });
		break;
	case Glyph::Last:
		p.box(11, 3, 13, 13, true);
		p.polygon({ 3, 3, 10, 8, 3, 13 });
		break;
	case Glyph::Previous:
		p.box(11, 3, 13, 13, true);
		p.polygon({ 10, 3, 3, 8, 10, 13 });
		break;
	case Glyph::Next:
		p.box(3, 3, 5, 13, true);
		p.polygon({ 6, 3, 13, 8, 6, 13 });
		break;
	case Glyph::Plus:
		p.box(7, 3, 9, 13, true);
		p.box(3, 7, 13, 9, true);
		break;
	case Glyph::Minus:
		p.box(3, 7, 13, 9, true);
		break;
	case Glyph::Trash:
		p.box(4, 5, 12, 14, false);
		p.line(3, 4, 13, 4);
		p.line(6, 2, 10, 2);
		p.line(6.5f, 7, 6.5f, 12);
		p.line(9.5f, 7, 9.5f, 12);
		break;
	case Glyph::Folder:
		p.polygon({ 2, 4, 6, 4, 7, 5, 14, 5, 14, 13, 2, 13 }, false);
		break;
	case Glyph::Eye:
		p.polygon({ 1, 8, 5, 4, 11, 4, 15, 8, 11, 12, 5, 12 }, false);
		p.ellipse(6, 6, 10, 10, true);
		break;
	case Glyph::Lock:
		p.box(4, 7, 12, 14, true);
		p.polygon({ 5.5f, 7, 5.5f, 4, 8, 2, 10.5f, 4, 10.5f, 7 }, false);
		break;
	case Glyph::Collapsed:
		p.polygon({ 6, 4, 11, 8, 6, 12 });
		break;
	case Glyph::Expanded:
		p.polygon({ 4, 6, 12, 6, 8, 11 });
		break;
	case Glyph::Close:
		p.line(4, 4, 12, 12);
		p.line(12, 4, 4, 12);
		break;
	case Glyph::Menu:
		p.box(3, 4, 13, 5, true);
		p.box(3, 7.5f, 13, 8.5f, true);
		p.box(3, 11, 13, 12, true);
		break;
	case Glyph::Search:
		p.ellipse(2, 2, 10, 10, false);
		p.line(9, 9, 14, 14);
		break;
	case Glyph::Timeline:
		p.polygon({ 8, 1, 15, 8, 8, 15, 1, 8 }, false);
		p.ellipse(6, 6, 10, 10, true);
		break;
	case Glyph::Bitmap:
		p.box(2, 3, 14, 13, false);
		p.polygon({ 3, 12, 7, 7, 10, 10, 11, 9, 13, 12 });
		break;
	case Glyph::Shape:
		p.polygon({ 2, 13, 8, 3, 14, 13 });
		break;
	case Glyph::Text:
		p.box(3, 3, 13, 5, true);
		p.box(7, 3, 9, 14, true);
		break;
	case Glyph::Font:
		p.polygon({ 2, 14, 7, 2, 9, 2, 14, 14, 12, 14, 8, 5, 4, 14 });
		p.box(5, 10, 11, 11.5f, true);
		break;
	case Glyph::Reference:
		p.polygon({ 8, 1, 15, 8, 8, 15, 1, 8 }, false);
		p.line(5, 11, 11, 5);
		p.polygon({ 8, 4, 12, 4, 12, 8 });
		break;
	case Glyph::Library:
		p.box(2, 2, 6, 14, false);
		p.box(7, 2, 10, 14, false);
		p.polygon({ 11, 3, 13, 2.5f, 15, 13.5f, 13, 14 }, false);
		break;
	case Glyph::AlignLeft:
		p.box(2, 1, 3, 15, true);
		p.box(4, 3, 13, 7, true);
		p.box(4, 9, 9, 13, true);
		break;
	case Glyph::AlignCenterH:
		p.box(7.5f, 1, 8.5f, 15, true);
		p.box(3, 3, 13, 7, true);
		p.box(5, 9, 11, 13, true);
		break;
	case Glyph::AlignRight:
		p.box(13, 1, 14, 15, true);
		p.box(3, 3, 12, 7, true);
		p.box(7, 9, 12, 13, true);
		break;
	case Glyph::AlignTop:
		p.box(1, 2, 15, 3, true);
		p.box(3, 4, 7, 13, true);
		p.box(9, 4, 13, 9, true);
		break;
	case Glyph::AlignCenterV:
		p.box(1, 7.5f, 15, 8.5f, true);
		p.box(3, 3, 7, 13, true);
		p.box(9, 5, 13, 11, true);
		break;
	case Glyph::AlignBottom:
		p.box(1, 13, 15, 14, true);
		p.box(3, 3, 7, 12, true);
		p.box(9, 7, 13, 12, true);
		break;
	case Glyph::DistributeH:
		p.box(2, 3, 5, 13, true);
		p.box(6.5f, 3, 9.5f, 13, true);
		p.box(11, 3, 14, 13, true);
		break;
	case Glyph::DistributeV:
		p.box(3, 2, 13, 5, true);
		p.box(3, 6.5f, 13, 9.5f, true);
		p.box(3, 11, 13, 14, true);
		break;
	case Glyph::MatchWidth:
		p.box(2, 3, 14, 7, false);
		p.box(2, 9, 14, 13, true);
		break;
	case Glyph::MatchHeight:
		p.box(3, 2, 7, 14, false);
		p.box(9, 2, 13, 14, true);
		break;
	case Glyph::Loop:
		p.polygon({ 3, 6, 3, 4, 12, 4, 12, 2, 15, 5, 12, 8, 12, 6 });
		p.polygon({ 13, 10, 13, 12, 4, 12, 4, 14, 1, 11, 4, 8, 4, 10 });
		break;
	case Glyph::Layer:
		p.polygon({ 8, 3, 15, 7, 8, 11, 1, 7 }, false);
		p.line(1, 10, 8, 14);
		p.line(8, 14, 15, 10);
		break;
	case Glyph::Flag:
		p.line(4, 2, 4, 15);
		p.polygon({ 4, 2, 13, 5, 4, 8 });
		break;
	case Glyph::Subselect:
		p.polygon({ 4, 2, 4, 14, 7, 11, 9, 15, 11, 14, 9, 10, 13, 10 }, false);
		break;
	case Glyph::Lasso:
		p.ellipse(2, 2, 15, 10, false);
		p.line(5, 9, 4, 12);
		p.line(4, 12, 6, 15);
		break;
	case Glyph::Pen:
		p.polygon({ 8, 1, 13, 8, 10, 14, 6, 14, 3, 8 }, false);
		p.line(8, 1, 8, 8);
		p.box(5, 14, 11, 15.5f, true);
		break;
	case Glyph::Pencil:
		p.polygon({ 11, 2, 14, 5, 6, 13, 2, 14, 3, 10 }, false);
		p.line(9, 4, 12, 7);
		break;
	case Glyph::Line:
		p.line(2, 14, 14, 2);
		break;
	case Glyph::Rectangle:
		p.box(2, 4, 14, 12, false);
		break;
	case Glyph::Oval:
		p.ellipse(2, 3, 14, 13, false);
		break;
	case Glyph::Brush:
		p.line(14, 2, 8, 8);
		p.polygon({ 7, 8, 9, 10, 6, 14, 2, 14, 3, 11 });
		break;
	case Glyph::Bucket:
		p.polygon({ 7, 2, 13, 8, 8, 13, 2, 7 }, false);
		p.line(2, 7, 13, 7);
		p.polygon({ 13, 9, 15, 13, 13, 14, 12, 13 });
		break;
	case Glyph::Eraser:
		p.polygon({ 10, 2, 15, 7, 8, 14, 3, 14, 1, 11 }, false);
		p.line(6, 6, 11, 11);
		break;
	case Glyph::Swap:
		p.line(4, 12, 4, 5);
		p.line(4, 4, 11, 4);
		p.polygon({ 2, 7, 4, 4, 6, 7 });
		p.polygon({ 10, 2, 13, 4, 10, 6 });
		break;
	default:
		break;
	}
}

Buffer::Buffer(HDC target, const RECT &rect) : m_target(target), m_rect(rect)
{
	m_dc = CreateCompatibleDC(target);
	m_bitmap = CreateCompatibleBitmap(target, std::max(1, (int)(rect.right - rect.left)), std::max(1, (int)(rect.bottom - rect.top)));
	m_previous = SelectObject(m_dc, m_bitmap);
	SetWindowOrgEx(m_dc, rect.left, rect.top, nullptr);
}

Buffer::~Buffer()
{
	SetWindowOrgEx(m_dc, 0, 0, nullptr);
	BitBlt(m_target, m_rect.left, m_rect.top, m_rect.right - m_rect.left, m_rect.bottom - m_rect.top, m_dc, 0, 0, SRCCOPY);
	SelectObject(m_dc, m_previous);
	DeleteObject(m_bitmap);
	DeleteDC(m_dc);
}

}
