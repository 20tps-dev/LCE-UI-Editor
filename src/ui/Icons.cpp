#include "Theme.h"

#include <objbase.h>
#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace theme
{

namespace
{

const DWORD kLine = 0x3a3a3a, kWhite = 0xffffff;

// The box an icon is made of when it stands for an object on the stage.
const DWORD kObjectTop = 0xd9e8fa, kObjectBottom = 0x7fa9da, kObjectLine = 0x35567f;

DWORD fromInk(COLORREF color)
{
	return (GetRValue(color) << 16) | (GetGValue(color) << 8) | GetBValue(color);
}

DWORD lighter(DWORD color, int amount)
{
	DWORD out = 0;
	for (int shift = 0; shift < 24; shift += 8)
		out |= (DWORD)std::max(0, std::min(255, (int)((color >> shift) & 255) + amount)) << shift;
	return out;
}

// Draws on a 16 x 16 grid that is centred in the rectangle. Coordinates are at pixel corners.
class Icon
{
public:
	Icon(HDC hdc, const RECT &rect, bool dim) : m_graphics(hdc), m_dim(dim)
	{
		int size = std::max(1, (int)std::min(rect.right - rect.left, rect.bottom - rect.top));
		m_unit = size / 16.0f;
		m_x = (float)(rect.left + (rect.right - rect.left - size) / 2);
		m_y = (float)(rect.top + (rect.bottom - rect.top - size) / 2);
		m_graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
		m_graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
	}

	// Outlines are written like SVG paths, with absolute M, L, C and Z commands.
	void fill(const char *path, DWORD top, DWORD bottom, int alpha = 255)
	{
		Gdiplus::GraphicsPath out(Gdiplus::FillModeWinding);
		parse(path, out);
		fill(out, top, bottom, alpha);
	}

	void stroke(const char *path, DWORD color, float width = 1, bool scaled = false, int alpha = 255)
	{
		Gdiplus::GraphicsPath out(Gdiplus::FillModeWinding);
		parse(path, out);
		stroke(out, color, width, scaled, alpha);
	}

	void shape(const char *path, DWORD top, DWORD bottom, DWORD line)
	{
		fill(path, top, bottom);
		stroke(path, line);
	}

	void ellipse(float x0, float y0, float x1, float y1, DWORD top, DWORD bottom)
	{
		Gdiplus::GraphicsPath out(Gdiplus::FillModeWinding);
		out.AddEllipse(x(x0), y(y0), x(x1) - x(x0), y(y1) - y(y0));
		m_top = y(y0);
		m_bottom = y(y1);
		fill(out, top, bottom, 255);
	}

	void ring(float x0, float y0, float x1, float y1, DWORD color, float width = 1, bool scaled = false)
	{
		Gdiplus::GraphicsPath out(Gdiplus::FillModeWinding);
		out.AddEllipse(x(x0), y(y0), x(x1) - x(x0), y(y1) - y(y0));
		stroke(out, color, width, scaled, 255);
	}

	// Boxes keep to whole pixels, so their edges are always sharp.
	void box(float x0, float y0, float x1, float y1, DWORD top, DWORD bottom, int alpha = 255)
	{
		float left = floorf(x(x0) + 0.5f), upper = floorf(y(y0) + 0.5f);
		rectangle(left, upper, std::max(left + 1, floorf(x(x1) + 0.5f)), std::max(upper + 1, floorf(y(y1) + 0.5f)), top, bottom, alpha);
	}

	void box(float x0, float y0, float x1, float y1, DWORD color) { box(x0, y0, x1, y1, color, color); }

	void framed(float x0, float y0, float x1, float y1, DWORD top, DWORD bottom, DWORD line)
	{
		float left = floorf(x(x0) + 0.5f), upper = floorf(y(y0) + 0.5f), right = floorf(x(x1) + 0.5f), lower = floorf(y(y1) + 0.5f);
		rectangle(left, upper, right, lower, line, line, 255);
		if (right - left > 2 && lower - upper > 2)
			rectangle(left + 1, upper + 1, right - 1, lower - 1, top, bottom, 255);
	}

	// Lines of whole pixels: at least one, thicker on dense displays.
	float weight(float width) const { return std::max(1.0f, floorf(width * std::max(1.0f, m_unit * 0.75f) + 0.25f)); }

private:
	float x(float value) const { return m_x + value * m_unit; }
	float y(float value) const { return m_y + value * m_unit; }

	Gdiplus::Color color(DWORD value, int alpha) const
	{
		int r = (value >> 16) & 255, g = (value >> 8) & 255, b = value & 255;
		if (m_dim)
		{
			r = g = b = (r * 77 + g * 151 + b * 28) >> 8;
			alpha = alpha * 2 / 5;
		}
		return Gdiplus::Color((BYTE)alpha, (BYTE)r, (BYTE)g, (BYTE)b);
	}

	void parse(const char *path, Gdiplus::GraphicsPath &out)
	{
		m_top = 1e9f;
		m_bottom = -1e9f;
		float px = 0, py = 0;
		char command = 'M';
		const char *p = path;
		auto point = [&](float &a, float &b) {
			char *end;
			a = x(strtof(p, &end));
			p = end;
			b = y(strtof(p, &end));
			p = end;
			m_top = std::min(m_top, b);
			m_bottom = std::max(m_bottom, b);
		};
		while (*p)
		{
			if (*p == ' ')
			{
				++p;
				continue;
			}
			if (*p >= 'A' && *p <= 'Z')
			{
				command = *p++;
				if (command == 'Z')
					out.CloseFigure();
				continue;
			}
			float a, b, c, d, e, f;
			point(a, b);
			if (command == 'M')
			{
				out.StartFigure();
				command = 'L';
			}
			else if (command == 'L')
			{
				out.AddLine(px, py, a, b);
			}
			else
			{
				point(c, d);
				point(e, f);
				out.AddBezier(px, py, a, b, c, d, e, f);
				a = e;
				b = f;
			}
			px = a;
			py = b;
		}
	}

	void fill(const Gdiplus::GraphicsPath &path, DWORD top, DWORD bottom, int alpha)
	{
		Gdiplus::LinearGradientBrush brush(Gdiplus::PointF(0, m_top - 1), Gdiplus::PointF(0, m_bottom + 1), color(top, alpha), color(bottom, alpha));
		m_graphics.FillPath(&brush, &path);
	}

	void stroke(const Gdiplus::GraphicsPath &path, DWORD value, float width, bool scaled, int alpha)
	{
		Gdiplus::Pen pen(color(value, alpha), scaled ? width * m_unit : width * std::max(1.0f, m_unit * 0.7f));
		pen.SetLineJoin(Gdiplus::LineJoinRound);
		pen.SetStartCap(Gdiplus::LineCapRound);
		pen.SetEndCap(Gdiplus::LineCapRound);
		m_graphics.DrawPath(&pen, &path);
	}

	void rectangle(float left, float top, float right, float bottom, DWORD first, DWORD second, int alpha)
	{
		Gdiplus::LinearGradientBrush brush(Gdiplus::PointF(0, top - 1), Gdiplus::PointF(0, bottom + 1), color(first, alpha), color(second, alpha));
		m_graphics.FillRectangle(&brush, left, top, right - left, bottom - top);
	}

	Gdiplus::Graphics m_graphics;
	bool m_dim;
	float m_unit;
	float m_x;
	float m_y;
	float m_top = 0;
	float m_bottom = 0;
};

const char *kArrow = "M4 1.4 L4 13 L6.7 10.5 L8.6 14.8 L10.7 13.9 L8.8 9.7 L12.4 9.5 Z";

// A film frame, for movie clips.
void film(Icon &icon, float x0, float y0, float x1, float y1)
{
	icon.framed(x0, y0, x1, y1, 0x5b93d6, 0x2a5a9c, 0x1d3f70);
	icon.box(x0 + 3, y0 + 2, x1 - 3, y1 - 2, 0xf4f9ff, 0xa9cdf5);
	for (float y = y0 + 2; y + 1 < y1 - 1; y += 3)
	{
		icon.box(x0 + 1, y, x0 + 2, y + 1, 0xe6f0fc);
		icon.box(x1 - 2, y, x1 - 1, y + 1, 0xe6f0fc);
	}
}

void object(Icon &icon, float x0, float y0, float x1, float y1)
{
	icon.framed(x0, y0, x1, y1, kObjectTop, kObjectBottom, kObjectLine);
}

}

void glyph(HDC hdc, Glyph which, const RECT &rect, COLORREF color)
{
	if (which == Glyph::None)
		return;
	const DWORD ink = fromInk(color), soft = lighter(ink, 70);
	bool plain = false; // drawn in the text colour alone
	switch (which)
	{
	case Glyph::Collapsed:
	case Glyph::Expanded:
	case Glyph::Close:
	case Glyph::Menu:
	case Glyph::Search:
	case Glyph::Flag:
		plain = true;
		break;
	default:
		break;
	}
	Icon p(hdc, rect, !plain && color == TextDim);
	switch (which)
	{
	// Tools

	case Glyph::Arrow:
		p.fill(kArrow, soft, ink);
		p.stroke(kArrow, ink);
		break;
	case Glyph::Subselect:
		p.shape(kArrow, kWhite, 0xd4d4d4, ink);
		break;
	case Glyph::Transform:
		p.framed(3, 3, 13, 13, 0xeaf2fc, 0xb4cdea, 0x5d7ba0);
		for (float x : { 2.0f, 7.0f, 12.0f })
		{
			for (float y : { 2.0f, 7.0f, 12.0f })
			{
				if (x != 7 || y != 7)
					p.box(x, y, x + 2, y + 2, ink);
			}
		}
		break;
	case Glyph::Lasso:
		p.stroke("M5.2 10.4 C2.6 9.6 1.4 8 1.6 6.2 C2 3.4 5.2 1.8 9 1.9 C12.6 2 15 3.8 14.7 6.3 C14.4 9 11 10.8 7.4 10.7", ink, 1.5f);
		p.stroke("M5.4 9.6 C3.4 8.8 2.5 7.6 2.7 6.3 C3 4.3 5.6 2.9 8.9 2.9", lighter(ink, 130), 0.6f);
		p.stroke("M5.6 11.6 C4 12.4 4.2 13.6 5.4 13.6 C6.8 13.7 6.6 15 5.2 15.2", ink, 1.2f);
		p.ellipse(4.2f, 9, 7.6f, 12, 0xe2b877, 0xa46f2c);
		p.ring(4.2f, 9, 7.6f, 12, 0x5b3c14);
		break;
	case Glyph::Pen:
		p.shape("M8 1 C9 4 12.4 6.4 12.4 9 L10.6 12.4 L5.4 12.4 L3.6 9 C3.6 6.4 7 4 8 1 Z", 0xfbfbfb, 0x9c9c9c, ink);
		p.stroke("M8 1.6 L8 7", ink);
		p.ellipse(6.9f, 6.8f, 9.1f, 9, ink, ink);
		p.shape("M5 12.6 L11 12.6 L11 15 L5 15 Z", 0x7db0ee, 0x2b62ab, 0x1d3f70);
		break;
	case Glyph::Text:
		p.fill("M2.6 2.4 L13.4 2.4 L13.7 6 L12.6 6 C12.3 4.5 11.8 4 10.4 4 L9.3 4 L9.3 12 C9.3 13 9.6 13.2 11 13.3 L11 14.2 L5 14.2 L5 13.3 C6.4 13.2 6.7 13 6.7 12 L6.7 4 L5.6 4 C4.2 4 3.7 4.5 3.4 6 L2.3 6 Z", soft, ink);
		break;
	case Glyph::Line:
		p.stroke("M2.6 13.4 L13.4 2.6", ink, 1.4f);
		break;
	case Glyph::Rectangle:
		p.framed(2, 4, 14, 13, kObjectTop, kObjectBottom, ink);
		break;
	case Glyph::Oval:
		p.ellipse(1.8f, 3, 14.2f, 13, kObjectTop, kObjectBottom);
		p.ring(1.8f, 3, 14.2f, 13, ink, 1.1f);
		break;
	case Glyph::Pencil:
		p.fill("M2 14 L3.1 10.4 L5.6 12.9 Z", 0xf5dcae, 0xe2ba7b);
		p.fill("M3.1 10.4 L10.6 2.9 L13.1 5.4 L5.6 12.9 Z", 0xffe27a, 0xe79d1a);
		p.stroke("M4.4 11.6 L11.8 4.2", 0xfff4c4, 0.8f);
		p.fill("M10.6 2.9 L11.9 1.6 C12.6 1 13.3 1.2 14 2 C14.8 2.8 15 3.5 14.4 4.1 L13.1 5.4 Z", 0xf4a6a6, 0xce5f66);
		p.fill("M2 14 L2.5 12.4 L3.6 13.5 Z", ink, ink);
		p.stroke("M2 14 L3.1 10.4 L11.9 1.6 C12.6 1 13.3 1.2 14 2 C14.8 2.8 15 3.5 14.4 4.1 L5.6 12.9 Z", 0x4d3a18, 0.9f);
		break;
	case Glyph::Brush:
		p.shape("M13.2 1.4 C14.2 1 15 1.8 14.6 2.8 L10 8.8 L7.8 6.6 Z", 0xe2a25c, 0x9a5a20, 0x5a3410);
		p.shape("M7.8 6.6 L10 8.8 L8.6 10.2 L6.4 8 Z", 0xf6f6f6, 0x9d9d9d, kLine);
		p.shape("M6.4 8 L8.6 10.2 C8.6 13 6 14.6 1.6 14.4 C3.4 13.4 2.8 12 3.6 10.2 C4.2 8.8 5.2 8.2 6.4 8 Z", 0x6d6d6d, 0x1d1d1d, 0x1d1d1d);
		break;
	case Glyph::Bucket:
		p.stroke("M4.6 6 C3.8 2.6 6 0.8 7.8 2.2 C8.8 3 9 4.4 8.8 6", 0x6a6a6a, 1.1f);
		p.shape("M7.4 2.8 L13 8.4 L7.6 13.8 C6.4 14.6 1.2 9.6 2 8.2 Z", 0xf7f7f7, 0x989898, kLine);
		p.fill("M7.4 3.6 L12.2 8.4 C9 8 5.6 7.4 3.4 7.6 Z", 0x7fb4f2, 0x2f6cbd);
		p.shape("M13.4 8.4 C14.2 10 15.4 11.4 15.2 12.8 C15 14.4 12.6 14.4 12.4 12.8 C12.3 11.4 13 10 13.4 8.4 Z", 0x7fb4f2, 0x2f6cbd, 0x1d3f70);
		break;
	case Glyph::Eyedropper:
		p.shape("M8.2 5.8 L10.2 7.8 L4.8 13.2 C4 14 3 14 2.4 14.6 L1.4 13.6 C2 13 2 12 2.8 11.2 Z", kWhite, 0xb8d4f4, kLine);
		p.fill("M3.3 11.4 L6.3 11.4 L4.7 12.9 C4 13.6 3.1 13.6 2.6 13.8 C2.6 13.1 2.6 12.1 3.3 11.4 Z", 0x5a97e0, 0x2f6cbd);
		p.shape("M7 4.6 L8 3.6 L12.4 8 L11.4 9 Z", 0x7a7a7a, 0x2a2a2a, 0x1d1d1d);
		p.shape("M9 4.6 L11.4 1.8 C12.6 0.6 13.6 1 14.3 1.7 C15 2.4 15.4 3.4 14.2 4.6 L11.4 7 Z", 0x8a8a8a, 0x262626, 0x1d1d1d);
		break;
	case Glyph::Eraser:
		p.shape("M9.6 2.4 L14.2 5.4 L14.2 8 L6.8 14.2 L2 11.2 L2 8.8 Z", 0xe08a8e, 0xb9525a, 0x5e2428);
		p.shape("M9.6 2.4 L14.2 5.4 L6.8 11.6 L2 8.8 Z", 0xffd9da, 0xf0a0a4, 0x5e2428);
		p.shape("M9.6 2.4 L14.2 5.4 L11.4 7.8 L6.6 4.9 Z", 0xffffff, 0xcfd8e4, 0x4a5566);
		break;
	case Glyph::Hand:
		p.shape("M5 14.6 C4.6 12.6 2.4 10.6 1.6 8.8 C1.2 7.6 2.6 7 3.4 8 L4.9 9.8 L4.3 4.2 C4.2 2.8 5.9 2.6 6.2 4 L7 7.4 L7 2.4 C7 1 8.9 1 9 2.4 L9.2 7.3 L10.3 3.2 C10.7 1.9 12.3 2.3 12.1 3.7 L11.4 8 L12.9 5.8 C13.6 4.8 15 5.4 14.5 6.7 C13.8 8.6 13.6 9.6 13 11.2 C12.6 12.4 12.2 13.2 12.1 14.6 Z", kWhite, 0xd6d6d6, ink);
		break;
	case Glyph::Zoom:
		p.stroke("M10.4 10.4 L14 14", 0x5a3410, 3.0f, true);
		p.stroke("M10.6 10.4 L13.8 13.6", 0xc98a48, 1.4f, true);
		p.ellipse(1.6f, 1.6f, 11.4f, 11.4f, 0xf4faff, 0xa6ccf2);
		p.ring(1.6f, 1.6f, 11.4f, 11.4f, ink, 1.4f);
		p.stroke("M4 6.5 L9 6.5", ink, 1.2f);
		p.stroke("M6.5 4 L6.5 9", ink, 1.2f);
		break;
	case Glyph::Swap:
		p.stroke("M4 11.4 C4 7 6.4 4.6 10.4 4.6", ink, 1.3f);
		p.fill("M1.8 10.4 L6.2 10.4 L4 14.2 Z", ink, ink);
		p.fill("M9.8 2.2 L13.8 4.6 L9.8 7 Z", ink, ink);
		break;

	// Playback

	case Glyph::Play:
		p.fill("M4.5 2.6 L13 8 L4.5 13.4 Z", soft, ink);
		break;
	case Glyph::Pause:
		p.box(4, 3, 7, 13, soft, ink);
		p.box(9, 3, 12, 13, soft, ink);
		break;
	case Glyph::First:
		p.box(3, 3, 5, 13, soft, ink);
		p.fill("M13 3 L5.6 8 L13 13 Z", soft, ink);
		break;
	case Glyph::Last:
		p.box(11, 3, 13, 13, soft, ink);
		p.fill("M3 3 L10.4 8 L3 13 Z", soft, ink);
		break;
	case Glyph::Previous:
		p.box(11, 3, 13, 13, soft, ink);
		p.fill("M9.8 3 L2.6 8 L9.8 13 Z", soft, ink);
		break;
	case Glyph::Next:
		p.box(3, 3, 5, 13, soft, ink);
		p.fill("M6.2 3 L13.4 8 L6.2 13 Z", soft, ink);
		break;
	case Glyph::Loop:
		p.stroke("M2.8 7.4 C2.8 5.4 4 4.4 6 4.4 L10.6 4.4", ink, 1.5f);
		p.fill("M10.2 1.6 L14.2 4.4 L10.2 7.2 Z", ink, ink);
		p.stroke("M13.2 8.6 C13.2 10.6 12 11.6 10 11.6 L5.4 11.6", ink, 1.5f);
		p.fill("M5.8 8.8 L1.8 11.6 L5.8 14.4 Z", ink, ink);
		break;

	// Actions

	case Glyph::Plus:
		p.shape("M6 2.5 L10 2.5 L10 6 L13.5 6 L13.5 10 L10 10 L10 13.5 L6 13.5 L6 10 L2.5 10 L2.5 6 L6 6 Z", 0x9fdc74, 0x3f9a26, 0x26640f);
		break;
	case Glyph::Minus:
		p.shape("M2.5 6 L13.5 6 L13.5 10 L2.5 10 Z", 0xf09a8c, 0xc23a28, 0x7a1c10);
		break;
	case Glyph::Trash:
		p.shape("M3.5 5 L12.5 5 L11.7 14.5 L4.3 14.5 Z", 0xf6f6f6, 0xa2a2a2, 0x4a4a4a);
		p.stroke("M6.2 7 L6.5 12.6", 0x7a7a7a);
		p.stroke("M8 7 L8 12.6", 0x7a7a7a);
		p.stroke("M9.8 7 L9.5 12.6", 0x7a7a7a);
		p.stroke("M6.2 2.8 C6.2 1.2 9.8 1.2 9.8 2.8", 0x4a4a4a);
		p.shape("M2.5 3 L13.5 3 L13.5 5 L2.5 5 Z", kWhite, 0xb4b4b4, 0x4a4a4a);
		break;
	case Glyph::Eye:
		p.shape("M0.8 8.2 C3.6 4 12.4 4 15.2 8.2 C12.4 12.2 3.6 12.2 0.8 8.2 Z", kWhite, 0xdfe6ee, ink);
		p.ellipse(5.2f, 5.2f, 10.8f, 10.8f, 0x8ec0f4, 0x2a66b4);
		p.ellipse(6.7f, 6.7f, 9.3f, 9.3f, 0x101010, 0x101010);
		p.ellipse(6.4f, 5.9f, 8, 7.5f, kWhite, kWhite);
		break;
	case Glyph::Lock:
		p.stroke("M5.2 8 L5.2 5 C5.2 1 10.8 1 10.8 5 L10.8 8", 0x5a5a5a, 2.0f, true);
		p.stroke("M5.2 8 L5.2 5 C5.2 1 10.8 1 10.8 5 L10.8 8", 0xd2d2d2, 0.8f, true);
		p.framed(3, 7, 13, 14, 0xffe28a, 0xdb9a1c, 0x74500c);
		p.box(7, 9, 9, 12, 0x5a3c06);
		break;

	// Library

	case Glyph::Folder:
		p.shape("M1.5 13.5 L1.5 3.5 L6 3.5 L7.5 5 L14.5 5 L14.5 13.5 Z", 0xf0c04c, 0xc98a1a, 0x7d5510);
		p.shape("M1.5 13.5 L1.5 6.5 L14.5 6.5 L14.5 13.5 Z", 0xfff0b4, 0xf0b93c, 0x7d5510);
		break;
	case Glyph::Library:
		p.framed(1, 3, 5, 14, 0xf0897c, 0xb53325, 0x661a10);
		p.box(2, 5, 4, 6, 0xffe3a0);
		p.framed(5, 2, 9, 14, 0x9ad072, 0x43862a, 0x274f16);
		p.box(6, 4, 8, 5, 0xffe3a0);
		p.shape("M9.8 3.6 L12.8 2.8 L15 13 L12 13.8 Z", 0x82b4f0, 0x2b62ab, 0x1d3f70);
		break;
	case Glyph::Timeline:
		film(p, 1, 3, 15, 13);
		p.fill("M6.6 5.4 L10.4 8 L6.6 10.6 Z", 0x3f78c0, 0x1d4784);
		break;
	case Glyph::Reference:
		film(p, 1, 2, 13, 11);
		p.shape("M6.2 15 C6 11.4 7.6 9.6 10.6 9.6 L10.6 7.4 L15 11 L10.6 14.4 L10.6 12.2 C8.6 12.2 7.2 13 6.2 15 Z", 0xb2e88a, 0x449a28, 0x26640f);
		break;
	case Glyph::Bitmap:
		p.framed(1, 2, 15, 14, kWhite, kWhite, 0x5a5a5a);
		p.box(3, 4, 13, 12, 0x6fb0f2, 0xd8ecff);
		p.ellipse(9.2f, 4.6f, 12, 7.4f, 0xfff2a0, 0xf6b820);
		p.fill("M3 12 L3 10 L6 6.8 L9 10 L10.6 8.6 L13 11 L13 12 Z", 0x7cc255, 0x2f7a1c);
		break;
	case Glyph::Shape:
		p.framed(1, 6, 10, 15, 0xa9d0fa, 0x3b78c4, 0x1d3f70);
		p.ellipse(6, 1.4f, 14.8f, 10.2f, 0xc2ef9c, 0x4c9f2c);
		p.ring(6, 1.4f, 14.8f, 10.2f, 0x26640f);
		break;
	case Glyph::Font:
		p.fill("M1 13.8 L1 13 C1.8 12.9 2 12.6 2.4 11.6 L6.2 1.8 L7.6 1.8 L11.4 11.6 C11.8 12.6 12 12.9 12.8 13 L12.8 13.8 L7.8 13.8 L7.8 13 C9 12.9 9.2 12.6 8.9 11.8 L8.2 9.8 L4.5 9.8 L3.8 11.8 C3.5 12.6 3.8 12.9 4.8 13 L4.8 13.8 Z M4.9 8.6 L7.8 8.6 L6.35 4.6 Z", 0x5c7ca8, 0x1c3558);
		p.fill("M12.4 1.6 L13.6 1.6 L13.6 3.4 L15.4 3.4 L15.4 4.6 L13.6 4.6 L13.6 6.4 L12.4 6.4 L12.4 4.6 L10.6 4.6 L10.6 3.4 L12.4 3.4 Z", 0x7cc255, 0x2f7a1c);
		break;
	case Glyph::Layer:
		p.shape("M2.5 1.5 L13.5 1.5 L13.5 10.5 L9.5 14.5 L2.5 14.5 Z", kWhite, 0xc4d8ee, 0x4f6785);
		p.shape("M13.5 10.5 L9.5 10.5 L9.5 14.5 Z", 0xf4f8fd, 0x93b2d6, 0x4f6785);
		break;
	case Glyph::Flag:
		p.box(3, 2, 4, 15, lighter(ink, 40), ink);
		p.fill("M4 2 L13.6 5.2 L4 8.6 Z", lighter(ink, 60), ink);
		break;

	case Glyph::Scene:
		p.framed(1, 7, 15, 14, 0xf4f4f4, 0xb9c3cf, 0x3a3a3a);
		p.shape("M1.5 6.5 L1.5 4.2 L14 1.4 L14.6 3.8 Z", 0x6a6a6a, 0x2a2a2a, 0x2a2a2a);
		p.fill("M4 3.8 L6 3.4 L5.4 5.4 L3.4 5.9 Z", kWhite, 0xe4e4e4);
		p.fill("M8 2.9 L10 2.4 L9.4 4.5 L7.4 5 Z", kWhite, 0xe4e4e4);
		p.fill("M12 2 L13.7 1.7 L13.4 3.6 L11.4 4.1 Z", kWhite, 0xe4e4e4);
		p.box(3, 9, 13, 10, 0x8fa3ba);
		p.box(3, 11, 10, 12, 0x8fa3ba);
		break;
	case Glyph::Archive:
		p.shape("M1.5 13.5 L1.5 3.5 L6 3.5 L7.5 5 L14.5 5 L14.5 13.5 Z", 0xffeeb0, 0xefb73a, 0x7d5510);
		for (float y : { 5.0f, 7.0f, 9.0f })
		{
			p.box(9, y, 10, y + 1, 0x5a5a5a);
			p.box(10, y + 1, 11, y + 2, 0x5a5a5a);
		}
		p.framed(8, 10, 12, 13, 0xf0f0f0, 0xa0a0a0, 0x4a4a4a);
		break;
	case Glyph::Help:
	case Glyph::Info:
		p.ellipse(1.2f, 1.2f, 14.8f, 14.8f, 0x8cc0f6, 0x2560ae);
		p.ring(1.2f, 1.2f, 14.8f, 14.8f, 0x1d3f70);
		if (which == Glyph::Info)
		{
			p.ellipse(6.8f, 3.4f, 9.2f, 5.8f, kWhite, kWhite);
			p.fill("M5.8 6.8 L9.2 6.8 L9.2 11.4 L10.2 11.4 L10.2 12.6 L5.8 12.6 L5.8 11.4 L6.9 11.4 L6.9 8 L5.8 8 Z", kWhite, kWhite);
		}
		else
		{
			p.stroke("M5.6 6 C5.6 3 10.6 3 10.5 6 C10.4 7.6 8 7.6 8 9.6", kWhite, 1.7f, true);
			p.ellipse(6.9f, 10.8f, 9.1f, 13, kWhite, kWhite);
		}
		break;

	// Arranging

	case Glyph::AlignLeft:
		p.box(1, 1, 2, 15, ink);
		object(p, 3, 3, 13, 7);
		object(p, 3, 9, 9, 13);
		break;
	case Glyph::AlignCenterH:
		p.box(7.5f, 1, 8.5f, 15, ink);
		object(p, 3, 3, 13, 7);
		object(p, 5, 9, 11, 13);
		break;
	case Glyph::AlignRight:
		p.box(14, 1, 15, 15, ink);
		object(p, 3, 3, 13, 7);
		object(p, 7, 9, 13, 13);
		break;
	case Glyph::AlignTop:
		p.box(1, 1, 15, 2, ink);
		object(p, 3, 3, 7, 13);
		object(p, 9, 3, 13, 9);
		break;
	case Glyph::AlignCenterV:
		p.box(1, 7.5f, 15, 8.5f, ink);
		object(p, 3, 3, 7, 13);
		object(p, 9, 5, 13, 11);
		break;
	case Glyph::AlignBottom:
		p.box(1, 14, 15, 15, ink);
		object(p, 3, 3, 7, 13);
		object(p, 9, 7, 13, 13);
		break;
	case Glyph::DistributeH:
		object(p, 1, 3, 5, 13);
		object(p, 6, 3, 10, 13);
		object(p, 11, 3, 15, 13);
		break;
	case Glyph::DistributeV:
		object(p, 3, 1, 13, 5);
		object(p, 3, 6, 13, 10);
		object(p, 3, 11, 13, 15);
		break;
	case Glyph::MatchWidth:
		p.framed(2, 2, 14, 7, kWhite, 0xd8d8d8, 0x6a6a6a);
		object(p, 2, 9, 14, 14);
		break;
	case Glyph::MatchHeight:
		p.framed(2, 2, 7, 14, kWhite, 0xd8d8d8, 0x6a6a6a);
		object(p, 9, 2, 14, 14);
		break;

	// Window parts

	case Glyph::Collapsed:
		p.fill("M6 4 L11 8 L6 12 Z", ink, ink);
		break;
	case Glyph::Expanded:
		p.fill("M4 6 L12 6 L8 11 Z", ink, ink);
		break;
	case Glyph::Close:
		p.stroke("M4.5 4.5 L11.5 11.5", ink, 1.2f);
		p.stroke("M11.5 4.5 L4.5 11.5", ink, 1.2f);
		break;
	case Glyph::Menu:
		p.fill("M1 7 L5.4 7 L3.2 9.8 Z", ink, ink);
		for (float y : { 4.0f, 7.0f, 10.0f })
			p.box(7, y, 15, y + 1, ink);
		break;
	case Glyph::Search:
		p.ring(2.4f, 2.4f, 10, 10, ink, 1.4f);
		p.stroke("M9.2 9.2 L13.4 13.4", ink, 2.0f);
		break;
	default:
		break;
	}
}

}
