// GDI: device contexts, pens, brushes, fonts, lines, shapes and text.
#include "shim.h"

#include "metrics.h"

#include <emscripten.h>

#include <algorithm>

EM_JS_DEPS(lce_gdi, "$UTF32ToString,$UTF8ToString");

// Height and advances for sizes missing from the table. Results are in 1/64 pixel.
EM_JS(int, js_measure, (const char *css, const wchar_t *text, int length, int what), {
	const c = (globalThis.lceMeasure ||= new OffscreenCanvas(8, 8).getContext('2d'));
	c.font = UTF8ToString(css);
	const m = c.measureText(UTF32ToString(text, length * 4));
	return Math.round(64 * (what == 0 ? m.width : what == 1 ? m.fontBoundingBoxAscent : m.fontBoundingBoxDescent));
});

// Text on an opaque canvas gets the same subpixel smoothing as ordinary page text.
EM_JS(void, js_glyph, (const char *css, int code, int pad, int width, int height, int baseline, int light, unsigned char *out), {
	let g = globalThis.lceGlyph;
	if (!g || g.canvas.width < width || g.canvas.height < height)
		g = globalThis.lceGlyph = new OffscreenCanvas(Math.max(width, 128), Math.max(height, 128)).getContext('2d', { alpha: false, willReadFrequently: true });
	g.fillStyle = light ? '#000' : '#fff';
	g.fillRect(0, 0, width, height);
	g.fillStyle = light ? '#fff' : '#000';
	g.font = UTF8ToString(css);
	g.textBaseline = 'alphabetic';
	g.fillText(String.fromCodePoint(code), pad, baseline);
	const p = g.getImageData(0, 0, width, height).data;
	const flip = light ? 0 : 255;
	for (let i = 0, o = out; i < p.length; i += 4) {
		HEAPU8[o++] = p[i] ^ flip;
		HEAPU8[o++] = p[i + 1] ^ flip;
		HEAPU8[o++] = p[i + 2] ^ flip;
	}
});

namespace
{

std::vector<GdiObject *> g_deleted;

struct Stock
{
	PenObject whitePen{ 0xffffff, 1, PS_SOLID, false }, blackPen{ 0, 1, PS_SOLID, false }, nullPen{ 0, 1, PS_NULL, false };
	BrushObject white{ 0xffffff, false }, black{ 0, false }, none{ 0, true };
	Stock() { whitePen.stock = blackPen.stock = nullPen.stock = white.stock = black.stock = none.stock = true; }
};

Stock &stock()
{
	static Stock objects;
	return objects;
}

void span(DcObject *dc, int y, int x0, int x1, DWORD pixel)
{
	for (const RECT &r : dc->state.clip)
	{
		if (y < r.top || y >= r.bottom)
			continue;
		int a = std::max<int>(x0, r.left), b = std::min<int>(x1, r.right);
		if (a < b)
			std::fill(dc->surface->row(y) + a, dc->surface->row(y) + b, pixel);
	}
}

RECT clipBounds(const DcObject *dc)
{
	RECT all = { 0, 0, 0, 0 };
	for (const RECT &r : dc->state.clip)
		all = bounding(all, r);
	return all;
}

void fillContours(DcObject *dc, const std::vector<std::vector<FPoint>> &contours, bool winding, DWORD pixel)
{
	scanPolygons(contours, winding, false, clipBounds(dc), [&](int y, int x0, int x1, const BYTE *coverage) {
		for (int x = x0; x < x1;)
		{
			if (!coverage[x - x0])
			{
				++x;
				continue;
			}
			int start = x;
			while (x < x1 && coverage[x - x0])
				++x;
			span(dc, y, start, x, pixel);
		}
	});
}

// Device coordinates. Like GDI, leaves out the last point.
void thinLine(DcObject *dc, int x0, int y0, int x1, int y1, int style, DWORD pixel, int &phase)
{
	int dx = abs(x1 - x0), dy = abs(y1 - y0);
	int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
	if (style == PS_SOLID && dy == 0)
	{
		span(dc, y0, sx > 0 ? x0 : x1 + 1, sx > 0 ? x1 : x0 + 1, pixel);
		return;
	}
	int count = std::max(dx, dy);
	if (count > 100000)
		return;
	int error = count / 2 - (sx < 0 && dx >= dy ? 1 - (count & 1) : 0);
	for (int i = 0; i < count; ++i, ++phase)
	{
		bool on = style == PS_SOLID || (style == PS_DOT ? phase % 6 < 3 : phase % 24 < 18);
		if (on)
			span(dc, y0, x0, x0 + 1, pixel);
		if (dx >= dy)
		{
			x0 += sx;
			error -= dy;
			if (error < 0)
			{
				error += dx;
				y0 += sy;
			}
		}
		else
		{
			y0 += sy;
			error -= dx;
			if (error < 0)
			{
				error += dy;
				x0 += sx;
			}
		}
	}
}

void strokePoints(DcObject *dc, const std::vector<POINT> &points, bool closed)
{
	const PenObject *pen = dc->state.pen;
	if (pen->style == PS_NULL || points.empty())
		return;
	DWORD pixel = toPixel(pen->color);
	if (pen->width <= 1)
	{
		int phase = 0;
		for (size_t i = 0; i + 1 < points.size() + (closed ? 1 : 0); ++i)
		{
			const POINT &a = points[i], &b = points[(i + 1) % points.size()];
			thinLine(dc, a.x, a.y, b.x, b.y, pen->style, pixel, phase);
		}
		return;
	}
	std::vector<FPoint> line;
	for (const POINT &p : points)
		line.push_back({ p.x + 0.5f, p.y + 0.5f });
	std::vector<std::vector<FPoint>> outline;
	strokePolyline(line, closed, (float)pen->width, true, true, outline);
	fillContours(dc, outline, true, pixel);
}

std::vector<POINT> toDevice(const DcObject *dc, const POINT *points, int count)
{
	std::vector<POINT> out(points, points + std::max(count, 0));
	for (POINT &p : out)
	{
		p.x += dc->dx();
		p.y += dc->dy();
	}
	return out;
}

}

