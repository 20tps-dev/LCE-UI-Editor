#include "Tooltip.h"

#include <commctrl.h>

namespace tooltip
{

namespace
{

const UINT kDelay = 600;
const UINT kQuickDelay = 80;
const UINT kPoll = 100;
const DWORD kQuickWindow = 600;

HWND g_tip;
HWND g_owner;
std::wstring g_text;
UINT_PTR g_timer;
bool g_shown;
DWORD g_hiddenAt;

void ensure()
{
	if (g_tip)
		return;
	g_tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT,
		CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
	TOOLINFOW info = { sizeof(info) };
	info.uFlags = TTF_TRACK | TTF_ABSOLUTE;
	info.uId = 1;
	info.lpszText = const_cast<wchar_t *>(L"");
	SendMessageW(g_tip, TTM_ADDTOOLW, 0, (LPARAM)&info);
	SendMessageW(g_tip, TTM_SETMAXTIPWIDTH, 0, 420);
}

void stopTimer()
{
	if (g_timer)
		KillTimer(nullptr, g_timer);
	g_timer = 0;
}

bool cursorOverOwner()
{
	if (!g_owner || !IsWindow(g_owner))
		return false;
	POINT cursor;
	GetCursorPos(&cursor);
	HWND under = WindowFromPoint(cursor);
	return under == g_owner || IsChild(g_owner, under);
}

void deactivate()
{
	if (g_shown && g_tip)
	{
		TOOLINFOW info = { sizeof(info) };
		info.uId = 1;
		SendMessageW(g_tip, TTM_TRACKACTIVATE, FALSE, (LPARAM)&info);
		g_hiddenAt = GetTickCount();
	}
	g_shown = false;
}

void CALLBACK tick(HWND, UINT, UINT_PTR, DWORD)
{
	if (!cursorOverOwner() || (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000)
	{
		stopTimer();
		deactivate();
		g_owner = nullptr;
		g_text.clear();
		return;
	}
	if (g_shown)
		return;
	ensure();
	TOOLINFOW info = { sizeof(info) };
	info.uId = 1;
	info.lpszText = const_cast<wchar_t *>(g_text.c_str());
	SendMessageW(g_tip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&info);
	POINT cursor;
	GetCursorPos(&cursor);
	SendMessageW(g_tip, TTM_TRACKPOSITION, 0, MAKELPARAM(cursor.x + 2, cursor.y + GetSystemMetrics(SM_CYCURSOR) / 2 + 4));
	SendMessageW(g_tip, TTM_TRACKACTIVATE, TRUE, (LPARAM)&info);
	SetWindowPos(g_tip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
	g_shown = true;
	stopTimer();
	g_timer = SetTimer(nullptr, 0, kPoll, tick);
}

}

void hover(HWND owner, const std::wstring &text)
{
	if (owner == g_owner && text == g_text)
		return;
	bool quick = g_shown || GetTickCount() - g_hiddenAt < kQuickWindow;
	stopTimer();
	deactivate();
	g_owner = text.empty() ? nullptr : owner;
	g_text = text;
	if (!text.empty())
		g_timer = SetTimer(nullptr, 0, quick ? kQuickDelay : kDelay, tick);
}

void hide()
{
	stopTimer();
	deactivate();
	g_owner = nullptr;
	g_text.clear();
}

}
