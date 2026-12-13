#pragma once

#include "Panel.h"
#include "Theme.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

struct NumberSpec
{
	double step = 1.0;
	double minimum = -100000.0;
	double maximum = 100000.0;
	int decimals = 1;
	std::wstring suffix;
};

class FormPanel : public Panel
{
public:
	FormPanel(const std::wstring &id, const std::wstring &title);
	~FormPanel() override;

	void refresh(int changes) override;
	void rebuild();

protected:
	virtual void build() = 0;
	virtual void beginEdit() {}
	virtual bool wantsRebuild(int changes) const { (void)changes; return true; }

	void section(const std::wstring &title, bool defaultCollapsed = false);
	bool expanded() const { return m_sectionOpen; }
	void row();
	void indent(int pixels) { m_indent = pixels; }
	void spacer(int height);
	void label(const std::wstring &text, int width = 0, COLORREF color = theme::Text, HFONT font = nullptr);
	void value(const std::wstring &caption, const std::wstring &text);
	void number(const std::wstring &caption, double current, const NumberSpec &spec, std::function<void(double)> commit, bool enabled = true);
	void text(const std::wstring &caption, const std::wstring &current, std::function<void(const std::wstring &)> commit, int width = -1, bool enabled = true);
	void multiline(const std::wstring &current, int lines, std::function<void(const std::wstring &)> commit);
	void check(const std::wstring &caption, bool current, std::function<void(bool)> commit, bool enabled = true);
	void choice(const std::wstring &caption, const std::vector<std::wstring> &options, int selected, std::function<void(int)> commit, int width = 0, bool enabled = true);
	void button(const std::wstring &caption, std::function<void()> click, int width = 0, theme::Glyph icon = theme::Glyph::None, bool enabled = true);
	void swatch(const std::wstring &caption, COLORREF color, std::function<void(COLORREF)> commit, bool enabled = true);
	void hint(const std::wstring &tip);

	int availableWidth() const;
	static std::wstring formatNumber(double value, int decimals);

	void onCreate() override;
	void paint(HDC hdc, const RECT &client) override;
	LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam) override;

private:
	enum class Kind
	{
		Section,
		Label,
		Number,
		Text,
		Multiline,
		Check,
		Choice,
		Button,
		Swatch,
	};

	struct Item
	{
		Kind kind;
		RECT rect;
		RECT control;
		std::wstring caption;
		std::wstring text;
		std::wstring tip;
		double number = 0.0;
		NumberSpec spec;
		std::vector<std::wstring> options;
		int selected = 0;
		bool checked = false;
		bool enabled = true;
		COLORREF color = 0;
		HFONT font = nullptr;
		theme::Glyph icon = theme::Glyph::None;
		int lines = 1;
		std::function<void(double)> onNumber;
		std::function<void(const std::wstring &)> onText;
		std::function<void(bool)> onCheck;
		std::function<void(int)> onChoice;
		std::function<void()> onClick;
		std::function<void(COLORREF)> onColor;
	};

	Item &add(Kind kind, int width, int height);
	void placeCaption(const std::wstring &caption, Item &item);
	int hitTest(POINT point) const;
	std::wstring tipFor(const Item &item) const;
	void activate(int index);
	void startEdit(int index);
	void finishEdit(bool commit);
	void setScroll(int value);
	void drawItem(HDC hdc, const Item &item, int index) const;
	static LRESULT CALLBACK editProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

	std::vector<Item> m_items;
	std::map<std::wstring, bool> m_collapsed;
	bool m_sectionOpen;
	int m_x;
	int m_y;
	int m_indent;
	int m_rowHeight;
	int m_contentHeight;
	int m_scroll;
	HDC m_measure;

	int m_hot;
	int m_pressed;
	bool m_dragging;
	bool m_dragMoved;
	int m_dragStartX;
	double m_dragStartValue;
	NumberSpec m_dragSpec;
	std::function<void(double)> m_dragCommit;

	HWND m_edit;
	WNDPROC m_editDefault;
	bool m_editing;
	bool m_editMultiline;
	NumberSpec m_editSpec;
	std::function<void(double)> m_editNumber;
	std::function<void(const std::wstring &)> m_editText;
	bool m_rebuildPending;
};
