#include "Panels.h"

#include "DocumentForm.h"
#include "StagePanel.h"
#include "../app/Commands.h"

#include <cmath>

namespace
{

bool hasInstances(Document *doc)
{
	return doc && doc->selectionKind == SelectionKind::Instances && !doc->selection.empty();
}

class AlignPanel : public DocumentForm
{
public:
	AlignPanel() : DocumentForm(L"align", L"Align") {}

	SIZE preferredSize() const override { return { 260, 220 }; }

protected:
	void build() override
	{
		Document *doc = app().document();
		bool any = hasInstances(doc);
		bool toStage = app().alignToStage();
		bool many = any && doc->selection.size() > 1;
		int size = theme::scale(28);

		section(L"ALIGN");
		if (expanded())
		{
			row();
			alignButton(Cmd_AlignLeft, theme::Glyph::AlignLeft, size, L"Align left edge");
			alignButton(Cmd_AlignCenterH, theme::Glyph::AlignCenterH, size, L"Align horizontal center");
			alignButton(Cmd_AlignRight, theme::Glyph::AlignRight, size, L"Align right edge");
			row();
			alignButton(Cmd_AlignTop, theme::Glyph::AlignTop, size, L"Align top edge");
			alignButton(Cmd_AlignCenterV, theme::Glyph::AlignCenterV, size, L"Align vertical center");
			alignButton(Cmd_AlignBottom, theme::Glyph::AlignBottom, size, L"Align bottom edge");
		}

		section(L"DISTRIBUTE");
		if (expanded())
		{
			row();
			button(L"Horizontal", [doc]() { distribute(*doc, true); }, theme::scale(96), theme::Glyph::DistributeH, any && doc->selection.size() > 2);
			button(L"Vertical", [doc]() { distribute(*doc, false); }, theme::scale(96), theme::Glyph::DistributeV, any && doc->selection.size() > 2);
		}

		section(L"MATCH SIZE");
		if (expanded())
		{
			row();
			button(L"Width", [doc]() { match(*doc, true, false); }, theme::scale(70), theme::Glyph::MatchWidth, many);
			button(L"Height", [doc]() { match(*doc, false, true); }, theme::scale(70), theme::Glyph::MatchHeight, many);
			button(L"Both", [doc]() { match(*doc, true, true); }, theme::scale(60), theme::Glyph::None, many);
		}

		section(L"OPTIONS");
		if (expanded())
		{
			row();
			check(L"Align to stage", toStage, [](bool) { app().command(Cmd_AlignToStage); });
		}
	}

	void beginEdit() override {}
	bool wantsRebuild(int changes) const override { (void)changes; return true; }

private:
	void alignButton(int command, theme::Glyph glyph, int size, const wchar_t *tip)
	{
		button(L"", [command]() { app().command(command); }, size, glyph, app().enabled(command));
		hint(tip);
	}

	static void distribute(Document &doc, bool horizontal)
	{
		app().beginEdit();
		edits::distribute(doc, app().renderer(), horizontal);
		app().edited(Change_Selection);
	}

	static void match(Document &doc, bool width, bool height)
	{
		app().beginEdit();
		edits::matchSize(doc, app().renderer(), width, height);
		app().edited(Change_Selection);
	}
};

class InfoPanel : public DocumentForm
{
public:
	InfoPanel() : DocumentForm(L"info", L"Info") {}

	SIZE preferredSize() const override { return { 260, 170 }; }

protected:
	bool wantsRebuild(int changes) const override { (void)changes; return true; }

	void build() override
	{
		Document *doc = app().document();
		bool any = hasInstances(doc);
		fui::Rect bounds = { 0, 0, 0, 0 };
		if (any)
			bounds = edits::selectionBounds(*doc, app().renderer());
		NumberSpec position = { 1, -100000, 100000, 1 };
		NumberSpec extent = { 1, 0.1, 100000, 1 };

		section(L"SELECTION");
		if (expanded())
		{
			row();
			number(L"W:", any ? bounds.width() : 0.0, extent, [doc, bounds](double value) {
				setSelectionBounds(*doc, bounds.minX, bounds.minY, (float)value, bounds.height());
				app().edited(Change_Selection);
			}, any);
			number(L"X:", any ? bounds.minX : 0.0, position, [doc, bounds](double value) {
				setSelectionBounds(*doc, (float)value, bounds.minY, bounds.width(), bounds.height());
				app().edited(Change_Selection);
			}, any);
			row();
			number(L"H:", any ? bounds.height() : 0.0, extent, [doc, bounds](double value) {
				setSelectionBounds(*doc, bounds.minX, bounds.minY, bounds.width(), (float)value);
				app().edited(Change_Selection);
			}, any);
			number(L"Y:", any ? bounds.minY : 0.0, position, [doc, bounds](double value) {
				setSelectionBounds(*doc, bounds.minX, (float)value, bounds.width(), bounds.height());
				app().edited(Change_Selection);
			}, any);
			row();
			label(any ? std::to_wstring(doc->selection.size()) + L" selected" : L"Nothing selected", 0, theme::TextDim);
		}

		section(L"CURSOR");
		if (expanded())
		{
			float x = 0.0f;
			float y = 0.0f;
			bool inside = app().stage() && app().stage()->cursorPosition(x, y);
			row();
			value(L"X:", inside ? formatNumber(x, 1) : L"-");
			value(L"Y:", inside ? formatNumber(y, 1) : L"-");
			if (doc && inside)
			{
				fui::Rect stage = edits::stageRect(*doc);
				row();
				bool onStage = x >= stage.minX && x <= stage.maxX && y >= stage.minY && y <= stage.maxY;
				label(onStage ? L"On stage" : L"On pasteboard", 0, theme::TextDim);
			}
		}
	}
};

class TransformPanel : public DocumentForm
{
public:
	TransformPanel() : DocumentForm(L"transform", L"Transform"), m_constrain(true) {}

