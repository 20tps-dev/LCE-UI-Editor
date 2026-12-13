#include "FormPanel.h"

#include "Tooltip.h"
#include "Dialogs.h"

#include <commdlg.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace
{

int margin() { return theme::scale(8); }
int gap() { return theme::scale(6); }
int rowHeight() { return theme::scale(22); }
int controlHeight() { return theme::scale(18); }

COLORREF g_customColors[16] = {
	RGB(255, 255, 255), RGB(0, 0, 0), RGB(255, 0, 0), RGB(0, 255, 0),
	RGB(0, 0, 255), RGB(255, 255, 0), RGB(0, 255, 255), RGB(255, 0, 255),
	RGB(192, 192, 192), RGB(128, 128, 128), RGB(64, 64, 64), RGB(255, 128, 0),
	RGB(56, 56, 56), RGB(198, 198, 198), RGB(85, 255, 85), RGB(255, 85, 85),
};

}

FormPanel::FormPanel(const std::wstring &id, const std::wstring &title)
	: Panel(id, title), m_sectionOpen(true), m_x(0), m_y(0), m_indent(0), m_rowHeight(0), m_contentHeight(0), m_scroll(0),
	m_measure(nullptr), m_hot(-1), m_pressed(-1), m_dragging(false), m_dragMoved(false), m_dragStartX(0), m_dragStartValue(0.0),
	m_edit(nullptr), m_editDefault(nullptr), m_editing(false), m_editMultiline(false), m_rebuildPending(false)
{
}

FormPanel::~FormPanel()
{
}

void FormPanel::onCreate()
{
	rebuild();
}

void FormPanel::refresh(int changes)
{
	if (wantsRebuild(changes))
		rebuild();
}

std::wstring FormPanel::formatNumber(double value, int decimals)
{
	wchar_t buffer[64];
	if (std::fabs(value) < 0.5 * std::pow(10.0, -decimals))
		value = 0.0;
	swprintf(buffer, 64, L"%.*f", decimals, value);
	return buffer;
}

int FormPanel::availableWidth() const
{
	RECT client = clientRect();
	return std::max(0, (int)(client.right - client.left) - margin() * 2 - theme::scale(6));
}

void FormPanel::rebuild()
{
	if (!m_hwnd)
		return;
	m_items.clear();
	m_indent = 0;
	m_x = margin();
	m_y = theme::scale(4);
	m_rowHeight = rowHeight();
	m_sectionOpen = true;
	m_hot = -1;
	if (!m_dragging)
		m_pressed = -1;
	m_measure = GetDC(m_hwnd);
	build();
	row();
	ReleaseDC(m_hwnd, m_measure);
	m_measure = nullptr;
	m_contentHeight = m_y + theme::scale(6);
	setScroll(m_scroll);
	InvalidateRect(m_hwnd, nullptr, FALSE);
}

void FormPanel::row()
{
	if (m_x > margin() + m_indent)
	{
		m_y += m_rowHeight;
		m_rowHeight = rowHeight();
	}
	m_x = margin() + m_indent;
}

void FormPanel::spacer(int height)
{
	if (!m_sectionOpen)
		return;
	row();
	m_y += height;
}

FormPanel::Item &FormPanel::add(Kind kind, int width, int height)
{
	int right = margin() + availableWidth();
	if (m_x + width > right && m_x > margin() + m_indent)
		row();
	Item item;
	item.kind = kind;
	int top = m_y + std::max(0, (rowHeight() - height) / 2);
	item.rect = { m_x, top, m_x + width, top + height };
	item.control = item.rect;
	m_x += width + gap();
	m_rowHeight = std::max(m_rowHeight, height + theme::scale(4));
	m_items.push_back(item);
	return m_items.back();
}

void FormPanel::placeCaption(const std::wstring &caption, Item &item)
{
	item.caption = caption;
	if (!caption.empty())
		item.control.left += theme::textWidth(m_measure, caption) + theme::scale(4);
}

