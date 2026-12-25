// Windows, messages, input, painting and the compositor that puts the windows on the page's canvas.
#include "window.h"

#include <emscripten.h>

#include <algorithm>
#include <cassert>
#include <set>

// web/page/host.js queues what happens on the page. Nothing there calls into this module; events are collected here.
EM_JS(int, js_event, (int *out), {
	const e = LCE.events.shift();
	if (!e) return 0;
	for (let i = 0; i < 8; ++i) HEAP32[(out >> 2) + i] = e[i] | 0;
	return 1;
});
EM_ASYNC_JS(void, js_wait, (int milliseconds), { await LCE.wait(milliseconds); });
EM_JS(int, js_screen, (int what), { return LCE.screen(what); });
EM_JS(void, js_present, (const void *pixels, int x, int y, int width, int height), { LCE.present(HEAPU8.buffer, pixels, x, y, width, height); });
EM_JS(void, js_unsaved, (int unsaved), { LCE.unsaved = !!unsaved; });
EM_JS(void, js_cursor, (int id), { LCE.cursor(id); });
EM_JS(void, js_title, (const wchar_t *text), { document.title = UTF32ToString(text); });
EM_JS_DEPS(lce_window, "$UTF32ToString");

std::function<bool(MSG &)> g_inputFilter;
HHOOK g_hook;
HOOKPROC g_hookProc;

