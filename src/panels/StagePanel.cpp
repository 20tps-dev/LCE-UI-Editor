#include "StagePanel.h"

#include "../app/Commands.h"
#include "../app/Editor.h"
#include "../app/Edits.h"
#include "../app/Util.h"
#include "../ui/Dialogs.h"
#include "../ui/Theme.h"
#include "../ui/Tooltip.h"

#include <windowsx.h>

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace
{

const float kPi = 3.14159265f;
const double kMinZoom = 0.04;
const double kMaxZoom = 32.0;

double steppedZoom(double zoom, int steps)
{
	int percent = (int)std::lround(zoom * 100.0);
	if (steps > 0)
		percent = percent / 10 * 10 + 10 * steps;
	else
		percent = (percent + 9) / 10 * 10 + 10 * steps;
	double result = std::max(10, std::min(percent, (int)(kMaxZoom * 100.0))) / 100.0;
	if ((steps > 0 && result <= zoom) || (steps < 0 && result >= zoom))
		return zoom;
	return result;
}
const COLORREF kSelectionBox = RGB(0, 153, 255);
const COLORREF kStageShadow = RGB(150, 150, 150);
const COLORREF kGridLine = RGB(222, 228, 236);

bool hasArea(const fui::Rect &rect)
{
	return rect.maxX >= rect.minX && rect.maxY >= rect.minY;
}

void drawScene(Renderer &renderer, Gdiplus::Graphics &g, fui::Instance &scene, const fui::Matrix &world, const std::set<int> *hidden)
{
	if (!hidden || hidden->empty())
	{
		renderer.drawChildren(g, scene, world, fui::ColorTransform::identity());
		return;
	}
	std::vector<std::unique_ptr<fui::Instance>> all;
	all.swap(scene.children);
	for (auto &child : all)
	{
		if (!hidden->count(child->depth))
			scene.children.push_back(std::move(child));
	}
	renderer.drawChildren(g, scene, world, fui::ColorTransform::identity());
	size_t next = 0;
	for (auto &slot : all)
	{
		if (!slot)
			slot = std::move(scene.children[next++]);
	}
	scene.children.swap(all);
}

void dottedRect(HDC hdc, const RECT &rect, COLORREF color)
{
	theme::dottedUnderline(hdc, rect.left, rect.right, rect.top, color);
	theme::dottedUnderline(hdc, rect.left, rect.right, rect.bottom - 1, color);
	for (int y = rect.top; y < rect.bottom; y += 2)
	{
		SetPixel(hdc, rect.left, y, color);
		SetPixel(hdc, rect.right - 1, y, color);
	}
}

bool selectable(Document &doc, const fui::Instance &child)
{
	return child.clipDepth == 0 && !doc.hiddenLayers().count(child.depth) && !doc.lockedLayers().count(child.depth);
}

fui::Color toColor(COLORREF color)
{
	return { GetRValue(color), GetGValue(color), GetBValue(color), 255 };
}

bool insidePolygon(const std::vector<fui::Vert> &polygon, float x, float y)
{
	bool inside = false;
	for (size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++)
	{
		const fui::Vert &a = polygon[i];
		const fui::Vert &b = polygon[j];
		if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x)
			inside = !inside;
	}
	return inside;
}

HPEN roundPen(COLORREF color, int width)
{
	LOGBRUSH brush = { BS_SOLID, color, 0 };
	return ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND, std::max(1, width), &brush, 0, nullptr);
}

}

StagePanel::StagePanel() : Panel(L"stage", L"Stage"), m_drag(Drag::None), m_dragStart{}, m_dragLast{}, m_dragHandle(Handle_None), m_dragDepth(-1),
	m_dragEdited(false), m_dragAdd(false), m_anchorX(0.0f), m_anchorY(0.0f), m_startX(0.0f), m_startY(0.0f), m_startBounds{},
	m_spaceDown(false), m_rightPan(false), m_wheel(0), m_cursorInside(false), m_cursorX(0.0f), m_cursorY(0.0f), m_hotTab(-1)
{
}

StagePanel::~StagePanel()
{
	releaseSceneCache();
}

void StagePanel::refresh(int changes)
{
	(void)changes;
	invalidate();
}

StagePanel::View &StagePanel::view()
{
	Document *doc = app().document();
	View &result = m_views[std::make_pair(doc, doc ? doc->currentTimeline() : 0)];
	if (!result.placed && doc)
	{
		result.placed = true;
		placeDefault();
	}
	return result;
}

RECT StagePanel::tabsRect() const
{
	RECT client = clientRect();
	return { 0, 0, client.right, theme::scale(24) };
}

RECT StagePanel::barRect() const
{
	RECT client = clientRect();
	int top = theme::scale(24);
	return { 0, top, client.right, top + theme::scale(26) };
}

RECT StagePanel::canvasRect() const
{
	RECT client = clientRect();
	RECT bar = barRect();
	return { 0, bar.bottom, client.right, std::max(bar.bottom, client.bottom) };
}

RECT StagePanel::zoomRect() const
{
	RECT bar = barRect();
	return { bar.right - theme::scale(78), bar.top + theme::scale(3), bar.right - theme::scale(6), bar.bottom - theme::scale(3) };
}

RECT StagePanel::tabCloseRect(const RECT &tab) const
{
	int size = theme::scale(14);
	int top = (tab.top + tab.bottom - size) / 2;
	return { tab.right - size - theme::scale(5), top, tab.right - theme::scale(5), top + size };
}

void StagePanel::layoutBars(HDC hdc)
{
	m_tabs.clear();
	RECT tabs = tabsRect();
	int x = theme::scale(2);
	for (int i = 0; i < app().documentCount(); ++i)
	{
		Document &doc = app().documentAt(i);
		std::wstring name = widen(doc.displayName()) + (doc.dirty ? L"*" : L"");
		int width = std::max(theme::scale(80), theme::textWidth(hdc, name) + theme::scale(40));
		m_tabs.push_back({ x, tabs.top + theme::scale(3), x + width, tabs.bottom });
		x += width + theme::scale(1);
	}

	m_crumbs.clear();
	Document *doc = app().document();
	if (!doc)
		return;
	RECT bar = barRect();
	x = theme::scale(8);
	if (!doc->contexts.empty())
		x += theme::scale(22);
	for (int level = 0; level <= (int)doc->contexts.size(); ++level)
	{
		std::wstring name = widen(doc->contextName(level));
		int width = theme::textWidth(hdc, name) + theme::scale(24);
		m_crumbs.push_back({ x, bar.top + theme::scale(3), x + width, bar.bottom - theme::scale(3) });
		x += width + theme::scale(10);
	}
}

void StagePanel::layoutBars()
{
	HDC hdc = GetDC(m_hwnd);
	layoutBars(hdc);
	ReleaseDC(m_hwnd, hdc);
}

void StagePanel::placeDefault()
{
	Document *doc = app().document();
	if (!doc)
		return;
	View &target = m_views[std::make_pair(doc, doc->currentTimeline())];
	RECT canvas = canvasRect();
	double width = canvas.right - canvas.left;
	double height = canvas.bottom - canvas.top;
	if (doc->contexts.empty())
	{
		fui::Rect stage = edits::stageRect(*doc);
		double fit = std::min((width - 40.0) / std::max(1.0f, stage.width()), (height - 40.0) / std::max(1.0f, stage.height()));
		target.zoom = std::max(kMinZoom, std::min(1.0, fit));
		target.x = canvas.left + (width - stage.width() * target.zoom) / 2.0 - stage.minX * target.zoom;
		target.y = canvas.top + (height - stage.height() * target.zoom) / 2.0 - stage.minY * target.zoom;
	}
	else
	{
		target.zoom = 1.0;
		target.x = canvas.left + width / 2.0;
		target.y = canvas.top + height / 2.0;
	}
}

void StagePanel::zoomAt(double zoom, POINT client)
{
	View &v = view();
	zoom = std::max(kMinZoom, std::min(zoom, kMaxZoom));
	double sx = (client.x - v.x) / v.zoom;
	double sy = (client.y - v.y) / v.zoom;
	v.zoom = zoom;
	v.x = client.x - sx * zoom;
	v.y = client.y - sy * zoom;
	invalidate();
	app().notify(Change_View);
}