void FormPanel::section(const std::wstring &title, bool defaultCollapsed)
{
	m_indent = 0;
	row();
	if (!m_items.empty())
		m_y += theme::scale(2);
	auto it = m_collapsed.find(title);
	if (it == m_collapsed.end())
		it = m_collapsed.emplace(title, defaultCollapsed).first;
	Item item;
	item.kind = Kind::Section;
	item.caption = title;
	item.checked = !it->second;
	RECT client = clientRect();
	item.rect = { 0, m_y, client.right, m_y + theme::scale(20) };
	item.control = item.rect;
	m_items.push_back(item);
	m_y += theme::scale(24);
	m_x = margin();
	m_rowHeight = rowHeight();
	m_sectionOpen = !it->second;
}

void FormPanel::label(const std::wstring &text, int width, COLORREF color, HFONT font)
{
	if (!m_sectionOpen)
		return;
	if (width <= 0)
		width = theme::textWidth(m_measure, text, font) + theme::scale(2);
	Item &item = add(Kind::Label, width, controlHeight());
	item.text = text;
	item.color = color;
	item.font = font;
}

void FormPanel::value(const std::wstring &caption, const std::wstring &text)
{
	if (!m_sectionOpen)
		return;
	int captionWidth = caption.empty() ? 0 : theme::textWidth(m_measure, caption) + theme::scale(4);
	int width = captionWidth + theme::textWidth(m_measure, text) + theme::scale(2);
	width = std::min(width, std::max(captionWidth + theme::scale(40), availableWidth() - m_indent));
	Item &item = add(Kind::Label, width, controlHeight());
	placeCaption(caption, item);
	item.text = text;
	item.color = theme::Text;
}

void FormPanel::number(const std::wstring &caption, double current, const NumberSpec &spec, std::function<void(double)> commit, bool enabled)
{
	if (!m_sectionOpen)
		return;
	std::wstring shown = formatNumber(current, spec.decimals) + spec.suffix;
	int captionWidth = caption.empty() ? 0 : theme::textWidth(m_measure, caption) + theme::scale(4);
	int width = captionWidth + std::max(theme::scale(28), theme::textWidth(m_measure, shown) + theme::scale(4));
	Item &item = add(Kind::Number, width, controlHeight());
	placeCaption(caption, item);
	item.number = current;
	item.spec = spec;
	item.text = shown;
	item.enabled = enabled && commit != nullptr;
	item.onNumber = std::move(commit);
}

void FormPanel::text(const std::wstring &caption, const std::wstring &current, std::function<void(const std::wstring &)> commit, int width, bool enabled)
{
	if (!m_sectionOpen)
		return;
	int captionWidth = caption.empty() ? 0 : theme::textWidth(m_measure, caption) + theme::scale(4);
	int right = margin() + availableWidth();
	if (width < 0)
	{
		if (right - m_x - captionWidth < theme::scale(60))
			row();
		width = std::max(theme::scale(40), right - m_x - captionWidth);
	}
	Item &item = add(Kind::Text, captionWidth + width, controlHeight());
	placeCaption(caption, item);
	item.text = current;
	item.enabled = enabled && commit != nullptr;
	item.onText = std::move(commit);
}

void FormPanel::multiline(const std::wstring &current, int lines, std::function<void(const std::wstring &)> commit)
{
	if (!m_sectionOpen)
		return;
	row();
	int height = lines * theme::scale(15) + theme::scale(6);
	Item &item = add(Kind::Multiline, availableWidth() - m_indent, height);
	item.rect.top = m_y;
	item.rect.bottom = m_y + height;
	item.control = item.rect;
	item.text = current;
	item.lines = lines;
	item.enabled = commit != nullptr;
	item.onText = std::move(commit);
	m_rowHeight = height + theme::scale(6);
	row();
}

void FormPanel::check(const std::wstring &caption, bool current, std::function<void(bool)> commit, bool enabled)
{
	if (!m_sectionOpen)
		return;
	int box = theme::scale(13);
	int width = box + theme::scale(5) + theme::textWidth(m_measure, caption);
	Item &item = add(Kind::Check, width, controlHeight());
	item.caption = caption;
	item.control = { item.rect.left, item.rect.top + (controlHeight() - box) / 2, item.rect.left + box, item.rect.top + (controlHeight() - box) / 2 + box };
	item.checked = current;
	item.enabled = enabled && commit != nullptr;
	item.onCheck = std::move(commit);
}

