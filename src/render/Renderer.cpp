#include "Renderer.h"

#include "../fui/Image.h"
#include "../../res/resource.h"

#include <algorithm>
#include <cmath>

using namespace Gdiplus;

namespace
{

const float kMissingSize = 40.0f;

BYTE clampChannel(float value)
{
	if (value <= 0.0f)
		return 0;
	if (value >= 255.0f)
		return 255;
	return (BYTE)(value + 0.5f);
}

Color applyColor(const fui::Color &color, const fui::ColorTransform &cx)
{
	return Color(clampChannel(color.a * cx.alphaMult + cx.alphaAdd * 255.0f),
		clampChannel(color.r * cx.redMult + cx.redAdd * 255.0f),
		clampChannel(color.g * cx.greenMult + cx.greenAdd * 255.0f),
		clampChannel(color.b * cx.blueMult + cx.blueAdd * 255.0f));
}

void setColorMatrix(ImageAttributes &attributes, const fui::ColorTransform &cx)
{
	ColorMatrix matrix = { {
		{ cx.redMult, 0, 0, 0, 0 },
		{ 0, cx.greenMult, 0, 0, 0 },
		{ 0, 0, cx.blueMult, 0, 0 },
		{ 0, 0, 0, cx.alphaMult, 0 },
		{ cx.redAdd, cx.greenAdd, cx.blueAdd, cx.alphaAdd, 1 },
	} };
	attributes.SetColorMatrix(&matrix);
}

void setSmoothing(Graphics &g, bool smooth)
{
	if (smooth)
	{
		g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
		g.SetPixelOffsetMode(PixelOffsetModeHalf);
	}
	else
	{
		g.SetInterpolationMode(InterpolationModeNearestNeighbor);
		g.SetPixelOffsetMode(PixelOffsetModeHalf);
	}
}

bool isGridWrapper(const fui::File &file, int timelineIndex)
{
	std::string name = file.objectDisplayName(fui::ObjectType::Timeline, timelineIndex);
	std::string type = name.substr(name.find_last_of('.') + 1);
	return type == "FJ_PanelRecessFade" || type == "FJ_panel9Grid_16Fade";
}

float scale9Axis(float value, float boundsMin, float boundsMax, float gridMin, float gridMax, float scale)
{
	if (scale == 0.0f || gridMax <= gridMin)
		return value;
	scale = fabsf(scale);
	float middle = (gridMin + gridMax) * 0.5f;
	if (gridMin >= value)
		return std::min((value - boundsMin) / scale + boundsMin, middle);
	if (value >= gridMax)
		return std::max((value - boundsMax) / scale + boundsMax, middle);
	return value;
}

bool triangleMap(const fui::Vert *from, const fui::Vert *to, float out[6])
{
	float ex = from[1].x - from[0].x, ey = from[1].y - from[0].y;
	float fx = from[2].x - from[0].x, fy = from[2].y - from[0].y;
	float det = ex * fy - fx * ey;
	if (fabsf(det) < 1e-6f)
		return false;
	float gx = to[1].x - to[0].x, gy = to[1].y - to[0].y;
	float hx = to[2].x - to[0].x, hy = to[2].y - to[0].y;
	float a = (gx * fy - hx * ey) / det;
	float b = (hx * ex - gx * fx) / det;
	float c = (gy * fy - hy * ey) / det;
	float d = (hy * ex - gy * fx) / det;
	out[0] = a;
	out[1] = c;
	out[2] = b;
	out[3] = d;
	out[4] = to[0].x - (a * from[0].x + b * from[0].y);
	out[5] = to[0].y - (c * from[0].x + d * from[0].y);
	return true;
}

fui::Rect unionRect(const fui::Rect &a, const fui::Rect &b)
{
	return { std::min(a.minX, b.minX), std::max(a.maxX, b.maxX), std::min(a.minY, b.minY), std::max(a.maxY, b.maxY) };
}

bool pointInTriangle(float px, float py, const fui::Vert &a, const fui::Vert &b, const fui::Vert &c)
{
	float d1 = (px - b.x) * (a.y - b.y) - (a.x - b.x) * (py - b.y);
	float d2 = (px - c.x) * (b.y - c.y) - (b.x - c.x) * (py - c.y);
	float d3 = (px - a.x) * (c.y - a.y) - (c.x - a.x) * (py - a.y);
	bool negative = d1 < 0 || d2 < 0 || d3 < 0;
	bool positive = d1 > 0 || d2 > 0 || d3 > 0;
	return !(negative && positive);
}

void addTriangle(GraphicsPath &path, PointF a, PointF b, PointF c)
{
	float cross = (b.X - a.X) * (c.Y - a.Y) - (b.Y - a.Y) * (c.X - a.X);
	if (cross < 0.0f)
		std::swap(b, c);
	PointF points[3] = { a, b, c };
	path.AddPolygon(points, 3);
}

std::unique_ptr<PrivateFontCollection> loadFontResource(int id)
{
	HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
	if (!resource)
		return nullptr;
	HGLOBAL handle = LoadResource(nullptr, resource);
	const void *data = LockResource(handle);
	DWORD size = SizeofResource(nullptr, resource);
	if (!data || !size)
		return nullptr;
	std::unique_ptr<PrivateFontCollection> collection(new PrivateFontCollection());
	if (collection->AddMemoryFont(data, (INT)size) != Ok || collection->GetFamilyCount() == 0)
		return nullptr;
	return collection;
}

}

