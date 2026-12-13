#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

class MenuBar
{
public:
	MenuBar();
	~MenuBar();

	HWND create(HWND parent, HMENU menu);
	HWND hwnd() const { return m_hwnd; }
	int height() const;

	void setWorkspace(const std::wstring &name);
	void setTitle(const std::wstring &title);
	void openMenu(int index, bool keyboard);
	bool openMnemonic(wchar_t key);
	void focusSearch();

	std::function<void(POINT screen)> onWorkspace;
	std::function<void(const std::wstring &text)> onSearch;

private:
	struct Item
	{
		std::wstring text;
		wchar_t mnemonic;
		HMENU popup;
		RECT rect;
	};

	void measure();
	int itemAt(POINT point) const;
	RECT workspaceRect() const;
	RECT searchRect() const;
	RECT captionRect(int index) const;
	int captionAt(POINT point) const;
	void paint(HDC hdc, const RECT &client);
	void track(int index, bool keyboard);
	LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);

	static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
	static LRESULT CALLBACK searchProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
	static LRESULT CALLBACK filterHook(int code, WPARAM wParam, LPARAM lParam);

	HWND m_hwnd;
	HWND m_search;
	WNDPROC m_searchDefault;
	HMENU m_menu;
	std::vector<Item> m_items;
	std::wstring m_workspace;
	std::wstring m_title;
	int m_hot;
	int m_open;
	int m_pending;
	bool m_pendingKeyboard;
	bool m_workspaceHot;
	bool m_tracking;
	bool m_inSubmenu;
	bool m_onPopupItem;
	int m_captionHot;
	int m_captionPressed;
	HHOOK m_hook;
};