void FormPanel::choice(const std::wstring &caption, const std::vector<std::wstring> &options, int selected, std::function<void(int)> commit, int width, bool enabled)
{
	if (!m_sectionOpen)
		return;
	int captionWidth = caption.empty() ? 0 : theme::textWidth(m_measure, caption) + theme::scale(4);
	if (width <= 0)
	{
		for (const std::wstring &option : options)
			width = std::max(width, theme::textWidth(m_measure, option));
		width += theme::scale(26);
	}
	if (width < 0 || captionWidth + width > availableWidth())
		width = std::max(theme::scale(50), availableWidth() - captionWidth - m_indent);
	Item &item = add(Kind::Choice, captionWidth + width, controlHeight() + theme::scale(1));
	placeCaption(caption, item);
	item.options = options;
	item.selected = selected;
	item.text = selected >= 0 && selected < (int)options.size() ? options[selected] : std::wstring();
	item.enabled = enabled && commit != nullptr;
	item.onChoice = std::move(commit);
}

void FormPanel::button(const std::wstring &caption, std::function<void()> click, int width, theme::Glyph icon, bool enabled)
{
	if (!m_sectionOpen)
		return;
	if (width <= 0)
	{
		width = caption.empty() ? theme::scale(24) : theme::textWidth(m_measure, caption) + theme::scale(18);
		if (icon != theme::Glyph::None && !caption.empty())
			width += theme::scale(16);
	}
	Item &item = add(Kind::Button, width, theme::scale(20));
	item.caption = caption;
	item.icon = icon;
	item.enabled = enabled && click != nullptr;
	item.onClick = std::move(click);
}

void FormPanel::swatch(const std::wstring &caption, COLORREF color, std::function<void(COLORREF)> commit, bool enabled)
{
	if (!m_sectionOpen)
		return;
	int captionWidth = caption.empty() ? 0 : theme::textWidth(m_measure, caption) + theme::scale(4);
	Item &item = add(Kind::Swatch, captionWidth + theme::scale(26), controlHeight());
	placeCaption(caption, item);
	item.color = color;
	item.enabled = enabled && commit != nullptr;
	item.onColor = std::move(commit);
}

void FormPanel::hint(const std::wstring &tip)
{
	if (!m_items.empty())
		m_items.back().tip = tip;
}

std::wstring FormPanel::tipFor(const Item &item) const
{
	if (!item.tip.empty())
		return item.tip;
	switch (item.kind)
	{
	case Kind::Number:
		return item.enabled ? item.caption + L"\nDrag to scrub, click to type" : std::wstring();
	case Kind::Swatch:
		return item.enabled ? (item.caption.empty() ? std::wstring(L"Color") : item.caption) + L"\nClick to pick a color" : std::wstring();
	case Kind::Text:
	case Kind::Multiline:
		return item.enabled && !item.text.empty() ? item.text : std::wstring();
	case Kind::Choice:
		return item.enabled && item.selected >= 0 && item.selected < (int)item.options.size() ? item.caption + L": " + item.options[item.selected] : std::wstring();
	case Kind::Section:
		return item.checked ? L"Click to expand" : L"Click to collapse";
	default:
		return std::wstring();
	}
}

int FormPanel::hitTest(POINT point) const
{
	point.y += m_scroll;
	for (int i = (int)m_items.size() - 1; i >= 0; --i)
	{
		const Item &item = m_items[i];
		const RECT &area = (item.kind == Kind::Check || item.kind == Kind::Section) ? item.rect : item.control;
		if (PtInRect(&area, point))
			return i;
	}
	return -1;
}

void FormPanel::setScroll(int value)
{
	RECT client = clientRect();
	int maximum = std::max(0, m_contentHeight - (int)client.bottom);
	value = std::max(0, std::min(value, maximum));
	if (value != m_scroll)
	{
		if (m_editing)
			finishEdit(true);
		m_scroll = value;
		InvalidateRect(m_hwnd, nullptr, FALSE);
	}
}