void StagePanel::zoomBy(double factor)
{
	if (!app().document())
		return;
	RECT canvas = canvasRect();
	zoomAt(view().zoom * factor, { (canvas.left + canvas.right) / 2, (canvas.top + canvas.bottom) / 2 });
}

void StagePanel::zoomStep(int steps)
{
	if (!app().document())
		return;
	RECT canvas = canvasRect();
	zoomAt(steppedZoom(view().zoom, steps), { (canvas.left + canvas.right) / 2, (canvas.top + canvas.bottom) / 2 });
}

void StagePanel::setZoom(double zoom)
{
	if (!app().document())
		return;
	RECT canvas = canvasRect();
	zoomAt(zoom, { (canvas.left + canvas.right) / 2, (canvas.top + canvas.bottom) / 2 });
}

void StagePanel::fitStage()
{
	Document *doc = app().document();
	if (!doc)
		return;
	View &v = view();
	RECT canvas = canvasRect();
	fui::Rect stage = edits::stageRect(*doc);
	double width = canvas.right - canvas.left;
	double height = canvas.bottom - canvas.top;
	v.zoom = std::max(kMinZoom, std::min(kMaxZoom, std::min((width - 40.0) / std::max(1.0f, stage.width()), (height - 40.0) / std::max(1.0f, stage.height()))));
	v.x = canvas.left + (width - stage.width() * v.zoom) / 2.0 - stage.minX * v.zoom;
	v.y = canvas.top + (height - stage.height() * v.zoom) / 2.0 - stage.minY * v.zoom;
	invalidate();
	app().notify(Change_View);
}

void StagePanel::showAll()
{
	Document *doc = app().document();
	if (!doc || !doc->scene)
		return;
	fui::Rect bounds = { FLT_MAX, -FLT_MAX, FLT_MAX, -FLT_MAX };
	for (const auto &child : doc->scene->children)
	{
		fui::Rect rect = edits::instanceBounds(*doc, app().renderer(), child->depth);
		if (!hasArea(rect))
			continue;
		bounds.minX = std::min(bounds.minX, rect.minX);
		bounds.maxX = std::max(bounds.maxX, rect.maxX);
		bounds.minY = std::min(bounds.minY, rect.minY);
		bounds.maxY = std::max(bounds.maxY, rect.maxY);
	}
	if (!hasArea(bounds))
	{
		fitStage();
		return;
	}
	View &v = view();
	RECT canvas = canvasRect();
	double width = canvas.right - canvas.left;
	double height = canvas.bottom - canvas.top;
	v.zoom = std::max(kMinZoom, std::min(kMaxZoom, std::min((width - 40.0) / std::max(1.0f, bounds.width()), (height - 40.0) / std::max(1.0f, bounds.height()))));
	v.x = canvas.left + (width - bounds.width() * v.zoom) / 2.0 - bounds.minX * v.zoom;
	v.y = canvas.top + (height - bounds.height() * v.zoom) / 2.0 - bounds.minY * v.zoom;
	invalidate();
	app().notify(Change_View);
}

void StagePanel::forget(Document *doc)
{
	for (auto it = m_views.begin(); it != m_views.end();)
	{
		if (it->first.first == doc)
			it = m_views.erase(it);
		else
			++it;
	}
}

void StagePanel::toStage(POINT client, float &x, float &y)
{
	View &v = view();
	x = (float)((client.x - v.x) / v.zoom);
	y = (float)((client.y - v.y) / v.zoom);
}

POINT StagePanel::toClient(float x, float y)
{
	View &v = view();
	return { (LONG)std::lround(x * v.zoom + v.x), (LONG)std::lround(y * v.zoom + v.y) };
}

fui::Matrix StagePanel::worldMatrix()
{
	View &v = view();
	return { (float)v.zoom, 0.0f, 0.0f, (float)v.zoom, (float)v.x, (float)v.y };
}

bool StagePanel::cursorPosition(float &x, float &y) const
{
	if (!m_cursorInside)
		return false;
	x = m_cursorX;
	y = m_cursorY;
	return true;
}

void StagePanel::dropItem(const LibraryItem &item, POINT screen)
{
	Document *doc = app().document();
	if (!doc || !item.valid())
		return;
	if (item.file == &doc->file && item.type == fui::ObjectType::Timeline && item.index == doc->currentTimeline())
	{
		app().log(L"A symbol cannot be placed inside itself.");
		return;
	}
	POINT client = screen;
	ScreenToClient(m_hwnd, &client);
	float x, y;
	toStage(client, x, y);
	fui::Rect bounds = app().renderer().objectBounds(item.object());
	if (hasArea(bounds) && !bounds.empty())
	{
		x -= (bounds.minX + bounds.maxX) * 0.5f;
		y -= (bounds.minY + bounds.maxY) * 0.5f;
	}
	app().beginEdit();
	int depth = edits::placeItem(*doc, item, std::round(x), std::round(y));
	if (depth < 0)
	{
		app().log(L"Could not place " + widen(item.file->objectDisplayName(item.type, item.index)) + L".");
		return;
	}
	doc->select({ depth });
	app().edited(Change_Selection | Change_Frame | Change_Library);
	SetFocus(m_hwnd);
}

void StagePanel::paint(HDC hdc, const RECT &client)
{
	layoutBars(hdc);
	paintTabs(hdc);
	paintBar(hdc);
	paintCanvas(hdc);
	(void)client;
}