Renderer::Renderer() : m_resolver(nullptr), m_showMissing(true), m_wrapX(1.0f), m_wrapY(1.0f)
{
	static const int fontIds[3] = { IDR_FONT_MOJANGLES, IDR_FONT_MOJANGLES11, IDR_FONT_MOJANGLES7 };
	m_families.reset(new FontFamily[3]);
	for (int i = 0; i < 3; ++i)
	{
		m_fontCollections.push_back(loadFontResource(fontIds[i]));
		if (m_fontCollections.back())
		{
			int found = 0;
			m_fontCollections.back()->GetFamilies(1, &m_families[i], &found);
		}
	}
	m_fallback.reset(new FontFamily(L"Arial"));
}

Renderer::~Renderer()
{
}

Gdiplus::Matrix Renderer::toGdi(const fui::Matrix &m)
{
	return Gdiplus::Matrix(m.scaleX, m.rotateSkew0, m.rotateSkew1, m.scaleY, m.translateX, m.translateY);
}

std::wstring Renderer::editTextPlain(const fui::EditText &text)
{
	std::wstring out;
	const char *src = text.htmlTextFormat;
	const char *end = src + sizeof(text.htmlTextFormat);
	while (src < end && *src)
	{
		if (*src == '<')
		{
			while (src < end && *src && *src != '>')
				++src;
			if (src < end && *src)
				++src;
			while (src < end && *src == ' ')
				++src;
			continue;
		}
		out.push_back((wchar_t)(unsigned char)*src);
		++src;
	}
	return out;
}

Bitmap *Renderer::bitmap(const fui::File *file, int index)
{
	const uint8_t *data = file->bitmapData(index);
	if (!data)
		return nullptr;
	std::pair<const uint8_t *, int> key(data, file->bitmapDataSize(index));
	auto it = m_bitmaps.find(key);
	if (it != m_bitmaps.end())
	{
		it->second.used = true;
		return it->second.image.get();
	}

	CachedBitmap &entry = m_bitmaps[key];
	entry.used = true;
	fui::Pixels pixels;
	if (fui::decodeBitmap(*file, index, pixels) && pixels.width > 0 && pixels.height > 0)
	{
		entry.pixels = std::move(pixels.bgra);
		for (uint32_t &px : entry.pixels)
		{
			uint32_t a = px >> 24;
			if (a == 255)
				continue;
			if (a == 0)
			{
				px = 0;
				continue;
			}
			uint32_t r = ((px >> 16) & 0xff) * a + 127;
			uint32_t g = ((px >> 8) & 0xff) * a + 127;
			uint32_t b = (px & 0xff) * a + 127;
			px = (a << 24) | (((r + (r >> 8)) >> 8) << 16) | (((g + (g >> 8)) >> 8) << 8) | ((b + (b >> 8)) >> 8);
		}
		entry.image.reset(new Bitmap(pixels.width, pixels.height, pixels.width * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE *>(entry.pixels.data())));
	}
	return entry.image.get();
}

FontFamily *Renderer::fontFamily(const fui::File *file, int fontId)
{
	std::string name;
	for (const fui::FontName &font : file->fontNames)
	{
		if (font.id == fontId)
		{
			name = fui::fixedString(font.fontName);
			break;
		}
	}
	int slot = 0;
	if (name.find("11") != std::string::npos)
		slot = 1;
	else if (name.find('7') != std::string::npos)
		slot = 2;
	if (m_fontCollections[slot])
		return &m_families[slot];
	if (m_fontCollections[0])
		return &m_families[0];
	return m_fallback.get();
}

