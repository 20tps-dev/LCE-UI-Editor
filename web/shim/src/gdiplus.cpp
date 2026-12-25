// GDI+: paths, brushes, pictures and text.
#include "shim.h"

#include <gdiplus.h>
#include <shlwapi.h>

#include <stb_image.h>

#include <emscripten.h>

#include <algorithm>

EM_JS_DEPS(lce_gdiplus, "$UTF32ToString,$UTF8ToString");

EM_JS(double, js_text_measure, (const char *css, const wchar_t *text, int length, int what), {
	const c = (globalThis.lceMeasure ||= new OffscreenCanvas(8, 8).getContext('2d'));
	c.font = UTF8ToString(css);
	const m = c.measureText(UTF32ToString(text, length * 4));
	return what == 0 ? m.width : what == 1 ? m.fontBoundingBoxAscent : m.fontBoundingBoxDescent;
});

EM_JS(void, js_text_mask, (const char *css, const wchar_t *text, int length, double a, double b, double c, double d, double e, double f, int width, int height, unsigned char *out), {
	let g = globalThis.lceTextMask;
	if (!g || g.canvas.width < width || g.canvas.height < height)
		g = globalThis.lceTextMask = new OffscreenCanvas(Math.max(width, 256), Math.max(height, 64)).getContext('2d', { willReadFrequently: true });
	g.setTransform(1, 0, 0, 1, 0, 0);
	g.clearRect(0, 0, width, height);
	g.setTransform(a, b, c, d, e, f);
	g.fillStyle = '#000';
	g.font = UTF8ToString(css);
	g.fillText(UTF32ToString(text, length * 4), 0, 0);
	const p = g.getImageData(0, 0, width, height).data;
	for (let i = 0; i < width * height; ++i)
		HEAPU8[out + i] = p[i * 4 + 3];
});

EM_ASYNC_JS(int, js_load_font, (const char *family, const void *data, int size), {
	try {
		const face = new FontFace(UTF8ToString(family), HEAPU8.slice(data, data + size).buffer);
		await face.load();
		document.fonts.add(face);
		return 1;
	} catch (e) {
		console.warn('font', e);
		return 0;
	}
});

namespace
{

inline DWORD scalePixel(DWORD p, unsigned k)
{
	DWORD rb = (p & 0xff00ff) * k + 0x800080, ag = ((p >> 8) & 0xff00ff) * k + 0x800080;
	rb = ((rb + ((rb >> 8) & 0xff00ff)) >> 8) & 0xff00ff;
	ag = (ag + ((ag >> 8) & 0xff00ff)) & 0xff00ff00;
	return rb | ag;
}

DWORD premultiply(DWORD argb)
{
	return (argb & 0xff000000) | (scalePixel(argb, argb >> 24) & 0xffffff);
}

DWORD unpremultiply(DWORD p)
{
	unsigned a = p >> 24;
	if (a == 255 || a == 0)
		return a ? p : 0;
	DWORD out = a << 24;
	for (int shift = 0; shift < 24; shift += 8)
		out |= (DWORD)std::min<unsigned>(255u, (((p >> shift) & 255) * 255 + a / 2) / a) << shift;
	return out;
}

BYTE toByte(float value)
{
	return value <= 0 ? 0 : value >= 255 ? 255 : (BYTE)(value + 0.5f);
}

DWORD recolor(DWORD p, const Gdiplus::ColorMatrix &m)
{
	p = unpremultiply(p);
	float in[5] = { (float)((p >> 16) & 255), (float)((p >> 8) & 255), (float)(p & 255), (float)(p >> 24), 255.0f }, out[4];
	for (int column = 0; column < 4; ++column)
	{
		out[column] = 0;
		for (int row = 0; row < 5; ++row)
			out[column] += in[row] * m.m[row][column];
	}
	return premultiply(((DWORD)toByte(out[3]) << 24) | (toByte(out[0]) << 16) | (toByte(out[1]) << 8) | toByte(out[2]));
}

float kernel(float x, bool cubic)
{
	x = fabsf(x);
	if (!cubic)
		return x < 1.0f ? 1.0f - x : 0.0f;
	if (x < 1.0f)
		return (1.5f * x - 2.5f) * x * x + 1.0f;
	return x < 2.0f ? ((-0.5f * x + 2.5f) * x - 4.0f) * x + 2.0f : 0.0f;
}

struct Weights { int first; std::vector<float> values; };

// Filter weights for one source coordinate, widened when the picture is being reduced.
Weights weightsAt(float center, float step, int low, int high, bool cubic)
{
	float scale = std::max(1.0f, step), radius = (cubic ? 2.0f : 1.0f) * scale;
	int first = (int)floorf(center - radius), last = (int)ceilf(center + radius);
	Weights out;
	out.first = std::max(low, std::min(high - 1, first));
	int end = std::max(low, std::min(high - 1, last));
	out.values.assign(end - out.first + 1, 0.0f);
	float total = 0;
	for (int i = first; i <= last; ++i)
	{
		float w = kernel((i + 0.5f - center) / scale, cubic);
		total += w;
		out.values[std::max(low, std::min(high - 1, i)) - out.first] += w;
	}
	for (float &w : out.values)
		w /= total;
	return out;
}

std::string cssFont(const std::wstring &family, float size, int style)
{
	std::string name(family.begin(), family.end());
	char text[256];
	snprintf(text, sizeof(text), "%d %gpx '%s', Arial, sans-serif", style & Gdiplus::FontStyleBold ? 700 : 400, size, name.c_str());
	return text;
}

struct MemoryStream : IStream
{
	std::vector<BYTE> bytes;
	ULONG count = 1;
	ULONG AddRef() override { return ++count; }
	ULONG Release() override
	{
		ULONG left = --count;
		if (!left)
			delete this;
		return left;
	}
	const BYTE *data() const override { return bytes.data(); }
	UINT size() const override { return (UINT)bytes.size(); }
};

std::shared_ptr<Surface> decodePicture(const BYTE *data, size_t size)
{
	int width, height, channels;
	BYTE *rgba = stbi_load_from_memory(data, (int)size, &width, &height, &channels, 4);
	if (!rgba)
		return nullptr;
	std::shared_ptr<Surface> out(new Surface(width, height));
	out->alpha = true;
	for (size_t i = 0; i < out->pixels.size(); ++i)
		out->pixels[i] = premultiply(((DWORD)rgba[i * 4 + 3] << 24) | (rgba[i * 4] << 16) | (rgba[i * 4 + 1] << 8) | rgba[i * 4 + 2]);
	stbi_image_free(rgba);
	return out;
}

}