DcState::DcState() : pen(&stock().blackPen), brush(&stock().white), font(guiFont())
{
}

void purgeDeletedObjects()
{
	for (GdiObject *object : g_deleted)
		delete object;
	g_deleted.clear();
}

// Fonts

FontObject::FontObject(const std::wstring &f, int s, int w) : GdiObject(FontKind), face(f), size(std::max(1, s)), weight(w)
{
	std::string family(f.begin(), f.end());
	if (family == "Segoe UI Light")
		weight = 300;
	bool mono = family == "Consolas" || family == "Courier New";
	char text[256];
	snprintf(text, sizeof(text), "%d %dpx %s", weight, size, mono ? "Consolas, 'DejaVu Sans Mono', Menlo, monospace"
		: family == "Segoe UI Light" ? "'Segoe UI Light', 'Segoe UI', 'Open Sans', 'Noto Sans', 'Helvetica Neue', Arial, sans-serif"
		: "'Segoe UI', 'Open Sans', 'Noto Sans', 'Helvetica Neue', Arial, sans-serif");
	css = text;
	for (const FontMetrics &m : kFontMetrics)
	{
		if (m.size != size || m.weight != w || f != m.face)
			continue;
		height = m.height;
		ascent = m.ascent;
		average = m.average;
		for (int i = 0; i < 224; ++i)
			widths[(wchar_t)(32 + i)] = m.widths[i];
		return;
	}
	ascent = (js_measure(css.c_str(), L"x", 1, 1) + 32) / 64;
	height = ascent + (js_measure(css.c_str(), L"x", 1, 2) + 32) / 64;
	average = advance(L'x');
}

int FontObject::advance(wchar_t c)
{
	if (c < 32)
		return 0;
	auto it = widths.find(c);
	if (it != widths.end())
		return it->second;
	return widths[c] = (js_measure(css.c_str(), &c, 1, 0) + 32) / 64;
}

const Glyph &FontObject::glyph(wchar_t c, bool light)
{
	Glyph &g = glyphs[{ c, light ? 1 : 0 }];
	if (g.width == 0)
	{
		int pad = 2 + size / 8;
		g.x = -pad;
		g.width = advance(c) + pad * 2 + size / 4;
		g.coverage.resize((size_t)g.width * height * 3);
		if (c > 32 && c != 0xa0)
			js_glyph(css.c_str(), (int)c, pad, g.width, height, ascent, light, g.coverage.data());
	}
	return g;
}