void Renderer::trimCache()
{
	for (auto it = m_paths.begin(); it != m_paths.end();)
	{
		if (!it->second.used)
		{
			it = m_paths.erase(it);
		}
		else
		{
			it->second.used = false;
			++it;
		}
	}
	for (auto it = m_bitmaps.begin(); it != m_bitmaps.end();)
	{
		if (!it->second.used)
		{
			it = m_bitmaps.erase(it);
		}
		else
		{
			it->second.used = false;
			++it;
		}
	}
}

GraphicsPath *Renderer::componentPath(const fui::ShapeComponent &component)
{
	const std::vector<fui::Vert> &verts = component.verts;
	uint64_t hash = 1469598103934665603ull;
	const uint32_t *words = reinterpret_cast<const uint32_t *>(verts.data());
	size_t wordCount = verts.size() * sizeof(fui::Vert) / sizeof(uint32_t);
	for (size_t i = 0; i < wordCount; ++i)
		hash = (hash ^ words[i]) * 1099511628211ull;

	CachedPath &entry = m_paths[&component];
	entry.used = true;
	if (entry.path && entry.data == verts.data() && entry.count == verts.size() && entry.hash == hash)
		return entry.path.get();

	entry.data = verts.data();
	entry.count = verts.size();
	entry.hash = hash;
	entry.path.reset(new GraphicsPath(FillModeWinding));
	for (size_t v = 0; v + 2 < verts.size(); v += 3)
		addTriangle(*entry.path, PointF(verts[v].x, verts[v].y), PointF(verts[v + 1].x, verts[v + 1].y), PointF(verts[v + 2].x, verts[v + 2].y));
	return entry.path.get();
}

void Renderer::addShapePath(GraphicsPath &path, const fui::File &file, int shapeIndex, const fui::Matrix *transform) const
{
	const fui::Shape &shape = file.shapes[shapeIndex];
	for (const fui::ShapeComponent &component : shape.components)
	{
		const std::vector<fui::Vert> &verts = component.verts;
		for (size_t v = 0; v + 2 < verts.size(); v += 3)
		{
			PointF p[3];
			for (int k = 0; k < 3; ++k)
			{
				float x = verts[v + k].x;
				float y = verts[v + k].y;
				if (transform)
					transform->apply(x, y, x, y);
				p[k] = PointF(x, y);
			}
			addTriangle(path, p[0], p[1], p[2]);
		}
	}
}

