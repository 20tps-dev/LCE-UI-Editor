// Dialogs built from templates, and message boxes.
#include "window.h"

#include <algorithm>

namespace
{

const int kShowPrefix = 1000; // set on a dialog once the keyboard is used, which turns underlines on

struct DialogState
{
	DLGPROC proc = nullptr;
	INT_PTR result = 0;
	bool ended = false;
	int defaultId = IDOK;
	HWND focus = nullptr;
	int unitX = 7, unitY = 15;
};

DialogState *stateOf(HWND hwnd)
{
	Window *w = toWindow(hwnd);
	return alive(w) && w->className == L"#32770" ? static_cast<DialogState *>(w->state.get()) : nullptr;
}

LRESULT CALLBACK dialogProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Window *w = toWindow(hwnd);
	DialogState *s = static_cast<DialogState *>(w->state.get());
	if (s && s->proc)
	{
		std::shared_ptr<void> hold = w->state;
		INT_PTR handled = s->proc(hwnd, message, wParam, lParam);
		if (handled)
			return handled;
		if (!alive(w))
			return 0;
	}
	switch (message)
	{
	case WM_ERASEBKGND:
		fillPixels(toDc((HDC)wParam), { 0, 0, w->width(), w->height() }, 0xfff0f0f0);
		return 1;
	case WM_CLOSE:
		PostMessageW(hwnd, WM_COMMAND, IDCANCEL, 0);
		return 0;
	case WM_ACTIVATE:
		if (!s)
			break;
		if (LOWORD(wParam) == WA_INACTIVE)
			s->focus = IsChild(hwnd, GetFocus()) ? GetFocus() : s->focus;
		else if (s->focus && IsWindow(s->focus))
			SetFocus(s->focus);
		return 0;
	case WM_SETFOCUS:
		if (s && s->focus && IsWindow(s->focus) && s->focus != hwnd)
			SetFocus(s->focus);
		return 0;
	default:
		break;
	}
	return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool tabStop(Window *c) { return c->visible && c->enabled && (c->style & WS_TABSTOP); }

Window *nextStop(Window *dialog, Window *from, int direction)
{
	int count = (int)dialog->children.size(), at = -1;
	for (int i = 0; i < count; ++i)
	{
		if (dialog->children[i] == from)
			at = i;
	}
	for (int i = 1; i <= count; ++i)
	{
		Window *c = dialog->children[((at < 0 && direction < 0 ? 0 : at) + direction * i + count * 2) % count];
		if (tabStop(c))
			return c;
	}
	return nullptr;
}

bool isButton(Window *c) { return c && c->className == L"BUTTON"; }

void focusControl(Window *dialog, Window *control)
{
	DialogState *s = stateOf(toHandle(dialog));
	SetFocus(toHandle(control));
	if (!alive(control) || !alive(dialog))
		return;
	if (control->className == L"EDIT" && !(control->style & ES_MULTILINE))
		SendMessageW(toHandle(control), EM_SETSEL, 0, -1);
	// The focused button is the one Enter presses.
	for (Window *c : dialog->children)
	{
		if (!isButton(c))
			continue;
		bool standard = isButton(control) ? c == control : c->id == s->defaultId;
		if (((c->style & 0xf) == BS_DEFPUSHBUTTON) != standard)
			SendMessageW(toHandle(c), BM_SETSTYLE, standard ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON, TRUE);
	}
}

void showPrefixes(Window *dialog)
{
	if (dialog->longs.count(kShowPrefix))
		return;
	dialog->longs[kShowPrefix] = 1;
	for (Window *c : dialog->children)
		InvalidateRect(toHandle(c), nullptr, FALSE);
}

HWND createDialog(const std::wstring &title, DWORD style, int width, int height, HWND owner)
{
	static bool registered = false;
	if (!registered)
	{
		WNDCLASSEXW wc = { sizeof(wc) };
		wc.lpfnWndProc = dialogProc;
		wc.style = CS_DBLCLKS;
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		wc.lpszClassName = L"#32770";
		RegisterClassExW(&wc);
		registered = true;
	}
	width += dpiScale(16);
	height += dpiScale(39);
	// Centred on the window it belongs to.
	RECT area = screenRect();
	Window *parent = toWindow(owner);
	if (alive(parent) && parent->visible && !parent->iconic)
	{
		parent = parent->root();
		area = intersection(area, parent->rect);
	}
	RECT screen = screenRect();
	int x = std::max<int>(-dpiScale(8), std::min<int>((area.left + area.right - width) / 2, screen.right - width + dpiScale(8)));
	int y = std::max<int>(0, std::min<int>((area.top + area.bottom - height) / 2, screen.bottom - height + dpiScale(8)));
	HWND hwnd = CreateWindowExW(0, L"#32770", title.c_str(), (style & ~WS_VISIBLE) | WS_CLIPCHILDREN, x, y, width, height, owner, nullptr, nullptr, nullptr);
	return hwnd;
}

INT_PTR runDialog(HWND hwnd, HWND owner)
{
	Window *w = toWindow(hwnd), *parent = alive(toWindow(owner)) ? toWindow(owner)->root() : nullptr;
	std::shared_ptr<void> hold = w->state;
	DialogState *s = static_cast<DialogState *>(hold.get());
	HWND previous = GetFocus();
	bool wasEnabled = parent && parent->enabled;
	if (GetCapture())
		ReleaseCapture();
	if (parent)
		EnableWindow(toHandle(parent), FALSE);
	if (!s->ended)
		ShowWindow(hwnd, SW_SHOW);
	bool quit = false;
	WPARAM code = 0;
	while (alive(w) && !s->ended)
	{
		MSG msg;
		nextMessage(msg, true);
		if (msg.message == WM_QUIT)
		{
			quit = true;
			code = msg.wParam;
			break;
		}
		if (dialogMessage(w, msg))
			continue;
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}
	if (wasEnabled && alive(parent))
		EnableWindow(toHandle(parent), TRUE);
	DestroyWindow(hwnd);
	if (alive(parent))
	{
		activate(parent);
		if (previous && IsWindow(previous))
			SetFocus(previous);
	}
	if (quit)
		PostQuitMessage((int)code);
	return s->result;
}

}