FontObject *guiFont()
{
	static FontObject *font = nullptr;
	if (!font)
	{
		font = new FontObject(L"Segoe UI", dpiScale(12), 400);
		font->stock = true;
	}
	return font;
}

int textWidth(FontObject *font, const wchar_t *text, int count)
{
	int width = 0;
	for (int i = 0; i < count; ++i)
		width += font->advance(text[i]);
	return width;
}

void drawText(HDC hdc, int x, int y, const wchar_t *text, int count)
{
	DcObject *dc = toDc(hdc);
	FontObject *font = dc->state.font;
	if (!dc->surface)
		return;
	if (dc->state.backMode == OPAQUE)
		fillPixels(dc, { x, y, x + textWidth(font, text, count), y + font->height }, toPixel(dc->state.backColor));
	x += dc->dx();
	y += dc->dy();
	COLORREF color = dc->state.textColor;
	int red = GetRValue(color), green = GetGValue(color), blue = GetBValue(color);
	bool light = red * 3 + green * 6 + blue > 1275;
	RECT bounds = clipBounds(dc);
	for (int i = 0; i < count; ++i)
	{
		wchar_t c = text[i];
		int advance = font->advance(c);
		if (c > 32 && x + advance + font->size > bounds.left && x - font->size < bounds.right)
		{
			const Glyph &g = font->glyph(c, light);
			RECT box = { x + g.x, y, x + g.x + g.width, y + font->height };
			for (const RECT &r : dc->state.clip)
			{
				RECT part = intersection(box, r);
				for (int py = part.top; py < part.bottom; ++py)
				{
					DWORD *row = dc->surface->row(py);
					const BYTE *mask = &g.coverage[((size_t)(py - box.top) * g.width + (part.left - box.left)) * 3];
					for (int px = part.left; px < part.right; ++px, mask += 3)
					{
						if (!(mask[0] | mask[1] | mask[2]))
							continue;
						DWORD d = row[px];
						int dr = (d >> 16) & 255, dg = (d >> 8) & 255, db = d & 255;
						dr += ((red - dr) * mask[0] + (red > dr ? 127 : -127)) / 255;
						dg += ((green - dg) * mask[1] + (green > dg ? 127 : -127)) / 255;
						db += ((blue - db) * mask[2] + (blue > db ? 127 : -127)) / 255;
						row[px] = 0xff000000 | (dr << 16) | (dg << 8) | db;
					}
				}
			}
		}
		x += advance;
	}
}

// Objects and device contexts

HPEN CreatePen(int style, int width, COLORREF color)
{
	return reinterpret_cast<HPEN>(static_cast<GdiObject *>(new PenObject(color, width, width > 1 && style != PS_NULL ? PS_SOLID : style, false)));
}

HPEN ExtCreatePen(DWORD style, DWORD width, const LOGBRUSH *brush, DWORD, const DWORD *)
{
	return reinterpret_cast<HPEN>(static_cast<GdiObject *>(new PenObject(brush->lbColor, width, style & 0xf, (style & PS_GEOMETRIC) != 0)));
}

HBRUSH CreateSolidBrush(COLORREF color)
{
	return reinterpret_cast<HBRUSH>(static_cast<GdiObject *>(new BrushObject(color, false)));
}

HFONT CreateFontW(int height, int, int, int, int weight, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, LPCWSTR face)
{
	return reinterpret_cast<HFONT>(static_cast<GdiObject *>(new FontObject(face, abs(height), weight ? weight : FW_NORMAL)));
}

HBITMAP CreateCompatibleBitmap(HDC, int width, int height)
{
	return reinterpret_cast<HBITMAP>(static_cast<GdiObject *>(new BitmapObject(std::max(1, width), std::max(1, height))));
}

HGDIOBJ GetStockObject(int index)
{
	Stock &s = stock();
	GdiObject *object = index == WHITE_BRUSH ? static_cast<GdiObject *>(&s.white) : index == BLACK_BRUSH ? &s.black : index == NULL_BRUSH ? &s.none
		: index == WHITE_PEN ? static_cast<GdiObject *>(&s.whitePen) : index == BLACK_PEN ? &s.blackPen : index == NULL_PEN ? &s.nullPen : static_cast<GdiObject *>(guiFont());
	return object;
}