void Renderer::drawShape(Graphics &g, const fui::File &file, int shapeIndex, const fui::Matrix &world, const fui::Matrix &local, const fui::ColorTransform &color, bool smooth, const Grid *grid)
{
	const fui::Shape &shape = file.shapes[shapeIndex];
	Gdiplus::Matrix transform = toGdi(world);
	g.SetTransform(&transform);
	SmoothingMode previous = g.GetSmoothingMode();
	g.SetSmoothingMode(SmoothingModeNone);

	fui::Rect localBounds = shape.record.rect;
	fui::Matrix gridInverse;
	if (grid)
	{
		localBounds = local.transformRect(shape.record.rect);
		gridInverse = local.inverse();
	}

	std::vector<fui::Vert> scaled;
	for (const fui::ShapeComponent &component : shape.components)
	{
		if (component.verts.size() < 3)
			continue;
		const std::vector<fui::Vert> *verts = &component.verts;
		if (grid)
		{
			scaled.resize(component.verts.size());
			for (size_t i = 0; i < component.verts.size(); ++i)
			{
				float x, y;
				local.apply(component.verts[i].x, component.verts[i].y, x, y);
				x = scale9Axis(x, localBounds.minX, localBounds.maxX, grid->rect.minX, grid->rect.maxX, grid->matrix.scaleX);
				y = scale9Axis(y, localBounds.minY, localBounds.maxY, grid->rect.minY, grid->rect.maxY, grid->matrix.scaleY);
				gridInverse.apply(x, y, scaled[i].x, scaled[i].y);
			}
			verts = &scaled;
		}

		GraphicsPath gridPath(FillModeWinding);
		GraphicsPath *pathPtr = &gridPath;
		if (grid)
		{
			for (size_t v = 0; v + 2 < verts->size(); v += 3)
				addTriangle(gridPath, PointF((*verts)[v].x, (*verts)[v].y), PointF((*verts)[v + 1].x, (*verts)[v + 1].y), PointF((*verts)[v + 2].x, (*verts)[v + 2].y));
		}
		else
		{
			pathPtr = componentPath(component);
		}
		GraphicsPath &path = *pathPtr;

		const fui::FillStyle &fill = component.record.fill;
		if (fill.type == 1)
		{
			SolidBrush brush(applyColor(fui::colorFromFile(fill.color), color));
			g.FillPath(&brush, &path);
			continue;
		}

		Bitmap *image = fill.bitmapIndex >= 0 && fill.bitmapIndex < (int)file.bitmaps.size() ? bitmap(&file, fill.bitmapIndex) : nullptr;
		if (!image)
			continue;
		float width = (float)image->GetWidth();
		float height = (float)image->GetHeight();

		ImageAttributes attributes;
		attributes.SetWrapMode(fill.type == 3 ? WrapModeTile : WrapModeClamp);
		if (!color.isIdentity())
			setColorMatrix(attributes, color);
		TextureBrush brush(image, RectF(0, 0, width, height), &attributes);

		if (fill.type == 3)
		{
			fui::Matrix box = { 32768.0f * 0.05f, 0.0f, 0.0f, 32768.0f * 0.05f, -16384.0f * 0.05f, -16384.0f * 0.05f };
			fui::Matrix full = fill.matrix * box;
			Gdiplus::Matrix brushMatrix(full.scaleX / width, 0.0f, 0.0f, full.scaleY / height, full.translateX, full.translateY);
			brush.SetTransform(&brushMatrix);
		}
		else
		{
			Gdiplus::Matrix brushMatrix(1.0f, 0.0f, 0.0f, 1.0f, fill.matrix.translateX, fill.matrix.translateY);
			brush.SetTransform(&brushMatrix);
		}
		setSmoothing(g, smooth);
		if (!grid)
		{
			g.FillPath(&brush, &path);
			continue;
		}

		Gdiplus::Matrix base;
		brush.GetTransform(&base);
		const std::vector<fui::Vert> &source = component.verts;
		float current[6] = {};
		bool open = false;
		float minX = 0, minY = 0, maxX = 0, maxY = 0, area = 0;
		GraphicsPath slice(FillModeWinding);
		auto flush = [&]()
		{
			if (!open)
				return;
			Gdiplus::Matrix map(current[0], current[1], current[2], current[3], current[4], current[5]);
			float box = (maxX - minX) * (maxY - minY);
			if (fill.type != 3 && fabsf(box - area) <= box * 1e-3f + 1e-2f)
			{
				float left = std::max(minX, fill.matrix.translateX), top = std::max(minY, fill.matrix.translateY);
				float right = std::min(maxX, fill.matrix.translateX + width), bottom = std::min(maxY, fill.matrix.translateY + height);
				if (right > left && bottom > top)
				{
					PointF corners[3] = { PointF(left, top), PointF(right, top), PointF(left, bottom) };
					map.TransformPoints(corners, 3);
					g.DrawImage(image, corners, 3, left - fill.matrix.translateX, top - fill.matrix.translateY, right - left, bottom - top, UnitPixel, &attributes);
				}
			}
			else
			{
				brush.SetTransform(&base);
				brush.MultiplyTransform(&map, MatrixOrderAppend);
				g.FillPath(&brush, &slice);
			}
			slice.Reset();
			open = false;
		};
		for (size_t v = 0; v + 2 < source.size(); v += 3)
		{
			float map[6];
			if (!triangleMap(&source[v], &(*verts)[v], map))
				continue;
			bool same = open;
			for (int k = 0; k < 6 && same; ++k)
				same = fabsf(map[k] - current[k]) <= 1e-3f;
			if (!same)
			{
				flush();
				std::copy(map, map + 6, current);
				open = true;
				minX = maxX = source[v].x;
				minY = maxY = source[v].y;
				area = 0;
			}
			for (int k = 0; k < 3; ++k)
			{
				minX = std::min(minX, source[v + k].x);
				maxX = std::max(maxX, source[v + k].x);
				minY = std::min(minY, source[v + k].y);
				maxY = std::max(maxY, source[v + k].y);
			}
			area += fabsf((source[v + 1].x - source[v].x) * (source[v + 2].y - source[v].y) - (source[v + 2].x - source[v].x) * (source[v + 1].y - source[v].y)) * 0.5f;
			addTriangle(slice, PointF((*verts)[v].x, (*verts)[v].y), PointF((*verts)[v + 1].x, (*verts)[v + 1].y), PointF((*verts)[v + 2].x, (*verts)[v + 2].y));
		}
		flush();
	}
	g.SetSmoothingMode(previous);
}