void FormPanel::activate(int index)
{
	Item &item = m_items[index];
	if (!item.enabled)
		return;
	switch (item.kind)
	{
	case Kind::Section:
		m_collapsed[item.caption] = item.checked;
		rebuild();
		break;
	case Kind::Text:
	case Kind::Multiline:
	case Kind::Number:
		startEdit(index);
		break;
	case Kind::Check:
	{
		std::function<void(bool)> commit = item.onCheck;
		bool next = !item.checked;
		beginEdit();
		commit(next);
		break;
	}
	case Kind::Choice:
	{
		HMENU menu = CreatePopupMenu();
		for (size_t i = 0; i < item.options.size(); ++i)
			AppendMenuW(menu, MF_STRING | ((int)i == item.selected ? MF_CHECKED : 0), i + 1, item.options[i].c_str());
		POINT origin = { item.control.left, item.control.bottom - m_scroll };
		ClientToScreen(m_hwnd, &origin);
		int picked = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, origin.x, origin.y, 0, m_hwnd, nullptr);
		DestroyMenu(menu);
		if (picked > 0 && picked - 1 != m_items[index].selected)
		{
			std::function<void(int)> commit = m_items[index].onChoice;
			beginEdit();
			commit(picked - 1);
		}
		break;
	}
	case Kind::Swatch:
	{
		COLORREF color = item.color;
		std::function<void(COLORREF)> commit = item.onColor;
		if (dialogs::pickColor(GetAncestor(m_hwnd, GA_ROOT), color, g_customColors))
		{
			beginEdit();
			commit(color);
		}
		break;
	}
	case Kind::Button:
	{
		std::function<void()> click = item.onClick;
		click();
		break;
	}
	default:
		break;
	}
}

void FormPanel::startEdit(int index)
{
	finishEdit(true);
	const Item &item = m_items[index];
	if (!item.enabled)
		return;
	m_editMultiline = item.kind == Kind::Multiline;
	DWORD style = WS_CHILD | WS_VISIBLE | WS_BORDER | (m_editMultiline ? ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL : ES_AUTOHSCROLL);
	RECT area = item.control;
	if (item.kind == Kind::Number)
		area.right = std::max(area.right, area.left + theme::scale(60));
	OffsetRect(&area, 0, -m_scroll);
	m_edit = CreateWindowExW(0, L"EDIT", nullptr, style, area.left, area.top, area.right - area.left, area.bottom - area.top,
		m_hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
	SendMessageW(m_edit, WM_SETFONT, (WPARAM)theme::uiFont(), FALSE);
	std::wstring initial = item.kind == Kind::Number ? formatNumber(item.number, item.spec.decimals) : item.text;
	if (m_editMultiline)
	{
		std::wstring converted;
		for (wchar_t c : initial)
		{
			if (c == L'\n')
				converted += L'\r';
			converted += c;
		}
		initial = converted;
	}
	SetWindowTextW(m_edit, initial.c_str());
	SendMessageW(m_edit, EM_SETSEL, 0, -1);
	SetWindowLongPtrW(m_edit, GWLP_USERDATA, (LONG_PTR)this);
	m_editDefault = (WNDPROC)SetWindowLongPtrW(m_edit, GWLP_WNDPROC, (LONG_PTR)editProc);
	m_editSpec = item.spec;
	m_editNumber = item.kind == Kind::Number ? item.onNumber : nullptr;
	m_editText = item.kind == Kind::Number ? nullptr : item.onText;
	m_editing = true;
	SetFocus(m_edit);
}

void FormPanel::finishEdit(bool commit)
{
	if (!m_editing)
		return;
	m_editing = false;
	int length = GetWindowTextLengthW(m_edit);
	std::wstring value(length, L'\0');
	GetWindowTextW(m_edit, &value[0], length + 1);
	HWND edit = m_edit;
	m_edit = nullptr;
	std::function<void(double)> number = std::move(m_editNumber);
	std::function<void(const std::wstring &)> text = std::move(m_editText);
	NumberSpec spec = m_editSpec;
	if (GetFocus() == edit)
		SetFocus(m_hwnd);
	DestroyWindow(edit);
	if (!commit)
		return;

	if (number)
	{
		wchar_t *end = nullptr;
		double parsed = wcstod(value.c_str(), &end);
		if (end == value.c_str())
			return;
		parsed = std::max(spec.minimum, std::min(spec.maximum, parsed));
		beginEdit();
		number(parsed);
	}
	else if (text)
	{
		value.erase(std::remove(value.begin(), value.end(), L'\r'), value.end());
		beginEdit();
		text(value);
	}
}

LRESULT CALLBACK FormPanel::editProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	FormPanel *form = reinterpret_cast<FormPanel *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	WNDPROC original = form->m_editDefault;
	switch (message)
	{
	case WM_GETDLGCODE:
		return DLGC_WANTALLKEYS;
	case WM_KEYDOWN:
		if (wParam == VK_ESCAPE)
		{
			form->finishEdit(false);
			return 0;
		}
		if (wParam == VK_RETURN && (!form->m_editMultiline || (GetKeyState(VK_CONTROL) & 0x8000)))
		{
			form->finishEdit(true);
			return 0;
		}
		if (wParam == VK_TAB)
		{
			form->finishEdit(true);
			return 0;
		}
		break;
	case WM_CHAR:
		if ((wParam == L'\r' && !form->m_editMultiline) || wParam == 27 || wParam == L'\t')
			return 0;
		if (wParam == L'\n' && form->m_editMultiline)
			return 0;
		break;
	case WM_KILLFOCUS:
		CallWindowProcW(original, hwnd, message, wParam, lParam);
		if (form->m_editing && form->m_edit == hwnd)
			form->finishEdit(true);
		return 0;
	default:
		break;
	}
	return CallWindowProcW(original, hwnd, message, wParam, lParam);
}