// Keyboard handling for dialogs. Returns true when the message has been dealt with.
bool dialogMessage(Window *dialog, MSG &msg)
{
	HWND hwnd = toHandle(dialog);
	if (msg.hwnd != hwnd && !IsChild(hwnd, msg.hwnd))
		return false;
	DialogState *s = stateOf(hwnd);
	Window *focus = toWindow(msg.hwnd);
	LRESULT code = msg.message == WM_KEYDOWN || msg.message == WM_CHAR || msg.message == WM_SYSCHAR ? SendMessageW(msg.hwnd, WM_GETDLGCODE, msg.wParam, (LPARAM)&msg) : 0;
	if (msg.message == WM_KEYDOWN)
	{
		int step = 0;
		switch (msg.wParam)
		{
		case VK_TAB:
			if (code & DLGC_WANTTAB)
				return false;
			step = GetKeyState(VK_SHIFT) < 0 ? -1 : 1;
			break;
		case VK_LEFT:
		case VK_UP:
		case VK_RIGHT:
		case VK_DOWN:
			if (code & (DLGC_WANTARROWS | DLGC_WANTALLKEYS))
				return false;
			step = msg.wParam == VK_LEFT || msg.wParam == VK_UP ? -1 : 1;
			break;
		case VK_RETURN:
		{
			if ((code & DLGC_WANTALLKEYS) && focus->className == L"EDIT")
				return false;
			int id = isButton(focus) ? (int)focus->id : s->defaultId;
			HWND control = GetDlgItem(hwnd, id);
			if (!control || IsWindowEnabled(control))
				SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), (LPARAM)control);
			return true;
		}
		case VK_ESCAPE:
			SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), (LPARAM)GetDlgItem(hwnd, IDCANCEL));
			return true;
		default:
			return false;
		}
		showPrefixes(dialog);
		if (Window *next = nextStop(dialog, focus, step))
			focusControl(dialog, next);
		return true;
	}
	if (msg.message == WM_SYSKEYDOWN && msg.wParam == VK_MENU)
		showPrefixes(dialog);
	if (msg.message == WM_SYSCHAR || (msg.message == WM_CHAR && !(code & DLGC_WANTCHARS)))
	{
		wchar_t key = (wchar_t)towlower((wint_t)msg.wParam);
		for (size_t i = 0; i < dialog->children.size() && key > 32; ++i)
		{
			Window *c = dialog->children[i];
			size_t amp = c->className == L"EDIT" || (c->style & SS_NOPREFIX && c->className == L"STATIC") ? std::wstring::npos : c->title.find(L'&');
			if (amp == std::wstring::npos || amp + 1 >= c->title.size() || towlower(c->title[amp + 1]) != (wint_t)key || !c->visible || !c->enabled)
				continue;
			if (c->className == L"STATIC")
			{
				if (Window *next = nextStop(dialog, c, 1))
					focusControl(dialog, next);
			}
			else
			{
				focusControl(dialog, c);
				if (isButton(c))
					SendMessageW(toHandle(c), BM_CLICK, 0, 0);
			}
			return true;
		}
	}
	return false;
}

