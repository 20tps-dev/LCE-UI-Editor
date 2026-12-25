// The part of GDI+ the editor uses, drawn by a software rasteriser in web/shim/src/gdiplus.cpp.
#pragma once

#include <objbase.h>

#include <memory>
#include <string>
#include <vector>

struct Surface;

#define PixelFormat32bppARGB 0x26200A
#define PixelFormat32bppPARGB 0xE200B

namespace Gdiplus
{

typedef DWORD ARGB;
enum Status { Ok = 0, GenericError = 1, InvalidParameter = 2 };
enum FillMode { FillModeAlternate, FillModeWinding };
enum SmoothingMode { SmoothingModeDefault = 0, SmoothingModeNone = 3, SmoothingModeAntiAlias = 4 };
enum InterpolationMode { InterpolationModeDefault = 0, InterpolationModeNearestNeighbor = 5, InterpolationModeHighQualityBilinear = 6, InterpolationModeHighQualityBicubic = 7 };
enum PixelOffsetMode { PixelOffsetModeDefault = 0, PixelOffsetModeHighQuality = 2, PixelOffsetModeNone = 3, PixelOffsetModeHalf = 4 };
enum TextRenderingHint { TextRenderingHintSystemDefault = 0, TextRenderingHintAntiAliasGridFit = 3, TextRenderingHintAntiAlias = 4 };
enum WrapMode { WrapModeTile = 0, WrapModeTileFlipXY = 3, WrapModeClamp = 4 };
enum MatrixOrder { MatrixOrderPrepend, MatrixOrderAppend };
enum CombineMode { CombineModeReplace, CombineModeIntersect };
enum Unit { UnitPixel = 2 };
enum FontStyle { FontStyleRegular = 0, FontStyleBold = 1 };
enum StringAlignment { StringAlignmentNear, StringAlignmentCenter, StringAlignmentFar };
enum StringFormatFlags { StringFormatFlagsMeasureTrailingSpaces = 0x800, StringFormatFlagsNoWrap = 0x1000, StringFormatFlagsLineLimit = 0x2000, StringFormatFlagsNoClip = 0x4000 };
enum LineJoin { LineJoinMiter = 0, LineJoinBevel = 1, LineJoinRound = 2 };
enum LineCap { LineCapFlat = 0, LineCapSquare = 1, LineCapRound = 2 };
enum ImageLockMode { ImageLockModeRead = 1, ImageLockModeWrite = 2 };
typedef INT PixelFormat;
typedef unsigned int GraphicsState;

struct GdiplusStartupInput {};
Status GdiplusStartup(ULONG_PTR *token, const GdiplusStartupInput *input, void *output);
void GdiplusShutdown(ULONG_PTR token);

struct PointF { REAL X, Y; PointF() : X(0), Y(0) {} PointF(REAL x, REAL y) : X(x), Y(y) {} };
struct RectF { REAL X, Y, Width, Height; RectF() : X(0), Y(0), Width(0), Height(0) {} RectF(REAL x, REAL y, REAL w, REAL h) : X(x), Y(y), Width(w), Height(h) {} };
struct Rect { INT X, Y, Width, Height; Rect() : X(0), Y(0), Width(0), Height(0) {} Rect(INT x, INT y, INT w, INT h) : X(x), Y(y), Width(w), Height(h) {} };
struct BitmapData { UINT Width, Height; INT Stride; PixelFormat Format; void *Scan0; UINT_PTR Reserved; };
struct ColorMatrix { REAL m[5][5]; };

class Color
{
public:
	Color() : m_value(0xff000000) {}
	Color(ARGB value) : m_value(value) {}
	Color(BYTE r, BYTE g, BYTE b) : Color(255, r, g, b) {}
	Color(BYTE a, BYTE r, BYTE g, BYTE b) : m_value(((ARGB)a << 24) | ((ARGB)r << 16) | ((ARGB)g << 8) | b) {}
	ARGB GetValue() const { return m_value; }
	BYTE GetA() const { return (BYTE)(m_value >> 24); }

private:
	ARGB m_value;
};

class Matrix
{
public:
	Matrix() : e{ 1, 0, 0, 1, 0, 0 } {}
	Matrix(REAL a, REAL b, REAL c, REAL d, REAL x, REAL y) : e{ a, b, c, d, x, y } {}
	void Multiply(const Matrix *other, MatrixOrder order = MatrixOrderPrepend);
	void Translate(REAL x, REAL y) { Matrix m(1, 0, 0, 1, x, y); Multiply(&m); }
	void Scale(REAL x, REAL y) { Matrix m(x, 0, 0, y, 0, 0); Multiply(&m); }
	void TransformPoints(PointF *points, INT count = 1) const;
	bool inverse(Matrix &out) const;