void FormPanel::drawItem(HDC hdc, const Item &item, int index) const
{
	COLORREF captionColor = item.enabled || item.kind == Kind::Label ? theme::Text : theme::TextDim;
	if (!item.caption.empty() && item.kind != Kind::Section && item.kind != Kind::Check && item.kind != Kind::Button)
	{
		RECT captionRect = { item.rect.left, item.rect.top, item.control.left, item.rect.bottom };
		theme::text(hdc, item.caption, captionRect, captionColor, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
	}

	RECT c = item.control;
	switch (item.kind)
	{
	case Kind::Section:
	{
		theme::gradient(hdc, c, theme::shade(theme::SectionBack, 22), theme::shade(theme::SectionBack, -10));
		theme::line(hdc, c.left, c.top, c.right, c.top, theme::BevelLight);
		theme::line(hdc, c.left, c.bottom - 1, c.right, c.bottom - 1, theme::BevelDark);
		int size = theme::scale(12);
		RECT arrow = { c.left + theme::scale(5), c.top + (c.bottom - c.top - size) / 2, c.left + theme::scale(5) + size, c.top + (c.bottom - c.top - size) / 2 + size };
		theme::glyph(hdc, item.checked ? theme::Glyph::Expanded : theme::Glyph::Collapsed, arrow, theme::Text);
		RECT title = { arrow.right + theme::scale(4), c.top, c.right, c.bottom };
		theme::text(hdc, item.caption, title, theme::Text, DT_SINGLELINE | DT_VCENTER | DT_LEFT, theme::boldFont());
		break;
	}
	case Kind::Label:
		theme::text(hdc, item.text, c, item.color, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS, item.font);
		break;
	case Kind::Number:
	{
		COLORREF color = item.enabled ? theme::HotText : theme::TextDim;
		theme::text(hdc, item.text, c, color, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
		if (item.enabled)
		{
			int width = theme::textWidth(hdc, item.text);
			theme::dottedUnderline(hdc, c.left, c.left + width, c.bottom - theme::scale(2), color);
		}
		break;
	}
	case Kind::Text:
	case Kind::Multiline:
	{
		theme::fill(hdc, c, item.enabled ? theme::FieldBack : theme::PanelBody);
		theme::frame(hdc, c, theme::FieldBorder);
		RECT inner = { c.left + theme::scale(3), c.top + theme::scale(1), c.right - theme::scale(3), c.bottom - theme::scale(1) };
		UINT format = item.kind == Kind::Multiline ? DT_WORDBREAK | DT_EDITCONTROL | DT_LEFT : DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS;
		theme::text(hdc, item.text, inner, item.enabled ? theme::Text : theme::TextDim, format);
		break;
	}
	case Kind::Check:
	{
		theme::fill(hdc, c, item.enabled ? theme::FieldBack : theme::PanelBody);
		theme::frame(hdc, c, theme::FieldBorder);
		if (item.checked)
		{
			RECT mark = { c.left + 1, c.top + 1, c.right - 1, c.bottom - 1 };
			int w = mark.right - mark.left;
			HPEN pen = CreatePen(PS_SOLID, std::max(1, theme::scale(2)), item.enabled ? theme::Text : theme::TextDim);
			HGDIOBJ old = SelectObject(hdc, pen);
			MoveToEx(hdc, mark.left + w / 5, mark.top + w / 2, nullptr);
			LineTo(hdc, mark.left + w * 2 / 5, mark.top + w * 3 / 4);
			LineTo(hdc, mark.left + w * 4 / 5, mark.top + w / 4);
			SelectObject(hdc, old);
			DeleteObject(pen);
		}
		RECT captionRect = { c.right + theme::scale(5), item.rect.top, item.rect.right + theme::scale(4), item.rect.bottom };
		theme::text(hdc, item.caption, captionRect, captionColor, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
		break;
	}
	case Kind::Choice:
	{
		theme::gradient(hdc, c, theme::shade(theme::ButtonFace, 22), theme::shade(theme::ButtonFace, -16));
		theme::bevel(hdc, c, true);
		theme::frame(hdc, { c.left - 1, c.top - 1, c.right + 1, c.bottom + 1 }, theme::FieldBorder);
		RECT label = { c.left + theme::scale(4), c.top, c.right - theme::scale(16), c.bottom };
		theme::text(hdc, item.text, label, item.enabled ? theme::Text : theme::TextDim, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS);
		int size = theme::scale(10);
		RECT arrow = { c.right - theme::scale(14), c.top + (c.bottom - c.top - size) / 2, c.right - theme::scale(14) + size, c.top + (c.bottom - c.top - size) / 2 + size };
		theme::glyph(hdc, theme::Glyph::Expanded, arrow, theme::Text);
		break;
	}
	case Kind::Button:
	{
		bool pressed = index == m_pressed && index == m_hot;
		COLORREF face = pressed ? theme::ButtonPressed : (index == m_hot && item.enabled ? theme::BevelLight : theme::ButtonFace);
		if (pressed)
			theme::gradient(hdc, c, theme::shade(face, -14), theme::shade(face, 8));
		else
			theme::gradient(hdc, c, theme::shade(face, 22), theme::shade(face, -16));
		theme::frame(hdc, c, theme::FieldBorder);
		theme::bevel(hdc, { c.left + 1, c.top + 1, c.right - 1, c.bottom - 1 }, !pressed);
		COLORREF color = item.enabled ? theme::Text : theme::TextDim;
		int size = theme::scale(14);
		if (item.icon != theme::Glyph::None && item.caption.empty())
		{
			RECT icon = { c.left + (c.right - c.left - size) / 2, c.top + (c.bottom - c.top - size) / 2, 0, 0 };
			icon.right = icon.left + size;
			icon.bottom = icon.top + size;
			theme::glyph(hdc, item.icon, icon, color);
		}
		else
		{
			RECT label = c;
			if (item.icon != theme::Glyph::None)
			{
				RECT icon = { c.left + theme::scale(5), c.top + (c.bottom - c.top - size) / 2, c.left + theme::scale(5) + size, c.top + (c.bottom - c.top - size) / 2 + size };
				theme::glyph(hdc, item.icon, icon, color);
				label.left = icon.right;
			}
			theme::text(hdc, item.caption, label, color, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
		}
		break;
	}
	case Kind::Swatch:
	{
		RECT box = { c.left, c.top, c.left + theme::scale(26), c.bottom };
		theme::frame(hdc, box, theme::FieldBorder);
		RECT inner = { box.left + 2, box.top + 2, box.right - 2, box.bottom - 2 };
		theme::fill(hdc, inner, item.color);
		if (!item.enabled)
			theme::frame(hdc, inner, theme::PanelBody);
		break;
	}
	}
}

void FormPanel::paint(HDC hdc, const RECT &client)
{
	theme::fill(hdc, client, theme::PanelBody);
	POINT old;
	SetViewportOrgEx(hdc, 0, -m_scroll, &old);
	for (size_t i = 0; i < m_items.size(); ++i)
	{
		const Item &item = m_items[i];
		if (item.rect.bottom < m_scroll || item.rect.top > m_scroll + client.bottom)
			continue;
		drawItem(hdc, item, (int)i);
	}
	SetViewportOrgEx(hdc, old.x, old.y, nullptr);

	if (m_contentHeight > client.bottom)
	{
		int track = client.bottom;
		int thumb = std::max(theme::scale(20), track * (int)client.bottom / m_contentHeight);
		int top = (track - thumb) * m_scroll / std::max(1, m_contentHeight - (int)client.bottom);
		RECT bar = { client.right - theme::scale(5), top + 1, client.right - 1, top + thumb - 1 };
		theme::fill(hdc, bar, theme::BevelDark);
	}
}

LRESULT FormPanel::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_SIZE:
		if (m_editing)
			finishEdit(true);
		rebuild();
		return 0;
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK:
	{
		if (m_editing)
			finishEdit(true);
		SetFocus(m_hwnd);
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		int index = hitTest(point);
		if (index < 0)
			return 0;
		Item &item = m_items[index];
		if (!item.enabled && item.kind != Kind::Section)
			return 0;
		if (item.kind == Kind::Number)
		{
			m_dragging = true;
			m_dragMoved = false;
			m_dragStartX = point.x;
			m_dragStartValue = item.number;
			m_dragSpec = item.spec;
			m_dragCommit = item.onNumber;
			m_pressed = index;
			SetCapture(m_hwnd);
			return 0;
		}
		if (item.kind == Kind::Button)
		{
			m_pressed = index;
			m_hot = index;
			SetCapture(m_hwnd);
			InvalidateRect(m_hwnd, nullptr, FALSE);
			return 0;
		}
		activate(index);
		return 0;
	}
	case WM_MOUSEMOVE:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		if (m_dragging)
		{
			int dx = point.x - m_dragStartX;
			if (!m_dragMoved && std::abs(dx) > 2)
			{
				m_dragMoved = true;
				beginEdit();
			}
			if (m_dragMoved)
			{
				double next = m_dragStartValue + dx * m_dragSpec.step;
				next = std::max(m_dragSpec.minimum, std::min(m_dragSpec.maximum, next));
				std::function<void(double)> commit = m_dragCommit;
				commit(next);
			}
			return 0;
		}
		int hot = hitTest(point);
		if (hot != m_hot)
		{
			m_hot = hot;
			InvalidateRect(m_hwnd, nullptr, FALSE);
			TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, m_hwnd, 0 };
			TrackMouseEvent(&track);
		}
		tooltip::hover(m_hwnd, hot >= 0 && !m_editing ? tipFor(m_items[hot]) : std::wstring());
		return 0;
	}
	case WM_MOUSELEAVE:
		tooltip::hide();
		if (m_hot >= 0)
		{
			m_hot = -1;
			InvalidateRect(m_hwnd, nullptr, FALSE);
		}
		return 0;
	case WM_LBUTTONUP:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		int pressed = m_pressed;
		bool wasDragging = m_dragging;
		bool moved = m_dragMoved;
		m_dragging = false;
		m_pressed = -1;
		if (GetCapture() == m_hwnd)
			ReleaseCapture();
		InvalidateRect(m_hwnd, nullptr, FALSE);
		if (pressed < 0 || pressed >= (int)m_items.size())
			return 0;
		if (wasDragging)
		{
			if (!moved && m_items[pressed].kind == Kind::Number)
				startEdit(pressed);
			return 0;
		}
		if (m_items[pressed].kind == Kind::Button && hitTest(point) == pressed)
			activate(pressed);
		return 0;
	}
	case WM_CAPTURECHANGED:
		m_dragging = false;
		return 0;
	case WM_SETCURSOR:
		if (LOWORD(lParam) == HTCLIENT)
		{
			POINT point;
			GetCursorPos(&point);
			ScreenToClient(m_hwnd, &point);
			int index = hitTest(point);
			LPCWSTR cursor = IDC_ARROW;
			if (m_dragging || (index >= 0 && m_items[index].kind == Kind::Number && m_items[index].enabled))
				cursor = IDC_SIZEWE;
			else if (index >= 0 && (m_items[index].kind == Kind::Text || m_items[index].kind == Kind::Multiline) && m_items[index].enabled)
				cursor = IDC_IBEAM;
			SetCursor(LoadCursorW(nullptr, cursor));
			return TRUE;
		}
		break;
	case WM_MOUSEWHEEL:
		setScroll(m_scroll - GET_WHEEL_DELTA_WPARAM(wParam) * theme::scale(48) / WHEEL_DELTA);
		return 0;
	default:
		break;
	}
	return Panel::handle(message, wParam, lParam);
}
