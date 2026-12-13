#include "Panels.h"

#include "DocumentForm.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace
{

bool hasInstances(Document *doc)
{
	return doc && doc->selectionKind == SelectionKind::Instances && !doc->selection.empty();
}

void applyColorTransform(Document &doc, const std::function<void(fui::ColorTransform &)> &change)
{
	for (int depth : doc.selection)
	{
		fui::Instance *child = doc.childAtDepth(depth);
		if (!child)
			continue;
		fui::ColorTransform ct = child->colorTransform;
		change(ct);
		edits::setColorTransform(doc, depth, ct);
	}
}

fui::EditText *selectedEditText(Document *doc)
{
	if (!hasInstances(doc) || doc->selection.size() != 1)
		return nullptr;
	fui::Instance *instance = doc->childAtDepth(doc->selection[0]);
	if (!instance || instance->isMissing() || instance->object.type != fui::ObjectType::EditText || instance->object.file != &doc->file)
		return nullptr;
	if (instance->object.index >= (int)doc->file.edittexts.size())
		return nullptr;
	return &doc->file.edittexts[instance->object.index];
}

class ColorPanel : public DocumentForm
{
public:
	ColorPanel() : DocumentForm(L"color", L"Color") {}

	SIZE preferredSize() const override { return { 260, 300 }; }

protected:
	void build() override
	{
		Document *doc = app().document();
		bool any = hasInstances(doc);
		fui::ColorTransform ct = fui::ColorTransform::identity();
		if (any)
		{
			if (fui::Instance *first = doc->childAtDepth(doc->selection[0]))
				ct = first->colorTransform;
		}
		NumberSpec percent = { 1, -1000, 1000, 0, L"%" };
		NumberSpec offset = { 1, -255, 255, 0 };

		section(L"COLOR TRANSFORM");
		if (expanded())
		{
			struct Channel
			{
				const wchar_t *name;
				float fui::ColorTransform::*mult;
				float fui::ColorTransform::*add;
			};
			const Channel channels[] = {
				{ L"Red:", &fui::ColorTransform::redMult, &fui::ColorTransform::redAdd },
				{ L"Green:", &fui::ColorTransform::greenMult, &fui::ColorTransform::greenAdd },
				{ L"Blue:", &fui::ColorTransform::blueMult, &fui::ColorTransform::blueAdd },
				{ L"Alpha:", &fui::ColorTransform::alphaMult, &fui::ColorTransform::alphaAdd },
			};
			for (const Channel &channel : channels)
			{
				float fui::ColorTransform::*mult = channel.mult;
				float fui::ColorTransform::*add = channel.add;
				row();
				number(channel.name, ct.*mult * 100.0, percent, [doc, mult](double value) {
					applyColorTransform(*doc, [&](fui::ColorTransform &c) { c.*mult = (float)value / 100.0f; });
					app().edited(Change_Selection);
				}, any);
				number(L"+", std::round(ct.*add * 255.0f), offset, [doc, add](double value) {
					applyColorTransform(*doc, [&](fui::ColorTransform &c) { c.*add = (float)value / 255.0f; });
					app().edited(Change_Selection);
				}, any);
			}
			row();
			button(L"Reset", [doc]() {
				app().beginEdit();
				applyColorTransform(*doc, [](fui::ColorTransform &c) { c = fui::ColorTransform::identity(); });
				app().edited(Change_Selection);
			}, theme::scale(70), theme::Glyph::None, any && !ct.isIdentity());
		}

		fui::EditText *field = selectedEditText(doc);
		section(L"TEXT COLOR");
		if (expanded())
		{
			if (!field)
			{
				row();
				label(L"Select a text field to edit its color.", 0, theme::TextDim);
				return;
			}
			fui::Color color = fui::colorFromFile(field->color);
			row();
			swatch(L"Fill:", RGB(color.r, color.g, color.b), [field](COLORREF value) {
				field->color = fromColorRef(value, field->color);
				app().edited(Change_Selection);
			});
			row();
			number(L"Alpha:", color.a * 100.0 / 255.0, { 1, 0, 100, 0, L"%" }, [field](double value) {
				fui::Color next = fui::colorFromFile(field->color);
				next.a = (uint8_t)std::lround(value * 255.0 / 100.0);
				field->color = fui::colorToFile(next);
				app().edited(Change_Selection);
			});
			row();
			wchar_t hex[16];
			swprintf_s(hex, L"%02X%02X%02X", color.r, color.g, color.b);
			text(L"Hex: #", hex, [field](const std::wstring &value) {
				unsigned int parsed = 0;
				if (swscanf_s(value.c_str(), L"%x", &parsed) != 1)
					return;
				fui::Color next = fui::colorFromFile(field->color);
				next.r = (uint8_t)(parsed >> 16);
				next.g = (uint8_t)(parsed >> 8);
				next.b = (uint8_t)parsed;
				field->color = fui::colorToFile(next);
				app().edited(Change_Selection);
			}, theme::scale(80));
		}
	}
};

class SwatchesPanel : public Panel
{
public:
	SwatchesPanel() : Panel(L"swatches", L"Swatches"), m_hot(-1)
	{
		for (int r = 0; r < 6; ++r)
		{
			for (int g = 0; g < 6; ++g)
			{
				for (int b = 0; b < 6; ++b)
					m_colors.push_back(RGB(r * 51, g * 51, b * 51));
			}
		}
		for (int i = 0; i < 12; ++i)
			m_colors.push_back(RGB(i * 255 / 11, i * 255 / 11, i * 255 / 11));
	}

	void refresh(int changes) override
	{
		if (changes == Change_Frame)
			return;
		invalidate();
	}

	SIZE preferredSize() const override { return { 260, 200 }; }

protected:
	void paint(HDC hdc, const RECT &client) override
	{
		theme::fill(hdc, client, theme::PanelBody);
		for (int i = 0; i < (int)m_colors.size(); ++i)
		{
			RECT cell = cellRect(i);
			if (cell.top > client.bottom)
				break;
			theme::fill(hdc, cell, m_colors[i]);
			theme::frame(hdc, cell, i == m_hot ? theme::HotText : theme::PanelBorder);
		}
		RECT hint = { theme::scale(4), client.bottom - theme::scale(18), client.right - theme::scale(4), client.bottom };
		std::wstring text = m_hot >= 0 ? hexOf(m_colors[m_hot]) : L"Click to tint the selection or color a text field";
		theme::text(hdc, text, hint, theme::TextDim, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
	}

	LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam) override
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		switch (message)
		{
		case WM_MOUSEMOVE:
		{
			int index = hit(point);
			if (index != m_hot)
			{
				m_hot = index;
				TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, m_hwnd, 0 };
				TrackMouseEvent(&track);
				invalidate();
			}
			return 0;
		}
		case WM_MOUSELEAVE:
			m_hot = -1;
			invalidate();
			return 0;
		case WM_LBUTTONDOWN:
		{
			int index = hit(point);
			if (index >= 0)
				pick(m_colors[index]);
			return 0;
		}
		default:
			break;
		}
		return Panel::handle(message, wParam, lParam);
	}