namespace
{

struct WindowClass { WNDPROC proc; UINT style; HCURSOR cursor; HBRUSH background; };
struct Timer { UINT_PTR id; UINT elapse; TIMERPROC proc; double due; };

std::map<std::wstring, WindowClass> g_classes;
std::set<Window *> g_windows;
std::vector<Window *> g_top;
std::vector<Window *> g_graveyard;
std::deque<MSG> g_posted;
std::map<std::pair<HWND, UINT_PTR>, Timer> g_timers;
Window *g_focus, *g_active, *g_capture, *g_hover, *g_tracked;
bool g_quit;
int g_quitCode;
POINT g_cursor = { -1, -1 };
int g_cursorId;
BYTE g_keys[256];
std::map<DWORD, wchar_t> g_chars; // characters typed, by the time stamp of their key message
DWORD g_stamp;
double g_lastYield;
std::unique_ptr<Surface> g_screen;
Region g_damage;
Window *g_lastClick;
int g_lastClickButton, g_lastClickHit;
double g_lastClickAt;
POINT g_lastClickPoint;
bool g_altAlone;
Window *g_caretWindow;
RECT g_caretRect;
bool g_caretOn;
double g_caretAt;
int g_paintDepth;

int sizeOf(const RECT &r) { return std::max<LONG>(0, r.right - r.left) * std::max<LONG>(0, r.bottom - r.top); }
RECT moved(const RECT &r, int dx, int dy) { return { r.left + dx, r.top + dy, r.right + dx, r.bottom + dy }; }
double now() { return emscripten_get_now(); }

LRESULT send(Window *window, UINT message, WPARAM wParam = 0, LPARAM lParam = 0)
{
	return SendMessageW(toHandle(window), message, wParam, lParam);
}

bool captioned(const Window *w) { return !w->child() && (w->style & WS_CAPTION) == WS_CAPTION; }

// The part of a top level window that can be seen. Resize borders outside the edge line are invisible.
RECT visibleRect(const Window *w)
{
	RECT r = w->rect;
	if (captioned(w) && !w->zoomed && !w->iconic)
	{
		int border = dpiScale(7);
		r = { r.left + border, r.top, r.right - border, r.bottom - border };
	}
	return r;
}

int shadowSize(const Window *w)
{
	if (w->iconic || w->zoomed)
		return 0;
	if (w->popupLook)
		return dpiScale(6);
	return captioned(w) ? dpiScale(16) : (w->classStyle & CS_DROPSHADOW) ? dpiScale(6) : 0;
}

int cornerRadius(const Window *w)
{
	if (w->iconic || w->zoomed)
		return 0;
	return captioned(w) ? dpiScale(8) : w->popupLook ? dpiScale(w->className == TOOLTIPS_CLASSW ? 4 : 8) : 0;
}

void damageWindow(const Window *w)
{
	RECT r = visibleRect(w);
	InflateRect(&r, shadowSize(w), shadowSize(w) * 3 / 2);
	damage(r);
}

bool shown(Window *w)
{
	for (; w; w = w->parent)
	{
		if (!w->visible || (w->iconic && !w->child()))
			return false;
		if (!w->child())
			return true;
	}
	return false;
}

// Client area in surface coordinates.
POINT surfaceOrigin(Window *w)
{
	POINT at = { w->client.left, w->client.top };
	for (; w->child() && w->parent; w = w->parent)
	{
		at.x += w->rect.left + w->parent->client.left;
		at.y += w->rect.top + w->parent->client.top;
	}
	return at;
}

// What can be drawn on, in surface coordinates.
Region visibleRegion(Window *w, bool clipChildren)
{
	POINT origin = surfaceOrigin(w);
	Region region(1, RECT{ origin.x, origin.y, origin.x + w->width(), origin.y + w->height() });
	Surface *surface = w->root()->surface.get();
	if (!surface)
		return Region();
	regionIntersect(region, { 0, 0, surface->width, surface->height });
	for (Window *c = w; c->child() && c->parent; c = c->parent)
	{
		POINT p = surfaceOrigin(c->parent);
		regionIntersect(region, { p.x, p.y, p.x + c->parent->width(), p.y + c->parent->height() });
		if (!(c->style & WS_CLIPSIBLINGS))
			continue;
		for (Window *sibling : c->parent->children)
		{
			if (sibling == c)
				break;
			if (sibling->visible)
				regionSubtract(region, moved(sibling->rect, p.x, p.y));
		}
	}
	if (clipChildren && (w->style & WS_CLIPCHILDREN))
	{
		for (Window *c : w->children)
		{
			if (c->visible)
				regionSubtract(region, moved(c->rect, origin.x, origin.y));
		}
	}
	return region;
}

void invalidate(Window *w, const RECT &area, bool erase, bool always)
{
	RECT r = intersection(area, { 0, 0, w->width(), w->height() });
	if (emptyRect(r) || !w->visible)
		return;
	regionAdd(w->update, r);
	w->erase |= erase;
	if (!always && (w->style & WS_CLIPCHILDREN))
		return;
	for (Window *c : w->children)
		invalidate(c, moved(r, -c->rect.left, -c->rect.top), erase, always);
}

void exposeParent(Window *w, const RECT &area)
{
	if (w->child() && w->parent)
		invalidate(w->parent, area, true, true);
}

void computeClient(Window *w)
{
	w->client = { 0, 0, w->rect.right - w->rect.left, w->rect.bottom - w->rect.top };
	if (w->child() || w->iconic)
		return;
	NCCALCSIZE_PARAMS params = {};
	params.rgrc[0] = w->rect;
	send(w, WM_NCCALCSIZE, TRUE, (LPARAM)&params);
	w->client = moved(params.rgrc[0], -w->rect.left, -w->rect.top);
	w->client.right = std::max(w->client.left, w->client.right);
	w->client.bottom = std::max(w->client.top, w->client.bottom);
}

void ensureSurface(Window *w)
{
	int width = std::max<int>(1, w->rect.right - w->rect.left), height = std::max<int>(1, w->rect.bottom - w->rect.top);
	if (w->surface && w->surface->width == width && w->surface->height == height)
		return;
	std::unique_ptr<Surface> next(new Surface(width, height));
	std::fill(next->pixels.begin(), next->pixels.end(), 0xfff0f0f0);
	if (w->surface)
	{
		for (int y = 0; y < std::min(height, w->surface->height); ++y)
			std::copy(w->surface->row(y), w->surface->row(y) + std::min(width, w->surface->width), next->row(y));
	}
	w->surface = std::move(next);
	w->frame = true;
}

void place(Window *w, const RECT &to)
{
	RECT old = w->rect;
	bool sized = to.right - to.left != old.right - old.left || to.bottom - to.top != old.bottom - old.top;
	bool shifted = to.left != old.left || to.top != old.top;
	if (!sized && !shifted)
		return;
	if (!w->child() && w->visible)
		damageWindow(w);
	w->rect = to;
	computeClient(w);
	if (!w->child())
	{
		ensureSurface(w);
		if (w->visible)
			damageWindow(w);
	}
	else if (w->visible)
	{
		exposeParent(w, old);
		invalidate(w, { 0, 0, w->width(), w->height() }, true, true);
	}
	if (shifted)
		send(w, WM_MOVE, 0, MAKELPARAM(to.left, to.top));
	if (sized && alive(w))
	{
		send(w, WM_SIZE, w->iconic ? SIZE_MINIMIZED : w->zoomed ? SIZE_MAXIMIZED : SIZE_RESTORED, MAKELPARAM(w->width(), w->height()));
		if (alive(w) && !w->child())
			invalidate(w, { 0, 0, w->width(), w->height() }, true, false);
	}
}

void raise(Window *w)
{
	std::vector<Window *> &list = w->child() && w->parent ? w->parent->children : g_top;
	auto it = std::find(list.begin(), list.end(), w);
	if (it == list.end())
		return;
	if (w->child())
	{
		if (it == list.begin())
			return;
		list.erase(it);
		list.insert(list.begin(), w);
		if (w->visible)
			invalidate(w, { 0, 0, w->width(), w->height() }, true, true);
		return;
	}
	auto level = [](Window *x) { return (x->exStyle & WS_EX_TOPMOST) ? 1 : 0; };
	auto owns = [](Window *owner, Window *x) {
		for (x = x->owner; x; x = x->owner)
			if (x == owner)
				return true;
		return false;
	};
	// A window takes the ones it owns along, so that they stay in front of it.
	std::vector<Window *> group, rest;
	for (Window *x : list)
		(x == w || owns(w, x) ? group : rest).push_back(x);
	std::stable_partition(group.begin(), group.end(), [&](Window *x) { return x == w; });
	std::vector<Window *> next;
	for (int l = 0; l < 2; ++l)
	{
		for (Window *x : rest)
			if (level(x) == l)
				next.push_back(x);
		for (Window *x : group)
			if (level(x) == l)
				next.push_back(x);
	}
	if (next != list)
	{
		list = next;
		for (Window *x : group)
			if (x->visible)
				damageWindow(x);
	}
}

void setVisible(Window *w, bool visible)
{
	if (w->visible == visible)
		return;
	if (!visible)
	{
		if (!w->child())
			damageWindow(w);
		w->visible = false;
		w->style &= ~WS_VISIBLE;
		w->update.clear();
		exposeParent(w, w->rect);
		if (g_focus && (g_focus == w || IsChild(toHandle(w), toHandle(g_focus))))
			SetFocus(w->child() ? toHandle(w->parent) : nullptr);
	}
	else
	{
		w->visible = true;
		w->style |= WS_VISIBLE;
		w->frame = true;
		if (!w->child())
		{
			ensureSurface(w);
			damageWindow(w);
		}
		invalidate(w, { 0, 0, w->width(), w->height() }, true, true);
	}
	send(w, WM_SHOWWINDOW, visible, 0);
	if (!visible && alive(w) && g_active == w)
	{
		Window *next = w->owner && w->owner->visible ? w->owner : nullptr;
		for (size_t i = g_top.size(); !next && i-- > 0;)
		{
			if (g_top[i] != w && g_top[i]->visible && g_top[i]->enabled && !(g_top[i]->exStyle & WS_EX_NOACTIVATE))
				next = g_top[i];
		}
		activate(next);
	}
}

RECT maximizedRect()
{
	int border = GetSystemMetrics(SM_CXFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
	RECT r = screenRect();
	return { r.left - border, r.top - border, r.right + border, r.bottom + border };
}

RECT iconicRect(const Window *w)
{
	RECT r = screenRect();
	int index = 0;
	for (Window *other : g_top)
	{
		if (other == w)
			break;
		index += other->iconic;
	}
	int width = dpiScale(240), height = dpiScale(34);
	return { index * width, r.bottom - height, (index + 1) * width, r.bottom };
}

void setShowState(Window *w, bool zoomed, bool iconic)
{
	if (w->zoomed == zoomed && w->iconic == iconic)
		return;
	if (!w->zoomed && !w->iconic)
		w->normal = w->rect;
	if (w->visible)
		damageWindow(w);
	bool wasIconic = w->iconic;
	w->iconic = iconic;
	if (!iconic)
		w->zoomed = zoomed;
	RECT target = iconic ? iconicRect(w) : zoomed ? maximizedRect() : w->normal;
	w->style = (w->style & ~(WS_MAXIMIZE | WS_MINIMIZE)) | (iconic ? WS_MINIMIZE : zoomed ? WS_MAXIMIZE : 0);
	place(w, target);
	if (!alive(w))
		return;
	w->frame = true;
	if (w->visible)
		damageWindow(w);
	if (wasIconic || !iconic)
		invalidate(w, { 0, 0, w->width(), w->height() }, true, true);
	for (Window *owned : g_top)
	{
		if (owned->owner == w && owned->visible)
			damageWindow(owned);
	}
}

// Windows owned by a minimised window are hidden with it.
bool hiddenByOwner(const Window *w)
{
	for (const Window *o = w->owner; o; o = o->owner)
	{
		if (o->iconic)
			return true;
	}
	return false;
}

void drawFrame(Window *w)
{
	w->frame = false;
	if (w->child() || !w->surface || (!captioned(w) && !w->iconic))
		return;
	DcObject dc;
	dc.surface = w->surface.get();
	dc.state.clip.assign(1, RECT{ 0, 0, w->surface->width, w->surface->height });
	if (!w->iconic)
		regionSubtract(dc.state.clip, w->client);
	drawCaption(w, toHandle(&dc));
	damageWindow(w);
}

// Compositor

float cornerCoverage(int x, int y, int width, int height, int radius)
{
	if (!radius)
		return 1.0f;
	float cx = x < radius ? radius - x - 0.5f : x >= width - radius ? x + 0.5f - (width - radius) : 0.0f;
	float cy = y < radius ? radius - y - 0.5f : y >= height - radius ? y + 0.5f - (height - radius) : 0.0f;
	if (cx <= 0 || cy <= 0)
		return 1.0f;
	return std::max(0.0f, std::min(1.0f, radius + 0.5f - sqrtf(cx * cx + cy * cy)));
}

inline DWORD mix(DWORD under, DWORD over, unsigned k)
{
	DWORD rb = ((over & 0xff00ff) * k + (under & 0xff00ff) * (255 - k) + 0x800080);
	DWORD g = ((over & 0x00ff00) >> 8) * k + ((under & 0x00ff00) >> 8) * (255 - k) + 0x80;
	rb = ((rb + ((rb >> 8) & 0xff00ff)) >> 8) & 0xff00ff;
	g = ((g + (g >> 8)) >> 8) & 0xff;
	return 0xff000000 | rb | (g << 8);
}

void composeWindow(Window *w, const RECT &area)
{
	RECT box = visibleRect(w);
	int shadow = shadowSize(w), radius = cornerRadius(w);
	if (shadow)
	{
		RECT outer = { box.left - shadow, box.top - shadow / 2, box.right + shadow, box.bottom + shadow * 3 / 2 };
		RECT part = intersection(outer, area);
		float strength = captioned(w) ? (w == g_active ? 70.0f : 40.0f) : 45.0f;
		for (int y = part.top; y < part.bottom; ++y)
		{
			DWORD *row = g_screen->row(y);
			for (int x = part.left; x < part.right; ++x)
			{
				if (y >= box.top + radius && y < box.bottom - radius && x >= box.left && x < box.right)
				{
					x = box.right - 1;
					continue;
				}
				float dx = std::max(std::max(box.left + radius - x, x + 1 - box.right + radius), 0L);
				float dy = std::max(std::max(box.top + shadow / 3 + radius - y, y + 1 - box.bottom - shadow / 3 + radius), 0L);
				float distance = sqrtf(dx * dx + dy * dy) - radius;
				if (distance >= shadow)
					continue;
				float t = 1.0f - std::max(0.0f, distance) / shadow;
				row[x] = mix(row[x], 0xff000000, (unsigned)(strength * t * t));
			}
		}
	}
	RECT part = intersection(box, area);
	int width = box.right - box.left, height = box.bottom - box.top;
	for (int y = part.top; y < part.bottom; ++y)
	{
		if (part.left >= part.right || y - w->rect.top >= w->surface->height)
			break;
		DWORD *to = g_screen->row(y);
		const DWORD *from = w->surface->row(y - w->rect.top) - w->rect.left;
		bool rounded = radius && (y < box.top + radius || y >= box.bottom - radius);
		if (w->alpha == 255 && !rounded)
		{
			std::copy(from + part.left, from + part.right, to + part.left);
			continue;
		}
		for (int x = part.left; x < part.right; ++x)
		{
			float k = rounded ? cornerCoverage(x - box.left, y - box.top, width, height, radius) : 1.0f;
			to[x] = mix(to[x], from[x], (unsigned)(w->alpha * k + 0.5f));
		}
	}
}

void blinkCaret()
{
	if (g_caretWindow && now() - g_caretAt >= 530)
	{
		g_caretOn = !g_caretOn;
		g_caretAt = now();
		POINT o = clientOrigin(g_caretWindow);
		damage(moved(g_caretRect, o.x, o.y));
	}
}

// Input

bool topVisible(Window *w)
{
	return w->visible && !hiddenByOwner(w);
}

Window *hitChild(Window *w, POINT screen, LRESULT &code)
{
	if (!w->visible || (w->child() && !w->enabled))
		return nullptr;
	POINT origin = w->child() ? clientOrigin(w->parent) : POINT{ 0, 0 };
	RECT r = moved(w->rect, origin.x, origin.y);
	if (!PtInRect(&r, screen))
		return nullptr;
	if (w->iconic)
	{
		code = HTCAPTION;
		return w;
	}
	POINT c = clientOrigin(w);
	RECT inside = { c.x, c.y, c.x + w->width(), c.y + w->height() };
	if (PtInRect(&inside, screen) && w->enabled)
	{
		std::vector<Window *> children = w->children;
		for (Window *child : children)
		{
			if (Window *found = hitChild(child, screen, code))
				return found;
		}
	}
	code = w->enabled ? send(w, WM_NCHITTEST, 0, MAKELPARAM(screen.x, screen.y)) : HTCLIENT;
	return code == HTTRANSPARENT ? nullptr : w;
}

Window *hitScreen(POINT screen, LRESULT &code)
{
	std::vector<Window *> list = g_top;
	for (size_t i = list.size(); i-- > 0;)
	{
		if (!topVisible(list[i]))
			continue;
		if (Window *found = hitChild(list[i], screen, code))
			return found;
	}
	code = HTNOWHERE;
	return nullptr;
}

WPARAM mouseKeys()
{
	return (g_keys[VK_LBUTTON] & 0x80 ? MK_LBUTTON : 0) | (g_keys[VK_RBUTTON] & 0x80 ? MK_RBUTTON : 0) | (g_keys[VK_MBUTTON] & 0x80 ? MK_MBUTTON : 0)
		| (g_keys[VK_SHIFT] & 0x80 ? MK_SHIFT : 0) | (g_keys[VK_CONTROL] & 0x80 ? MK_CONTROL : 0);
}

MSG makeMessage(Window *w, UINT message, WPARAM wParam, LPARAM lParam)
{
	return { toHandle(w), message, wParam, lParam, ++g_stamp, g_cursor };
}

void setHover(Window *w)
{
	g_hover = w;
	if (g_tracked && g_tracked != w)
	{
		if (alive(g_tracked))
			g_posted.push_back(makeMessage(g_tracked, WM_MOUSELEAVE, 0, 0));
		g_tracked = nullptr;
	}
}

bool mouseMessage(UINT message, WPARAM extra, MSG &out)
{
	if (g_inputFilter)
	{
		out = makeMessage(nullptr, message, mouseKeys() | extra, MAKELPARAM(g_cursor.x, g_cursor.y));
		return true;
	}
	bool wheel = message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL;
	LRESULT code = HTCLIENT;
	Window *target = g_capture;
	if (!target)
	{
		target = hitScreen(g_cursor, code);
		setHover(target && target->enabled ? target : nullptr);
	}
	if (wheel)
	{
		// Goes to the window under the pointer, as Windows 10 and later do by default.
		if (!target || !target->enabled)
			return false;
		out = makeMessage(target, message, mouseKeys() | extra, MAKELPARAM(g_cursor.x, g_cursor.y));
		return true;
	}
	bool down = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN;
	if (!target)
		return false;
	Window *root = target->root();
	if (!root->enabled)
	{
		if (message == WM_MOUSEMOVE)
			SetCursor(LoadCursorW(nullptr, IDC_ARROW));
		if (down)
		{
			// A click behind a dialog brings the dialog forward.
			for (size_t i = g_top.size(); i-- > 0;)
			{
				if (g_top[i]->visible && g_top[i]->enabled && !(g_top[i]->exStyle & WS_EX_NOACTIVATE))
				{
					activate(g_top[i]);
					break;
				}
			}
			MessageBeep(MB_OK);
		}
		return false;
	}
	if (root->iconic)
	{
		if (message == WM_LBUTTONDOWN)
			ShowWindow(toHandle(root), SW_RESTORE);
		return false;
	}
	if (!g_capture)
	{
		if (down)
		{
			LRESULT activation = send(target, WM_MOUSEACTIVATE, (WPARAM)toHandle(root), MAKELPARAM(code, message));
			if (activation != MA_NOACTIVATE && g_active != root && !(root->exStyle & WS_EX_NOACTIVATE))
				activate(root);
			if (!alive(target))
				return false;
		}
		send(target, WM_SETCURSOR, (WPARAM)toHandle(target), MAKELPARAM(code, message));
		if (!alive(target))
			return false;
	}
	if (down)
	{
		double at = now();
		int slop = dpiScale(2);
		bool twice = g_lastClick == target && g_lastClickButton == (int)message && g_lastClickHit == code && at - g_lastClickAt < 500
			&& abs(g_lastClickPoint.x - g_cursor.x) <= slop && abs(g_lastClickPoint.y - g_cursor.y) <= slop;
		if (twice && ((target->classStyle & CS_DBLCLKS) || code != HTCLIENT))
			message += 2;
		g_lastClick = twice ? nullptr : target;
		g_lastClickButton = message;
		g_lastClickHit = (int)code;
		g_lastClickAt = at;
		g_lastClickPoint = g_cursor;
	}
	if (code != HTCLIENT)
	{
		out = makeMessage(target, message - WM_MOUSEMOVE + WM_NCMOUSEMOVE, code, MAKELPARAM(g_cursor.x, g_cursor.y));
		return true;
	}
	POINT origin = clientOrigin(target);
	out = makeMessage(target, message, mouseKeys() | extra, MAKELPARAM(g_cursor.x - origin.x, g_cursor.y - origin.y));
	return true;
}

// Kinds of event, shared with host.js.
enum { EvMove = 1, EvDown, EvUp, EvWheel, EvKeyDown, EvKeyUp, EvLeave, EvResize, EvDrop, EvClose, EvBlur };

// Files can arrive before a window is ready for them, such as while the splash screen is up. A dialog refuses them.
bool g_dropped;

bool deliverDrop(MSG &out)
{
	for (size_t i = g_top.size(); i-- > 0;)
	{
		Window *w = g_top[i];
		if (!(w->exStyle & WS_EX_ACCEPTFILES) || !w->visible)
			continue;
		g_dropped = false;
		if (w->enabled)
			out = makeMessage(w, WM_DROPFILES, 1, 0);
		else
			EM_ASM({ LCE.dropped.length = 0; });
		return w->enabled;
	}
	return false;
}

// The main window is told that the session is ending, so that it can save its settings.
Window *mainWindow()
{
	for (Window *w : g_top)
	{
		if (!w->owner && (w->style & WS_CAPTION) == WS_CAPTION)
			return w;
	}
	return nullptr;
}

bool translateEvent(const int *e, MSG &out)
{
	auto modifiers = [&](int bits) {
		g_keys[VK_SHIFT] = bits & 1 ? 0x80 : 0;
		g_keys[VK_CONTROL] = bits & 2 ? 0x80 : 0;
		g_keys[VK_MENU] = bits & 4 ? 0x80 : 0;
	};
	static const int buttons[3] = { VK_LBUTTON, VK_MBUTTON, VK_RBUTTON };
	static const UINT downs[3] = { WM_LBUTTONDOWN, WM_MBUTTONDOWN, WM_RBUTTONDOWN };
	switch (e[0])
	{
	case EvMove:
		g_cursor = { e[1], e[2] };
		modifiers(e[3]);
		return mouseMessage(WM_MOUSEMOVE, 0, out);
	case EvDown:
	case EvUp:
		if (e[4] < 0 || e[4] > 2)
			return false;
		g_cursor = { e[1], e[2] };
		modifiers(e[3]);
		g_altAlone = false;
		g_keys[buttons[e[4]]] = e[0] == EvDown ? 0x80 : 0;
		return mouseMessage(downs[e[4]] + (e[0] == EvUp ? 1 : 0), 0, out);
	case EvWheel:
		g_cursor = { e[1], e[2] };
		modifiers(e[3]);
		return mouseMessage(e[5] ? WM_MOUSEHWHEEL : WM_MOUSEWHEEL, (WPARAM)(WORD)(short)e[4] << 16, out);
	case EvKeyDown:
	case EvKeyUp:
	{
		bool down = e[0] == EvKeyDown;
		int key = e[1] & 255;
		modifiers(e[3]);
		if (key == VK_SHIFT || key == VK_CONTROL || key == VK_MENU)
			g_keys[key] = down ? 0x80 : 0;
		else
			g_keys[key] = down ? 0x80 : 0;
		bool alt = (e[3] & 4) || key == VK_MENU;
		bool system = (alt && !(e[3] & 2)) || key == VK_F10;
		if (down)
			g_altAlone = key == VK_MENU;
		Window *target = g_focus ? g_focus : g_active;
		if (!target || !target->root()->enabled)
			return false;
		LPARAM info = 1 | (alt ? 1 << 29 : 0) | (down && e[4] ? 1 << 30 : 0) | (down ? 0 : 3u << 30);
		out = makeMessage(target, down ? (system ? WM_SYSKEYDOWN : WM_KEYDOWN) : (system ? WM_SYSKEYUP : WM_KEYUP), key, info);
		if (down && e[2])
			g_chars[out.time] = (wchar_t)e[2];
		return true;
	}
	case EvLeave:
		if (!g_capture)
		{
			g_cursor = { -1, -1 };
			setHover(nullptr);
			if (g_inputFilter)
				return mouseMessage(WM_MOUSEMOVE, 0, out);
		}
		return false;
	case EvResize:
	{
		g_screen.reset(new Surface(js_screen(0), js_screen(1)));
		g_damage.clear();
		damage(screenRect());
		std::vector<Window *> list = g_top;
		for (Window *w : list)
		{
			if (alive(w) && w->iconic)
				place(w, iconicRect(w));
			else if (alive(w) && w->zoomed)
				place(w, maximizedRect());
			else if (alive(w) && w->visible)
			{
				// Keep something to grab on the page when it gets smaller.
				RECT r = w->rect;
				OffsetRect(&r, std::min(0, g_screen->width - dpiScale(120) - (int)r.left), std::min(0, g_screen->height - dpiScale(40) - (int)r.top));
				if (!EqualRect(&r, &w->rect))
					place(w, r);
			}
		}
		return false;
	}
	case EvDrop:
		g_dropped = true;
		return false;
	case EvClose:
		if (Window *w = mainWindow())
			send(w, WM_ENDSESSION, TRUE);
		return false;
	case EvBlur:
		memset(g_keys, 0, sizeof(g_keys));
		g_altAlone = false;
		if (g_capture)
			ReleaseCapture();
		return false;
	default:
		return false;
	}
}

Window *findPaint(Window *w)
{
	if (!w->visible || w->iconic)
		return nullptr;
	if (!w->update.empty())
		return w;
	for (size_t i = w->children.size(); i-- > 0;)
	{
		if (Window *found = findPaint(w->children[i]))
			return found;
	}
	return nullptr;
}

bool matches(const MSG &msg, HWND filter)
{
	return !filter || msg.hwnd == filter || IsChild(filter, msg.hwnd);
}

void yieldToPage(int milliseconds)
{
	present();
	static bool unsaved = false;
	if (Window *w = mainWindow())
	{
		bool now = !send(w, WM_QUERYENDSESSION);
		if (now != unsaved)
			js_unsaved(unsaved = now);
	}
	if (!g_paintDepth)
		purgeDeletedObjects();
	for (Window *w : g_graveyard)
		delete w;
	g_graveyard.clear();
	js_wait(milliseconds);
	g_lastYield = now();
}

}

int dpiScale(int pixels)
{
	static int dpi = 0;
	if (!dpi)
		dpi = js_screen(2);
	return (pixels * dpi + 48) / 96;
}

bool alive(Window *window) { return window && g_windows.count(window); }
const std::vector<Window *> &topLevel() { return g_top; }
Window *activeWindow() { return g_active; }
Window *focusWindow() { return g_focus; }
RECT screenRect() { return { 0, 0, js_screen(0), js_screen(1) }; }

void damage(const RECT &screen)
{
	RECT r = intersection(screen, screenRect());
	if (!emptyRect(r))
		regionAdd(g_damage, r);
}

void present()
{
	for (Window *w : g_top)
	{
		if (w->visible && w->frame)
			drawFrame(w);
	}
	blinkCaret();
	if (g_damage.empty())
		return;
	if (!g_screen)
	{
		g_screen.reset(new Surface(js_screen(0), js_screen(1)));
		g_damage.assign(1, { 0, 0, g_screen->width, g_screen->height });
	}
	Region region;
	region.swap(g_damage);
	for (const RECT &r : region)
	{
		// Nothing under a maximised window can be seen.
		size_t first = 0;
		for (size_t i = g_top.size(); i-- > 0 && !first;)
		{
			Window *w = g_top[i];
			RECT v = visibleRect(w);
			if (topVisible(w) && w->surface && w->alpha == 255 && !cornerRadius(w) && v.left <= r.left && v.top <= r.top && v.right >= r.right && v.bottom >= r.bottom)
				first = i + 1;
		}
		if (!first)
		{
			for (int y = r.top; y < r.bottom; ++y)
				std::fill(g_screen->row(y) + r.left, g_screen->row(y) + r.right, 0xff20242a);
		}
		for (size_t i = first ? first - 1 : 0; i < g_top.size(); ++i)
		{
			if (topVisible(g_top[i]) && g_top[i]->surface)
				composeWindow(g_top[i], r);
		}
		if (g_caretWindow && g_caretOn && shown(g_caretWindow))
		{
			POINT o = clientOrigin(g_caretWindow);
			RECT caret = intersection(moved(g_caretRect, o.x, o.y), { o.x, o.y, o.x + g_caretWindow->width(), o.y + g_caretWindow->height() });
			caret = intersection(caret, r);
			for (int y = caret.top; y < caret.bottom; ++y)
			{
				for (int x = caret.left; x < caret.right; ++x)
					g_screen->row(y)[x] ^= 0xffffff;
			}
		}
		// The canvas wants red first.
		static std::vector<DWORD> swapped;
		int width = r.right - r.left, height = r.bottom - r.top;
		swapped.resize((size_t)width * height);
		for (int y = 0; y < height; ++y)
		{
			const DWORD *from = g_screen->row(r.top + y) + r.left;
			DWORD *to = &swapped[(size_t)y * width];
			for (int x = 0; x < width; ++x)
				to[x] = 0xff000000 | ((from[x] & 0xff) << 16) | (from[x] & 0xff00) | ((from[x] >> 16) & 0xff);
		}
		js_present(swapped.data(), r.left, r.top, width, height);
	}
}

void showCaret(Window *window, const RECT &rect)
{
	hideCaret(g_caretWindow);
	g_caretWindow = window;
	g_caretRect = rect;
	g_caretOn = true;
	g_caretAt = now();
	POINT o = clientOrigin(window);
	damage(moved(rect, o.x, o.y));
}

void hideCaret(Window *window)
{
	if (!window || window != g_caretWindow)
		return;
	if (alive(window))
	{
		POINT o = clientOrigin(window);
		damage(moved(g_caretRect, o.x, o.y));
	}
	g_caretWindow = nullptr;
}

POINT clientOrigin(Window *w)
{
	POINT at = { 0, 0 };
	for (; w; w = w->child() ? w->parent : nullptr)
	{
		at.x += w->rect.left + w->client.left;
		at.y += w->rect.top + w->client.top;
	}
	return at;
}

// Message queue

bool nextMessage(MSG &msg, bool wait, HWND filter, bool remove)
{
	for (;;)
	{
		for (auto it = g_posted.begin(); it != g_posted.end();)
		{
			if (it->hwnd && !alive(toWindow(it->hwnd)))
			{
				it = g_posted.erase(it);
				continue;
			}
			if (matches(*it, filter))
			{
				msg = *it;
				if (remove)
					g_posted.erase(it);
				return true;
			}
			++it;
		}
		if (g_quit && !filter)
		{
			g_quit = false;
			msg = { nullptr, WM_QUIT, (WPARAM)g_quitCode, 0, 0, g_cursor };
			return true;
		}
		// The page only gets a turn when this module waits, so give it one regularly.
		if (now() - g_lastYield > 12)
			yieldToPage(0);
		int event[8];
		if (js_event(event))
		{
			if (!translateEvent(event, msg))
				continue;
			if (remove && matches(msg, filter))
				return true;
			g_posted.push_back(msg);
			continue;
		}
		if (!g_posted.empty() && !filter)
			continue;
		if (g_dropped && !filter && deliverDrop(msg))
			return true;
		std::vector<Window *> list = g_top;
		for (Window *w : list)
		{
			Window *paint = findPaint(w);
			if (paint && (!filter || filter == toHandle(paint) || IsChild(filter, toHandle(paint))))
			{
				msg = makeMessage(paint, WM_PAINT, 0, 0);
				return true;
			}
		}
		double at = now(), next = at + 1000;
		for (auto &entry : g_timers)
		{
			Timer &timer = entry.second;
			if (filter && entry.first.first != filter)
				continue;
			if (timer.due <= at)
			{
				timer.due = at + timer.elapse;
				msg = { entry.first.first, WM_TIMER, timer.id, (LPARAM)timer.proc, ++g_stamp, g_cursor };
				return true;
			}
			next = std::min(next, timer.due);
		}
		if (!wait)
			return false;
		if (g_caretWindow)
			next = std::min(next, g_caretAt + 530);
		yieldToPage(std::max(1, (int)ceil(next - at)));
	}
}

BOOL GetMessageW(MSG *msg, HWND hwnd, UINT, UINT)
{
	nextMessage(*msg, true, hwnd);
	return msg->message != WM_QUIT;
}

BOOL PeekMessageW(MSG *msg, HWND hwnd, UINT, UINT, UINT remove)
{
	return nextMessage(*msg, false, hwnd, (remove & PM_REMOVE) != 0);
}

BOOL TranslateMessage(const MSG *msg)
{
	if (msg->message != WM_KEYDOWN && msg->message != WM_SYSKEYDOWN)
		return FALSE;
	auto it = g_chars.find(msg->time);
	if (it == g_chars.end())
		return FALSE;
	MSG typed = *msg;
	typed.message = msg->message == WM_KEYDOWN ? WM_CHAR : WM_SYSCHAR;
	typed.wParam = it->second;
	g_chars.erase(g_chars.begin(), std::next(it));
	g_posted.push_front(typed);
	return TRUE;
}

LRESULT DispatchMessageW(const MSG *msg)
{
	if (msg->message == WM_TIMER && msg->lParam)
	{
		reinterpret_cast<TIMERPROC>(msg->lParam)(msg->hwnd, WM_TIMER, msg->wParam, GetTickCount());
		return 0;
	}
	Window *w = toWindow(msg->hwnd);
	if (!alive(w))
		return 0;
	LRESULT result = SendMessageW(msg->hwnd, msg->message, msg->wParam, msg->lParam);
	if (msg->message == WM_PAINT && alive(w))
		w->update.clear();
	return result;
}

BOOL PostMessageW(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	if (hwnd && !alive(toWindow(hwnd)))
		return FALSE;
	g_posted.push_back(makeMessage(toWindow(hwnd), message, wParam, lParam));
	return TRUE;
}

void PostQuitMessage(int code)
{
	g_quit = true;
	g_quitCode = code;
}

namespace
{

std::vector<size_t> g_subclassDepth;

}

LRESULT SendMessageW(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Window *w = toWindow(hwnd);
	if (!alive(w))
		return 0;
	if (w->subclasses.empty())
		return w->proc(hwnd, message, wParam, lParam);
	size_t level = w->subclasses.size() - 1;
	Subclass top = w->subclasses[level];
	g_subclassDepth.push_back(level);
	LRESULT result = top.proc(hwnd, message, wParam, lParam, top.id, top.data);
	g_subclassDepth.pop_back();
	return result;
}

LRESULT DefSubclassProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Window *w = toWindow(hwnd);
	if (g_subclassDepth.empty() || g_subclassDepth.back() == 0 || g_subclassDepth.back() > w->subclasses.size())
		return w->proc(hwnd, message, wParam, lParam);
	size_t level = g_subclassDepth.back() - 1;
	Subclass next = w->subclasses[level];
	g_subclassDepth.push_back(level);
	LRESULT result = next.proc(hwnd, message, wParam, lParam, next.id, next.data);
	g_subclassDepth.pop_back();
	return result;
}