void Renderer::drawBitmap(Graphics &g, const fui::File &file, int bitmapIndex, const fui::Matrix &world, const fui::ColorTransform &color, bool smooth)
{
	Bitmap *image = bitmap(&file, bitmapIndex);
	if (!image)
		return;
	Gdiplus::Matrix transform = toGdi(world);
	g.SetTransform(&transform);
	setSmoothing(g, smooth);
	float width = (float)image->GetWidth();
	float height = (float)image->GetHeight();
	if (color.isIdentity())
	{
		g.DrawImage(image, RectF(0, 0, width, height), 0, 0, width, height, UnitPixel);
		return;
	}
	ImageAttributes attributes;
	setColorMatrix(attributes, color);
	g.DrawImage(image, RectF(0, 0, width, height), 0, 0, width, height, UnitPixel, &attributes);
}

void Renderer::drawEditText(Graphics &g, const fui::File &file, int textIndex, const fui::Matrix &world, const fui::ColorTransform &color)
{
	const fui::EditText &text = file.edittexts[textIndex];
	std::wstring content = editTextPlain(text);
	if (content.empty())
		return;

	Gdiplus::Matrix transform = toGdi(world);
	g.SetTransform(&transform);
	float size = text.fontScale != 0.0f ? text.fontScale : 1.0f;
	Font font(fontFamily(&file, text.fontId), size, FontStyleRegular, UnitPixel);
	SolidBrush brush(applyColor(fui::colorFromFile(text.color), color));

	StringFormat format(StringFormat::GenericTypographic());
	static const StringAlignment alignments[3] = { StringAlignmentNear, StringAlignmentFar, StringAlignmentCenter };
	uint8_t align = (uint8_t)(text.alignment & 0xff);
	static const int mapped[4] = { 0, 1, 2, 0 };
	format.SetAlignment(alignments[align < 4 ? mapped[align] : 0]);
	const uint8_t *flags = reinterpret_cast<const uint8_t *>(&text.unknown7);
	INT formatFlags = StringFormatFlagsMeasureTrailingSpaces;
	if (!flags[0])
		formatFlags |= StringFormatFlagsNoWrap;
	format.SetFormatFlags(formatFlags);

	TextRenderingHint previous = g.GetTextRenderingHint();
	g.SetTextRenderingHint(TextRenderingHintAntiAlias);
	RectF layout(text.rect.minX, 0.0f, text.rect.width(), text.rect.height());
	g.DrawString(content.c_str(), (INT)content.size(), &font, layout, &format, &brush);
	g.SetTextRenderingHint(previous);
}

void Renderer::drawMissing(Graphics &g, const std::string &name, const fui::Matrix &world)
{
	if (!m_showMissing)
		return;
	Gdiplus::Matrix transform = toGdi(world);
	g.SetTransform(&transform);
	SolidBrush fill(Color(60, 220, 40, 40));
	Pen pen(Color(220, 200, 30, 30), 0.0f);
	g.FillRectangle(&fill, 0.0f, 0.0f, kMissingSize, kMissingSize);
	g.DrawRectangle(&pen, 0.0f, 0.0f, kMissingSize, kMissingSize);
	g.DrawLine(&pen, 0.0f, 0.0f, kMissingSize, kMissingSize);
	g.DrawLine(&pen, kMissingSize, 0.0f, 0.0f, kMissingSize);
	if (!name.empty())
	{
		std::wstring label(name.begin(), name.end());
		Font font(L"Segoe UI", 9.0f, FontStyleRegular, UnitPixel);
		SolidBrush text(Color(255, 180, 20, 20));
		g.DrawString(label.c_str(), (INT)label.size(), &font, PointF(0.0f, kMissingSize + 2.0f), &text);
	}
}

void Renderer::drawInstance(Graphics &g, const fui::Instance &instance, const fui::Matrix &parent, const fui::ColorTransform &parentColor)
{
	drawInstanceInternal(g, instance, parent, parentColor, nullptr, 0);
}