private:
	int cellSize() const { return theme::scale(12); }

	int columns() const
	{
		RECT client = clientRect();
		return std::max(1, (int)(client.right - theme::scale(8)) / cellSize());
	}

	RECT cellRect(int index) const
	{
		int perRow = columns();
		int left = theme::scale(4) + (index % perRow) * cellSize();
		int top = theme::scale(4) + (index / perRow) * cellSize();
		return { left, top, left + cellSize(), top + cellSize() };
	}

	int hit(POINT point) const
	{
		for (int i = 0; i < (int)m_colors.size(); ++i)
		{
			RECT cell = cellRect(i);
			if (PtInRect(&cell, point))
				return i;
		}
		return -1;
	}

	static std::wstring hexOf(COLORREF color)
	{
		wchar_t text[16];
		swprintf_s(text, L"#%02X%02X%02X", GetRValue(color), GetGValue(color), GetBValue(color));
		return text;
	}

	void pick(COLORREF color)
	{
		Document *doc = app().document();
		if (!hasInstances(doc))
			return;
		app().beginEdit();
		if (fui::EditText *text = selectedEditText(doc))
		{
			fui::Color next = fui::colorFromFile(text->color);
			next.r = GetRValue(color);
			next.g = GetGValue(color);
			next.b = GetBValue(color);
			text->color = fui::colorToFile(next);
		}
		else
		{
			applyColorTransform(*doc, [color](fui::ColorTransform &ct) {
				ct.redMult = ct.greenMult = ct.blueMult = 0.0f;
				ct.redAdd = GetRValue(color) / 255.0f;
				ct.greenAdd = GetGValue(color) / 255.0f;
				ct.blueAdd = GetBValue(color) / 255.0f;
			});
		}
		app().edited(Change_Selection);
	}

	std::vector<COLORREF> m_colors;
	int m_hot;
};

}

std::unique_ptr<Panel> createColorPanel()
{
	return std::unique_ptr<Panel>(new ColorPanel());
}

std::unique_ptr<Panel> createSwatchesPanel()
{
	return std::unique_ptr<Panel>(new SwatchesPanel());
}