BOOL SetWindowSubclass(HWND hwnd, SUBCLASSPROC proc, UINT_PTR id, DWORD_PTR data)
{
	for (Subclass &s : toWindow(hwnd)->subclasses)
	{
		if (s.proc == proc && s.id == id)
		{
			s.data = data;
			return TRUE;
		}
	}
	toWindow(hwnd)->subclasses.push_back({ proc, id, data });
	return TRUE;
}

BOOL RemoveWindowSubclass(HWND hwnd, SUBCLASSPROC proc, UINT_PTR id)
{
	std::vector<Subclass> &list = toWindow(hwnd)->subclasses;
	list.erase(std::remove_if(list.begin(), list.end(), [&](const Subclass &s) { return s.proc == proc && s.id == id; }), list.end());
	return TRUE;
}

LRESULT CallWindowProcW(WNDPROC proc, HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	return proc(hwnd, message, wParam, lParam);
}

// Creating and destroying

ATOM RegisterClassExW(const WNDCLASSEXW *wc)
{
	g_classes[wc->lpszClassName] = { wc->lpfnWndProc, wc->style, wc->hCursor, wc->hbrBackground };
	return (ATOM)g_classes.size();
}

HWND CreateWindowExW(DWORD exStyle, LPCWSTR className, LPCWSTR title, DWORD style, int x, int y, int width, int height, HWND parent, HMENU menu, HINSTANCE instance, LPVOID param)
{
	registerControls();
	std::wstring name = className;
	auto found = std::find_if(g_classes.begin(), g_classes.end(), [&](const auto &c) { return _wcsicmp(c.first.c_str(), name.c_str()) == 0; });
	if (found == g_classes.end())
		return nullptr;
	Window *w = new Window();
	g_windows.insert(w);
	w->className = found->first;
	w->proc = found->second.proc;
	w->classStyle = found->second.style;
	w->cursor = found->second.cursor;
	w->background = found->second.background;
	w->title = title ? title : L"";
	w->style = style & ~WS_VISIBLE;
	w->exStyle = exStyle;
	w->id = (LONG_PTR)menu;
	RECT screen = screenRect();
	if (width == CW_USEDEFAULT)
		width = height = 0;
	if (x == CW_USEDEFAULT)
	{
		x = std::max(0L, std::min<LONG>(dpiScale(60), (screen.right - width) / 2));
		y = std::max(0L, std::min<LONG>(dpiScale(40), (screen.bottom - height) / 2));
	}
	if (style & WS_CHILD)
	{
		w->parent = toWindow(parent);
		w->parent->children.push_back(w);
	}
	else
	{
		w->owner = parent ? toWindow(parent)->root() : nullptr;
		g_top.push_back(w);
		raise(w);
	}
	CREATESTRUCTW create = { param, instance, menu, parent, height, width, y, x, (LONG)style, title, className, exStyle };
	w->proc(toHandle(w), WM_NCCREATE, 0, (LPARAM)&create);
	w->rect = { x, y, x + std::max(0, width), y + std::max(0, height) };
	w->normal = w->rect;
	computeClient(w);
	if (!w->child())
		ensureSurface(w);
	if (send(w, WM_CREATE, 0, (LPARAM)&create) == -1)
	{
		DestroyWindow(toHandle(w));
		return nullptr;
	}
	send(w, WM_SIZE, SIZE_RESTORED, MAKELPARAM(w->width(), w->height()));
	if (style & WS_VISIBLE)
		ShowWindow(toHandle(w), SW_SHOW);
	return toHandle(w);
}