	REAL e[6];
};

class GraphicsPath
{
public:
	explicit GraphicsPath(FillMode mode = FillModeAlternate) : fill(mode) {}
	void Reset() { figures.clear(); m_open = false; }
	void StartFigure() { m_open = false; }
	void CloseFigure();
	void AddPolygon(const PointF *points, INT count);
	void AddLine(REAL x0, REAL y0, REAL x1, REAL y1);
	void AddBezier(REAL x0, REAL y0, REAL x1, REAL y1, REAL x2, REAL y2, REAL x3, REAL y3);
	void AddEllipse(REAL x, REAL y, REAL w, REAL h);
	void AddRectangle(const RectF &rect);

	struct Figure { std::vector<PointF> points; bool closed; };
	std::vector<Figure> figures;
	FillMode fill;

private:
	void append(PointF point);
	bool m_open = false;
};

class Image
{
public:
	virtual ~Image() {}
	UINT GetWidth() const { return m_width; }
	UINT GetHeight() const { return m_height; }
	Status GetLastStatus() const { return m_status; }

	const DWORD *pixels() const { return m_pixels; } // premultiplied BGRA
	Surface *surface() const { return m_surface.get(); }

protected:
	UINT m_width = 0, m_height = 0;
	Status m_status = Ok;
	const DWORD *m_pixels = nullptr;
	std::shared_ptr<Surface> m_surface;
};

class Bitmap : public Image
{
public:
	Bitmap(INT width, INT height, PixelFormat format);
	Bitmap(INT width, INT height, INT stride, PixelFormat format, BYTE *scan0);
	static Bitmap *FromStream(IStream *stream);
	Status LockBits(const Rect *rect, UINT flags, PixelFormat format, BitmapData *data);
	Status UnlockBits(BitmapData *data);

private:
	std::vector<DWORD> m_locked;
};

class ImageAttributes
{
public:
	void SetColorMatrix(const ColorMatrix *matrix) { colors = *matrix; hasColors = true; }
	void SetWrapMode(WrapMode mode) { wrap = mode; }

	ColorMatrix colors;
	bool hasColors = false;
	WrapMode wrap = WrapModeClamp;
};

class Brush
{
public:
	virtual ~Brush() {}
};

class SolidBrush : public Brush
{
public:
	explicit SolidBrush(const Color &value) : color(value) {}
	Color color;
};

class LinearGradientBrush : public Brush
{
public:
	LinearGradientBrush(const PointF &from, const PointF &to, const Color &first, const Color &second) : a(from), b(to), start(first), end(second) {}
	PointF a, b;
	Color start, end;
};

class TextureBrush : public Brush
{
public:
	TextureBrush(Image *source, const RectF &, const ImageAttributes *use) : image(source), attributes(*use) {}
	void SetTransform(const Matrix *matrix) { transform = *matrix; }
	void GetTransform(Matrix *matrix) const { *matrix = transform; }
	void MultiplyTransform(const Matrix *matrix, MatrixOrder order = MatrixOrderPrepend) { transform.Multiply(matrix, order); }

	Image *image;
	ImageAttributes attributes;
	Matrix transform;
};

class Pen
{
public:
	Pen(const Color &value, REAL size = 1.0f) : color(value), width(size) {}
	void SetLineJoin(LineJoin value) { join = value; }
	void SetStartCap(LineCap value) { cap = value; }
	void SetEndCap(LineCap value) { cap = value; }