INT_PTR DialogBoxIndirectParamW(HINSTANCE, const DLGTEMPLATE *dialog, HWND owner, DLGPROC proc, LPARAM param)
{
	const WORD *start = reinterpret_cast<const WORD *>(dialog), *p = start;
	auto dword = [&]() { DWORD v = p[0] | ((DWORD)p[1] << 16); p += 2; return v; };
	auto text = [&]() {
		std::wstring out;
		while (*p)
			out += (wchar_t)*p++;
		++p;
		return out;
	};
	DWORD style = dword();
	dword();
	int count = *p++;
	p += 2;
	int width = (short)*p++, height = (short)*p++;
	p += 2; // no menu, standard class
	std::wstring title = text();
	if (style & DS_SETFONT)
	{
		++p;
		text();
	}
	FontObject *font = guiFont();
	int unitX = (textWidth(font, L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz", 52) / 26 + 1) / 2, unitY = font->height;
	HWND hwnd = createDialog(title, style, MulDiv(width, unitX, 4), MulDiv(height, unitY, 8), owner);
	Window *w = toWindow(hwnd);
	std::shared_ptr<DialogState> state(new DialogState());
	state->unitX = unitX;
	state->unitY = unitY;
	state->defaultId = 0;
	w->state = state;
	HFONT handle = reinterpret_cast<HFONT>(static_cast<GdiObject *>(font));
	w->font = handle;
	for (int i = 0; i < count; ++i)
	{
		if ((p - start) & 1)
			++p;
		DWORD childStyle = dword();
		dword();
		RECT r = { (short)p[0], (short)p[1], (short)p[2], (short)p[3] };
		p += 4;
		int id = (short)*p++;
		std::wstring name;
		if (*p == 0xffff)
		{
			static const wchar_t *const kinds[] = { L"BUTTON", L"EDIT", L"STATIC", L"LISTBOX" };
			name = kinds[(p[1] - 0x80) & 3];
			p += 2;
		}
		else
		{
			name = text();
		}
		std::wstring caption = text();
		p += 1 + *p / 2;
		int x = MulDiv(r.left, unitX, 4), y = MulDiv(r.top, unitY, 8);
		HWND child = CreateWindowExW(0, name.c_str(), caption.c_str(), childStyle, x, y, MulDiv(r.right, unitX, 4), MulDiv(r.bottom, unitY, 8), hwnd, (HMENU)(LONG_PTR)id, nullptr, nullptr);
		SendMessageW(child, WM_SETFONT, (WPARAM)handle, FALSE);
		if (name == L"BUTTON" && (childStyle & 0xf) == BS_DEFPUSHBUTTON)
			state->defaultId = id;
	}
	state->proc = proc;
	Window *first = nextStop(w, nullptr, 1);
	state->focus = first ? toHandle(first) : hwnd;
	bool setFocus = proc(hwnd, WM_INITDIALOG, (WPARAM)state->focus, param) != 0;
	if (!setFocus && IsChild(hwnd, GetFocus()))
		state->focus = GetFocus();
	if (alive(w) && !state->ended)
	{
		activate(w);
		if (setFocus && first)
			focusControl(w, first);
	}
	return runDialog(hwnd, owner);
}

BOOL EndDialog(HWND hwnd, INT_PTR result)
{
	DialogState *s = stateOf(hwnd);
	if (!s)
		return FALSE;
	s->result = result;
	s->ended = true;
	return TRUE;
}

HWND GetDlgItem(HWND hwnd, int id)
{
	Window *w = toWindow(hwnd);
	if (!alive(w))
		return nullptr;
	for (Window *c : w->children)
	{
		if (c->id == id)
			return toHandle(c);
	}
	return nullptr;
}

int GetDlgCtrlID(HWND hwnd) { return alive(toWindow(hwnd)) ? (int)toWindow(hwnd)->id : 0; }
BOOL SetDlgItemTextW(HWND hwnd, int id, LPCWSTR text) { return SetWindowTextW(GetDlgItem(hwnd, id), text); }
LRESULT SendDlgItemMessageW(HWND hwnd, int id, UINT message, WPARAM wParam, LPARAM lParam) { return SendMessageW(GetDlgItem(hwnd, id), message, wParam, lParam); }

BOOL SetDlgItemInt(HWND hwnd, int id, UINT value, BOOL isSigned)
{
	return SetDlgItemTextW(hwnd, id, (isSigned ? std::to_wstring((int)value) : std::to_wstring(value)).c_str());
}

UINT GetDlgItemInt(HWND hwnd, int id, BOOL *translated, BOOL isSigned)
{
	wchar_t text[64] = {};
	GetWindowTextW(GetDlgItem(hwnd, id), text, 64);
	wchar_t *end = nullptr;
	long long value = wcstoll(text, &end, 10);
	bool ok = end != text && !*end && (isSigned || value >= 0) && value <= 0xffffffffll;
	if (translated)
		*translated = ok;
	return ok ? (UINT)value : 0;
}

BOOL MapDialogRect(HWND hwnd, RECT *r)
{
	const DialogState *s = stateOf(hwnd);
	if (!s)
		return FALSE;
	*r = { MulDiv(r->left, s->unitX, 4), MulDiv(r->top, s->unitY, 8), MulDiv(r->right, s->unitX, 4), MulDiv(r->bottom, s->unitY, 8) };
	return TRUE;
}

// Message boxes

namespace
{

struct BoxState { std::wstring text; UINT icon; RECT textRect; int footer; };
BoxState *g_box;

void paintBoxIcon(HDC hdc, UINT icon, int x, int y)
{
	int size = dpiScale(32);
	std::vector<std::vector<FPoint>> shape(1);
	DcObject *dc = toDc(hdc);
	RECT clip = { 0, 0, 0, 0 };
	for (const RECT &r : dc->state.clip)
		clip = bounding(clip, r);
	auto fill = [&](std::vector<FPoint> points, DWORD color) {
		for (FPoint &p : points)
			p = { (x + p.x * size / 32.0f) + dc->dx(), (y + p.y * size / 32.0f) + dc->dy() };
		scanPolygons({ points }, true, true, clip, [&](int row, int x0, int x1, const BYTE *coverage) {
			DWORD *to = dc->surface->row(row);
			for (int px = x0; px < x1; ++px)
			{
				unsigned k = coverage[px - x0];
				DWORD out = 0xff000000;
				for (int shift = 0; shift < 24; shift += 8)
					out |= ((((color >> shift) & 255) * k + ((to[px] >> shift) & 255) * (255 - k)) / 255) << shift;
				to[px] = out;
			}
		});
	};
	auto circle = [](float cx, float cy, float r) {
		std::vector<FPoint> out;
		for (int i = 0; i < 48; ++i)
			out.push_back({ cx + r * cosf(i * 6.2831853f / 48), cy + r * sinf(i * 6.2831853f / 48) });
		return out;
	};
	if (icon == MB_ICONWARNING)
	{
		fill({ { 15, 1.5f }, { 17, 1.5f }, { 31, 28 }, { 30, 30.5f }, { 2, 30.5f }, { 1, 28 } }, 0xffd9a300);
		fill({ { 15.4f, 3 }, { 16.6f, 3 }, { 29.6f, 28 }, { 29, 29.3f }, { 3, 29.3f }, { 2.4f, 28 } }, 0xffffcc00);
		fill({ { 14.2f, 11 }, { 17.8f, 11 }, { 17, 21 }, { 15, 21 } }, 0xff1f1f1f);
		fill(circle(16, 25, 1.9f), 0xff1f1f1f);
		return;
	}
	fill(circle(16, 16, 15), icon == MB_ICONERROR ? 0xffd13438 : 0xff0078d4);
	if (icon == MB_ICONERROR)
	{
		fill({ { 10.2f, 12 }, { 12, 10.2f }, { 21.8f, 20 }, { 20, 21.8f } }, 0xffffffff);
		fill({ { 20, 10.2f }, { 21.8f, 12 }, { 12, 21.8f }, { 10.2f, 20 } }, 0xffffffff);
		return;
	}
	FontObject font(L"Segoe UI", dpiScale(22), 600);
	FontObject *keep = dc->state.font;
	dc->state.font = &font;
	dc->state.textColor = RGB(255, 255, 255);
	const wchar_t *mark = icon == MB_ICONQUESTION ? L"?" : L"i";
	drawText(hdc, x + (size - font.advance(*mark)) / 2, y + (size - font.height) / 2, mark, 1);
	dc->state.font = keep;
}

INT_PTR CALLBACK boxProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM)
{
	if (message == WM_ERASEBKGND)
	{
		HDC hdc = (HDC)wParam;
		DcObject *dc = toDc(hdc);
		RECT client;
		GetClientRect(hwnd, &client);
		fillPixels(dc, { 0, 0, client.right, client.bottom - g_box->footer }, 0xffffffff);
		fillPixels(dc, { 0, client.bottom - g_box->footer, client.right, client.bottom }, 0xfff0f0f0);
		dc->state.backMode = TRANSPARENT;
		dc->state.font = guiFont();
		RECT text = g_box->textRect;
		DrawTextW(hdc, g_box->text.c_str(), -1, &text, DT_WORDBREAK | DT_NOPREFIX | DT_EXPANDTABS | DT_EDITCONTROL);
		if (g_box->icon)
			paintBoxIcon(hdc, g_box->icon, dpiScale(23), dpiScale(24));
		return 1;
	}
	if (message == WM_COMMAND)
	{
		int id = LOWORD(wParam);
		if (GetDlgItem(hwnd, id))
			EndDialog(hwnd, id);
		else if (id == IDCANCEL && GetDlgItem(hwnd, IDOK))
			EndDialog(hwnd, IDOK);
		return 1;
	}
	return 0;
}

}

int messageBox(HWND owner, const std::wstring &text, const std::wstring &caption, UINT type)
{
	struct Choice { int id; const wchar_t *text; };
	std::vector<Choice> choices;
	switch (type & 0xf)
	{
	case MB_OKCANCEL: choices = { { IDOK, L"OK" }, { IDCANCEL, L"Cancel" } }; break;
	case MB_YESNO: choices = { { IDYES, L"&Yes" }, { IDNO, L"&No" } }; break;
	case MB_YESNOCANCEL: choices = { { IDYES, L"&Yes" }, { IDNO, L"&No" }, { IDCANCEL, L"Cancel" } }; break;
	default: choices = { { IDOK, L"OK" } }; break;
	}
	BoxState box;
	box.text = text;
	box.icon = type & 0xf0;
	box.footer = dpiScale(42);
	int left = box.icon ? dpiScale(63) : dpiScale(12);
	int limit = std::max(dpiScale(300), std::min<int>(screenRect().right * 5 / 8, dpiScale(328) + (int)std::min<size_t>(text.size() / 4, 160)));
	HDC hdc = GetDC(nullptr);
	RECT r = { 0, 0, limit, 0 };
	DrawTextW(hdc, text.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EXPANDTABS | DT_EDITCONTROL);
	ReleaseDC(nullptr, hdc);
	int buttonWidth = dpiScale(75), gap = dpiScale(8);
	int width = std::max<int>(left + r.right + dpiScale(38), (int)choices.size() * (buttonWidth + gap) + dpiScale(24));
	width = std::max(width, std::min(limit, textWidth(guiFont(), caption.c_str(), (int)caption.size()) + dpiScale(70)));
	int body = std::max<int>(r.bottom + dpiScale(50), box.icon ? dpiScale(80) : dpiScale(62));
	int top = box.icon && r.bottom < dpiScale(32) ? dpiScale(24) + (dpiScale(32) - r.bottom) / 2 : dpiScale(24);
	box.textRect = { left, top, left + r.right, top + r.bottom };

	BoxState *outer = g_box;
	g_box = &box;
	HWND hwnd = createDialog(caption, WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, width, body + box.footer, owner);
	Window *w = toWindow(hwnd);
	std::shared_ptr<DialogState> state(new DialogState());
	state->defaultId = choices[0].id;
	w->state = state;
	int x = width - dpiScale(15) - (int)choices.size() * buttonWidth - ((int)choices.size() - 1) * gap;
	Window *first = nullptr;
	for (const Choice &choice : choices)
	{
		HWND button = CreateWindowExW(0, L"BUTTON", choice.text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | (first ? BS_PUSHBUTTON : BS_DEFPUSHBUTTON), x, body + dpiScale(10), buttonWidth, dpiScale(23), hwnd,
			(HMENU)(LONG_PTR)choice.id, nullptr, nullptr);
		if (!first)
			first = toWindow(button);
		x += buttonWidth + gap;
	}
	state->proc = boxProc;
	state->focus = toHandle(first);
	activate(w);
	focusControl(w, first);
	INT_PTR result = runDialog(hwnd, owner);
	g_box = outer;
	return (int)result;
}

int MessageBoxW(HWND owner, LPCWSTR text, LPCWSTR caption, UINT type)
{
	return messageBox(owner, text, caption ? caption : L"Error", type);
}

// Small dialogs the page needs where the browser has no file dialogs of its own.

namespace
{

struct SimpleTemplate
{
	std::vector<WORD> words;
	void dword(DWORD v)
	{
		words.push_back(LOWORD(v));
		words.push_back(HIWORD(v));
	}
	void text(const std::wstring &t)
	{
		words.insert(words.end(), t.begin(), t.end());
		words.push_back(0);
	}
	SimpleTemplate(const std::wstring &title, int width, int height)
	{
		dword(DS_MODALFRAME | WS_POPUP | WS_CAPTION | WS_SYSMENU);
		dword(0);
		for (int v : { 0, 0, 0, width, height, 0, 0 })
			words.push_back((WORD)v);
		text(title);
	}
	void add(WORD kind, DWORD style, int x, int y, int width, int height, int id, const std::wstring &caption)
	{
		if (words.size() & 1)
			words.push_back(0);
		dword(style | WS_CHILD | WS_VISIBLE);
		dword(0);
		for (int v : { x, y, width, height, id, 0xffff, (int)kind })
			words.push_back((WORD)v);
		text(caption);
		words.push_back(0);
		++words[4];
	}
};

struct PromptState { std::wstring *value; const std::vector<std::wstring> *items; int chosen; };

INT_PTR CALLBACK promptProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	if (message == WM_INITDIALOG)
		SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
	PromptState *s = reinterpret_cast<PromptState *>(GetWindowLongPtrW(hwnd, DWLP_USER));
	HWND control = GetDlgItem(hwnd, 200);
	if (message == WM_INITDIALOG)
	{
		if (s->items)
		{
			for (const std::wstring &item : *s->items)
				SendMessageW(control, LB_ADDSTRING, 0, (LPARAM)item.c_str());
			SendMessageW(control, LB_SETCURSEL, 0, 0);
		}
		else
		{
			SetWindowTextW(control, s->value->c_str());
		}
		return TRUE;
	}
	if (message != WM_COMMAND)
		return FALSE;
	if (LOWORD(wParam) == IDCANCEL)
	{
		EndDialog(hwnd, IDCANCEL);
		return TRUE;
	}
	if (LOWORD(wParam) == IDOK || (LOWORD(wParam) == 200 && s->items && HIWORD(wParam) == LBN_DBLCLK))
	{
		if (s->items)
		{
			s->chosen = (int)SendMessageW(control, LB_GETCURSEL, 0, 0);
		}
		else
		{
			wchar_t text[512];
			GetWindowTextW(control, text, 512);
			*s->value = text;
		}
		EndDialog(hwnd, IDOK);
		return TRUE;
	}
	return FALSE;
}

}