BOOL DestroyWindow(HWND hwnd)
{
	Window *w = toWindow(hwnd);
	if (!alive(w) || w->destroyed)
		return FALSE;
	w->destroyed = true;
	setVisible(w, false);
	send(w, WM_DESTROY);
	while (!w->children.empty())
	{
		Window *c = w->children.front();
		DestroyWindow(toHandle(c));
		w->children.erase(std::remove(w->children.begin(), w->children.end(), c), w->children.end());
	}
	std::vector<Window *> list = g_top;
	for (Window *owned : list)
	{
		if (owned->owner == w)
			DestroyWindow(toHandle(owned));
	}
	send(w, WM_NCDESTROY);
	for (auto it = g_timers.begin(); it != g_timers.end();)
		it = it->first.first == hwnd ? g_timers.erase(it) : std::next(it);
	hideCaret(w);
	std::vector<Window *> &siblings = w->child() && w->parent ? w->parent->children : g_top;
	siblings.erase(std::remove(siblings.begin(), siblings.end(), w), siblings.end());
	g_windows.erase(w);
	for (Window **slot : { &g_focus, &g_active, &g_capture, &g_hover, &g_tracked, &g_lastClick })
	{
		if (*slot == w)
			*slot = nullptr;
	}
	g_graveyard.push_back(w); // callers up the stack may still hold the pointer
	return TRUE;
}