BOOL DeleteObject(HGDIOBJ handle)
{
	GdiObject *object = static_cast<GdiObject *>(handle);
	if (!object || object->stock)
		return object != nullptr;
	// It may still be selected somewhere, so it is freed once drawing has finished.
	if (std::find(g_deleted.begin(), g_deleted.end(), object) == g_deleted.end())
		g_deleted.push_back(object);
	return TRUE;
}

HGDIOBJ SelectObject(HDC hdc, HGDIOBJ handle)
{
	DcObject *dc = toDc(hdc);
	GdiObject *object = static_cast<GdiObject *>(handle);
	if (!dc || !object)
		return nullptr;
	GdiObject *previous = nullptr;
	switch (object->kind)
	{
	case GdiObject::PenKind:
		previous = dc->state.pen;
		dc->state.pen = static_cast<PenObject *>(object);
		break;
	case GdiObject::BrushKind:
		previous = dc->state.brush;
		dc->state.brush = static_cast<BrushObject *>(object);
		break;
	case GdiObject::FontKind:
		previous = dc->state.font;
		dc->state.font = static_cast<FontObject *>(object);
		break;
	case GdiObject::BitmapKind:
	{
		static BitmapObject empty(1, 1);
		empty.stock = true;
		previous = dc->state.bitmap ? dc->state.bitmap : &empty;
		BitmapObject *bitmap = static_cast<BitmapObject *>(object);
		dc->state.bitmap = bitmap;
		dc->surface = &bitmap->surface;
		dc->state.clip.assign(1, RECT{ 0, 0, bitmap->surface.width, bitmap->surface.height });
		break;
	}
	}
	return previous;
}

HDC CreateCompatibleDC(HDC)
{
	return toHandle(new DcObject());
}

BOOL DeleteDC(HDC hdc)
{
	delete toDc(hdc);
	return TRUE;
}

int SaveDC(HDC hdc)
{
	DcObject *dc = toDc(hdc);
	dc->saved.push_back(dc->state);
	return (int)dc->saved.size();
}

BOOL RestoreDC(HDC hdc, int saved)
{
	DcObject *dc = toDc(hdc);
	int level = saved < 0 ? (int)dc->saved.size() + saved : saved - 1;
	if (level < 0 || level >= (int)dc->saved.size())
		return FALSE;
	dc->state = dc->saved[level];
	dc->saved.resize(level);
	return TRUE;
}

COLORREF SetBkColor(HDC hdc, COLORREF color) { return std::exchange(toDc(hdc)->state.backColor, color); }
int SetBkMode(HDC hdc, int mode) { return std::exchange(toDc(hdc)->state.backMode, mode); }
COLORREF SetTextColor(HDC hdc, COLORREF color) { return std::exchange(toDc(hdc)->state.textColor, color); }
int GetDeviceCaps(HDC, int) { return dpiScale(96); }

BOOL SetWindowOrgEx(HDC hdc, int x, int y, POINT *previous)
{
	POINT old = std::exchange(toDc(hdc)->state.window, POINT{ x, y });
	if (previous)
		*previous = old;
	return TRUE;
}

BOOL SetViewportOrgEx(HDC hdc, int x, int y, POINT *previous)
{
	POINT old = std::exchange(toDc(hdc)->state.viewport, POINT{ x, y });
	if (previous)
		*previous = old;
	return TRUE;
}

int IntersectClipRect(HDC hdc, int left, int top, int right, int bottom)
{
	DcObject *dc = toDc(hdc);
	int dx = dc->dx(), dy = dc->dy();
	regionIntersect(dc->state.clip, { left + dx, top + dy, right + dx, bottom + dy });
	return dc->state.clip.empty() ? NULLREGION : SIMPLEREGION;
}

// Shapes

void fillPixels(DcObject *dc, const RECT &rect, DWORD pixel)
{
	RECT r = { rect.left + dc->dx(), rect.top + dc->dy(), rect.right + dc->dx(), rect.bottom + dc->dy() };
	for (const RECT &clip : dc->state.clip)
	{
		RECT part = intersection(r, clip);
		for (int y = part.top; y < part.bottom && part.left < part.right; ++y)
			std::fill(dc->surface->row(y) + part.left, dc->surface->row(y) + part.right, pixel);
	}
}

