#pragma once

#include "../app/Editor.h"
#include "../app/Edits.h"
#include "../ui/FormPanel.h"

class DocumentForm : public FormPanel
{
public:
	DocumentForm(const std::wstring &id, const std::wstring &title) : FormPanel(id, title) {}

	void refresh(int changes) override
	{
		if (changes == Change_Frame && app().playing())
			return;
		FormPanel::refresh(changes);
	}

protected:
	void beginEdit() override { app().beginEdit(); }
	bool wantsRebuild(int changes) const override { return (changes & ~Change_View) != 0; }

	static fui::Instance *singleInstance(Document &doc)
	{
		if (doc.selectionKind != SelectionKind::Instances || doc.selection.size() != 1)
			return nullptr;
		return doc.childAtDepth(doc.selection[0]);
	}

	static fui::EditText *ownEditText(Document &doc, fui::Instance *instance)
	{
		if (!instance || instance->isMissing() || instance->object.type != fui::ObjectType::EditText)
			return nullptr;
		if (instance->object.file != &doc.file || instance->object.index >= (int)doc.file.edittexts.size())
			return nullptr;
		return &doc.file.edittexts[instance->object.index];
	}

	static void setSelectionBounds(Document &doc, float x, float y, float width, float height)
	{
		if (doc.selection.empty())
			return;
		fui::Rect bounds = edits::selectionBounds(doc, app().renderer());
		float sx = bounds.width() > 0.0f ? width / bounds.width() : 1.0f;
		float sy = bounds.height() > 0.0f ? height / bounds.height() : 1.0f;
		fui::Matrix change = fui::Matrix::translation(x, y) * fui::Matrix::scaling(sx, sy) * fui::Matrix::translation(-bounds.minX, -bounds.minY);
		edits::transformSelection(doc, [&](const fui::Matrix &matrix) { return change * matrix; });
	}

	static COLORREF toColorRef(const fui::RGBA &stored)
	{
		fui::Color color = fui::colorFromFile(stored);
		return RGB(color.r, color.g, color.b);
	}

	static fui::RGBA fromColorRef(COLORREF value, const fui::RGBA &previous)
	{
		fui::Color color = fui::colorFromFile(previous);
		color.r = GetRValue(value);
		color.g = GetGValue(value);
		color.b = GetBValue(value);
		return fui::colorToFile(color);
	}
};
