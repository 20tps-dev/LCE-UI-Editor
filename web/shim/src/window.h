// The window manager's own view of a window, shared by window.cpp, controls.cpp, menu.cpp and dialog.cpp.
#pragma once

#include "shim.h"

#include <deque>

struct Subclass { SUBCLASSPROC proc; UINT_PTR id; DWORD_PTR data; };

struct Window
{
	std::wstring className, title;
	WNDPROC proc = nullptr;
	UINT classStyle = 0;
	HCURSOR cursor = nullptr;
	HBRUSH background = nullptr;
	DWORD style = 0, exStyle = 0;
	Window *parent = nullptr; // for child windows
	Window *owner = nullptr; // for top level windows
	std::vector<Window *> children; // topmost first
	RECT rect = { 0, 0, 0, 0 }; // in the parent's client area, or on the screen
	RECT client = { 0, 0, 0, 0 }; // inside rect
	RECT normal = { 0, 0, 0, 0 }; // place to restore to
	LONG_PTR id = 0;
	std::map<int, LONG_PTR> longs;
	std::vector<Subclass> subclasses;
	HFONT font = nullptr;
	Region update;
	bool erase = false, frame = false, visible = false, enabled = true, zoomed = false, iconic = false, destroyed = false;
	int alpha = 255;
	bool popupLook = false; // rounded corners and a shadow, for menus and tooltips
	std::unique_ptr<Surface> surface; // top level windows only
	std::shared_ptr<void> state; // built-in controls keep their data here

	bool child() const { return (style & WS_CHILD) != 0; }
	Window *root() { return child() && parent ? parent->root() : this; }
	int width() const { return client.right - client.left; }
	int height() const { return client.bottom - client.top; }
};

inline Window *toWindow(HWND hwnd) { return reinterpret_cast<Window *>(hwnd); }
inline HWND toHandle(Window *window) { return reinterpret_cast<HWND>(window); }

bool alive(Window *window);
POINT clientOrigin(Window *window); // on the screen
const std::vector<Window *> &topLevel(); // topmost last
Window *activeWindow();
Window *focusWindow();
void activate(Window *window);
RECT screenRect();
void damage(const RECT &screen);
void present();

// Takes the next message, waiting for one when asked to. Menus and move loops use this directly.
bool nextMessage(MSG &msg, bool wait, HWND filter = nullptr, bool remove = true);
// While set, mouse input goes to this instead of the window under the pointer.
extern std::function<bool(MSG &)> g_inputFilter;
extern HHOOK g_hook;
extern HOOKPROC g_hookProc;

void registerControls();
LRESULT menuNotify(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
int trackMenu(HMENU menu, UINT flags, int x, int y, HWND hwnd, const RECT *exclude);
bool dialogMessage(Window *dialog, MSG &msg);
void showCaret(Window *window, const RECT &rect); // client coordinates
void hideCaret(Window *window);
void drawCaption(Window *window, HDC hdc);
bool clipboardText(std::wstring &text);
void setClipboardText(const std::wstring &text);
bool promptText(HWND owner, const std::wstring &title, const std::wstring &label, std::wstring &value);
int pickFromList(HWND owner, const std::wstring &title, const std::wstring &label, const std::vector<std::wstring> &items);
int messageBox(HWND owner, const std::wstring &text, const std::wstring &caption, UINT type);

// Files dropped on the page, or an empty list.
std::vector<std::wstring> takeDroppedFiles();