	Color color;
	REAL width;
	LineJoin join = LineJoinMiter;
	LineCap cap = LineCapFlat;
};

class FontCollection;

class FontFamily
{
public:
	FontFamily() {}
	explicit FontFamily(const WCHAR *family) : name(family) {}
	std::wstring name;
};

class PrivateFontCollection
{
public:
	Status AddMemoryFont(const void *data, INT size);
	INT GetFamilyCount() const { return (INT)m_names.size(); }
	Status GetFamilies(INT count, FontFamily *families, INT *found) const;

private:
	std::vector<std::wstring> m_names;
};

class Font
{
public:
	Font(const FontFamily *family, REAL em, INT kind, Unit) : name(family->name), size(em), style(kind) {}
	Font(const WCHAR *family, REAL em, INT kind, Unit) : name(family), size(em), style(kind) {}
	std::wstring name;
	REAL size;
	INT style;
};

class StringFormat
{
public:
	StringFormat() {}
	explicit StringFormat(const StringFormat *other) { *this = *other; }
	static const StringFormat *GenericTypographic();
	void SetAlignment(StringAlignment value) { alignment = value; }
	void SetFormatFlags(INT value) { flags = value; }

	StringAlignment alignment = StringAlignmentNear;
	INT flags = 0;
	bool typographic = false;
};

class Graphics
{
public:
	explicit Graphics(HDC hdc);
	explicit Graphics(Image *image);
	~Graphics();

	GraphicsState Save();
	void Restore(GraphicsState state);
	void SetTransform(const Matrix *matrix) { m_state.world = *matrix; }
	void ResetTransform() { m_state.world = Matrix(); }
	void SetClip(const Rect &rect, CombineMode mode = CombineModeReplace);
	void SetClip(const RectF &rect, CombineMode mode = CombineModeReplace);
	void SetClip(const GraphicsPath *path, CombineMode mode = CombineModeReplace);
	void SetSmoothingMode(SmoothingMode mode) { m_state.smoothing = mode; }
	SmoothingMode GetSmoothingMode() const { return m_state.smoothing; }
	void SetInterpolationMode(InterpolationMode mode) { m_state.interpolation = mode; }
	void SetPixelOffsetMode(PixelOffsetMode mode) { m_state.offset = mode; }
	void SetTextRenderingHint(TextRenderingHint hint) { m_state.text = hint; }
	TextRenderingHint GetTextRenderingHint() const { return m_state.text; }

	void Clear(const Color &color);
	void FillPath(const Brush *brush, const GraphicsPath *path);
	void DrawPath(const Pen *pen, const GraphicsPath *path);
	void FillRectangle(const Brush *brush, REAL x, REAL y, REAL width, REAL height);
	void DrawRectangle(const Pen *pen, REAL x, REAL y, REAL width, REAL height);
	void DrawLine(const Pen *pen, REAL x0, REAL y0, REAL x1, REAL y1);
	void DrawImage(Image *image, const Rect &target);
	void DrawImage(Image *image, const Rect &target, INT x, INT y, INT width, INT height, Unit unit, const ImageAttributes *attributes = nullptr);
	void DrawImage(Image *image, const RectF &target, REAL x, REAL y, REAL width, REAL height, Unit unit, const ImageAttributes *attributes = nullptr);
	void DrawImage(Image *image, const PointF *corners, INT count, REAL x, REAL y, REAL width, REAL height, Unit unit, const ImageAttributes *attributes = nullptr);
	void DrawString(const WCHAR *text, INT length, const Font *font, const RectF &layout, const StringFormat *format, const Brush *brush);
	void DrawString(const WCHAR *text, INT length, const Font *font, const PointF &origin, const Brush *brush);

private:
	struct ClipMask { RECT bounds; std::vector<BYTE> inside; };
	struct State
	{
		Matrix world;
		RECT clip;
		std::shared_ptr<ClipMask> mask;
		SmoothingMode smoothing = SmoothingModeNone;
		InterpolationMode interpolation = InterpolationModeDefault;
		PixelOffsetMode offset = PixelOffsetModeDefault;
		TextRenderingHint text = TextRenderingHintSystemDefault;
	};

	Matrix device() const;
	void setClipRect(float x0, float y0, float x1, float y1, CombineMode mode);
	void fill(const Brush *brush, const std::vector<std::vector<PointF>> &contours, bool winding, bool smooth);
	void image(Image *image, const Matrix &toDevice, const RectF &source, const ImageAttributes *attributes);
	void blend(int y, int x0, int x1, const DWORD *source, const BYTE *coverage);
	void glyphs(const std::wstring &line, const Font *font, float x, float baseline, float width, float ascent, float descent, const Brush *brush, const RectF *clip);

	Surface *m_surface;
	POINT m_origin;
	RECT m_base;
	std::vector<RECT> m_region;
	State m_state;
	std::vector<State> m_saved;
};

}
