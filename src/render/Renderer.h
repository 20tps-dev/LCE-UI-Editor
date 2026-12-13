#pragma once

#include "../fui/Scene.h"

#include <windows.h>
#include <gdiplus.h>

#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class Renderer
{
public:
	Renderer();
	~Renderer();

	void setResolver(const fui::Resolver *resolver) { m_resolver = resolver; }
	void setShowMissing(bool show) { m_showMissing = show; }

	void drawInstance(Gdiplus::Graphics &g, const fui::Instance &instance, const fui::Matrix &parent, const fui::ColorTransform &parentColor);
	void drawChildren(Gdiplus::Graphics &g, const fui::Instance &clip, const fui::Matrix &world, const fui::ColorTransform &color);
	void drawObjectPreview(Gdiplus::Graphics &g, const fui::ObjectRef &object, const Gdiplus::RectF &area);

	fui::Rect localBounds(const fui::Instance &instance) const;
	fui::Rect objectBounds(const fui::ObjectRef &object) const;
	bool hitTest(const fui::Instance &instance, const fui::Matrix &parent, float x, float y) const;

	Gdiplus::Bitmap *bitmap(const fui::File *file, int index);
	Gdiplus::FontFamily *fontFamily(const fui::File *file, int fontId);
	void trimCache();

	static Gdiplus::Matrix toGdi(const fui::Matrix &m);
	static std::wstring editTextPlain(const fui::EditText &text);

private:
	struct Grid
	{
		fui::Rect rect;
		fui::Matrix matrix;
	};

	struct CachedBitmap
	{
		std::unique_ptr<Gdiplus::Bitmap> image;
		std::vector<uint32_t> pixels;
		bool used;
	};

	struct CachedPath
	{
		const fui::Vert *data;
		size_t count;
		uint64_t hash;
		std::unique_ptr<Gdiplus::GraphicsPath> path;
		bool used;
	};

	Gdiplus::GraphicsPath *componentPath(const fui::ShapeComponent &component);

	void drawShape(Gdiplus::Graphics &g, const fui::File &file, int shapeIndex, const fui::Matrix &world, const fui::Matrix &local, const fui::ColorTransform &color, bool smooth, const Grid *grid);
	void drawBitmap(Gdiplus::Graphics &g, const fui::File &file, int bitmapIndex, const fui::Matrix &world, const fui::ColorTransform &color, bool smooth);
	void drawEditText(Gdiplus::Graphics &g, const fui::File &file, int textIndex, const fui::Matrix &world, const fui::ColorTransform &color);
	void drawMissing(Gdiplus::Graphics &g, const std::string &name, const fui::Matrix &world);
	void drawInstanceInternal(Gdiplus::Graphics &g, const fui::Instance &instance, const fui::Matrix &parent, const fui::ColorTransform &parentColor, const Grid *grid, uint8_t parentFilter);
	void drawChildrenInternal(Gdiplus::Graphics &g, const fui::Instance &clip, const fui::Matrix &world, const fui::ColorTransform &color, const Grid *grid, uint8_t filter);
	void addMaskPath(Gdiplus::GraphicsPath &path, const fui::Instance &instance, const fui::Matrix &parent) const;
	void addShapePath(Gdiplus::GraphicsPath &path, const fui::File &file, int shapeIndex, const fui::Matrix *transform) const;
	bool hitShape(const fui::File &file, int shapeIndex, float x, float y) const;
	fui::Rect childrenBounds(const fui::Instance &clip) const;

	const fui::Resolver *m_resolver;
	bool m_showMissing;
	float m_wrapX;
	float m_wrapY;
	std::map<std::pair<const uint8_t *, int>, CachedBitmap> m_bitmaps;
	std::unordered_map<const fui::ShapeComponent *, CachedPath> m_paths;
	std::vector<std::unique_ptr<Gdiplus::PrivateFontCollection>> m_fontCollections;
	std::unique_ptr<Gdiplus::FontFamily[]> m_families;
	std::unique_ptr<Gdiplus::FontFamily> m_fallback;
};
