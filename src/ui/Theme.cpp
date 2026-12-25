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