int FillRect(HDC hdc, const RECT *rect, HBRUSH brush)
{
	const BrushObject *b = static_cast<const BrushObject *>(reinterpret_cast<GdiObject *>(brush));
	if (!b->none)
		fillPixels(toDc(hdc), *rect, toPixel(b->color));
	return 1;
}

int FrameRect(HDC hdc, const RECT *rect, HBRUSH brush)
{
	RECT r = *rect;
	const RECT sides[4] = { { r.left, r.top, r.right, r.top + 1 }, { r.left, r.bottom - 1, r.right, r.bottom }, { r.left, r.top, r.left + 1, r.bottom }, { r.right - 1, r.top, r.right, r.bottom } };
	for (const RECT &side : sides)
		FillRect(hdc, &side, brush);
	return 1;
}

BOOL Rectangle(HDC hdc, int left, int top, int right, int bottom)
{
	DcObject *dc = toDc(hdc);
	if (left > right)
		std::swap(left, right);
	if (top > bottom)
		std::swap(top, bottom);
	if (!dc->state.brush->none)
		fillPixels(dc, { left, top, right - 1, bottom - 1 }, toPixel(dc->state.brush->color));
	POINT corners[4] = { { left, top }, { right - 1, top }, { right - 1, bottom - 1 }, { left, bottom - 1 } };
	strokePoints(dc, toDevice(dc, corners, 4), true);
	return TRUE;
}

BOOL Ellipse(HDC hdc, int left, int top, int right, int bottom)
{
	DcObject *dc = toDc(hdc);
	const PenObject *pen = dc->state.pen;
	bool fill = !dc->state.brush->none;
	DWORD inside = toPixel(dc->state.brush->color);
	int x0 = left + dc->dx(), y0 = top + dc->dy(), x1 = right - 1 + dc->dx(), y1 = bottom - 1 + dc->dy();
	if (pen->style == PS_NULL)
	{
		--x1;
		--y1;
	}
	if (x1 < x0 || y1 < y0)
		return TRUE;
	if (pen->width > 1 && pen->style != PS_NULL)
	{
		std::vector<FPoint> ring;
		float cx = (x0 + x1 + 1) * 0.5f, cy = (y0 + y1 + 1) * 0.5f, rx = (x1 - x0) * 0.5f, ry = (y1 - y0) * 0.5f;
		int steps = std::max(24, (int)(rx + ry) * 2);
		for (int i = 0; i < steps; ++i)
			ring.push_back({ cx + cosf(6.2831853f * i / steps) * rx, cy + sinf(6.2831853f * i / steps) * ry });
		if (fill)
			fillContours(dc, { ring }, true, inside);
		std::vector<std::vector<FPoint>> outline;
		strokePolyline(ring, true, (float)pen->width, true, true, outline);
		fillContours(dc, outline, true, toPixel(pen->color));
		return TRUE;
	}

	// Outline extents per row, from the integer ellipse between the box corners.
	int rows = y1 - y0 + 1;
	std::vector<std::pair<int, int>> outer(rows, { x1 + 1, x0 - 1 }), inner(rows, { x0 - 1, x1 + 1 });
	auto plot = [&](int xl, int xr, int y) {
		if (y < y0 || y > y1)
			return;
		std::pair<int, int> &o = outer[y - y0], &i = inner[y - y0];
		o.first = std::min(o.first, xl);
		o.second = std::max(o.second, xr);
		i.first = std::max(i.first, xl);
		i.second = std::min(i.second, xr);
	};
	{
		long a = x1 - x0, b = y1 - y0, b1 = b & 1;
		double dx = 4.0 * (1.0 - a) * b * b, dy = 4.0 * (b1 + 1.0) * a * a, error = dx + dy + (double)b1 * a * a;
		int xl = x0, xr = x1, yb = y0 + (b + 1) / 2, yt = yb - b1;
		double a8 = 8.0 * a * a, b8 = 8.0 * b * b;
		do
		{
			plot(xl, xr, yb);
			plot(xl, xr, yt);
			double e2 = 2 * error;
			if (e2 <= dy)
			{
				++yb;
				--yt;
				error += dy += a8;
			}
			if (e2 >= dx || 2 * error > dy)
			{
				++xl;
				--xr;
				error += dx += b8;
			}
		} while (xl <= xr);
		while (yb - yt <= b)
		{
			plot(xl - 1, xr + 1, yb++);
			plot(xl - 1, xr + 1, yt--);
		}
	}
	DWORD edge = pen->style == PS_NULL ? inside : toPixel(pen->color);
	bool outline = pen->style != PS_NULL;
	for (int i = 0; i < rows; ++i)
	{
		if (outer[i].second < outer[i].first)
			continue;
		if (fill)
			span(dc, y0 + i, outer[i].first, outer[i].second + 1, inside);
		if (!outline)
			continue;
		if (i == 0 || i == rows - 1 || inner[i].first >= inner[i].second)
		{
			span(dc, y0 + i, outer[i].first, outer[i].second + 1, edge);
			continue;
		}
		span(dc, y0 + i, outer[i].first, inner[i].first + 1, edge);
		span(dc, y0 + i, inner[i].second, outer[i].second + 1, edge);
	}
	return TRUE;
}