IStream *SHCreateMemStream(const BYTE *data, UINT size)
{
	MemoryStream *stream = new MemoryStream();
	stream->bytes.assign(data, data + size);
	return stream;
}

HICON makeIcon(const BYTE *data, size_t size)
{
	IconObject *icon = new IconObject();
	auto word = [&](size_t at) { return at + 1 < size ? data[at] | (data[at + 1] << 8) : 0; };
	auto dword = [&](size_t at) { return (DWORD)word(at) | ((DWORD)word(at + 2) << 16); };
	int count = size > 6 && word(0) == 0 && word(2) == 1 ? word(4) : 0;
	for (int i = 0; i < count; ++i)
	{
		size_t entry = 6 + i * 16;
		DWORD length = dword(entry + 8), offset = dword(entry + 12);
		if (offset + length > size || length < 40)
			continue;
		if (data[offset] == 0x89)
		{
			if (std::shared_ptr<Surface> picture = decodePicture(data + offset, length))
				icon->sizes.push_back(picture);
			continue;
		}
		int width = (int)dword(offset + 4), height = (int)dword(offset + 8) / 2;
		if (word(offset + 14) != 32 || width <= 0 || height <= 0 || 40 + (size_t)width * height * 4 > length)
			continue;
		std::shared_ptr<Surface> picture(new Surface(width, height));
		picture->alpha = true;
		for (int y = 0; y < height; ++y)
		{
			for (int x = 0; x < width; ++x)
				picture->row(y)[x] = premultiply(dword(offset + 40 + ((size_t)(height - 1 - y) * width + x) * 4));
		}
		icon->sizes.push_back(picture);
	}
	if (count == 0)
	{
		if (std::shared_ptr<Surface> picture = decodePicture(data, size))
			icon->sizes.push_back(picture);
	}
	return reinterpret_cast<HICON>(icon);
}

