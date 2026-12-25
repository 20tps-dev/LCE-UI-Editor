// Shared by the files that implement the Win32 layer. Nothing here is visible to the editor.
#pragma once

#include <commctrl.h>
#include <windows.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct Surface
{
	int width = 0, height = 0;
	bool alpha = false; // premultiplied when true, otherwise the top byte is ignored
	std::vector<DWORD> pixels; // 0xAARRGGBB
	Surface(int w, int h) : width(w), height(h), pixels((size_t)w * h, 0xff000000) {}
	DWORD *row(int y) { return pixels.data() + (size_t)y * width; }
};

typedef std::vector<RECT> Region; // rectangles that do not overlap

inline bool emptyRect(const RECT &r) { return r.right <= r.left || r.bottom <= r.top; }
RECT intersection(const RECT &a, const RECT &b);
RECT bounding(const RECT &a, const RECT &b);
void regionIntersect(Region &region, const RECT &rect);
void regionSubtract(Region &region, const RECT &rect);
void regionAdd(Region &region, const RECT &rect);

struct GdiObject
{
	enum Kind { PenKind, BrushKind, FontKind, BitmapKind } kind;
	bool stock = false;
	explicit GdiObject(Kind k) : kind(k) {}
	virtual ~GdiObject() {}
};

struct PenObject : GdiObject
{
	COLORREF color;
	int width, style;
	bool geometric;
	PenObject(COLORREF c, int w, int s, bool g) : GdiObject(PenKind), color(c), width(w), style(s), geometric(g) {}
};

struct BrushObject : GdiObject
{
	COLORREF color;
	bool none;
	BrushObject(COLORREF c, bool n) : GdiObject(BrushKind), color(c), none(n) {}
};

struct Glyph
{
	int x = 0, width = 0;
	std::vector<BYTE> coverage; // three bytes per pixel, red green blue
};

struct FontObject : GdiObject
{
	std::wstring face;
	int size, weight;
	int height = 0, ascent = 0, average = 0;
	std::string css;
	std::map<wchar_t, int> widths;
	std::map<std::pair<wchar_t, int>, Glyph> glyphs;
	FontObject(const std::wstring &f, int s, int w);
	int advance(wchar_t c);
	const Glyph &glyph(wchar_t c, bool light);
};

struct BitmapObject : GdiObject
{
	Surface surface;
	BitmapObject(int w, int h) : GdiObject(BitmapKind), surface(w, h) {}
};

struct DcState
{
	POINT window = { 0, 0 }, viewport = { 0, 0 }, position = { 0, 0 };
	PenObject *pen;
	BrushObject *brush;
	FontObject *font;
	BitmapObject *bitmap = nullptr;
	COLORREF textColor = 0, backColor = 0xffffff;
	int backMode = OPAQUE;
	Region clip;
	DcState();
};

struct DcObject
{
	Surface *surface = nullptr;
	POINT origin = { 0, 0 };
	DcState state;
	std::vector<DcState> saved;
	int dx() const { return origin.x + state.viewport.x - state.window.x; }
	int dy() const { return origin.y + state.viewport.y - state.window.y; }
};

inline DcObject *toDc(HDC hdc) { return reinterpret_cast<DcObject *>(hdc); }
inline HDC toHandle(DcObject *dc) { return reinterpret_cast<HDC>(dc); }
inline DWORD toPixel(COLORREF c) { return 0xff000000 | (GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c); }

struct Resource { int id; const BYTE *data; DWORD size; };
const Resource *findResource(int id);

// Scan conversion shared by GDI and GDI+. Coverage is 0..255 per pixel from x0 to x1.
struct FPoint { float x, y; };
typedef std::function<void(int y, int x0, int x1, const BYTE *coverage)> SpanSink;
void scanPolygons(const std::vector<std::vector<FPoint>> &contours, bool winding, bool smooth, const RECT &clip, const SpanSink &sink);
void strokePolyline(const std::vector<FPoint> &points, bool closed, float width, bool roundCaps, bool roundJoins, std::vector<std::vector<FPoint>> &out);

void fillPixels(DcObject *dc, const RECT &rect, DWORD pixel); // logical coordinates
void drawText(HDC hdc, int x, int y, const wchar_t *text, int count);
int textWidth(FontObject *font, const wchar_t *text, int count);
int dpiScale(int pixels);
FontObject *guiFont();

// Icons are premultiplied pictures, kept in every size the icon file has.
struct IconObject { std::vector<std::shared_ptr<Surface>> sizes; };
HICON makeIcon(const BYTE *data, size_t size);
void purgeDeletedObjects();