BOOL Polygon(HDC hdc, const POINT *points, int count)
{
	DcObject *dc = toDc(hdc);
	std::vector<POINT> device = toDevice(dc, points, count);
	if (!dc->state.brush->none)
	{
		std::vector<FPoint> contour;
		for (const POINT &p : device)
			contour.push_back({ p.x + 0.5f, p.y + 0.5f });
		fillContours(dc, { contour }, false, toPixel(dc->state.brush->color));
	}
	strokePoints(dc, device, true);
	return TRUE;
}

BOOL Polyline(HDC hdc, const POINT *points, int count)
{
	strokePoints(toDc(hdc), toDevice(toDc(hdc), points, count), false);
	return TRUE;
}

BOOL MoveToEx(HDC hdc, int x, int y, POINT *previous)
{
	POINT old = std::exchange(toDc(hdc)->state.position, POINT{ x, y });
	if (previous)
		*previous = old;
	return TRUE;
}

BOOL LineTo(HDC hdc, int x, int y)
{
	POINT line[2] = { toDc(hdc)->state.position, { x, y } };
	toDc(hdc)->state.position = line[1];
	return Polyline(hdc, line, 2);
}

COLORREF SetPixel(HDC hdc, int x, int y, COLORREF color)
{
	fillPixels(toDc(hdc), { x, y, x + 1, y + 1 }, toPixel(color));
	return color;
}

BOOL BitBlt(HDC to, int x, int y, int width, int height, HDC from, int fromX, int fromY, DWORD)
{
	DcObject *target = toDc(to), *source = toDc(from);
	x += target->dx();
	y += target->dy();
	int ox = fromX + source->dx() - x, oy = fromY + source->dy() - y;
	RECT area = intersection({ x, y, x + width, y + height }, { -ox, -oy, source->surface->width - ox, source->surface->height - oy });
	for (const RECT &clip : target->state.clip)
	{
		RECT part = intersection(area, clip);
		for (int row = part.top; row < part.bottom && part.left < part.right; ++row)
			memmove(target->surface->row(row) + part.left, source->surface->row(row + oy) + part.left + ox, (part.right - part.left) * 4);
	}
	return TRUE;
}

int SetDIBitsToDevice(HDC hdc, int x, int y, DWORD width, DWORD height, int fromX, int fromY, UINT, UINT lines, const void *bits, const BITMAPINFO *info, UINT)
{
	DcObject *dc = toDc(hdc);
	const DWORD *pixels = static_cast<const DWORD *>(bits);
	int stride = info->bmiHeader.biWidth;
	bool topDown = info->bmiHeader.biHeight < 0;
	int total = abs(info->bmiHeader.biHeight);
	x += dc->dx();
	y += dc->dy();
	for (const RECT &clip : dc->state.clip)
	{
		RECT part = intersection({ x, y, x + (LONG)width, y + (LONG)height }, clip);
		for (int row = part.top; row < part.bottom; ++row)
		{
			int line = topDown ? row - y + fromY : total - 1 - (row - y + fromY);
			if (line < 0 || line >= total)
				continue;
			for (int px = part.left; px < part.right; ++px)
				dc->surface->row(row)[px] = 0xff000000 | pixels[line * stride + px - x + fromX];
		}
	}
	return (int)lines;
}

// Text calls

