#pragma once

#include <windows.h>

#include <string>

class Panel
{
public:
	Panel(const std::wstring &id, const std::wstring &title);
	virtual ~Panel();

	HWND create(HWND parent);
	HWND hwnd() const { return m_hwnd; }
	const std::wstring &id() const { return m_id; }
	const std::wstring &title() const { return m_title; }

	virtual void refresh(int changes) { (void)changes; }
	virtual SIZE preferredSize() const { return { 260, 200 }; }
	virtual bool fixedHeight() const { return false; }
	virtual bool headerless() const { return false; }

	void invalidate() const;

protected:
	virtual void onCreate() {}
	virtual void paint(HDC hdc, const RECT &client);
	virtual LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);

	RECT clientRect() const;

	HWND m_hwnd;

private:
	static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

	std::wstring m_id;
	std::wstring m_title;
};