void Renderer::drawChildren(Graphics &g, const fui::Instance &clip, const fui::Matrix &world, const fui::ColorTransform &color)
{
	drawChildrenInternal(g, clip, world, color, nullptr, (uint8_t)(clip.flags & 3));
}

void Renderer::drawInstanceInternal(Graphics &g, const fui::Instance &instance, const fui::Matrix &parent, const fui::ColorTransform &parentColor, const Grid *grid, uint8_t parentFilter)
{
	fui::Matrix world = parent * instance.matrix;
	fui::ColorTransform color = parentColor * instance.colorTransform;
	if (color.alphaMult <= 0.0f && color.alphaAdd <= 0.0f)
		return;

	if (instance.isMissing())
	{
		drawMissing(g, instance.missingName, world);
		return;
	}

	const fui::File &file = *instance.object.file;
	uint8_t filter = parentFilter | (uint8_t)(instance.flags & 3);
	bool smooth = (filter & 1) != 0;
	switch (instance.object.type)
	{
	case fui::ObjectType::Shape:
		drawShape(g, file, instance.object.index, world, instance.matrix, color, smooth, grid);
		break;
	case fui::ObjectType::Bitmap:
		drawBitmap(g, file, instance.object.index, world, color, smooth);
		break;
	case fui::ObjectType::EditText:
		drawEditText(g, file, instance.object.index, world, color);
		break;
	case fui::ObjectType::Timeline:
	{
		const fui::Timeline *timeline = instance.timeline();
		float scaleX = sqrtf(instance.matrix.scaleX * instance.matrix.scaleX + instance.matrix.rotateSkew1 * instance.matrix.rotateSkew1);
		float scaleY = sqrtf(instance.matrix.rotateSkew0 * instance.matrix.rotateSkew0 + instance.matrix.scaleY * instance.matrix.scaleY);
		Grid childGrid = {};
		bool sliced = timeline && !timeline->record.rect.empty();
		if (sliced)
		{
			childGrid = { timeline->record.rect, instance.matrix };
			childGrid.matrix.scaleX = scaleX * m_wrapX;
			childGrid.matrix.scaleY = scaleY * m_wrapY;
		}
		float wrapX = m_wrapX, wrapY = m_wrapY;
		if (isGridWrapper(file, instance.object.index))
		{
			m_wrapX = scaleX;
			m_wrapY = scaleY;
		}
		drawChildrenInternal(g, instance, world, color, sliced ? &childGrid : nullptr, filter);
		m_wrapX = wrapX;
		m_wrapY = wrapY;
		break;
	}
	default:
		break;
	}
}

void Renderer::drawChildrenInternal(Graphics &g, const fui::Instance &clip, const fui::Matrix &world, const fui::ColorTransform &color, const Grid *grid, uint8_t filter)
{
	const auto &children = clip.children;
	for (size_t i = 0; i < children.size(); ++i)
	{
		const fui::Instance &child = *children[i];
		if (child.clipDepth == 0)
		{
			drawInstanceInternal(g, child, world, color, grid, filter);
			continue;
		}

		GraphicsPath mask(FillModeWinding);
		addMaskPath(mask, child, world);
		GraphicsState state = g.Save();
		g.ResetTransform();
		g.SetClip(&mask, CombineModeIntersect);
		size_t j = i + 1;
		for (; j < children.size() && children[j]->depth <= child.clipDepth; ++j)
			drawInstanceInternal(g, *children[j], world, color, grid, filter);
		g.Restore(state);
		i = j - 1;
	}
}

void Renderer::addMaskPath(GraphicsPath &path, const fui::Instance &instance, const fui::Matrix &parent) const
{
	fui::Matrix world = parent * instance.matrix;
	if (instance.isMissing())
		return;
	const fui::File &file = *instance.object.file;
	switch (instance.object.type)
	{
	case fui::ObjectType::Shape:
		addShapePath(path, file, instance.object.index, &world);
		break;
	case fui::ObjectType::Timeline:
		for (const auto &child : instance.children)
			addMaskPath(path, *child, world);
		break;
	default:
	{
		fui::Rect r = localBounds(instance);
		PointF corners[4];
		float xs[4] = { r.minX, r.maxX, r.maxX, r.minX };
		float ys[4] = { r.minY, r.minY, r.maxY, r.maxY };
		for (int k = 0; k < 4; ++k)
		{
			float x, y;
			world.apply(xs[k], ys[k], x, y);
			corners[k] = PointF(x, y);
		}
		path.AddPolygon(corners, 4);
		break;
	}
	}
}

