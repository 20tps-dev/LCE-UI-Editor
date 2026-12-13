#pragma once

#include "../app/Document.h"
#include "../ui/Panel.h"

#include <map>
#include <vector>

enum class Tool;

class StagePanel : public Panel
{
public:
	StagePanel();
	~StagePanel() override;

	void refresh(int changes) override;
	bool headerless() const override { return true; }
	SIZE preferredSize() const override { return { 640, 480 }; }

	void zoomBy(double factor);
	void zoomStep(int steps);
	void setZoom(double zoom);
	void fitStage();
	void showAll();
	void forget(Document *doc);
	void dropItem(const LibraryItem &item, POINT screen);
	bool cursorPosition(float &x, float &y) const;

protected:
	void paint(HDC hdc, const RECT &client) override;
	LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam) override;

private:
	struct View
	{
		double zoom = 1.0;
		double x = 0.0;
		double y = 0.0;
		bool placed = false;
	};

	enum class Drag
	{
		None,
		Pending,
		Move,
		Marquee,
		Pan,
		Scale,
		Rotate,
		Draw,
		Lasso,
		Erase,
	};

	enum Handle
	{
		Handle_None = -1,
		Handle_TopLeft,
		Handle_Top,
		Handle_TopRight,
		Handle_Right,
		Handle_BottomRight,
		Handle_Bottom,
		Handle_BottomLeft,
		Handle_Left,
		Handle_Rotate,
	};

	struct SceneKey
	{
		const Document *doc = nullptr;
		const fui::Instance *scene = nullptr;
		double zoom = 0.0, x = 0.0, y = 0.0;
		RECT client = {};
		RECT canvas = {};
		bool grid = false;
		bool pasteboard = false;
		bool root = false;

		bool operator==(const SceneKey &o) const
		{
			return doc == o.doc && scene == o.scene && zoom == o.zoom && x == o.x && y == o.y && EqualRect(&client, &o.client) &&
				EqualRect(&canvas, &o.canvas) && grid == o.grid && pasteboard == o.pasteboard && root == o.root;
		}
	};

	void invalidate() { m_sceneDirty = true; Panel::invalidate(); }
	void invalidateOverlay() { Panel::invalidate(); }
	void releaseSceneCache();

	View &view();
	RECT canvasRect() const;
	RECT tabsRect() const;
	RECT barRect() const;
	RECT zoomRect() const;
	RECT tabCloseRect(const RECT &tab) const;
	void layoutBars(HDC hdc);
	void layoutBars();
	void zoomAt(double zoom, POINT client);
	void placeDefault();
	void toStage(POINT client, float &x, float &y);
	POINT toClient(float x, float y);
	fui::Matrix worldMatrix();

	void paintTabs(HDC hdc);
	void paintBar(HDC hdc);
	void paintCanvas(HDC hdc);
	void paintOverlay(HDC hdc);

	int hitInstance(float x, float y);
	int hitHandle(POINT client, bool &rotate);
	bool selectionRect(RECT &out);
	void beginTransform(Drag kind, int handle, POINT client);
	void updateTransform(POINT client, bool constrain);
	void nudge(float dx, float dy);
	void zoomMenu();
	void setCursorFor(POINT client);
	void dragBox(Tool tool, float &x0, float &y0, float &x1, float &y1) const;
	std::vector<fui::Vert> drawingOutline(Tool tool, bool &closed) const;
	void commitDrawing(Tool tool, bool closed);

	HDC m_sceneDC = nullptr;
	HBITMAP m_sceneBitmap = nullptr;
	HGDIOBJ m_sceneOld = nullptr;
	SIZE m_sceneSize = {};
	SceneKey m_sceneKey;
	bool m_sceneDirty = true;

	std::map<std::pair<Document *, int>, View> m_views;
	std::vector<RECT> m_tabs;
	std::vector<RECT> m_crumbs;
	Drag m_drag;
	POINT m_dragStart;
	POINT m_dragLast;
	int m_dragHandle;
	int m_dragDepth;
	bool m_dragEdited;
	bool m_dragAdd;
	float m_anchorX;
	float m_anchorY;
	float m_startX;
	float m_startY;
	fui::Rect m_startBounds;
	std::map<int, fui::Matrix> m_startMatrices;
	std::vector<int> m_startSelection;
	View m_panStart;
	bool m_spaceDown;
	bool m_rightPan;
	int m_wheel;
	bool m_cursorInside;
	float m_cursorX;
	float m_cursorY;
	int m_hotTab;
	std::vector<fui::Vert> m_points;
};