	SIZE preferredSize() const override { return { 260, 230 }; }

protected:
	void build() override
	{
		Document *doc = app().document();
		bool any = hasInstances(doc);
		fui::Matrix matrix = fui::Matrix::identity();
		if (any)
		{
			if (fui::Instance *first = doc->childAtDepth(doc->selection[0]))
				matrix = first->matrix;
		}
		float sx = matrix.xScale();
		float sy = matrix.yScale();
		float skewX = matrix.skewXDegrees();
		float skewY = matrix.skewYDegrees();
		bool rotated = std::fabs(skewX - skewY) < 0.01f;
		NumberSpec percent = { 1, -10000, 10000, 1, L"%" };
		NumberSpec angle = { 1, -360, 360, 1, L"°" };

		section(L"SCALE");
		if (expanded())
		{
			row();
			number(L"W:", sx * 100.0, percent, [this, doc, sy, sx](double value) {
				float next = (float)value / 100.0f;
				float other = m_constrain && sx != 0.0f ? sy * next / sx : sy;
				apply(*doc, [&](float &x, float &y, float &, float &) { x = next; y = other; });
			}, any);
			number(L"H:", sy * 100.0, percent, [this, doc, sx, sy](double value) {
				float next = (float)value / 100.0f;
				float other = m_constrain && sy != 0.0f ? sx * next / sy : sx;
				apply(*doc, [&](float &x, float &y, float &, float &) { x = other; y = next; });
			}, any);
			row();
			check(L"Constrain", m_constrain, [this](bool value) { m_constrain = value; });
		}

		section(L"ROTATE AND SKEW");
		if (expanded())
		{
			row();
			number(L"Rotate:", rotated ? skewY : 0.0, angle, [doc, skewX, skewY](double value) {
				float delta = (float)value - skewY;
				apply(*doc, [&](float &, float &, float &kx, float &ky) { kx = skewX + delta; ky = skewY + delta; });
			}, any);
			row();
			number(L"Skew H:", skewX, angle, [doc](double value) {
				apply(*doc, [&](float &, float &, float &kx, float &) { kx = (float)value; });
			}, any);
			number(L"V:", skewY, angle, [doc](double value) {
				apply(*doc, [&](float &, float &, float &, float &ky) { ky = (float)value; });
			}, any);
		}

		section(L"COMMANDS");
		if (expanded())
		{
			row();
			commandButton(L"Flip H", Cmd_FlipHorizontal);
			commandButton(L"Flip V", Cmd_FlipVertical);
			row();
			commandButton(L"Rotate 90° CW", Cmd_Rotate90CW);
			commandButton(L"CCW", Cmd_Rotate90CCW);
			row();
			commandButton(L"Remove Transform", Cmd_RemoveTransform);
		}
	}

private:
	void commandButton(const std::wstring &caption, int command)
	{
		button(caption, [command]() { app().command(command); }, 0, theme::Glyph::None, app().enabled(command));
	}

	static void apply(Document &doc, const std::function<void(float &, float &, float &, float &)> &change)
	{
		edits::transformSelection(doc, [&](const fui::Matrix &m) {
			float sx = m.xScale();
			float sy = m.yScale();
			float kx = m.skewXDegrees();
			float ky = m.skewYDegrees();
			change(sx, sy, kx, ky);
			return fui::Matrix::compose(m.translateX, m.translateY, sx, sy, kx, ky);
		});
		app().edited(Change_Selection);
	}

	bool m_constrain;
};

}

std::unique_ptr<Panel> createAlignPanel()
{
	return std::unique_ptr<Panel>(new AlignPanel());
}

std::unique_ptr<Panel> createInfoPanel()
{
	return std::unique_ptr<Panel>(new InfoPanel());
}

std::unique_ptr<Panel> createTransformPanel()
{
	return std::unique_ptr<Panel>(new TransformPanel());
}