fui::Rect Renderer::objectBounds(const fui::ObjectRef &object) const
{
	fui::Rect empty = { 0, 0, 0, 0 };
	if (!object.valid())
		return { 0.0f, kMissingSize, 0.0f, kMissingSize };
	const fui::File &file = *object.file;
	switch (object.type)
	{
	case fui::ObjectType::Shape:
		return file.shapes[object.index].record.rect;
	case fui::ObjectType::Bitmap:
	{
		const fui::Bitmap &b = file.bitmaps[object.index];
		return { 0.0f, (float)b.width, 0.0f, (float)b.height };
	}
	case fui::ObjectType::EditText:
	{
		const fui::EditText &t = file.edittexts[object.index];
		return { t.rect.minX, t.rect.maxX, 0.0f, t.rect.height() };
	}
	case fui::ObjectType::Timeline:
	{
		if (!m_resolver)
			return empty;
		std::unique_ptr<fui::Instance> instance = fui::makeInstance(object);
		fui::buildFrame(*instance, 0, *m_resolver, true);
		return childrenBounds(*instance);
	}
	default:
		return empty;
	}
}

fui::Rect Renderer::childrenBounds(const fui::Instance &clip) const
{
	bool first = true;
	fui::Rect out = { 0, 0, 0, 0 };
	for (const auto &child : clip.children)
	{
		fui::Rect r = child->matrix.transformRect(localBounds(*child));
		out = first ? r : unionRect(out, r);
		first = false;
	}
	return out;
}

fui::Rect Renderer::localBounds(const fui::Instance &instance) const
{
	if (instance.isTimeline())
		return childrenBounds(instance);
	return objectBounds(instance.object);
}

bool Renderer::hitShape(const fui::File &file, int shapeIndex, float x, float y) const
{
	const fui::Shape &shape = file.shapes[shapeIndex];
	const fui::Rect &r = shape.record.rect;
	if (x < r.minX || x > r.maxX || y < r.minY || y > r.maxY)
		return false;
	for (const fui::ShapeComponent &component : shape.components)
	{
		const std::vector<fui::Vert> &v = component.verts;
		for (size_t i = 0; i + 2 < v.size(); i += 3)
		{
			if (pointInTriangle(x, y, v[i], v[i + 1], v[i + 2]))
				return true;
		}
	}
	return false;
}

bool Renderer::hitTest(const fui::Instance &instance, const fui::Matrix &parent, float x, float y) const
{
	fui::Matrix world = parent * instance.matrix;
	if (instance.isTimeline())
	{
		for (const auto &child : instance.children)
		{
			if (hitTest(*child, world, x, y))
				return true;
		}
		return false;
	}

	float lx, ly;
	world.inverse().apply(x, y, lx, ly);
	if (!instance.isMissing() && instance.object.type == fui::ObjectType::Shape)
		return hitShape(*instance.object.file, instance.object.index, lx, ly);
	fui::Rect r = localBounds(instance);
	return lx >= r.minX && lx <= r.maxX && ly >= r.minY && ly <= r.maxY;
}

void Renderer::drawObjectPreview(Graphics &g, const fui::ObjectRef &object, const RectF &area)
{
	if (!object.valid() || !m_resolver || area.Width <= 2 || area.Height <= 2)
		return;
	std::unique_ptr<fui::Instance> instance = fui::makeInstance(object);
	if (object.type == fui::ObjectType::Timeline)
		fui::buildFrame(*instance, 0, *m_resolver, true);
	fui::Rect bounds = localBounds(*instance);
	float width = std::max(bounds.width(), 1.0f);
	float height = std::max(bounds.height(), 1.0f);
	float scale = std::min((area.Width - 8.0f) / width, (area.Height - 8.0f) / height);
	scale = std::min(scale, 4.0f);
	float offsetX = area.X + (area.Width - width * scale) * 0.5f - bounds.minX * scale;
	float offsetY = area.Y + (area.Height - height * scale) * 0.5f - bounds.minY * scale;
	fui::Matrix view = { scale, 0.0f, 0.0f, scale, offsetX, offsetY };

	GraphicsState state = g.Save();
	g.SetClip(area);
	g.SetSmoothingMode(SmoothingModeAntiAlias);
	instance->matrix = fui::Matrix::identity();
	drawInstance(g, *instance, view, fui::ColorTransform::identity());
	g.Restore(state);
}