// Activation and focus

void activate(Window *w)
{
	if (w == g_active || (w && (!alive(w) || w->destroyed)))
		return;
	Window *old = g_active;
	g_active = w;
	if (alive(old))
	{
		send(old, WM_NCACTIVATE, FALSE);
		send(old, WM_ACTIVATE, WA_INACTIVE, (LPARAM)toHandle(w));
		old->frame = true;
		damageWindow(old);
	}
	if (!w || g_active != w)
		return;
	raise(w);
	send(w, WM_NCACTIVATE, TRUE);
	w->frame = true;
	damageWindow(w);
	send(w, WM_ACTIVATE, WA_ACTIVE, (LPARAM)(alive(old) ? toHandle(old) : nullptr));
	if (alive(w) && (!g_focus || g_focus->root() != w))
		SetFocus(toHandle(w));
	if (w->style & WS_CAPTION)
		js_title(w->owner ? w->owner->title.c_str() : w->title.c_str());
}

HWND SetFocus(HWND hwnd)
{
	Window *w = toWindow(hwnd), *old = g_focus;
	if (w == old || (w && (!alive(w) || !w->enabled)))
		return toHandle(old);
	if (w && w->root() != g_active)
	{
		g_focus = nullptr;
		if (alive(old))
			send(old, WM_KILLFOCUS, (WPARAM)hwnd);
		g_focus = w;
		activate(w->root());
		if (alive(w) && g_focus == w)
			send(w, WM_SETFOCUS);
		return toHandle(old);
	}
	g_focus = w;
	if (alive(old))
		send(old, WM_KILLFOCUS, (WPARAM)hwnd);
	if (alive(w) && g_focus == w)
		send(w, WM_SETFOCUS, (WPARAM)(alive(old) ? toHandle(old) : nullptr));
	return alive(old) ? toHandle(old) : nullptr;
}

HWND GetFocus() { return toHandle(g_focus); }
HWND GetCapture() { return toHandle(g_capture); }

HWND SetCapture(HWND hwnd)
{
	Window *old = g_capture;
	g_capture = toWindow(hwnd);
	if (alive(old) && old != g_capture)
		send(old, WM_CAPTURECHANGED, 0, (LPARAM)hwnd);
	return toHandle(old);
}

BOOL ReleaseCapture()
{
	Window *old = g_capture;
	g_capture = nullptr;
	if (alive(old))
		send(old, WM_CAPTURECHANGED);
	return TRUE;
}

BOOL SetForegroundWindow(HWND hwnd)
{
	if (alive(toWindow(hwnd)))
		activate(toWindow(hwnd)->root());
	return TRUE;
}

BOOL EnableWindow(HWND hwnd, BOOL enable)
{
	Window *w = toWindow(hwnd);
	if (!alive(w))
		return FALSE;
	bool was = w->enabled;
	if (was == (enable != FALSE))
		return !was;
	w->enabled = enable != FALSE;
	w->style = enable ? w->style & ~WS_DISABLED : w->style | WS_DISABLED;
	if (!enable && g_focus == w && w->child())
		SetFocus(nullptr);
	send(w, WM_ENABLE, enable);
	if (w->child())
		InvalidateRect(hwnd, nullptr, TRUE);
	return !was;
}

// Placement

BOOL SetWindowPos(HWND hwnd, HWND after, int x, int y, int width, int height, UINT flags)
{
	Window *w = toWindow(hwnd);
	if (!alive(w))
		return FALSE;
	if (after == HWND_TOPMOST && !(flags & SWP_NOZORDER))
		w->exStyle |= WS_EX_TOPMOST;
	if (!(flags & SWP_NOZORDER) && after != HWND_BOTTOM)
		raise(w);
	if (flags & SWP_NOMOVE)
	{
		x = w->rect.left;
		y = w->rect.top;
	}
	if (flags & SWP_NOSIZE)
	{
		width = w->rect.right - w->rect.left;
		height = w->rect.bottom - w->rect.top;
	}
	if ((flags & SWP_NOMOVE) && (flags & SWP_NOSIZE))
	{
		if (flags & SWP_FRAMECHANGED)
		{
			computeClient(w);
			w->frame = true;
		}
	}
	else
	{
		place(w, { x, y, x + std::max(0, width), y + std::max(0, height) });
	}
	if (!alive(w))
		return FALSE;
	if (flags & SWP_SHOWWINDOW)
		setVisible(w, true);
	if (flags & SWP_HIDEWINDOW)
		setVisible(w, false);
	if (!(flags & SWP_NOACTIVATE) && !w->child() && w->visible && alive(w))
		activate(w);
	return TRUE;
}