BOOL ExtTextOutW(HDC hdc, int x, int y, UINT options, const RECT *rect, LPCWSTR text, UINT count, const INT *)
{
	DcObject *dc = toDc(hdc);
	if (rect && (options & ETO_OPAQUE))
		fillPixels(dc, *rect, toPixel(dc->state.backColor));
	if (text && count)
		drawText(hdc, x, y, text, (int)count);
	return TRUE;
}

BOOL GetTextExtentPoint32W(HDC hdc, LPCWSTR text, int count, SIZE *size)
{
	FontObject *font = toDc(hdc)->state.font;
	*size = { textWidth(font, text, count), font->height };
	return TRUE;
}

int DrawTextW(HDC hdc, LPCWSTR text, int count, RECT *rect, UINT format)
{
	DcObject *dc = toDc(hdc);
	FontObject *font = dc->state.font;
	std::wstring source = count < 0 ? std::wstring(text) : std::wstring(text, count);
	std::vector<bool> under;
	std::wstring content;
	bool mark = false;
	for (size_t i = 0; i < source.size(); ++i)
	{
		if (source[i] == L'&' && !(format & DT_NOPREFIX) && i + 1 < source.size())
		{
			if (source[i + 1] != L'&')
			{
				mark = true;
				continue;
			}
			++i;
		}
		if (source[i] == L'\r' && !(format & DT_SINGLELINE))
			continue;
		content += source[i];
		under.push_back(mark);
		mark = false;
	}
	const int width = rect->right - rect->left;
	const int tab = font->average * 8;

	struct Line { size_t from, to; };
	std::vector<Line> lines;
	if (format & DT_SINGLELINE)
	{
		lines.push_back({ 0, content.size() });
	}
	else
	{
		size_t start = 0;
		while (start <= content.size())
		{
			size_t end = content.find(L'\n', start);
			if (end == std::wstring::npos)
				end = content.size();
			size_t from = start;
			while (format & DT_WORDBREAK)
			{
				int used = 0;
				size_t at = from, space = std::wstring::npos;
				for (; at < end; ++at)
				{
					used += font->advance(content[at]);
					if (used > width && content[at] != L' ')
						break;
					if (content[at] == L' ')
						space = at;
				}
				if (at >= end)
					break;
				size_t cut = space != std::wstring::npos ? space : (format & DT_EDITCONTROL) ? std::max(at, from + 1) : std::min(content.find(L' ', at), end);
				if (cut >= end)
					break;
				lines.push_back({ from, cut });
				from = content[cut] == L' ' ? cut + 1 : cut;
			}
			lines.push_back({ from, end });
			start = end + 1;
			if (start == content.size() && end < content.size())
				break;
		}
	}
	auto measure = [&](size_t from, size_t to) {
		int x = 0;
		for (size_t i = from; i < to; ++i)
			x = content[i] == L'\t' && (format & DT_EXPANDTABS) ? (x / tab + 1) * tab : x + font->advance(content[i]);
		return x;
	};
	int height = (int)lines.size() * font->height;
	if (format & DT_CALCRECT)
	{
		int widest = 0;
		for (const Line &line : lines)
			widest = std::max(widest, measure(line.from, line.to));
		rect->right = rect->left + widest;
		rect->bottom = rect->top + height;
		return height;
	}

	Region clip = dc->state.clip;
	if (!(format & DT_NOCLIP))
		IntersectClipRect(hdc, rect->left, rect->top, rect->right, rect->bottom);
	int y = rect->top;
	if (format & DT_SINGLELINE)
	{
		if (format & DT_VCENTER)
			y = rect->top + (rect->bottom - rect->top - font->height) / 2;
		else if (format & DT_BOTTOM)
			y = rect->bottom - font->height;
	}
	for (const Line &line : lines)
	{
		std::wstring part = content.substr(line.from, line.to - line.from);
		int used = measure(line.from, line.to);
		if ((format & DT_END_ELLIPSIS) && used > width)
		{
			int dots = font->advance(L'.') * 3;
			while (!part.empty() && textWidth(font, part.c_str(), (int)part.size()) + dots > width)
				part.pop_back();
			part += L"...";
			used = textWidth(font, part.c_str(), (int)part.size());
		}
		int x = (format & DT_CENTER) ? (rect->left + rect->right - used) / 2 : (format & DT_RIGHT) ? rect->right - used : rect->left;
		if ((format & DT_EXPANDTABS) && part.find(L'\t') != std::wstring::npos)
		{
			for (size_t i = 0; i < part.size();)
			{
				size_t stop = std::min(part.find(L'\t', i), part.size());
				drawText(hdc, x + measure(line.from, line.from + i), y, part.c_str() + i, (int)(stop - i));
				i = stop + 1;
			}
		}
		else
		{
			drawText(hdc, x, y, part.c_str(), (int)part.size());
		}
		if (!(format & DT_HIDEPREFIX))
		{
			for (size_t i = 0; i < part.size() && line.from + i < under.size(); ++i)
			{
				if (!under[line.from + i])
					continue;
				int at = x + measure(line.from, line.from + i);
				fillPixels(dc, { at, y + font->ascent + 1, at + font->advance(part[i]), y + font->ascent + 2 }, toPixel(dc->state.textColor));
			}
		}
		y += font->height;
	}
	dc->state.clip = clip;
	return format & DT_SINGLELINE ? y - rect->top : height;
}