namespace Gdiplus
{

Status GdiplusStartup(ULONG_PTR *token, const GdiplusStartupInput *, void *)
{
	*token = 1;
	return Ok;
}

void GdiplusShutdown(ULONG_PTR)
{
}

// Matrix. Points are row vectors, as in GDI+.
void Matrix::Multiply(const Matrix *other, MatrixOrder order)
{
	const REAL *a = order == MatrixOrderPrepend ? other->e : e, *b = order == MatrixOrderPrepend ? e : other->e;
	REAL out[6] = {
		a[0] * b[0] + a[1] * b[2], a[0] * b[1] + a[1] * b[3],
		a[2] * b[0] + a[3] * b[2], a[2] * b[1] + a[3] * b[3],
		a[4] * b[0] + a[5] * b[2] + b[4], a[4] * b[1] + a[5] * b[3] + b[5],
	};
	std::copy(out, out + 6, e);
}

void Matrix::TransformPoints(PointF *points, INT count) const
{
	for (int i = 0; i < count; ++i)
		points[i] = PointF(points[i].X * e[0] + points[i].Y * e[2] + e[4], points[i].X * e[1] + points[i].Y * e[3] + e[5]);
}

bool Matrix::inverse(Matrix &out) const
{
	double det = (double)e[0] * e[3] - (double)e[1] * e[2];
	if (fabs(det) < 1e-12)
		return false;
	double a = e[3] / det, b = -e[1] / det, c = -e[2] / det, d = e[0] / det;
	out = Matrix((REAL)a, (REAL)b, (REAL)c, (REAL)d, (REAL)-(e[4] * a + e[5] * c), (REAL)-(e[4] * b + e[5] * d));
	return true;
}

// Paths

void GraphicsPath::append(PointF point)
{
	if (!m_open)
	{
		figures.push_back({ {}, false });
		m_open = true;
	}
	std::vector<PointF> &points = figures.back().points;
	if (points.empty() || points.back().X != point.X || points.back().Y != point.Y)
		points.push_back(point);
}

void GraphicsPath::CloseFigure()
{
	if (m_open)
		figures.back().closed = true;
	m_open = false;
}

void GraphicsPath::AddPolygon(const PointF *points, INT count)
{
	figures.push_back({ std::vector<PointF>(points, points + count), true });
	m_open = false;
}

void GraphicsPath::AddLine(REAL x0, REAL y0, REAL x1, REAL y1)
{
	append(PointF(x0, y0));
	append(PointF(x1, y1));
}

void GraphicsPath::AddBezier(REAL x0, REAL y0, REAL x1, REAL y1, REAL x2, REAL y2, REAL x3, REAL y3)
{
	const int steps = 16;
	for (int i = 0; i <= steps; ++i)
	{
		float t = (float)i / steps, u = 1.0f - t;
		float a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
		append(PointF(a * x0 + b * x1 + c * x2 + d * x3, a * y0 + b * y1 + c * y2 + d * y3));
	}
}

void GraphicsPath::AddEllipse(REAL x, REAL y, REAL w, REAL h)
{
	std::vector<PointF> points;
	const int steps = 64;
	for (int i = 0; i < steps; ++i)
		points.push_back(PointF(x + w * 0.5f * (1.0f + cosf(6.2831853f * i / steps)), y + h * 0.5f * (1.0f + sinf(6.2831853f * i / steps))));
	AddPolygon(points.data(), steps);
}

void GraphicsPath::AddRectangle(const RectF &r)
{
	PointF corners[4] = { { r.X, r.Y }, { r.X + r.Width, r.Y }, { r.X + r.Width, r.Y + r.Height }, { r.X, r.Y + r.Height } };
	AddPolygon(corners, 4);
}

// Pictures

Bitmap::Bitmap(INT width, INT height, PixelFormat)
{
	m_surface.reset(new Surface(std::max(1, width), std::max(1, height)));
	m_surface->alpha = true;
	std::fill(m_surface->pixels.begin(), m_surface->pixels.end(), 0);
	m_width = m_surface->width;
	m_height = m_surface->height;
	m_pixels = m_surface->pixels.data();
}

Bitmap::Bitmap(INT width, INT height, INT, PixelFormat format, BYTE *scan0)
{
	m_width = width;
	m_height = height;
	m_pixels = reinterpret_cast<const DWORD *>(scan0);
	if (format == PixelFormat32bppARGB)
	{
		m_surface.reset(new Surface(width, height));
		m_surface->alpha = true;
		for (size_t i = 0; i < m_surface->pixels.size(); ++i)
			m_surface->pixels[i] = premultiply(m_pixels[i]);
		m_pixels = m_surface->pixels.data();
	}
}

Bitmap *Bitmap::FromStream(IStream *stream)
{
	Bitmap *out = new Bitmap(1, 1, PixelFormat32bppARGB);
	std::shared_ptr<Surface> picture = decodePicture(stream->data(), stream->size());
	if (!picture)
	{
		out->m_status = InvalidParameter;
		return out;
	}
	out->m_surface = picture;
	out->m_width = picture->width;
	out->m_height = picture->height;
	out->m_pixels = picture->pixels.data();
	return out;
}

Status Bitmap::LockBits(const Rect *rect, UINT, PixelFormat format, BitmapData *data)
{
	m_locked.resize((size_t)rect->Width * rect->Height);
	for (int y = 0; y < rect->Height; ++y)
	{
		for (int x = 0; x < rect->Width; ++x)
		{
			DWORD p = m_pixels[(size_t)(y + rect->Y) * m_width + x + rect->X];
			m_locked[(size_t)y * rect->Width + x] = format == PixelFormat32bppARGB ? unpremultiply(p) : p;
		}
	}
	*data = { (UINT)rect->Width, (UINT)rect->Height, rect->Width * 4, format, m_locked.data(), 0 };
	return Ok;
}

Status Bitmap::UnlockBits(BitmapData *)
{
	m_locked.clear();
	return Ok;
}

// Fonts

Status PrivateFontCollection::AddMemoryFont(const void *data, INT size)
{
	static int count = 0;
	std::string name = "lce-font-" + std::to_string(++count);
	if (!js_load_font(name.c_str(), data, size))
		return GenericError;
	m_names.push_back(std::wstring(name.begin(), name.end()));
	return Ok;
}

Status PrivateFontCollection::GetFamilies(INT count, FontFamily *families, INT *found) const
{
	*found = std::min(count, (INT)m_names.size());
	for (int i = 0; i < *found; ++i)
		families[i].name = m_names[i];
	return Ok;
}

const StringFormat *StringFormat::GenericTypographic()
{
	static StringFormat format;
	format.typographic = true;
	format.flags = StringFormatFlagsLineLimit | StringFormatFlagsNoClip;
	return &format;
}

// Graphics

Graphics::Graphics(HDC hdc)
{
	DcObject *dc = toDc(hdc);
	m_surface = dc->surface;
	m_origin = { dc->dx(), dc->dy() };
	m_region = dc->state.clip;
	m_base = { 0, 0, m_surface->width, m_surface->height };
	m_state.clip = m_base;
}

Graphics::Graphics(Image *image)
{
	m_surface = image->surface();
	m_origin = { 0, 0 };
	m_base = { 0, 0, m_surface->width, m_surface->height };
	m_region.assign(1, m_base);
	m_state.clip = m_base;
}

Graphics::~Graphics()
{
}

GraphicsState Graphics::Save()
{
	m_saved.push_back(m_state);
	return (GraphicsState)m_saved.size();
}

void Graphics::Restore(GraphicsState state)
{
	if (!state || state > m_saved.size())
		return;
	m_state = m_saved[state - 1];
	m_saved.resize(state - 1);
}

// GDI+ puts pixel centres on whole coordinates unless the half pixel offset is on.
Matrix Graphics::device() const
{
	float shift = m_state.offset == PixelOffsetModeHalf || m_state.offset == PixelOffsetModeHighQuality ? 0.0f : 0.5f;
	Matrix out = m_state.world;
	out.e[4] += m_origin.x + shift;
	out.e[5] += m_origin.y + shift;
	return out;
}

void Graphics::setClipRect(float x0, float y0, float x1, float y1, CombineMode mode)
{
	if (m_state.world.e[1] == 0 && m_state.world.e[2] == 0)
	{
		PointF corners[2] = { PointF(x0, y0), PointF(x1, y1) };
		device().TransformPoints(corners, 2);
		RECT rect = { (LONG)ceilf(std::min(corners[0].X, corners[1].X) - 0.5f), (LONG)ceilf(std::min(corners[0].Y, corners[1].Y) - 0.5f),
			(LONG)ceilf(std::max(corners[0].X, corners[1].X) - 0.5f), (LONG)ceilf(std::max(corners[0].Y, corners[1].Y) - 0.5f) };
		if (mode == CombineModeReplace)
			m_state.mask.reset();
		m_state.clip = intersection(mode == CombineModeReplace ? m_base : m_state.clip, rect);
		return;
	}
	GraphicsPath path;
	path.AddRectangle(RectF(x0, y0, x1 - x0, y1 - y0));
	SetClip(&path, mode);
}

void Graphics::SetClip(const Rect &r, CombineMode mode) { setClipRect((float)r.X, (float)r.Y, (float)(r.X + r.Width), (float)(r.Y + r.Height), mode); }
void Graphics::SetClip(const RectF &r, CombineMode mode) { setClipRect(r.X, r.Y, r.X + r.Width, r.Y + r.Height, mode); }

void Graphics::SetClip(const GraphicsPath *path, CombineMode mode)
{
	if (mode == CombineModeReplace)
	{
		m_state.clip = m_base;
		m_state.mask.reset();
	}
	Matrix toDevice = device();
	std::vector<std::vector<FPoint>> contours;
	for (const GraphicsPath::Figure &figure : path->figures)
	{
		std::vector<PointF> points = figure.points;
		toDevice.TransformPoints(points.data(), (INT)points.size());
		contours.emplace_back();
		for (const PointF &p : points)
			contours.back().push_back({ p.X, p.Y });
	}
	std::shared_ptr<ClipMask> old = m_state.mask, mask(new ClipMask());
	mask->bounds = m_state.clip;
	if (emptyRect(mask->bounds))
		return;
	int width = mask->bounds.right - mask->bounds.left;
	mask->inside.assign((size_t)width * (mask->bounds.bottom - mask->bounds.top), 0);
	RECT used = { 0, 0, 0, 0 };
	scanPolygons(contours, path->fill == FillModeWinding, false, mask->bounds, [&](int y, int x0, int x1, const BYTE *coverage) {
		BYTE *row = &mask->inside[(size_t)(y - mask->bounds.top) * width] - mask->bounds.left;
		for (int x = x0; x < x1; ++x)
		{
			if (coverage[x - x0] && (!old || old->inside[(size_t)(y - old->bounds.top) * (old->bounds.right - old->bounds.left) + x - old->bounds.left]))
				row[x] = 1;
		}
		used = bounding(used, { x0, y, x1, y + 1 });
	});
	m_state.clip = intersection(m_state.clip, used);
	m_state.mask = mask;
}

// Source pixels are premultiplied. Coverage may be null for a solid span.
void Graphics::blend(int y, int x0, int x1, const DWORD *source, const BYTE *coverage)
{
	if (y < m_state.clip.top || y >= m_state.clip.bottom)
		return;
	const ClipMask *mask = m_state.mask.get();
	const BYTE *inside = mask ? mask->inside.data() + (ptrdiff_t)(y - mask->bounds.top) * (mask->bounds.right - mask->bounds.left) - mask->bounds.left : nullptr;
	DWORD *row = m_surface->row(y);
	for (const RECT &r : m_region)
	{
		if (y < r.top || y >= r.bottom)
			continue;
		int a = std::max<int>(std::max<int>(x0, r.left), m_state.clip.left), b = std::min<int>(std::min<int>(x1, r.right), m_state.clip.right);
		for (int x = a; x < b; ++x)
		{
			unsigned k = coverage ? coverage[x - x0] : 255;
			if (!k || (inside && !inside[x]))
				continue;
			DWORD s = source[x - x0];
			if (k != 255)
				s = scalePixel(s, k);
			unsigned alpha = s >> 24;
			if (alpha == 255)
				row[x] = s;
			else if (s)
				row[x] = s + scalePixel(row[x], 255 - alpha);
		}
	}
}

void Graphics::Clear(const Color &color)
{
	DWORD pixel = premultiply(color.GetValue());
	for (const RECT &r : m_region)
	{
		RECT part = intersection(r, m_state.clip);
		for (int y = part.top; y < part.bottom && part.left < part.right; ++y)
			std::fill(m_surface->row(y) + part.left, m_surface->row(y) + part.right, pixel);
	}
}

void Graphics::fill(const Brush *brush, const std::vector<std::vector<PointF>> &shape, bool winding, bool smooth)
{
	std::vector<std::vector<FPoint>> contours;
	for (const std::vector<PointF> &points : shape)
	{
		contours.emplace_back();
		contours.back().reserve(points.size());
		for (const PointF &p : points)
			contours.back().push_back({ floorf(p.X * 16.0f + 0.5f) / 16.0f, floorf(p.Y * 16.0f + 0.5f) / 16.0f });
	}
	RECT clip = { 0, 0, 0, 0 };
	for (const RECT &r : m_region)
		clip = bounding(clip, r);
	clip = intersection(clip, m_state.clip);
	std::vector<DWORD> line(std::max<LONG>(0, clip.right - clip.left));

	if (const SolidBrush *solid = dynamic_cast<const SolidBrush *>(brush))
	{
		std::fill(line.begin(), line.end(), premultiply(solid->color.GetValue()));
		scanPolygons(contours, winding, smooth, clip, [&](int y, int x0, int x1, const BYTE *coverage) { blend(y, x0, x1, line.data(), coverage); });
		return;
	}
	Matrix inverse;
	if (const LinearGradientBrush *gradient = dynamic_cast<const LinearGradientBrush *>(brush))
	{
		if (!device().inverse(inverse))
			return;
		float dx = gradient->b.X - gradient->a.X, dy = gradient->b.Y - gradient->a.Y, length = std::max(1e-6f, dx * dx + dy * dy);
		DWORD from = gradient->start.GetValue(), to = gradient->end.GetValue();
		scanPolygons(contours, winding, smooth, clip, [&](int y, int x0, int x1, const BYTE *coverage) {
			for (int x = x0; x < x1; ++x)
			{
				PointF p(x + 0.5f, y + 0.5f);
				inverse.TransformPoints(&p);
				float t = std::max(0.0f, std::min(1.0f, ((p.X - gradient->a.X) * dx + (p.Y - gradient->a.Y) * dy) / length));
				DWORD color = 0;
				for (int shift = 0; shift < 32; shift += 8)
					color |= (DWORD)toByte(((from >> shift) & 255) * (1.0f - t) + ((to >> shift) & 255) * t) << shift;
				line[x - x0] = premultiply(color);
			}
			blend(y, x0, x1, line.data(), coverage);
		});
		return;
	}
	const TextureBrush *texture = dynamic_cast<const TextureBrush *>(brush);
	if (!texture)
		return;
	Matrix toDevice = texture->transform;
	Matrix world = device();
	toDevice.Multiply(&world, MatrixOrderAppend);
	if (!toDevice.inverse(inverse))
		return;
	const Image *image = texture->image;
	const int width = image->GetWidth(), height = image->GetHeight();
	const DWORD *pixels = image->pixels();
	const bool tile = texture->attributes.wrap != WrapModeClamp;
	const bool nearest = m_state.interpolation == InterpolationModeNearestNeighbor;
	const ColorMatrix *colors = texture->attributes.hasColors ? &texture->attributes.colors : nullptr;
	auto at = [&](int u, int v) -> DWORD {
		if (tile)
		{
			u %= width;
			v %= height;
			return pixels[(size_t)(v < 0 ? v + height : v) * width + (u < 0 ? u + width : u)];
		}
		return u < 0 || v < 0 || u >= width || v >= height ? 0 : pixels[(size_t)v * width + u];
	};
	scanPolygons(contours, winding, smooth, clip, [&](int y, int x0, int x1, const BYTE *coverage) {
		DWORD lastSource = 0, lastResult = 0;
		for (int x = x0; x < x1; ++x)
		{
			if (!coverage[x - x0])
				continue;
			float u = (x + 0.5f) * inverse.e[0] + (y + 0.5f) * inverse.e[2] + inverse.e[4];
			float v = (x + 0.5f) * inverse.e[1] + (y + 0.5f) * inverse.e[3] + inverse.e[5];
			DWORD p;
			if (nearest)
			{
				p = at((int)floorf(u), (int)floorf(v));
			}
			else
			{
				u -= 0.5f;
				v -= 0.5f;
				int iu = (int)floorf(u), iv = (int)floorf(v);
				unsigned fu = (unsigned)((u - iu) * 255.0f + 0.5f), fv = (unsigned)((v - iv) * 255.0f + 0.5f);
				DWORD a = at(iu, iv), b = at(iu + 1, iv), c = at(iu, iv + 1), d = at(iu + 1, iv + 1);
				if (a == b && a == c && a == d)
				{
					p = a;
				}
				else
				{
					DWORD upper = scalePixel(a, 255 - fu) + scalePixel(b, fu), lower = scalePixel(c, 255 - fu) + scalePixel(d, fu);
					p = scalePixel(upper, 255 - fv) + scalePixel(lower, fv);
				}
			}
			if (colors)
			{
				if (p != lastSource || x == x0)
				{
					lastSource = p;
					lastResult = recolor(p, *colors);
				}
				p = lastResult;
			}
			line[x - x0] = p;
		}
		blend(y, x0, x1, line.data(), coverage);
	});
}

void Graphics::FillPath(const Brush *brush, const GraphicsPath *path)
{
	Matrix toDevice = device();
	std::vector<std::vector<PointF>> contours;
	contours.reserve(path->figures.size());
	for (const GraphicsPath::Figure &figure : path->figures)
	{
		contours.push_back(figure.points);
		toDevice.TransformPoints(contours.back().data(), (INT)contours.back().size());
	}
	fill(brush, contours, path->fill == FillModeWinding, m_state.smoothing == SmoothingModeAntiAlias);
}

void Graphics::DrawPath(const Pen *pen, const GraphicsPath *path)
{
	Matrix toDevice = device();
	float scale = sqrtf(fabsf(toDevice.e[0] * toDevice.e[3] - toDevice.e[1] * toDevice.e[2]));
	float width = std::max(1.0f, pen->width * scale);
	std::vector<std::vector<FPoint>> pieces;
	for (const GraphicsPath::Figure &figure : path->figures)
	{
		std::vector<FPoint> line;
		for (PointF p : figure.points)
		{
			toDevice.TransformPoints(&p);
			line.push_back({ p.X, p.Y });
		}
		strokePolyline(line, figure.closed, width, pen->cap == LineCapRound, pen->join == LineJoinRound, pieces);
	}
	std::vector<std::vector<PointF>> contours;
	for (const std::vector<FPoint> &piece : pieces)
	{
		contours.emplace_back();
		for (const FPoint &p : piece)
			contours.back().push_back(PointF(p.x, p.y));
	}
	SolidBrush brush(pen->color);
	fill(&brush, contours, true, m_state.smoothing == SmoothingModeAntiAlias);
}

void Graphics::FillRectangle(const Brush *brush, REAL x, REAL y, REAL width, REAL height)
{
	GraphicsPath path;
	path.AddRectangle(RectF(x, y, width, height));
	FillPath(brush, &path);
}

void Graphics::DrawRectangle(const Pen *pen, REAL x, REAL y, REAL width, REAL height)
{
	GraphicsPath path;
	path.AddRectangle(RectF(x, y, width, height));
	DrawPath(pen, &path);
}

void Graphics::DrawLine(const Pen *pen, REAL x0, REAL y0, REAL x1, REAL y1)
{
	GraphicsPath path;
	path.AddLine(x0, y0, x1, y1);
	DrawPath(pen, &path);
}

void Graphics::image(Image *image, const Matrix &toDevice, const RectF &source, const ImageAttributes *attributes)
{
	Matrix inverse;
	if (!image->pixels() || !toDevice.inverse(inverse) || source.Width <= 0 || source.Height <= 0)
		return;
	PointF corners[4] = { { source.X, source.Y }, { source.X + source.Width, source.Y }, { source.X + source.Width, source.Y + source.Height }, { source.X, source.Y + source.Height } };
	toDevice.TransformPoints(corners, 4);
	const DWORD *pixels = image->pixels();
	const int stride = image->GetWidth();
	const int left = std::max(0, (int)floorf(source.X)), top = std::max(0, (int)floorf(source.Y));
	const int right = std::min(stride, (int)ceilf(source.X + source.Width)), bottom = std::min((int)image->GetHeight(), (int)ceilf(source.Y + source.Height));
	if (left >= right || top >= bottom)
		return;
	const ColorMatrix *colors = attributes && attributes->hasColors ? &attributes->colors : nullptr;
	const bool nearest = m_state.interpolation == InterpolationModeNearestNeighbor;
	const bool cubic = m_state.interpolation == InterpolationModeHighQualityBicubic;
	RECT clip = { 0, 0, 0, 0 };
	for (const RECT &r : m_region)
		clip = bounding(clip, r);
	clip = intersection(clip, m_state.clip);
	std::vector<DWORD> line(std::max<LONG>(0, clip.right - clip.left));
	std::vector<std::vector<FPoint>> contour(1);
	for (const PointF &p : corners)
		contour[0].push_back({ p.X, p.Y });
	auto finish = [&](int y, int x0, int x1, const BYTE *coverage) {
		if (colors)
		{
			for (int x = x0; x < x1; ++x)
				line[x - x0] = coverage[x - x0] ? recolor(line[x - x0], *colors) : 0;
		}
		blend(y, x0, x1, line.data(), coverage);
	};
	auto pack = [](const float *sum) {
		unsigned a = toByte(sum[3]);
		DWORD out = a << 24;
		for (int k = 0; k < 3; ++k)
			out |= std::min<unsigned>(a, toByte(sum[k])) << (k * 8);
		return out;
	};
	if (nearest)
	{
		scanPolygons(contour, true, false, clip, [&](int y, int x0, int x1, const BYTE *coverage) {
			for (int x = x0; x < x1; ++x)
			{
				int u = (int)floorf((x + 0.5f) * inverse.e[0] + (y + 0.5f) * inverse.e[2] + inverse.e[4]);
				int v = (int)floorf((x + 0.5f) * inverse.e[1] + (y + 0.5f) * inverse.e[3] + inverse.e[5]);
				line[x - x0] = pixels[(size_t)std::max(top, std::min(bottom - 1, v)) * stride + std::max(left, std::min(right - 1, u))];
			}
			finish(y, x0, x1, coverage);
		});
		return;
	}
	const float stepX = sqrtf(inverse.e[0] * inverse.e[0] + inverse.e[2] * inverse.e[2]), stepY = sqrtf(inverse.e[1] * inverse.e[1] + inverse.e[3] * inverse.e[3]);
	auto add = [](float *sum, DWORD p, float w) {
		sum[0] += (p & 255) * w;
		sum[1] += ((p >> 8) & 255) * w;
		sum[2] += ((p >> 16) & 255) * w;
		sum[3] += (p >> 24) * w;
	};
	if (inverse.e[1] == 0 && inverse.e[2] == 0)
	{
		// Unrotated pictures are filtered along rows first; each filtered row is reused by the lines that need it.
		std::map<int, Weights> columns;
		std::map<int, std::vector<float>> rows;
		scanPolygons(contour, true, false, clip, [&](int y, int x0, int x1, const BYTE *coverage) {
			Weights vertical = weightsAt((y + 0.5f) * inverse.e[3] + inverse.e[5], stepY, top, bottom, cubic);
			if (columns.empty())
			{
				for (int x = x0; x < x1; ++x)
					columns[x] = weightsAt((x + 0.5f) * inverse.e[0] + inverse.e[4], stepX, left, right, cubic);
			}
			int lastRow = vertical.first + (int)vertical.values.size();
			for (auto it = rows.begin(); it != rows.end();)
				it = it->first < vertical.first || it->first >= lastRow ? rows.erase(it) : std::next(it);
			std::vector<float> sums((size_t)(x1 - x0) * 4, 0.0f);
			for (int v = vertical.first; v < lastRow; ++v)
			{
				std::vector<float> &filtered = rows[v];
				if (filtered.empty())
				{
					filtered.assign((size_t)(x1 - x0) * 4, 0.0f);
					auto column = columns.begin();
					for (int x = x0; x < x1 && column != columns.end(); ++x, ++column)
					{
						const DWORD *p = pixels + (size_t)v * stride + column->second.first;
						for (float w : column->second.values)
							add(&filtered[(size_t)(x - x0) * 4], *p++, w);
					}
				}
				float w = vertical.values[v - vertical.first];
				for (size_t i = 0; i < sums.size(); ++i)
					sums[i] += filtered[i] * w;
			}
			for (int x = x0; x < x1; ++x)
				line[x - x0] = pack(&sums[(size_t)(x - x0) * 4]);
			finish(y, x0, x1, coverage);
		});
		return;
	}
	scanPolygons(contour, true, false, clip, [&](int y, int x0, int x1, const BYTE *coverage) {
		for (int x = x0; x < x1; ++x)
		{
			if (!coverage[x - x0])
				continue;
			float u = (x + 0.5f) * inverse.e[0] + (y + 0.5f) * inverse.e[2] + inverse.e[4];
			float v = (x + 0.5f) * inverse.e[1] + (y + 0.5f) * inverse.e[3] + inverse.e[5];
			Weights h = weightsAt(u, stepX, left, right, cubic), w = weightsAt(v, stepY, top, bottom, cubic);
			float sum[4] = {};
			for (size_t j = 0; j < w.values.size(); ++j)
			{
				const DWORD *p = pixels + (size_t)(w.first + j) * stride + h.first;
				for (float k : h.values)
					add(sum, *p++, k * w.values[j]);
			}
			line[x - x0] = pack(sum);
		}
		finish(y, x0, x1, coverage);
	});
}

void Graphics::DrawImage(Image *picture, const RectF &target, REAL x, REAL y, REAL width, REAL height, Unit, const ImageAttributes *attributes)
{
	Matrix toDevice(target.Width / width, 0, 0, target.Height / height, target.X - x * target.Width / width, target.Y - y * target.Height / height);
	Matrix world = device();
	toDevice.Multiply(&world, MatrixOrderAppend);
	image(picture, toDevice, RectF(x, y, width, height), attributes);
}

void Graphics::DrawImage(Image *picture, const Rect &t, INT x, INT y, INT width, INT height, Unit unit, const ImageAttributes *attributes)
{
	DrawImage(picture, RectF((REAL)t.X, (REAL)t.Y, (REAL)t.Width, (REAL)t.Height), (REAL)x, (REAL)y, (REAL)width, (REAL)height, unit, attributes);
}

void Graphics::DrawImage(Image *picture, const Rect &target)
{
	DrawImage(picture, target, 0, 0, picture->GetWidth(), picture->GetHeight(), UnitPixel);
}

void Graphics::DrawImage(Image *picture, const PointF *p, INT, REAL x, REAL y, REAL width, REAL height, Unit, const ImageAttributes *attributes)
{
	float a = (p[1].X - p[0].X) / width, b = (p[1].Y - p[0].Y) / width, c = (p[2].X - p[0].X) / height, d = (p[2].Y - p[0].Y) / height;
	Matrix toDevice(a, b, c, d, p[0].X - a * x - c * y, p[0].Y - b * x - d * y);
	Matrix world = device();
	toDevice.Multiply(&world, MatrixOrderAppend);
	image(picture, toDevice, RectF(x, y, width, height), attributes);
}

void Graphics::glyphs(const std::wstring &line, const Font *font, float x, float baseline, float width, float ascent, float descent, const Brush *brush, const RectF *clip)
{
	const SolidBrush *solid = dynamic_cast<const SolidBrush *>(brush);
	if (line.empty() || !solid)
		return;
	Matrix m = m_state.world;
	m.e[4] += m_origin.x;
	m.e[5] += m_origin.y;
	State saved = m_state;
	if (clip)
		setClipRect(clip->X, clip->Y, clip->X + clip->Width, clip->Y + clip->Height, CombineModeIntersect);
	float margin = font->size * 0.5f;
	PointF corners[4] = { { x - margin, baseline - ascent - margin }, { x + width + margin, baseline - ascent - margin }, { x + width + margin, baseline + descent + margin }, { x - margin, baseline + descent + margin } };
	m.TransformPoints(corners, 4);
	RECT box = { (LONG)floorf(corners[0].X), (LONG)floorf(corners[0].Y), (LONG)ceilf(corners[0].X), (LONG)ceilf(corners[0].Y) };
	for (const PointF &p : corners)
		box = { std::min(box.left, (LONG)floorf(p.X)), std::min(box.top, (LONG)floorf(p.Y)), std::max(box.right, (LONG)ceilf(p.X)), std::max(box.bottom, (LONG)ceilf(p.Y)) };
	box = intersection(box, m_state.clip);
	if (!emptyRect(box))
	{
		int w = box.right - box.left, h = box.bottom - box.top;
		std::vector<BYTE> mask((size_t)w * h);
		// The font is asked for at a readable size and scaled down, because browsers round tiny font sizes.
		float up = std::max(1.0f, 64.0f / font->size);
		PointF start(x, baseline);
		m.TransformPoints(&start);
		std::string css = cssFont(font->name, font->size * up, font->style);
		js_text_mask(css.c_str(), line.c_str(), (int)line.size(), m.e[0] / up, m.e[1] / up, m.e[2] / up, m.e[3] / up, start.X - box.left, start.Y - box.top, w, h, mask.data());
		std::vector<DWORD> color(w, premultiply(solid->color.GetValue()));
		for (int y = 0; y < h; ++y)
			blend(box.top + y, box.left, box.right, color.data(), &mask[(size_t)y * w]);
	}
	m_state = saved;
}

void Graphics::DrawString(const WCHAR *text, INT length, const Font *font, const RectF &layout, const StringFormat *format, const Brush *brush)
{
	StringFormat standard;
	if (!format)
		format = &standard;
	std::wstring content = length < 0 ? std::wstring(text) : std::wstring(text, length);
	const float measured = 100.0f;
	std::string css = cssFont(font->name, measured, font->style);
	float scale = font->size / measured;
	auto width = [&](const std::wstring &part) { return part.empty() ? 0.0f : (float)js_text_measure(css.c_str(), part.c_str(), (int)part.size(), 0) * scale; };
	float ascent = (float)js_text_measure(css.c_str(), L"x", 1, 1) * scale, descent = (float)js_text_measure(css.c_str(), L"x", 1, 2) * scale;
	float pad = format->typographic ? 0.0f : font->size / 6.0f;
	bool wrap = !(format->flags & StringFormatFlagsNoWrap) && layout.Width > 0;
	std::vector<std::wstring> lines;
	size_t start = 0;
	while (start <= content.size())
	{
		size_t end = std::min(content.find(L'\n', start), content.size());
		std::wstring rest = content.substr(start, end - start);
		if (!rest.empty() && rest.back() == L'\r')
			rest.pop_back();
		while (wrap && width(rest) > layout.Width)
		{
			size_t cut = 1, space = std::wstring::npos;
			for (; cut < rest.size() && width(rest.substr(0, cut + (rest[cut] == L' ' ? 0 : 1))) <= layout.Width; ++cut)
			{
				if (rest[cut] == L' ')
					space = cut;
			}
			if (cut >= rest.size())
				break;
			if (space != std::wstring::npos)
				cut = space;
			lines.push_back(rest.substr(0, cut));
			rest.erase(0, rest[cut] == L' ' ? cut + 1 : cut);
		}
		lines.push_back(rest);
		start = end + 1;
	}
	const RectF *clip = !(format->flags & StringFormatFlagsNoClip) && layout.Width > 0 && layout.Height > 0 ? &layout : nullptr;
	float y = layout.Y;
	for (const std::wstring &line : lines)
	{
		if (clip && y >= layout.Y + layout.Height)
			break;
		float used = width(line);
		float x = layout.X + pad;
		if (format->alignment == StringAlignmentCenter)
			x = layout.X + (layout.Width - used) * 0.5f;
		else if (format->alignment == StringAlignmentFar)
			x = layout.X + layout.Width - used - pad;
		glyphs(line, font, x, y + ascent, used, ascent, descent, brush, clip);
		y += ascent + descent;
	}
}

void Graphics::DrawString(const WCHAR *text, INT length, const Font *font, const PointF &origin, const Brush *brush)
{
	DrawString(text, length, font, RectF(origin.X, origin.Y, 0, 0), nullptr, brush);
}

}