BOOL MoveWindow(HWND hwnd, int x, int y, int width, int height, BOOL)
{
	return SetWindowPos(hwnd, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

BOOL ShowWindow(HWND hwnd, int command)
{
	Window *w = toWindow(hwnd);
	if (!alive(w))
		return FALSE;
	bool was = w->visible;
	if (command == SW_HIDE)
	{
		setVisible(w, false);
		return was;
	}
	if (!w->child())
	{
		if (command == SW_SHOWMAXIMIZED)
			setShowState(w, true, false);
		else if (command == SW_MINIMIZE || command == SW_SHOWMINIMIZED || command == SW_SHOWMINNOACTIVE)
			setShowState(w, w->zoomed, true);
		else if (command == SW_RESTORE)
			setShowState(w, w->iconic && w->zoomed, false);
		else if (command == SW_SHOWNORMAL)
			setShowState(w, false, false);
	}
	if (!alive(w))
		return was;
	setVisible(w, true);
	if (!w->child() && command != SW_SHOWNOACTIVATE && command != SW_SHOWMINNOACTIVE && command != SW_MINIMIZE && !(w->exStyle & WS_EX_NOACTIVATE))
		activate(w);
	return was;
}

BOOL GetWindowPlacement(HWND hwnd, WINDOWPLACEMENT *p)
{
	Window *w = toWindow(hwnd);
	p->showCmd = w->iconic ? SW_SHOWMINIMIZED : w->zoomed ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
	p->flags = 0;
	p->rcNormalPosition = w->zoomed || w->iconic ? w->normal : w->rect;
	return TRUE;
}

BOOL SetWindowPlacement(HWND hwnd, const WINDOWPLACEMENT *p)
{
	Window *w = toWindow(hwnd);
	RECT r = p->rcNormalPosition, screen = screenRect();
	// The page may be smaller than it was last time.
	int width = std::min(r.right - r.left, screen.right), height = std::min(r.bottom - r.top, screen.bottom);
	r.left = std::max(-(LONG)dpiScale(8), std::min(r.left, screen.right - width));
	r.top = std::max(0L, std::min(r.top, screen.bottom - height));
	r = { r.left, r.top, r.left + width, r.top + height };
	if (!w->zoomed && !w->iconic)
		place(w, r);
	w->normal = r;
	return ShowWindow(hwnd, p->showCmd);
}

BOOL GetClientRect(HWND hwnd, RECT *rect)
{
	Window *w = toWindow(hwnd);
	*rect = { 0, 0, 0, 0 };
	if (!alive(w))
		return FALSE;
	*rect = { 0, 0, w->width(), w->height() };
	return TRUE;
}

BOOL GetWindowRect(HWND hwnd, RECT *rect)
{
	Window *w = toWindow(hwnd);
	if (!alive(w))
		return FALSE;
	POINT o = w->child() ? clientOrigin(w->parent) : POINT{ 0, 0 };
	*rect = moved(w->rect, o.x, o.y);
	return TRUE;
}

BOOL ClientToScreen(HWND hwnd, POINT *point)
{
	POINT o = clientOrigin(toWindow(hwnd));
	*point = { point->x + o.x, point->y + o.y };
	return TRUE;
}

BOOL ScreenToClient(HWND hwnd, POINT *point)
{
	POINT o = clientOrigin(toWindow(hwnd));
	*point = { point->x - o.x, point->y - o.y };
	return TRUE;
}

int MapWindowPoints(HWND from, HWND to, POINT *points, UINT count)
{
	for (UINT i = 0; i < count; ++i)
	{
		if (from)
			ClientToScreen(from, &points[i]);
		if (to)
			ScreenToClient(to, &points[i]);
	}
	return 0;
}

// Relationships and properties

// Only the owner can be asked for.
HWND GetWindow(HWND hwnd, UINT which)
{
	Window *w = toWindow(hwnd);
	return alive(w) && w->owner && which == GW_OWNER ? toHandle(w->owner) : nullptr;
}

HWND GetParent(HWND hwnd)
{
	Window *w = toWindow(hwnd);
	return alive(w) ? toHandle(w->child() ? w->parent : w->owner) : nullptr;
}

HWND SetParent(HWND hwnd, HWND parent)
{
	Window *w = toWindow(hwnd), *old = w->parent, *next = toWindow(parent);
	if (old == next)
		return parent;
	if (w->visible)
		exposeParent(w, w->rect);
	if (old)
		old->children.erase(std::remove(old->children.begin(), old->children.end(), w), old->children.end());
	w->parent = next;
	next->children.insert(next->children.begin(), w);
	if (w->visible)
		invalidate(w, { 0, 0, w->width(), w->height() }, true, true);
	return toHandle(old);
}

HWND GetAncestor(HWND hwnd, UINT flags)
{
	Window *w = toWindow(hwnd);
	return !alive(w) ? nullptr : toHandle(flags == GA_ROOT ? w->root() : w->parent);
}

BOOL IsChild(HWND parent, HWND hwnd)
{
	Window *w = toWindow(hwnd);
	if (!alive(w))
		return FALSE;
	for (w = w->child() ? w->parent : nullptr; w; w = w->child() ? w->parent : nullptr)
	{
		if (toHandle(w) == parent)
			return TRUE;
	}
	return FALSE;
}

BOOL IsWindow(HWND hwnd) { return alive(toWindow(hwnd)); }
BOOL IsWindowEnabled(HWND hwnd) { return alive(toWindow(hwnd)) && toWindow(hwnd)->enabled; }
BOOL IsZoomed(HWND hwnd) { return alive(toWindow(hwnd)) && toWindow(hwnd)->zoomed; }
BOOL IsIconic(HWND hwnd) { return alive(toWindow(hwnd)) && toWindow(hwnd)->iconic; }

BOOL IsWindowVisible(HWND hwnd)
{
	Window *w = toWindow(hwnd);
	if (!alive(w))
		return FALSE;
	for (; w; w = w->child() ? w->parent : nullptr)
	{
		if (!w->visible)
			return FALSE;
	}
	return TRUE;
}

HWND WindowFromPoint(POINT point)
{
	LRESULT code;
	return toHandle(hitScreen(point, code));
}

LONG_PTR GetWindowLongPtrW(HWND hwnd, int index)
{
	Window *w = toWindow(hwnd);
	if (!alive(w))
		return 0;
	switch (index)
	{
	case GWLP_WNDPROC: return (LONG_PTR)w->proc;
	case GWL_STYLE: return w->style;
	case GWL_EXSTYLE: return w->exStyle;
	case GWLP_ID: return w->id;
	default:
	{
		auto it = w->longs.find(index);
		return it == w->longs.end() ? 0 : it->second;
	}
	}
}

LONG_PTR SetWindowLongPtrW(HWND hwnd, int index, LONG_PTR value)
{
	Window *w = toWindow(hwnd);
	if (!alive(w))
		return 0;
	LONG_PTR old = GetWindowLongPtrW(hwnd, index);
	switch (index)
	{
	case GWLP_WNDPROC: w->proc = (WNDPROC)value; break;
	case GWL_STYLE: w->style = value; break;
	case GWL_EXSTYLE: w->exStyle = value; break;
	case GWLP_ID: w->id = value; break;
	default: w->longs[index] = value; break;
	}
	return old;
}

BOOL SetWindowTextW(HWND hwnd, LPCWSTR text) { return SendMessageW(hwnd, WM_SETTEXT, 0, (LPARAM)text) != 0; }
int GetWindowTextW(HWND hwnd, LPWSTR buffer, int count) { return (int)SendMessageW(hwnd, WM_GETTEXT, count, (LPARAM)buffer); }
int GetWindowTextLengthW(HWND hwnd) { return (int)SendMessageW(hwnd, WM_GETTEXTLENGTH, 0, 0); }

int GetClassNameW(HWND hwnd, LPWSTR buffer, int count)
{
	const std::wstring &name = toWindow(hwnd)->className;
	int length = std::min<int>(count - 1, name.size());
	wmemcpy(buffer, name.c_str(), length);
	buffer[length] = 0;
	return length;
}

BOOL SetLayeredWindowAttributes(HWND hwnd, COLORREF, BYTE alpha, DWORD)
{
	toWindow(hwnd)->alpha = alpha;
	return TRUE;
}

// Painting

BOOL InvalidateRect(HWND hwnd, const RECT *rect, BOOL erase)
{
	Window *w = toWindow(hwnd);
	if (!hwnd)
	{
		damage(screenRect());
		return TRUE;
	}
	if (!alive(w))
		return FALSE;
	invalidate(w, rect ? *rect : RECT{ 0, 0, w->width(), w->height() }, erase != FALSE, false);
	return TRUE;
}

BOOL UpdateWindow(HWND hwnd)
{
	Window *w = toWindow(hwnd);
	while (alive(w) && shown(w))
	{
		Window *paint = findPaint(w);
		if (!paint)
			break;
		send(paint, WM_PAINT);
		if (alive(paint))
			paint->update.clear();
	}
	return TRUE;
}

HDC BeginPaint(HWND hwnd, PAINTSTRUCT *ps)
{
	Window *w = toWindow(hwnd);
	++g_paintDepth;
	DcObject *dc = new DcObject();
	dc->surface = w->root()->surface.get();
	dc->origin = surfaceOrigin(w);
	dc->state.clip = visibleRegion(w, true);
	RECT bounds = { 0, 0, 0, 0 };
	for (const RECT &r : w->update)
		bounds = bounding(bounds, r);
	regionIntersect(dc->state.clip, moved(bounds, dc->origin.x, dc->origin.y));
	w->update.clear();
	ps->hdc = toHandle(dc);
	ps->rcPaint = bounds;
	ps->fErase = FALSE;
	if (w->erase)
	{
		w->erase = false;
		ps->fErase = !send(w, WM_ERASEBKGND, (WPARAM)ps->hdc);
	}
	return ps->hdc;
}

BOOL EndPaint(HWND hwnd, const PAINTSTRUCT *ps)
{
	Window *w = toWindow(hwnd);
	--g_paintDepth;
	if (alive(w) && shown(w))
	{
		Window *root = w->root();
		RECT area = { 0, 0, 0, 0 };
		for (const RECT &r : visibleRegion(w, true))
			area = bounding(area, r);
		POINT o = surfaceOrigin(w);
		area = intersection(area, moved(ps->rcPaint, o.x, o.y));
		damage(moved(area, root->rect.left, root->rect.top));
	}
	delete toDc(ps->hdc);
	return TRUE;
}

HDC GetDC(HWND hwnd)
{
	DcObject *dc = new DcObject();
	Window *w = toWindow(hwnd);
	if (alive(w) && w->root()->surface)
	{
		dc->surface = w->root()->surface.get();
		dc->origin = surfaceOrigin(w);
		if (shown(w))
			dc->state.clip = visibleRegion(w, true);
	}
	return toHandle(dc);
}

int ReleaseDC(HWND, HDC hdc)
{
	delete toDc(hdc);
	return 1;
}

// Timers

UINT_PTR SetTimer(HWND hwnd, UINT_PTR id, UINT elapse, TIMERPROC proc)
{
	static UINT_PTR next = 0x7000;
	if (!hwnd && !g_timers.count({ hwnd, id }))
		id = ++next;
	elapse = std::max(10u, elapse);
	g_timers[{ hwnd, id }] = { id, elapse, proc, now() + elapse };
	return id;
}

BOOL KillTimer(HWND hwnd, UINT_PTR id)
{
	g_posted.erase(std::remove_if(g_posted.begin(), g_posted.end(), [&](const MSG &m) { return m.message == WM_TIMER && m.hwnd == hwnd && m.wParam == id; }), g_posted.end());
	return g_timers.erase({ hwnd, id }) != 0;
}

BOOL TrackMouseEvent(TRACKMOUSEEVENT *track)
{
	g_tracked = toWindow(track->hwndTrack);
	return TRUE;
}

DWORD GetTickCount() { return (DWORD)now(); }

void Sleep(DWORD milliseconds)
{
	yieldToPage((int)milliseconds);
}

// Input state

SHORT GetKeyState(int key) { return g_keys[key & 255] & 0x80 ? (SHORT)0x8000 : 0; }
SHORT GetAsyncKeyState(int key) { return GetKeyState(key); }

BOOL GetCursorPos(POINT *point)
{
	*point = g_cursor;
	return TRUE;
}

HCURSOR LoadCursorW(HINSTANCE, LPCWSTR name) { return (HCURSOR)name; }

HCURSOR SetCursor(HCURSOR cursor)
{
	HCURSOR old = (HCURSOR)(ULONG_PTR)g_cursorId;
	int id = (int)(ULONG_PTR)cursor;
	if (id != g_cursorId)
	{
		g_cursorId = id;
		js_cursor(id);
	}
	return old;
}

int GetSystemMetrics(int index)
{
	switch (index)
	{
	case SM_CXSCREEN:
	case SM_CXVIRTUALSCREEN: return js_screen(0);
	case SM_CYSCREEN:
	case SM_CYVIRTUALSCREEN: return js_screen(1);
	case SM_CXVSCROLL:
	case SM_CYHSCROLL: return dpiScale(17);
	case SM_CYCAPTION: return dpiScale(23);
	case SM_CYCURSOR: return dpiScale(32);
	case SM_CXFRAME:
	case SM_CYFRAME:
	case SM_CXPADDEDBORDER: return dpiScale(4);
	case SM_CXSMICON:
	case SM_CYSMICON: return dpiScale(16);
	default: return 0;
	}
}

DWORD GetSysColor(int index)
{
	switch (index)
	{
	case COLOR_WINDOW: return RGB(255, 255, 255);
	case COLOR_BTNFACE: return RGB(240, 240, 240);
	case COLOR_HIGHLIGHT: return RGB(0, 120, 215);
	default: return RGB(0, 0, 0);
	}
}

HMONITOR MonitorFromRect(const RECT *, DWORD) { return (HMONITOR)1; }
HMONITOR MonitorFromPoint(POINT, DWORD) { return (HMONITOR)1; }
HMONITOR MonitorFromWindow(HWND, DWORD) { return (HMONITOR)1; }

BOOL GetMonitorInfoW(HMONITOR, MONITORINFO *info)
{
	info->rcMonitor = info->rcWork = screenRect();
	info->dwFlags = 1;
	return TRUE;
}

HHOOK SetWindowsHookExW(int, HOOKPROC proc, HINSTANCE, DWORD)
{
	g_hookProc = proc;
	return g_hook = (HHOOK)1;
}

BOOL UnhookWindowsHookEx(HHOOK)
{
	g_hook = nullptr;
	g_hookProc = nullptr;
	return TRUE;
}

LRESULT CallNextHookEx(HHOOK, int, WPARAM, LPARAM) { return 0; }

// Accelerators

struct HACCEL__Table { std::vector<ACCEL> entries; };

HACCEL CreateAcceleratorTableW(ACCEL *entries, int count)
{
	return reinterpret_cast<HACCEL>(new HACCEL__Table{ std::vector<ACCEL>(entries, entries + count) });
}

BOOL DestroyAcceleratorTable(HACCEL table)
{
	delete reinterpret_cast<HACCEL__Table *>(table);
	return TRUE;
}

int TranslateAcceleratorW(HWND hwnd, HACCEL table, MSG *msg)
{
	if (msg->message != WM_KEYDOWN && msg->message != WM_SYSKEYDOWN)
		return 0;
	for (const ACCEL &a : reinterpret_cast<HACCEL__Table *>(table)->entries)
	{
		if (a.key != msg->wParam || ((a.fVirt & FSHIFT) != 0) != (GetKeyState(VK_SHIFT) < 0) || ((a.fVirt & FCONTROL) != 0) != (GetKeyState(VK_CONTROL) < 0)
			|| ((a.fVirt & FALT) != 0) != (GetKeyState(VK_MENU) < 0))
			continue;
		SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(a.cmd, 1), 0);
		return 1;
	}
	return 0;
}

// Default behaviour

namespace
{

RECT closeButton(const Window *w)
{
	RECT v = visibleRect(w);
	int width = dpiScale(45), height = dpiScale(30);
	return { v.right - w->rect.left - dpiScale(1) - width, dpiScale(1), v.right - w->rect.left - dpiScale(1), height };
}

int g_captionHot, g_captionPressed;
Window *g_captionWindow;

LRESULT hitFrame(Window *w, POINT screen)
{
	POINT p = { screen.x - w->rect.left, screen.y - w->rect.top };
	if (PtInRect(&w->client, p))
		return HTCLIENT;
	if (w->style & WS_THICKFRAME && !w->zoomed)
	{
		int edge = dpiScale(8), corner = dpiScale(16), width = w->rect.right - w->rect.left, height = w->rect.bottom - w->rect.top;
		bool left = p.x < edge, right = p.x >= width - edge, top = p.y < dpiScale(4), bottom = p.y >= height - edge;
		if (left || right || top || bottom)
		{
			bool nearLeft = p.x < corner, nearRight = p.x >= width - corner, nearTop = p.y < corner, nearBottom = p.y >= height - corner;
			if (nearTop && nearLeft)
				return HTTOPLEFT;
			if (nearTop && nearRight)
				return HTTOPRIGHT;
			if (nearBottom && nearLeft)
				return HTBOTTOMLEFT;
			if (nearBottom && nearRight)
				return HTBOTTOMRIGHT;
			return left ? HTLEFT : right ? HTRIGHT : top ? HTTOP : HTBOTTOM;
		}
	}
	if ((w->style & WS_CAPTION) == WS_CAPTION && p.y < w->client.top)
	{
		RECT close = closeButton(w);
		if ((w->style & WS_SYSMENU) && PtInRect(&close, p))
			return HTCLOSE;
		if (w->style & WS_MAXIMIZEBOX)
		{
			OffsetRect(&close, close.left - close.right, 0);
			if (PtInRect(&close, p))
				return HTMAXBUTTON;
		}
		return HTCAPTION;
	}
	return HTNOWHERE;
}

// Moving and sizing with the mouse. Runs its own message loop until the button is released, as Windows does.
void moveLoop(Window *w, int hit)
{
	POINT start = g_cursor;
	RECT original = w->rect;
	bool started = false;
	MINMAXINFO limits = {};
	limits.ptMinTrackSize = { dpiScale(136), dpiScale(39) };
	limits.ptMaxTrackSize = { 100000, 100000 };
	send(w, WM_GETMINMAXINFO, 0, (LPARAM)&limits);
	SetCapture(toHandle(w));
	auto keep = g_inputFilter;
	g_inputFilter = [](MSG &) { return true; };
	MSG msg;
	while (alive(w) && g_capture == w)
	{
		nextMessage(msg, true);
		if (msg.message == WM_QUIT)
		{
			PostQuitMessage((int)msg.wParam);
			break;
		}
		if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE)
		{
			if (started)
				place(w, original);
			break;
		}
		if (msg.message == WM_LBUTTONUP && !msg.hwnd)
			break;
		if (msg.message != WM_MOUSEMOVE || msg.hwnd)
		{
			if (msg.message < WM_MOUSEFIRST || msg.message > WM_MOUSELAST)
				DispatchMessageW(&msg);
			continue;
		}
		int dx = msg.pt.x - start.x, dy = msg.pt.y - start.y;
		if (!started && abs(dx) < dpiScale(3) && abs(dy) < dpiScale(3))
			continue;
		if (!started && hit == HTCAPTION && w->zoomed)
		{
			// Dragging a maximised window restores it under the pointer.
			int width = w->normal.right - w->normal.left;
			float along = (float)start.x / std::max<LONG>(1, screenRect().right);
			setShowState(w, false, false);
			int left = start.x - (int)(width * along);
			place(w, { left, 0, left + width, w->rect.bottom - w->rect.top });
			original = w->rect;
		}
		started = true;
		RECT r = original;
		if (hit == HTCAPTION)
		{
			OffsetRect(&r, dx, dy);
			r.bottom -= std::min(r.top, 0L);
			r.top = std::max(r.top, 0L);
			r.bottom = r.top + original.bottom - original.top;
		}
		if (hit == HTLEFT || hit == HTTOPLEFT || hit == HTBOTTOMLEFT)
			r.left = std::min(original.left + dx, original.right - limits.ptMinTrackSize.x);
		if (hit == HTRIGHT || hit == HTTOPRIGHT || hit == HTBOTTOMRIGHT)
			r.right = std::max(original.right + dx, original.left + limits.ptMinTrackSize.x);
		if (hit == HTTOP || hit == HTTOPLEFT || hit == HTTOPRIGHT)
			r.top = std::min(original.top + dy, original.bottom - limits.ptMinTrackSize.y);
		if (hit == HTBOTTOM || hit == HTBOTTOMLEFT || hit == HTBOTTOMRIGHT)
			r.bottom = std::max(original.bottom + dy, original.top + limits.ptMinTrackSize.y);
		place(w, r);
	}
	g_inputFilter = keep;
	if (g_capture == w)
		ReleaseCapture();
}

void captionButton(Window *w, int hit)
{
	g_captionWindow = w;
	g_captionPressed = hit;
	g_captionHot = hit;
	w->frame = true;
	SetCapture(toHandle(w));
	auto keep = g_inputFilter;
	g_inputFilter = [](MSG &) { return true; };
	bool fire = false;
	MSG msg;
	while (alive(w) && g_capture == w)
	{
		nextMessage(msg, true);
		if (msg.message == WM_QUIT)
		{
			PostQuitMessage((int)msg.wParam);
			break;
		}
		int over = (int)hitFrame(w, g_cursor);
		if (over != g_captionHot)
		{
			g_captionHot = over;
			w->frame = true;
		}
		if (msg.message == WM_LBUTTONUP)
		{
			fire = over == hit;
			break;
		}
		if (msg.hwnd)
			DispatchMessageW(&msg);
	}
	g_inputFilter = keep;
	g_captionPressed = 0;
	if (g_capture == w)
		ReleaseCapture();
	if (fire && alive(w))
		PostMessageW(toHandle(w), WM_SYSCOMMAND, hit == HTCLOSE ? SC_CLOSE : w->zoomed ? SC_RESTORE : SC_MAXIMIZE, 0);
}

void systemMenu(Window *w, POINT at)
{
	HMENU menu = CreatePopupMenu();
	bool large = w->zoomed || w->iconic;
	AppendMenuW(menu, MF_STRING | (large ? 0 : MF_GRAYED), SC_RESTORE, L"&Restore");
	AppendMenuW(menu, MF_STRING | (w->iconic || !(w->style & WS_MINIMIZEBOX) ? MF_GRAYED : 0), SC_MINIMIZE, L"Mi&nimize");
	AppendMenuW(menu, MF_STRING | (w->zoomed || !(w->style & WS_MAXIMIZEBOX) ? MF_GRAYED : 0), SC_MAXIMIZE, L"Ma&ximize");
	AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	AppendMenuW(menu, MF_STRING, SC_CLOSE, L"&Close\tAlt+F4");
	int command = trackMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, at.x, at.y, toHandle(w), nullptr);
	DestroyMenu(menu);
	if (command)
		PostMessageW(toHandle(w), WM_SYSCOMMAND, command, 0);
}

}