BOOL DrawIconEx(HDC hdc, int x, int y, HICON handle, int width, int height, UINT, HBRUSH, UINT)
{
	DcObject *dc = toDc(hdc);
	IconObject *icon = reinterpret_cast<IconObject *>(handle);
	if (!icon || icon->sizes.empty())
		return FALSE;
	Surface *best = icon->sizes[0].get();
	for (const std::shared_ptr<Surface> &s : icon->sizes)
	{
		if (best->width < width ? s->width > best->width : s->width >= width && s->width < best->width)
			best = s.get();
	}
	if (!width)
		width = best->width;
	if (!height)
		height = best->height;
	x += dc->dx();
	y += dc->dy();
	float sx = (float)best->width / width, sy = (float)best->height / height;
	for (const RECT &clip : dc->state.clip)
	{
		RECT part = intersection({ x, y, x + width, y + height }, clip);
		for (int py = part.top; py < part.bottom; ++py)
		{
			for (int px = part.left; px < part.right; ++px)
			{
				// Average of the source pixels this one covers.
				float u0 = (px - x) * sx, u1 = u0 + sx, v0 = (py - y) * sy, v1 = v0 + sy, sum[4] = {}, total = 0;
				for (int v = (int)v0; v < std::min((int)ceilf(v1 - 1e-4f), best->height); ++v)
				{
					for (int u = (int)u0; u < std::min((int)ceilf(u1 - 1e-4f), best->width); ++u)
					{
						float weight = (std::min(u1, u + 1.0f) - std::max(u0, (float)u)) * (std::min(v1, v + 1.0f) - std::max(v0, (float)v));
						DWORD s = best->row(v)[u];
						for (int k = 0; k < 4; ++k)
							sum[k] += ((s >> (k * 8)) & 255) * weight;
						total += weight;
					}
				}
				if (total <= 0)
					continue;
				DWORD &d = dc->surface->row(py)[px];
				float keep = 1.0f - sum[3] / total / 255.0f;
				DWORD out = 0xff000000;
				for (int k = 0; k < 3; ++k)
					out |= (DWORD)std::min(255.0f, sum[k] / total + ((d >> (k * 8)) & 255) * keep + 0.5f) << (k * 8);
				d = out;
			}
		}
	}
	return TRUE;
}

BOOL DestroyIcon(HICON icon)
{
	delete reinterpret_cast<IconObject *>(icon);
	return TRUE;
}

// Rectangles

BOOL PtInRect(const RECT *r, POINT p) { return p.x >= r->left && p.x < r->right && p.y >= r->top && p.y < r->bottom; }
BOOL EqualRect(const RECT *a, const RECT *b) { return a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom; }

BOOL OffsetRect(RECT *r, int dx, int dy)
{
	*r = { r->left + dx, r->top + dy, r->right + dx, r->bottom + dy };
	return TRUE;
}

BOOL InflateRect(RECT *r, int dx, int dy)
{
	*r = { r->left - dx, r->top - dy, r->right + dx, r->bottom + dy };
	return TRUE;
}

BOOL IntersectRect(RECT *out, const RECT *a, const RECT *b)
{
	*out = intersection(*a, *b);
	if (!emptyRect(*out))
		return TRUE;
	*out = { 0, 0, 0, 0 };
	return FALSE;
}