void StagePanel::paintTabs(HDC hdc)
{
	RECT tabs = tabsRect();
	theme::fill(hdc, tabs, theme::AppBack);
	for (int i = 0; i < (int)m_tabs.size(); ++i)
	{
		Document &doc = app().documentAt(i);
		RECT tab = m_tabs[i];
		bool active = i == app().activeIndex();
		COLORREF face = active ? theme::PanelBody : (i == m_hotTab ? theme::TabHot : theme::PanelHeader);
		theme::gradient(hdc, tab, theme::shade(face, active ? 26 : 18), active ? face : theme::shade(face, -8));
		RECT label = tab;
		label.left += theme::scale(8);
		label.right -= theme::scale(22);
		std::wstring name = widen(doc.displayName()) + (doc.dirty ? L"*" : L"");
		theme::text(hdc, name, label, active ? theme::Text : theme::PanelHeaderText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
		if (active || i == m_hotTab)
			theme::glyph(hdc, theme::Glyph::Close, tabCloseRect(tab), active ? theme::TextDim : theme::PanelHeaderText);
	}
}

void StagePanel::paintBar(HDC hdc)
{
	RECT bar = barRect();
	theme::gradient(hdc, bar, theme::shade(theme::PanelBody, 22), theme::shade(theme::PanelBody, -10));
	theme::line(hdc, bar.left, bar.bottom - 1, bar.right, bar.bottom - 1, theme::PanelBorder);
	Document *doc = app().document();
	if (!doc)
		return;
	if (!doc->contexts.empty())
	{
		RECT back = { theme::scale(6), bar.top + theme::scale(5), theme::scale(24), bar.bottom - theme::scale(5) };
		theme::glyph(hdc, theme::Glyph::Previous, back, theme::Text);
	}
	for (int level = 0; level < (int)m_crumbs.size(); ++level)
	{
		RECT crumb = m_crumbs[level];
		RECT icon = { crumb.left, crumb.top, crumb.left + theme::scale(18), crumb.bottom };
		theme::glyph(hdc, level == 0 ? theme::Glyph::Scene : theme::Glyph::Timeline, icon, theme::Text);
		RECT label = crumb;
		label.left += theme::scale(20);
		bool last = level == (int)m_crumbs.size() - 1;
		theme::text(hdc, widen(doc->contextName(level)), label, last ? theme::Text : theme::HotText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
		if (!last)
		{
			RECT arrow = { crumb.right, crumb.top, crumb.right + theme::scale(10), crumb.bottom };
			theme::glyph(hdc, theme::Glyph::Collapsed, arrow, theme::TextDim);
		}
	}

	RECT zoom = zoomRect();
	theme::fill(hdc, zoom, theme::FieldBack);
	theme::frame(hdc, zoom, theme::FieldBorder);
	RECT label = zoom;
	label.left += theme::scale(4);
	label.right -= theme::scale(14);
	wchar_t text[32];
	swprintf(text, 32, L"%g%%", std::round(view().zoom * 1000.0) / 10.0);
	theme::text(hdc, text, label, theme::Text, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
	RECT drop = { zoom.right - theme::scale(13), zoom.top, zoom.right - theme::scale(2), zoom.bottom };
	theme::glyph(hdc, theme::Glyph::Expanded, drop, theme::Text);
}

void StagePanel::releaseSceneCache()
{
	if (m_sceneDC)
	{
		SelectObject(m_sceneDC, m_sceneOld);
		DeleteDC(m_sceneDC);
		m_sceneDC = nullptr;
	}
	if (m_sceneBitmap)
	{
		DeleteObject(m_sceneBitmap);
		m_sceneBitmap = nullptr;
	}
	m_sceneSize = {};
	m_sceneDirty = true;
}

void StagePanel::paintCanvas(HDC hdc)
{
	RECT canvas = canvasRect();
	Document *doc = app().document();
	if (!doc)
	{
		theme::fill(hdc, canvas, theme::Pasteboard);
		theme::text(hdc, L"Open a FUI or SWF file (Ctrl+O) or an archive (Ctrl+Shift+O) to begin.", canvas, theme::TextDim,
			DT_CENTER | DT_VCENTER | DT_SINGLELINE);
		return;
	}
	if (canvas.bottom <= canvas.top)
	{
		theme::fill(hdc, canvas, theme::Pasteboard);
		return;
	}

	View &v = view();
	fui::Matrix world = worldMatrix();
	fui::Rect stage = edits::stageRect(*doc);
	POINT stageTopLeft = toClient(stage.minX, stage.minY);
	POINT stageBottomRight = toClient(stage.maxX, stage.maxY);
	RECT stageRect = { stageTopLeft.x, stageTopLeft.y, stageBottomRight.x, stageBottomRight.y };
	bool root = doc->contexts.empty();
	fui::Instance *preview = app().preview();
	fui::Instance *scene = preview ? preview : doc->scene.get();

	RECT client = clientRect();
	SceneKey key;
	key.doc = doc;
	key.scene = scene;
	key.zoom = v.zoom;
	key.x = v.x;
	key.y = v.y;
	key.client = client;
	key.canvas = canvas;
	key.grid = app().showGrid();
	key.pasteboard = app().showPasteboard();
	key.root = root;

	SIZE size = { std::max(1L, client.right), std::max(1L, client.bottom) };
	if (!m_sceneDC || m_sceneSize.cx != size.cx || m_sceneSize.cy != size.cy)
	{
		releaseSceneCache();
		m_sceneDC = CreateCompatibleDC(hdc);
		m_sceneBitmap = CreateCompatibleBitmap(hdc, size.cx, size.cy);
		m_sceneOld = SelectObject(m_sceneDC, m_sceneBitmap);
		m_sceneSize = size;
	}

	if (m_sceneDirty || !(key == m_sceneKey))
	{
		HDC layer = m_sceneDC;
		int layerSaved = SaveDC(layer);
		IntersectClipRect(layer, canvas.left, canvas.top, canvas.right, canvas.bottom);
		theme::fill(layer, canvas, theme::Pasteboard);
		if (root)
		{
			RECT shadow = stageRect;
			OffsetRect(&shadow, theme::scale(3), theme::scale(3));
			theme::fill(layer, shadow, kStageShadow);
			theme::fill(layer, stageRect, RGB(255, 255, 255));
		}

		if (key.grid)
		{
			double step = 10.0;
			while (step * v.zoom < 8.0)
				step *= 2.0;
			double left = root ? stage.minX : (canvas.left - v.x) / v.zoom;
			double right = root ? stage.maxX : (canvas.right - v.x) / v.zoom;
			double top = root ? stage.minY : (canvas.top - v.y) / v.zoom;
			double bottom = root ? stage.maxY : (canvas.bottom - v.y) / v.zoom;
			for (double gx = std::ceil(left / step) * step; gx <= right; gx += step)
			{
				int x = (int)std::lround(gx * v.zoom + v.x);
				theme::line(layer, x, (int)std::lround(top * v.zoom + v.y), x, (int)std::lround(bottom * v.zoom + v.y), kGridLine);
			}
			for (double gy = std::ceil(top / step) * step; gy <= bottom; gy += step)
			{
				int y = (int)std::lround(gy * v.zoom + v.y);
				theme::line(layer, (int)std::lround(left * v.zoom + v.x), y, (int)std::lround(right * v.zoom + v.x), y, kGridLine);
			}
		}

		if (scene)
		{
			Gdiplus::Graphics g(layer);
			Gdiplus::Rect canvasClip(canvas.left, canvas.top, canvas.right - canvas.left, canvas.bottom - canvas.top);
			g.SetClip(canvasClip);
			if (root && !key.pasteboard)
				g.SetClip(Gdiplus::Rect(stageRect.left, stageRect.top, stageRect.right - stageRect.left, stageRect.bottom - stageRect.top), Gdiplus::CombineModeIntersect);
			g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
			g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
			g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
			drawScene(app().renderer(), g, *scene, world, preview ? nullptr : &doc->hiddenLayers());
		}
		RestoreDC(layer, layerSaved);
		m_sceneKey = key;
		m_sceneDirty = false;
	}

	BitBlt(hdc, canvas.left, canvas.top, canvas.right - canvas.left, canvas.bottom - canvas.top, m_sceneDC, canvas.left, canvas.top, SRCCOPY);

	int saved = SaveDC(hdc);
	IntersectClipRect(hdc, canvas.left, canvas.top, canvas.right, canvas.bottom);
	if (!root)
	{
		POINT origin = toClient(0.0f, 0.0f);
		int arm = theme::scale(6);
		theme::line(hdc, origin.x - arm, origin.y, origin.x + arm + 1, origin.y, theme::Text);
		theme::line(hdc, origin.x, origin.y - arm, origin.x, origin.y + arm + 1, theme::Text);
	}
	if (!preview)
		paintOverlay(hdc);
	RestoreDC(hdc, saved);
}

bool StagePanel::selectionRect(RECT &out)
{
	Document *doc = app().document();
	if (!doc || doc->selection.empty())
		return false;
	fui::Rect bounds = edits::selectionBounds(*doc, app().renderer());
	if (!hasArea(bounds))
		return false;
	POINT a = toClient(bounds.minX, bounds.minY);
	POINT b = toClient(bounds.maxX, bounds.maxY);
	out = { a.x, a.y, b.x + 1, b.y + 1 };
	return true;
}

void StagePanel::paintOverlay(HDC hdc)
{
	Document *doc = app().document();
	if (!doc->scene)
		return;
	Renderer &renderer = app().renderer();
	if (app().showBounds())
	{
		for (const auto &child : doc->scene->children)
		{
			if (doc->hiddenLayers().count(child->depth))
				continue;
			fui::Rect bounds = edits::instanceBounds(*doc, renderer, child->depth);
			POINT a = toClient(bounds.minX, bounds.minY);
			POINT b = toClient(bounds.maxX, bounds.maxY);
			dottedRect(hdc, { a.x, a.y, b.x + 1, b.y + 1 }, theme::TextDim);
		}
	}

	for (int depth : doc->selection)
	{
		fui::Instance *child = doc->childAtDepth(depth);
		if (!child)
			continue;
		fui::Rect local = renderer.localBounds(*child);
		if (!hasArea(local))
			local = { -4.0f, 4.0f, -4.0f, 4.0f };
		float cx[4] = { local.minX, local.maxX, local.maxX, local.minX };
		float cy[4] = { local.minY, local.minY, local.maxY, local.maxY };
		POINT corners[5];
		for (int i = 0; i < 4; ++i)
		{
			float x, y;
			child->matrix.apply(cx[i], cy[i], x, y);
			corners[i] = toClient(x, y);
		}
		corners[4] = corners[0];
		HPEN pen = CreatePen(PS_SOLID, 1, kSelectionBox);
		HGDIOBJ old = SelectObject(hdc, pen);
		Polyline(hdc, corners, 5);
		SelectObject(hdc, old);
		DeleteObject(pen);
		POINT origin = toClient(child->matrix.translateX, child->matrix.translateY);
		int arm = theme::scale(3);
		theme::line(hdc, origin.x - arm, origin.y, origin.x + arm + 1, origin.y, theme::Text);
		theme::line(hdc, origin.x, origin.y - arm, origin.x, origin.y + arm + 1, theme::Text);
	}

	RECT box;
	if (app().tool() == Tool::Transform && selectionRect(box))
	{
		theme::frame(hdc, box, theme::Text);
		int half = theme::scale(3);
		POINT points[8] = {
			{ box.left, box.top }, { (box.left + box.right) / 2, box.top }, { box.right - 1, box.top }, { box.right - 1, (box.top + box.bottom) / 2 },
			{ box.right - 1, box.bottom - 1 }, { (box.left + box.right) / 2, box.bottom - 1 }, { box.left, box.bottom - 1 }, { box.left, (box.top + box.bottom) / 2 },
		};
		for (const POINT &p : points)
		{
			RECT handle = { p.x - half, p.y - half, p.x + half + 1, p.y + half + 1 };
			theme::fill(hdc, handle, RGB(255, 255, 255));
			theme::frame(hdc, handle, theme::Text);
		}
		POINT center = { (box.left + box.right) / 2, (box.top + box.bottom) / 2 };
		HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(WHITE_BRUSH));
		HGDIOBJ oldPen = SelectObject(hdc, GetStockObject(BLACK_PEN));
		Ellipse(hdc, center.x - half, center.y - half, center.x + half + 1, center.y + half + 1);
		SelectObject(hdc, oldPen);
		SelectObject(hdc, oldBrush);
	}

	if (m_drag == Drag::Marquee)
	{
		RECT marquee = { std::min(m_dragStart.x, m_dragLast.x), std::min(m_dragStart.y, m_dragLast.y),
			std::max(m_dragStart.x, m_dragLast.x) + 1, std::max(m_dragStart.y, m_dragLast.y) + 1 };
		dottedRect(hdc, marquee, theme::Text);
	}

	Editor &editor = app();
	Tool tool = editor.tool();
	double zoom = view().zoom;
	if (tool == Tool::Eraser && m_cursorInside)
	{
		POINT center = toClient(m_cursorX, m_cursorY);
		int radius = std::max(2, (int)std::lround(editor.brushSize() * 0.5 * zoom));
		HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
		HGDIOBJ oldPen = SelectObject(hdc, GetStockObject(BLACK_PEN));
		Ellipse(hdc, center.x - radius, center.y - radius, center.x + radius + 1, center.y + radius + 1);
		SelectObject(hdc, oldPen);
		SelectObject(hdc, oldBrush);
	}
	if (m_points.empty() || (m_drag != Drag::Draw && m_drag != Drag::Lasso && tool != Tool::Pen))
		return;
	bool closed = false;
	std::vector<fui::Vert> outline = m_drag == Drag::Lasso ? m_points : drawingOutline(tool, closed);
	std::vector<POINT> points;
	for (const fui::Vert &v : outline)
		points.push_back(toClient(v.x, v.y));
	if (tool == Tool::Pen && m_cursorInside)
		points.push_back(toClient(m_cursorX, m_cursorY));
	if (points.size() == 1)
		points.push_back({ points[0].x + 1, points[0].y });
	HPEN pen = nullptr;
	HBRUSH brush = nullptr;
	if (m_drag == Drag::Lasso)
		pen = CreatePen(PS_SOLID, 1, theme::Text);
	else if (tool == Tool::Brush)
		pen = roundPen(editor.fillColor(), (int)std::lround(editor.brushSize() * zoom));
	else if (editor.strokeEnabled())
		pen = roundPen(editor.strokeColor(), (int)std::lround(editor.strokeWidth() * zoom));
	else
		pen = CreatePen(PS_DOT, 1, theme::Text);
	if (closed && editor.fillEnabled() && tool != Tool::Brush)
		brush = CreateSolidBrush(editor.fillColor());
	HGDIOBJ oldPen = SelectObject(hdc, pen);
	HGDIOBJ oldBrush = SelectObject(hdc, brush ? (HGDIOBJ)brush : GetStockObject(NULL_BRUSH));
	if (closed)
		Polygon(hdc, points.data(), (int)points.size());
	else
		Polyline(hdc, points.data(), (int)points.size());
	if (m_drag == Drag::Lasso && points.size() > 2)
	{
		MoveToEx(hdc, points.back().x, points.back().y, nullptr);
		LineTo(hdc, points[0].x, points[0].y);
	}
	SelectObject(hdc, oldBrush);
	SelectObject(hdc, oldPen);
	if (brush)
		DeleteObject(brush);
	DeleteObject(pen);
	if (tool == Tool::Pen)
	{
		int half = theme::scale(3);
		for (const fui::Vert &v : m_points)
		{
			POINT p = toClient(v.x, v.y);
			RECT box = { p.x - half, p.y - half, p.x + half + 1, p.y + half + 1 };
			theme::fill(hdc, box, RGB(255, 255, 255));
			theme::frame(hdc, box, kSelectionBox);
		}
	}
}

void StagePanel::dragBox(Tool tool, float &x0, float &y0, float &x1, float &y1) const
{
	x0 = m_points.front().x;
	y0 = m_points.front().y;
	x1 = m_points.back().x;
	y1 = m_points.back().y;
	float dx = x1 - x0;
	float dy = y1 - y0;
	if (GetKeyState(VK_SHIFT) & 0x8000)
	{
		if (tool == Tool::Line)
		{
			float length = std::sqrt(dx * dx + dy * dy);
			float angle = std::round(std::atan2(dy, dx) / (kPi / 4.0f)) * (kPi / 4.0f);
			x1 = x0 + std::cos(angle) * length;
			y1 = y0 + std::sin(angle) * length;
		}
		else
		{
			float size = std::max(std::fabs(dx), std::fabs(dy));
			x1 = x0 + (dx < 0.0f ? -size : size);
			y1 = y0 + (dy < 0.0f ? -size : size);
		}
	}
	if (tool != Tool::Line && (GetKeyState(VK_MENU) & 0x8000))
	{
		x0 -= x1 - x0;
		y0 -= y1 - y0;
	}
	if (tool != Tool::Line)
	{
		if (x0 > x1)
			std::swap(x0, x1);
		if (y0 > y1)
			std::swap(y0, y1);
	}
}

std::vector<fui::Vert> StagePanel::drawingOutline(Tool tool, bool &closed) const
{
	closed = false;
	if (m_points.empty())
		return {};
	if (tool == Tool::Line || tool == Tool::Rectangle || tool == Tool::Oval)
	{
		float x0, y0, x1, y1;
		dragBox(tool, x0, y0, x1, y1);
		if (tool == Tool::Line)
			return { { x0, y0 }, { x1, y1 } };
		closed = true;
		return tool == Tool::Rectangle ? edits::rectangleOutline(x0, y0, x1, y1) : edits::ovalOutline(x0, y0, x1, y1);
	}
	return m_points;
}

void StagePanel::commitDrawing(Tool tool, bool closed)
{
	bool shapeClosed = false;
	std::vector<fui::Vert> outline = drawingOutline(tool, shapeClosed);
	m_points.clear();
	invalidate();
	closed = closed || shapeClosed;
	Document *doc = app().document();
	if (!doc || outline.size() < 2)
		return;
	fui::Rect bounds = { FLT_MAX, -FLT_MAX, FLT_MAX, -FLT_MAX };
	for (const fui::Vert &v : outline)
	{
		bounds.minX = std::min(bounds.minX, v.x);
		bounds.maxX = std::max(bounds.maxX, v.x);
		bounds.minY = std::min(bounds.minY, v.y);
		bounds.maxY = std::max(bounds.maxY, v.y);
	}
	if (bounds.maxX - bounds.minX < 0.5f && bounds.maxY - bounds.minY < 0.5f)
		return;
	Editor &editor = app();
	std::vector<edits::ShapeFill> fills;
	if (tool == Tool::Brush)
		fills.push_back({ toColor(editor.fillColor()), edits::strokeVerts(outline, editor.brushSize(), false) });
	else
	{
		if (closed && editor.fillEnabled())
			fills.push_back({ toColor(editor.fillColor()), edits::fillVerts(outline) });
		if (editor.strokeEnabled())
			fills.push_back({ toColor(editor.strokeColor()), edits::strokeVerts(outline, editor.strokeWidth(), closed) });
	}
	fills.erase(std::remove_if(fills.begin(), fills.end(), [](const edits::ShapeFill &fill) { return fill.verts.empty(); }), fills.end());
	if (fills.empty())
		return;
	editor.beginEdit();
	edits::addShape(*doc, fills);
	editor.edited(Change_Frame | Change_Library);
}

int StagePanel::hitInstance(float x, float y)
{
	Document *doc = app().document();
	if (!doc || !doc->scene)
		return -1;
	const auto &children = doc->scene->children;
	for (int i = (int)children.size() - 1; i >= 0; --i)
	{
		const fui::Instance &child = *children[i];
		if (selectable(*doc, child) && app().renderer().hitTest(child, fui::Matrix::identity(), x, y))
			return child.depth;
	}
	return -1;
}

int StagePanel::hitHandle(POINT client, bool &rotate)
{
	rotate = false;
	RECT box;
	if (app().tool() != Tool::Transform || !selectionRect(box))
		return Handle_None;
	POINT points[8] = {
		{ box.left, box.top }, { (box.left + box.right) / 2, box.top }, { box.right - 1, box.top }, { box.right - 1, (box.top + box.bottom) / 2 },
		{ box.right - 1, box.bottom - 1 }, { (box.left + box.right) / 2, box.bottom - 1 }, { box.left, box.bottom - 1 }, { box.left, (box.top + box.bottom) / 2 },
	};
	int grab = theme::scale(5);
	for (int i = 0; i < 8; ++i)
	{
		if (std::abs(client.x - points[i].x) <= grab && std::abs(client.y - points[i].y) <= grab)
			return i;
	}
	int reach = theme::scale(16);
	for (int i = 0; i < 8; i += 2)
	{
		if (std::abs(client.x - points[i].x) <= reach && std::abs(client.y - points[i].y) <= reach && !PtInRect(&box, client))
		{
			rotate = true;
			return i;
		}
	}
	return Handle_None;
}

void StagePanel::beginTransform(Drag kind, int handle, POINT client)
{
	Document *doc = app().document();
	m_drag = kind;
	m_dragHandle = handle;
	m_dragStart = client;
	m_dragLast = client;
	m_dragEdited = false;
	m_startBounds = edits::selectionBounds(*doc, app().renderer());
	m_startMatrices.clear();
	for (int depth : doc->selection)
	{
		if (fui::Instance *child = doc->childAtDepth(depth))
			m_startMatrices[depth] = child->matrix;
	}
	const fui::Rect &b = m_startBounds;
	float cx = (b.minX + b.maxX) * 0.5f;
	float cy = (b.minY + b.maxY) * 0.5f;
	float hx[8] = { b.minX, cx, b.maxX, b.maxX, b.maxX, cx, b.minX, b.minX };
	float hy[8] = { b.minY, b.minY, b.minY, cy, b.maxY, b.maxY, b.maxY, cy };
	if (kind == Drag::Rotate)
	{
		m_anchorX = cx;
		m_anchorY = cy;
		toStage(client, m_startX, m_startY);
	}
	else
	{
		int opposite = (handle + 4) % 8;
		m_anchorX = hx[opposite];
		m_anchorY = hy[opposite];
		m_startX = hx[handle];
		m_startY = hy[handle];
	}
}

void StagePanel::updateTransform(POINT client, bool constrain)
{
	Document *doc = app().document();
	if (!doc)
		return;
	if (!m_dragEdited)
	{
		if (std::abs(client.x - m_dragStart.x) < theme::scale(2) && std::abs(client.y - m_dragStart.y) < theme::scale(2))
			return;
		app().beginEdit();
		m_dragEdited = true;
	}
	float x, y;
	toStage(client, x, y);
	bool around = (GetKeyState(VK_MENU) & 0x8000) != 0;
	float ax = m_anchorX;
	float ay = m_anchorY;
	if (around && m_drag == Drag::Scale)
	{
		ax = (m_startBounds.minX + m_startBounds.maxX) * 0.5f;
		ay = (m_startBounds.minY + m_startBounds.maxY) * 0.5f;
	}

	fui::Matrix delta;
	if (m_drag == Drag::Rotate)
	{
		float angle = std::atan2(y - ay, x - ax) - std::atan2(m_startY - ay, m_startX - ax);
		if (constrain)
		{
			float step = kPi / 12.0f;
			angle = std::round(angle / step) * step;
		}
		delta = fui::Matrix::translation(ax, ay) * fui::Matrix::rotation(angle) * fui::Matrix::translation(-ax, -ay);
	}
	else
	{
		bool horizontal = m_dragHandle != Handle_Top && m_dragHandle != Handle_Bottom;
		bool vertical = m_dragHandle != Handle_Left && m_dragHandle != Handle_Right;
		float sx = 1.0f;
		float sy = 1.0f;
		if (horizontal && std::fabs(m_startX - ax) > 0.001f)
			sx = (x - ax) / (m_startX - ax);
		if (vertical && std::fabs(m_startY - ay) > 0.001f)
			sy = (y - ay) / (m_startY - ay);
		if (constrain && horizontal && vertical)
		{
			float s = std::max(std::fabs(sx), std::fabs(sy));
			sx = sx < 0.0f ? -s : s;
			sy = sy < 0.0f ? -s : s;
		}
		if (std::fabs(sx) < 0.001f)
			sx = 0.001f;
		if (std::fabs(sy) < 0.001f)
			sy = 0.001f;
		delta = fui::Matrix::translation(ax, ay) * fui::Matrix::scaling(sx, sy) * fui::Matrix::translation(-ax, -ay);
	}
	for (const auto &entry : m_startMatrices)
		edits::setMatrix(*doc, entry.first, delta * entry.second);
	invalidate();
	if (Panel *info = app().dock().panel(L"info"))
		info->refresh(Change_View);
}

void StagePanel::nudge(float dx, float dy)
{
	Document *doc = app().document();
	if (!doc || doc->selection.empty())
		return;
	app().beginEdit();
	edits::transformSelection(*doc, [dx, dy](const fui::Matrix &m) {
		fui::Matrix moved = m;
		moved.translateX += dx;
		moved.translateY += dy;
		return moved;
	});
	app().edited(Change_Selection);
}

void StagePanel::zoomMenu()
{
	HMENU menu = CreatePopupMenu();
	AppendMenuW(menu, MF_STRING, Cmd_ZoomFit, L"Fit in Window");
	AppendMenuW(menu, MF_STRING, Cmd_ShowAll, L"Show All");
	AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	const int percents[] = { 25, 50, 100, 200, 400, 800 };
	for (int i = 0; i < 6; ++i)
		AppendMenuW(menu, MF_STRING, 1 + i, (std::to_wstring(percents[i]) + L"%").c_str());
	RECT zoom = zoomRect();
	POINT at = { zoom.left, zoom.bottom };
	ClientToScreen(m_hwnd, &at);
	int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, at.x, at.y, 0, m_hwnd, nullptr);
	DestroyMenu(menu);
	if (chosen == Cmd_ZoomFit)
		fitStage();
	else if (chosen == Cmd_ShowAll)
		showAll();
	else if (chosen >= 1 && chosen <= 6)
		setZoom(percents[chosen - 1] / 100.0);
}

void StagePanel::setCursorFor(POINT client)
{
	RECT canvas = canvasRect();
	LPCWSTR cursor = IDC_ARROW;
	Document *doc = app().document();
	if (doc && PtInRect(&canvas, client))
	{
		Tool tool = app().tool();
		if (m_drag == Drag::Pan || tool == Tool::Hand || m_spaceDown)
			cursor = m_drag == Drag::Pan ? IDC_SIZEALL : IDC_HAND;
		else if (tool == Tool::Zoom)
			cursor = IDC_CROSS;
		else if (tool >= Tool::Lasso)
			cursor = tool == Tool::Text ? IDC_IBEAM : IDC_CROSS;
		else if (m_drag == Drag::Move)
			cursor = IDC_SIZEALL;
		else
		{
			bool rotate = false;
			int handle = m_drag == Drag::Scale || m_drag == Drag::Rotate ? m_dragHandle : hitHandle(client, rotate);
			if (m_drag == Drag::Rotate)
				rotate = true;
			if (handle != Handle_None)
			{
				static const LPCWSTR sizes[8] = { IDC_SIZENWSE, IDC_SIZENS, IDC_SIZENESW, IDC_SIZEWE, IDC_SIZENWSE, IDC_SIZENS, IDC_SIZENESW, IDC_SIZEWE };
				cursor = rotate ? IDC_CROSS : sizes[handle];
			}
			else
			{
				float x, y;
				toStage(client, x, y);
				if (hitInstance(x, y) >= 0)
					cursor = IDC_SIZEALL;
			}
		}
	}
	else
	{
		for (int i = 0; i + 1 < (int)m_crumbs.size(); ++i)
		{
			if (PtInRect(&m_crumbs[i], client))
				cursor = IDC_HAND;
		}
	}
	SetCursor(LoadCursorW(nullptr, cursor));
}

LRESULT StagePanel::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_SIZE:
	{
		Document *doc = app().document();
		if (doc && !m_views[std::make_pair(doc, doc->currentTimeline())].placed)
			view();
		break;
	}
	case WM_SETCURSOR:
		if (LOWORD(lParam) == HTCLIENT)
		{
			POINT point;
			GetCursorPos(&point);
			ScreenToClient(m_hwnd, &point);
			setCursorFor(point);
			return TRUE;
		}
		break;
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		SetFocus(m_hwnd);
		layoutBars();
		for (int i = 0; i < (int)m_tabs.size(); ++i)
		{
			if (!PtInRect(&m_tabs[i], point))
				continue;
			RECT close = tabCloseRect(m_tabs[i]);
			if (PtInRect(&close, point))
				app().closeDocument(i);
			else if (i != app().activeIndex())
				app().activate(i);
			return 0;
		}
		Document *doc = app().document();
		if (!doc)
			return 0;
		RECT bar = barRect();
		if (PtInRect(&bar, point))
		{
			RECT zoom = zoomRect();
			if (PtInRect(&zoom, point))
			{
				zoomMenu();
				return 0;
			}
			if (!doc->contexts.empty() && point.x < theme::scale(26))
			{
				app().stopPlayback();
				doc->exitTo((int)doc->contexts.size() - 1);
				app().notify(Change_All);
				return 0;
			}
			for (int level = 0; level + 1 < (int)m_crumbs.size(); ++level)
			{
				if (PtInRect(&m_crumbs[level], point))
				{
					app().stopPlayback();
					doc->exitTo(level);
					app().notify(Change_All);
					return 0;
				}
			}
			return 0;
		}

		RECT canvas = canvasRect();
		if (!PtInRect(&canvas, point))
			return 0;
		if (app().playing())
			app().stopPlayback();
		float x, y;
		toStage(point, x, y);
		Tool tool = app().tool();
		bool shift = (wParam & MK_SHIFT) != 0;

		if (tool == Tool::Hand || m_spaceDown)
		{
			m_drag = Drag::Pan;
			m_dragStart = point;
			m_panStart = view();
			SetCapture(m_hwnd);
			setCursorFor(point);
			return 0;
		}
		if (tool == Tool::Zoom)
		{
			bool out = (GetKeyState(VK_MENU) & 0x8000) != 0;
			zoomAt(steppedZoom(view().zoom, out ? -1 : 1), point);
			return 0;
		}
		if (tool != Tool::Pen)
			m_points.clear();
		switch (tool)
		{
		case Tool::Pen:
		{
			if (!m_points.empty())
			{
				POINT first = toClient(m_points.front().x, m_points.front().y);
				int snap = theme::scale(5);
				if (m_points.size() > 2 && std::abs(point.x - first.x) <= snap && std::abs(point.y - first.y) <= snap)
				{
					commitDrawing(tool, true);
					return 0;
				}
				if (message == WM_LBUTTONDBLCLK)
				{
					commitDrawing(tool, false);
					return 0;
				}
			}
			m_points.push_back({ x, y });
			invalidateOverlay();
			return 0;
		}
		case Tool::Line:
		case Tool::Rectangle:
		case Tool::Oval:
		case Tool::Pencil:
		case Tool::Brush:
		case Tool::Lasso:
			m_drag = tool == Tool::Lasso ? Drag::Lasso : Drag::Draw;
			m_dragStart = point;
			m_dragLast = point;
			m_dragAdd = shift;
			m_startSelection = shift ? doc->selection : std::vector<int>();
			m_points.push_back({ x, y });
			SetCapture(m_hwnd);
			invalidateOverlay();
			return 0;
		case Tool::Eraser:
			m_drag = Drag::Erase;
			app().beginEdit();
			m_dragEdited = edits::erase(*doc, x, y, app().brushSize() * 0.5f);
			SetCapture(m_hwnd);
			invalidate();
			return 0;
		case Tool::Text:
		{
			std::wstring value;
			if (!dialogs::input(GetAncestor(m_hwnd, GA_ROOT), L"Text Tool", L"Text:", value) || value.empty())
				return 0;
			app().beginEdit();
			int depth = edits::addText(*doc, x, y, toColor(app().fillColor()), narrow(value));
			if (depth >= 0)
				doc->select({ depth });
			app().edited(Change_Selection | Change_Frame | Change_Library);
			return 0;
		}
		case Tool::PaintBucket:
		case Tool::Eyedropper:
		{
			int depth = hitInstance(x, y);
			fui::Color color;
			if (depth < 0 || !edits::sampleColor(*doc, depth, x, y, color))
				return 0;
			if (tool == Tool::Eyedropper)
			{
				app().setFillColor(RGB(color.r, color.g, color.b), true);
				app().setTool(Tool::PaintBucket);
				return 0;
			}
			app().beginEdit();
			edits::recolor(*doc, depth, x, y, toColor(app().fillColor()));
			app().edited(Change_Library);
			return 0;
		}
		default:
			break;
		}

		if (message == WM_LBUTTONDBLCLK)
		{
			int depth = hitInstance(x, y);
			fui::Instance *child = depth >= 0 ? doc->childAtDepth(depth) : nullptr;
			if (child && child->isTimeline())
			{
				if (child->object.file == &doc->file)
					app().editSymbol(child->object.index);
				else
					app().log(L"\"" + widen(child->object.file->objectDisplayName(child->object.type, child->object.index)) +
						L"\" lives in a library file. Open that file to edit it.");
				return 0;
			}
			if (child && !child->isMissing() && child->object.type == fui::ObjectType::EditText && child->object.file == &doc->file)
			{
				doc->select({ depth });
				app().notify(Change_Selection);
				app().command(Cmd_TextEdit);
				return 0;
			}
			if (!child && !doc->contexts.empty())
			{
				doc->exitTo((int)doc->contexts.size() - 1);
				app().notify(Change_All);
				return 0;
			}
		}

		bool rotate = false;
		int handle = hitHandle(point, rotate);
		if (handle != Handle_None)
		{
			beginTransform(rotate ? Drag::Rotate : Drag::Scale, handle, point);
			SetCapture(m_hwnd);
			return 0;
		}

		int depth = hitInstance(x, y);
		m_dragStart = point;
		m_dragLast = point;
		m_dragEdited = false;
		m_dragDepth = depth;
		if (depth >= 0)
		{
			std::vector<int> selection = doc->selection;
			if (shift)
			{
				auto it = std::find(selection.begin(), selection.end(), depth);
				if (it != selection.end())
					selection.erase(it);
				else
					selection.push_back(depth);
				if (selection.empty())
					doc->clearSelection();
				else
					doc->select(selection);
				app().notify(Change_Selection);
				if (!doc->isSelected(depth))
					return 0;
			}
			else if (!doc->isSelected(depth))
			{
				doc->select({ depth });
				app().notify(Change_Selection);
			}
			m_startMatrices.clear();
			for (int selected : doc->selection)
			{
				if (fui::Instance *child = doc->childAtDepth(selected))
					m_startMatrices[selected] = child->matrix;
			}
			m_drag = Drag::Pending;
		}
		else
		{
			m_startSelection = shift ? doc->selection : std::vector<int>();
			if (!shift && doc->selectionKind != SelectionKind::None)
			{
				doc->clearSelection();
				app().notify(Change_Selection);
			}
			m_drag = Drag::Marquee;
			m_dragAdd = shift;
		}
		SetCapture(m_hwnd);
		return 0;
	}
	case WM_MBUTTONDOWN:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		layoutBars();
		for (int i = 0; i < (int)m_tabs.size(); ++i)
		{
			if (PtInRect(&m_tabs[i], point))
			{
				app().closeDocument(i);
				return 0;
			}
		}
		RECT canvas = canvasRect();
		if (app().document() && PtInRect(&canvas, point))
		{
			m_drag = Drag::Pan;
			m_dragStart = point;
			m_panStart = view();
			SetCapture(m_hwnd);
		}
		return 0;
	}
	case WM_RBUTTONDOWN:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		RECT canvas = canvasRect();
		if (!app().document() || !PtInRect(&canvas, point) || m_drag != Drag::None)
			break;
		SetFocus(m_hwnd);
		tooltip::hide();
		m_drag = Drag::Pan;
		m_rightPan = true;
		m_dragStart = point;
		m_panStart = view();
		SetCapture(m_hwnd);
		return 0;
	}
	case WM_RBUTTONUP:
	{
		if (!m_rightPan)
			break;
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		bool moved = std::abs(point.x - m_dragStart.x) > theme::scale(3) || std::abs(point.y - m_dragStart.y) > theme::scale(3);
		m_rightPan = false;
		m_drag = Drag::None;
		if (GetCapture() == m_hwnd)
			ReleaseCapture();
		setCursorFor(point);
		if (moved)
		{
			app().notify(Change_View);
			return 0;
		}
		View &v = view();
		v.x = m_panStart.x;
		v.y = m_panStart.y;
		POINT screen = point;
		ClientToScreen(m_hwnd, &screen);
		SendMessageW(m_hwnd, WM_CONTEXTMENU, (WPARAM)m_hwnd, MAKELPARAM(screen.x, screen.y));
		return 0;
	}
	case WM_MOUSEMOVE:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, m_hwnd, 0 };
		TrackMouseEvent(&track);

		int hot = -1;
		for (int i = 0; i < (int)m_tabs.size(); ++i)
		{
			if (PtInRect(&m_tabs[i], point))
				hot = i;
		}
		if (m_rightPan && m_drag == Drag::Pan)
			setCursorFor(point);
		std::wstring tip;
		if (hot >= 0 && hot < app().documentCount())
		{
			Document &tabDoc = app().documentAt(hot);
			tip = tabDoc.path.empty() ? widen(tabDoc.displayName()) + L" (not saved yet)" : tabDoc.path;
			if (tabDoc.fromArchive())
				tip = tabDoc.archivePath + L" > " + widen(tabDoc.archiveEntry);
			tip += L"\nMiddle-click to close";
		}
		else if (m_drag == Drag::None && app().document())
		{
			RECT area = canvasRect();
			if (PtInRect(&area, point))
			{
				Document *hoverDoc = app().document();
				float hx, hy;
				toStage(point, hx, hy);
				int depth = hitInstance(hx, hy);
				fui::Instance *child = depth >= 0 ? hoverDoc->childAtDepth(depth) : nullptr;
				if (child)
				{
					std::wstring kind = child->isMissing() ? L"Missing library item \"" + widen(child->missingName) + L"\""
						: widen(fui::objectTypeName(child->object.type)) + L": " +
							widen(child->object.file->objectDisplayName(child->object.type, child->object.index));
					tip = (child->name.empty() ? L"<no instance name>" : widen(child->name)) + L"\n" + kind + L"\nDepth " + std::to_wstring(depth);
				}
			}
		}
		tooltip::hover(m_hwnd, tip);
		if (hot != m_hotTab)
		{
			m_hotTab = hot;
			RECT tabs = tabsRect();
			InvalidateRect(m_hwnd, &tabs, FALSE);
		}

		Document *doc = app().document();
		RECT canvas = canvasRect();
		bool inside = doc && PtInRect(&canvas, point);
		if (inside)
			toStage(point, m_cursorX, m_cursorY);
		if (inside || m_cursorInside)
		{
			m_cursorInside = inside;
			if (Panel *info = app().dock().panel(L"info"))
				info->refresh(Change_View);
		}
		if (!doc)
			return 0;

		switch (m_drag)
		{
		case Drag::Pan:
		{
			View &v = view();
			v.x = m_panStart.x + (point.x - m_dragStart.x);
			v.y = m_panStart.y + (point.y - m_dragStart.y);
			invalidate();
			break;
		}
		case Drag::Pending:
			if (std::abs(point.x - m_dragStart.x) < theme::scale(3) && std::abs(point.y - m_dragStart.y) < theme::scale(3))
				break;
			app().beginEdit();
			m_dragEdited = true;
			m_drag = Drag::Move;
		case Drag::Move:
		{
			View &v = view();
			float dx = (float)((point.x - m_dragStart.x) / v.zoom);
			float dy = (float)((point.y - m_dragStart.y) / v.zoom);
			if (wParam & MK_SHIFT)
			{
				if (std::fabs(dx) > std::fabs(dy))
					dy = 0.0f;
				else
					dx = 0.0f;
			}
			if (v.zoom <= 1.0)
			{
				dx = std::round(dx);
				dy = std::round(dy);
			}
			for (const auto &entry : m_startMatrices)
			{
				fui::Matrix moved = entry.second;
				moved.translateX += dx;
				moved.translateY += dy;
				edits::setMatrix(*doc, entry.first, moved);
			}
			invalidate();
			break;
		}
		case Drag::Marquee:
			m_dragLast = point;
			invalidateOverlay();
			break;
		case Drag::Draw:
		case Drag::Lasso:
		{
			float sx, sy;
			toStage(point, sx, sy);
			Tool tool = app().tool();
			if (m_drag == Drag::Draw && (tool == Tool::Line || tool == Tool::Rectangle || tool == Tool::Oval))
			{
				if (m_points.size() < 2)
					m_points.push_back({ sx, sy });
				else
					m_points.back() = { sx, sy };
			}
			else if (std::abs(point.x - m_dragLast.x) + std::abs(point.y - m_dragLast.y) >= 2)
			{
				m_points.push_back({ sx, sy });
				m_dragLast = point;
			}
			invalidateOverlay();
			break;
		}
		case Drag::Erase:
		{
			float sx, sy;
			toStage(point, sx, sy);
			if (edits::erase(*doc, sx, sy, app().brushSize() * 0.5f))
				m_dragEdited = true;
			invalidate();
			break;
		}
		case Drag::Scale:
		case Drag::Rotate:
			updateTransform(point, (wParam & MK_SHIFT) != 0);
			break;
		default:
			if (inside && (app().tool() == Tool::Eraser || (app().tool() == Tool::Pen && !m_points.empty())))
				invalidateOverlay();
			break;
		}
		return 0;
	}
	case WM_MOUSELEAVE:
		tooltip::hover(m_hwnd, L"");
		if (m_hotTab >= 0)
		{
			m_hotTab = -1;
			invalidateOverlay();
		}
		if (m_cursorInside)
		{
			m_cursorInside = false;
			if (Panel *info = app().dock().panel(L"info"))
				info->refresh(Change_View);
		}
		return 0;
	case WM_LBUTTONUP:
	case WM_MBUTTONUP:
	{
		Drag drag = m_drag;
		m_drag = Drag::None;
		if (GetCapture() == m_hwnd)
			ReleaseCapture();
		Document *doc = app().document();
		if (!doc)
			return 0;
		if (drag == Drag::Marquee)
		{
			float x0, y0, x1, y1;
			toStage(m_dragStart, x0, y0);
			toStage(m_dragLast, x1, y1);
			fui::Rect area = { std::min(x0, x1), std::max(x0, x1), std::min(y0, y1), std::max(y0, y1) };
			std::vector<int> selection = m_startSelection;
			if (doc->scene && (std::abs(m_dragLast.x - m_dragStart.x) > 1 || std::abs(m_dragLast.y - m_dragStart.y) > 1))
			{
				for (const auto &child : doc->scene->children)
				{
					if (!selectable(*doc, *child))
						continue;
					fui::Rect bounds = edits::instanceBounds(*doc, app().renderer(), child->depth);
					bool overlaps = bounds.minX <= area.maxX && bounds.maxX >= area.minX && bounds.minY <= area.maxY && bounds.maxY >= area.minY;
					if (overlaps && std::find(selection.begin(), selection.end(), child->depth) == selection.end())
						selection.push_back(child->depth);
				}
			}
			if (selection.empty())
				doc->clearSelection();
			else
				doc->select(selection);
			app().notify(Change_Selection);
			invalidate();
		}
		else if (drag == Drag::Draw)
		{
			commitDrawing(app().tool(), false);
		}
		else if (drag == Drag::Lasso)
		{
			std::vector<fui::Vert> polygon;
			polygon.swap(m_points);
			std::vector<int> selection = m_startSelection;
			if (doc->scene && polygon.size() > 2)
			{
				for (const auto &child : doc->scene->children)
				{
					if (!selectable(*doc, *child))
						continue;
					fui::Rect bounds = edits::instanceBounds(*doc, app().renderer(), child->depth);
					if (insidePolygon(polygon, (bounds.minX + bounds.maxX) * 0.5f, (bounds.minY + bounds.maxY) * 0.5f) &&
						std::find(selection.begin(), selection.end(), child->depth) == selection.end())
						selection.push_back(child->depth);
				}
			}
			if (selection.empty())
				doc->clearSelection();
			else
				doc->select(selection);
			app().notify(Change_Selection);
			invalidate();
		}
		else if (drag == Drag::Erase)
		{
			if (m_dragEdited)
				doc->clearSelection();
			m_dragEdited = false;
			app().edited(Change_Selection | Change_Library);
		}
		else if (drag == Drag::Pending)
		{
			if (!(wParam & MK_SHIFT) && doc->selection.size() > 1 && m_dragDepth >= 0)
			{
				doc->select({ m_dragDepth });
				app().notify(Change_Selection);
			}
		}
		else if ((drag == Drag::Move || drag == Drag::Scale || drag == Drag::Rotate) && m_dragEdited)
		{
			m_dragEdited = false;
			app().edited(Change_Selection);
		}
		else if (drag == Drag::Pan)
		{
			app().notify(Change_View);
		}
		return 0;
	}
	case WM_CAPTURECHANGED:
		if ((HWND)lParam != m_hwnd && m_drag != Drag::None)
		{
			Drag drag = m_drag;
			m_drag = Drag::None;
			m_rightPan = false;
			if ((drag == Drag::Move || drag == Drag::Scale || drag == Drag::Rotate || drag == Drag::Erase) && m_dragEdited)
			{
				m_dragEdited = false;
				app().edited(Change_Selection);
			}
			m_points.clear();
			invalidate();
		}
		return 0;
	case WM_MOUSEWHEEL:
	{
		Document *doc = app().document();
		if (!doc)
			return 0;
		int delta = GET_WHEEL_DELTA_WPARAM(wParam);
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		ScreenToClient(m_hwnd, &point);
		WORD keys = GET_KEYSTATE_WPARAM(wParam);
		if (keys & MK_CONTROL)
		{
			m_wheel += delta;
			int steps = m_wheel / WHEEL_DELTA;
			m_wheel -= steps * WHEEL_DELTA;
			if (steps)
				zoomAt(steppedZoom(view().zoom, steps), point);
			return 0;
		}
		View &v = view();
		double step = delta / (double)WHEEL_DELTA * theme::scale(48);
		if (keys & MK_SHIFT)
			v.x += step;
		else
			v.y += step;
		invalidate();
		return 0;
	}
	case WM_MOUSEHWHEEL:
	{
		if (!app().document())
			return 0;
		view().x -= GET_WHEEL_DELTA_WPARAM(wParam) / (double)WHEEL_DELTA * theme::scale(48);
		invalidate();
		return 0;
	}
	case WM_KEYDOWN:
	{
		float step = (GetKeyState(VK_SHIFT) & 0x8000) ? 10.0f : 1.0f;
		switch (wParam)
		{
		case VK_LEFT: nudge(-step, 0.0f); return 0;
		case VK_RIGHT: nudge(step, 0.0f); return 0;
		case VK_UP: nudge(0.0f, -step); return 0;
		case VK_DOWN: nudge(0.0f, step); return 0;
		case VK_ESCAPE:
			if (!m_points.empty() && app().tool() == Tool::Pen)
			{
				commitDrawing(Tool::Pen, false);
				return 0;
			}
			if (Document *doc = app().document())
			{
				doc->clearSelection();
				app().notify(Change_Selection);
			}
			return 0;
		case VK_SPACE:
			if (!m_spaceDown)
			{
				m_spaceDown = true;
				POINT point;
				GetCursorPos(&point);
				ScreenToClient(m_hwnd, &point);
				setCursorFor(point);
			}
			return 0;
		}
		break;
	}
	case WM_KEYUP:
		if (wParam == VK_SPACE)
		{
			m_spaceDown = false;
			POINT point;
			GetCursorPos(&point);
			ScreenToClient(m_hwnd, &point);
			setCursorFor(point);
			return 0;
		}
		break;
	case WM_KILLFOCUS:
		m_spaceDown = false;
		break;
	case WM_GETDLGCODE:
		return DLGC_WANTARROWS | DLGC_WANTCHARS;
	case WM_CONTEXTMENU:
	{
		Document *doc = app().document();
		if (!doc)
			return 0;
		POINT screen = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		POINT point = screen;
		ScreenToClient(m_hwnd, &point);
		RECT canvas = canvasRect();
		if (!PtInRect(&canvas, point))
			return 0;
		float x, y;
		toStage(point, x, y);
		int depth = hitInstance(x, y);
		if (depth >= 0 && !doc->isSelected(depth))
		{
			doc->select({ depth });
			app().notify(Change_Selection);
		}
		HMENU menu = CreatePopupMenu();
		struct Entry
		{
			int command;
			const wchar_t *text;
		};
		const Entry entries[] = {
			{ Cmd_EditSymbol, L"Edit Symbol" }, { Cmd_TextEdit, L"Edit Text..." }, { Cmd_InstanceName, L"Instance Name..." }, { 0, nullptr },
			{ Cmd_ScaleRotate, L"Scale and Rotate..." }, { Cmd_Rotate90CW, L"Rotate 90° CW" }, { Cmd_Rotate90CCW, L"Rotate 90° CCW" },
			{ Cmd_FlipHorizontal, L"Flip Horizontal" }, { Cmd_FlipVertical, L"Flip Vertical" }, { Cmd_RemoveTransform, L"Remove Transform" }, { 0, nullptr },
			{ Cmd_BringToFront, L"Bring to Front" }, { Cmd_BringForward, L"Bring Forward" }, { Cmd_SendBackward, L"Send Backward" },
			{ Cmd_SendToBack, L"Send to Back" }, { 0, nullptr }, { Cmd_Delete, L"Delete" }, { Cmd_SelectAll, L"Select All" },
		};
		for (const Entry &entry : entries)
		{
			if (!entry.text)
				AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
			else
				AppendMenuW(menu, MF_STRING | (app().enabled(entry.command) ? 0 : MF_GRAYED), entry.command, entry.text);
		}
		int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, m_hwnd, nullptr);
		DestroyMenu(menu);
		if (chosen)
			app().command(chosen);
		return 0;
	}
	default:
		break;
	}
	return Panel::handle(message, wParam, lParam);
}