void drawCaption(Window *w, HDC hdc)
{
	int width = w->rect.right - w->rect.left, height = w->rect.bottom - w->rect.top;
	RECT v = moved(visibleRect(w), -w->rect.left, -w->rect.top);
	bool active = w == g_active;
	DcObject *dc = toDc(hdc);
	bool themed = w->client.top == 0 && !w->iconic; // the editor draws its own title bar
	fillPixels(dc, { 0, 0, width, height }, themed ? 0xff484848 : 0xfff0f0f0);
	if (themed)
	{
		fillPixels(dc, { v.left, v.top, v.left + 1, v.bottom }, 0xff303030);
		fillPixels(dc, { v.right - 1, v.top, v.right, v.bottom }, 0xff303030);
		fillPixels(dc, { v.left, v.bottom - 1, v.right, v.bottom }, 0xff303030);
		return;
	}
	int bar = w->iconic ? height : w->client.top;
	fillPixels(dc, { 0, 0, width, bar }, 0xfff3f3f3);
	SelectObject(hdc, static_cast<GdiObject *>(guiFont()));
	SetBkMode(hdc, TRANSPARENT);
	SetTextColor(hdc, active || w->iconic ? RGB(0, 0, 0) : RGB(140, 140, 140));
	RECT text = { v.left + dpiScale(9), 0, closeButton(w).left - ((w->style & WS_MAXIMIZEBOX) ? dpiScale(45) : 0), bar + dpiScale(1) };
	DrawTextW(hdc, w->title.c_str(), -1, &text, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
	if (w->iconic || !(w->style & WS_SYSMENU))
		return;
	auto button = [&](RECT r, int hit) {
		bool hot = g_captionWindow == w && g_captionHot == hit, pressed = hot && g_captionPressed == hit;
		if (hot)
			fillPixels(dc, r, hit == HTCLOSE ? (pressed ? 0xffc83c31 : 0xffc42b1c) : 0xffe6e6e6);
		COLORREF ink = hot && hit == HTCLOSE ? RGB(255, 255, 255) : active ? RGB(0, 0, 0) : RGB(120, 120, 120);
		HPEN pen = CreatePen(PS_SOLID, 1, ink);
		SelectObject(hdc, pen);
		int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, half = dpiScale(5);
		if (hit == HTCLOSE)
		{
			MoveToEx(hdc, cx - half, cy - half, nullptr);
			LineTo(hdc, cx + half, cy + half);
			MoveToEx(hdc, cx + half - 1, cy - half, nullptr);
			LineTo(hdc, cx - half - 1, cy + half);
		}
		else
		{
			POINT box[5] = { { cx - half, cy - half }, { cx + half - 1, cy - half }, { cx + half - 1, cy + half - 1 }, { cx - half, cy + half - 1 }, { cx - half, cy - half } };
			Polyline(hdc, box, 5);
		}
		DeleteObject(pen);
	};
	RECT close = closeButton(w);
	button(close, HTCLOSE);
	if (w->style & WS_MAXIMIZEBOX)
	{
		OffsetRect(&close, close.left - close.right, 0);
		button(close, HTMAXBUTTON);
	}
}

LRESULT DefWindowProcW(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Window *w = toWindow(hwnd);
	switch (message)
	{
	case WM_NCCREATE:
	case WM_QUERYENDSESSION:
		return TRUE;
	case WM_NCCALCSIZE:
	{
		RECT &r = reinterpret_cast<NCCALCSIZE_PARAMS *>(lParam)->rgrc[0];
		if (captioned(w))
		{
			int border = dpiScale(8);
			r = { r.left + border, r.top + dpiScale(31), r.right - border, r.bottom - border };
		}
		return 0;
	}
	case WM_NCHITTEST:
		return w->child() ? (LRESULT)HTCLIENT : hitFrame(w, { (short)LOWORD(lParam), (short)HIWORD(lParam) });
	case WM_SETTEXT:
		w->title = lParam ? (LPCWSTR)lParam : L"";
		w->frame = true;
		if (w == g_active)
			js_title(w->title.c_str());
		return TRUE;
	case WM_GETTEXTLENGTH:
		return (LRESULT)w->title.size();
	case WM_GETTEXT:
	{
		if (!wParam)
			return 0;
		size_t length = std::min<size_t>(wParam - 1, w->title.size());
		wmemcpy((wchar_t *)lParam, w->title.c_str(), length);
		((wchar_t *)lParam)[length] = 0;
		return (LRESULT)length;
	}
	case WM_SETFONT:
		w->font = (HFONT)wParam;
		return 0;
	case WM_GETFONT:
		return (LRESULT)w->font;
	case WM_ERASEBKGND:
	{
		if (!w->background)
			return 0;
		RECT r = { 0, 0, w->width(), w->height() };
		if ((ULONG_PTR)w->background <= 31)
			fillPixels(toDc((HDC)wParam), r, toPixel(GetSysColor((int)(ULONG_PTR)w->background - 1)));
		else
			FillRect((HDC)wParam, &r, w->background);
		return 1;
	}
	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		BeginPaint(hwnd, &ps);
		EndPaint(hwnd, &ps);
		return 0;
	}
	case WM_CLOSE:
		DestroyWindow(hwnd);
		return 0;
	case WM_MOUSEACTIVATE:
		return w->child() && w->parent ? send(w->parent, message, wParam, lParam) : MA_ACTIVATE;
	case WM_SETCURSOR:
	{
		if (w->child() && w->parent && send(w->parent, message, wParam, lParam))
			return TRUE;
		if (toHandle(w) != (HWND)wParam)
			return FALSE;
		int hit = (short)LOWORD(lParam);
		LPCWSTR name = hit == HTLEFT || hit == HTRIGHT ? IDC_SIZEWE : hit == HTTOP || hit == HTBOTTOM ? IDC_SIZENS
			: hit == HTTOPLEFT || hit == HTBOTTOMRIGHT ? IDC_SIZENWSE : hit == HTTOPRIGHT || hit == HTBOTTOMLEFT ? IDC_SIZENESW : nullptr;
		if (name)
			SetCursor(LoadCursorW(nullptr, name));
		else
			SetCursor(hit == HTCLIENT && w->cursor ? w->cursor : LoadCursorW(nullptr, IDC_ARROW));
		return TRUE;
	}
	case WM_NCMOUSEMOVE:
	{
		if ((g_captionWindow != w || g_captionHot != (int)wParam) && (w->style & WS_SYSMENU))
		{
			g_captionWindow = w;
			g_captionHot = (int)wParam;
			w->frame = true;
			TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, hwnd, 0 };
			TrackMouseEvent(&track);
		}
		return 0;
	}
	case WM_MOUSEMOVE:
	case WM_MOUSELEAVE:
		if (g_captionWindow == w && g_captionHot)
		{
			g_captionHot = 0;
			w->frame = true;
		}
		return 0;
	case WM_NCLBUTTONDOWN:
		if (wParam == HTCAPTION || (wParam >= HTLEFT && wParam <= HTBOTTOMRIGHT))
			moveLoop(w, (int)wParam);
		else if (wParam == HTCLOSE || wParam == HTMAXBUTTON)
			captionButton(w, (int)wParam);
		return 0;
	case WM_NCLBUTTONDBLCLK:
		if (wParam == HTCAPTION && (w->style & WS_MAXIMIZEBOX))
			send(w, WM_SYSCOMMAND, w->zoomed ? SC_RESTORE : SC_MAXIMIZE);
		return 0;
	case WM_NCRBUTTONUP:
		if (wParam == HTCAPTION && (w->style & WS_SYSMENU))
			systemMenu(w, { (short)LOWORD(lParam), (short)HIWORD(lParam) });
		return 0;
	case WM_RBUTTONUP:
		send(w, WM_CONTEXTMENU, (WPARAM)hwnd, MAKELPARAM(g_cursor.x, g_cursor.y));
		return 0;
	case WM_CONTEXTMENU:
		return w->child() && w->parent ? send(w->parent, message, wParam, lParam) : 0;
	case WM_MOUSEWHEEL:
	case WM_MOUSEHWHEEL:
		return w->child() && w->parent ? send(w->parent, message, wParam, lParam) : 0;
	case WM_SYSKEYDOWN:
		if (wParam == VK_F4)
			PostMessageW(toHandle(w->root()), WM_SYSCOMMAND, SC_CLOSE, 0);
		return 0;
	case WM_KEYUP:
	case WM_SYSKEYUP:
		if ((wParam == VK_MENU && g_altAlone) || wParam == VK_F10)
		{
			g_altAlone = false;
			send(w->root(), WM_SYSCOMMAND, SC_KEYMENU, 0);
		}
		return 0;
	case WM_SYSCHAR:
		if (wParam > 32 || wParam == L' ')
			send(w->root(), WM_SYSCOMMAND, SC_KEYMENU, towlower((wint_t)wParam));
		return 0;
	case WM_SYSCOMMAND:
		switch (wParam & 0xfff0)
		{
		case SC_CLOSE: send(w, WM_CLOSE); break;
		case SC_MINIMIZE: ShowWindow(hwnd, SW_MINIMIZE); break;
		case SC_MAXIMIZE: ShowWindow(hwnd, SW_SHOWMAXIMIZED); break;
		case SC_RESTORE: ShowWindow(hwnd, SW_RESTORE); break;
		case SC_KEYMENU:
			if (lParam == L' ' && captioned(w))
				systemMenu(w, { w->rect.left + w->client.left, w->rect.top + dpiScale(31) });
			break;
		default: break;
		}
		return 0;
	case WM_CTLCOLOREDIT:
	case WM_CTLCOLORLISTBOX:
		return (LRESULT)GetStockObject(WHITE_BRUSH);
	default:
		return 0;
	}
}