bool promptText(HWND owner, const std::wstring &title, const std::wstring &label, std::wstring &value)
{
	SimpleTemplate t(title, 220, 62);
	t.add(0x82, SS_LEFT | SS_NOPREFIX, 10, 8, 200, 10, 0xffff, label);
	t.add(0x81, ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 10, 20, 200, 13, 200, L"");
	t.add(0x80, BS_DEFPUSHBUTTON | WS_TABSTOP, 106, 40, 50, 14, IDOK, L"OK");
	t.add(0x80, BS_PUSHBUTTON | WS_TABSTOP, 160, 40, 50, 14, IDCANCEL, L"Cancel");
	PromptState state = { &value, nullptr, -1 };
	return DialogBoxIndirectParamW(nullptr, reinterpret_cast<const DLGTEMPLATE *>(t.words.data()), owner, promptProc, (LPARAM)&state) == IDOK && !value.empty();
}

int pickFromList(HWND owner, const std::wstring &title, const std::wstring &label, const std::vector<std::wstring> &items)
{
	SimpleTemplate t(title, 260, 220);
	t.add(0x82, SS_LEFT | SS_NOPREFIX, 10, 8, 240, 10, 0xffff, label);
	t.add(0x83, LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_BORDER | WS_TABSTOP, 10, 20, 240, 172, 200, L"");
	t.add(0x80, BS_DEFPUSHBUTTON | WS_TABSTOP, 146, 198, 50, 14, IDOK, L"Open");
	t.add(0x80, BS_PUSHBUTTON | WS_TABSTOP, 200, 198, 50, 14, IDCANCEL, L"Cancel");
	PromptState state = { nullptr, &items, -1 };
	return DialogBoxIndirectParamW(nullptr, reinterpret_cast<const DLGTEMPLATE *>(t.words.data()), owner, promptProc, (LPARAM)&state) == IDOK ? state.chosen : -1;
}
