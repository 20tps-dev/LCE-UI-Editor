#include "Dialogs.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace dialogs
{

namespace
{

const wchar_t *kAppTitle = L"LCE UI Editor";

enum ControlClass : WORD
{
	ClassButton = 0x0080,
	ClassEdit = 0x0081,
	ClassStatic = 0x0082,
	ClassListBox = 0x0083,
};

typedef std::function<INT_PTR(HWND, UINT, WPARAM, LPARAM)> Handler;

class Template
{
public:
	Template(const std::wstring &title, short width, short height, DWORD extraStyle = 0)
	{
		dword(DS_SETFONT | DS_MODALFRAME | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU | extraStyle);
		dword(0);
		m_countIndex = m_words.size();
		m_words.push_back(0);
		m_words.push_back(0);
		m_words.push_back(0);
		m_words.push_back((WORD)width);
		m_words.push_back((WORD)height);
		m_words.push_back(0);
		m_words.push_back(0);
		string(title);
		m_words.push_back(9);
		string(L"Segoe UI");
	}

	void add(ControlClass type, DWORD style, short x, short y, short width, short height, WORD id, const std::wstring &caption = std::wstring())
	{
		if (m_words.size() & 1)
			m_words.push_back(0);
		dword(style | WS_CHILD | WS_VISIBLE);
		dword(0);
		m_words.push_back((WORD)x);
		m_words.push_back((WORD)y);
		m_words.push_back((WORD)width);
		m_words.push_back((WORD)height);
		m_words.push_back(id);
		m_words.push_back(0xffff);
		m_words.push_back(type);
		string(caption);
		m_words.push_back(0);
		++m_words[m_countIndex];
	}

	INT_PTR run(HWND owner, Handler handler)
	{
		return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), reinterpret_cast<const DLGTEMPLATE *>(m_words.data()),
			owner, proc, reinterpret_cast<LPARAM>(&handler));
	}

private:
	void dword(DWORD value)
	{
		m_words.push_back(LOWORD(value));
		m_words.push_back(HIWORD(value));
	}

	void string(const std::wstring &value)
	{
		m_words.insert(m_words.end(), value.begin(), value.end());
		m_words.push_back(0);
	}

	static INT_PTR CALLBACK proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
	{
		if (message == WM_INITDIALOG)
			SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
		Handler *handler = reinterpret_cast<Handler *>(GetWindowLongPtrW(hwnd, DWLP_USER));
		if (!handler)
			return FALSE;
		INT_PTR result = (*handler)(hwnd, message, wParam, lParam);
		if (!result && message == WM_COMMAND && (LOWORD(wParam) == IDCANCEL))
		{
			EndDialog(hwnd, IDCANCEL);
			return TRUE;
		}
		return result;
	}

	std::vector<WORD> m_words;
	size_t m_countIndex;
};

std::wstring windowText(HWND hwnd)
{
	int length = GetWindowTextLengthW(hwnd);
	std::wstring out(length, L'\0');
	if (length > 0)
		GetWindowTextW(hwnd, &out[0], length + 1);
	return out;
}

std::wstring listText(HWND list, int index)
{
	int length = (int)SendMessageW(list, LB_GETTEXTLEN, index, 0);
	if (length <= 0)
		return std::wstring();
	std::wstring out(length, L'\0');
	SendMessageW(list, LB_GETTEXT, index, (LPARAM)&out[0]);
	return out;
}

const int IdBrowse = 100;
const int IdSkip = 101;
const int IdSkipAll = 102;
const int IdList = 110;
const int IdRename = 111;
const int IdDelete = 112;
const int IdFieldBase = 200;

}

MissingChoice missingLibrary(HWND owner, const std::wstring &name, const std::wstring &requestedBy)
{
	Template dialog(L"Missing Library", 280, 104);
	std::wstring message = L"The imported library \"" + name + L"\" required by \"" + requestedBy +
		L"\" could not be found next to the document or in its archive.\n\n"
		L"Browse for the file, skip this library, or skip all missing libraries. Skipped references are drawn as placeholders.";
	dialog.add(ClassStatic, SS_LEFT, 10, 10, 260, 62, 0xffff, message);
	dialog.add(ClassButton, BS_DEFPUSHBUTTON | WS_TABSTOP, 105, 80, 54, 15, IdBrowse, L"&Browse...");
	dialog.add(ClassButton, BS_PUSHBUTTON | WS_TABSTOP, 163, 80, 50, 15, IdSkip, L"&Skip");
	dialog.add(ClassButton, BS_PUSHBUTTON | WS_TABSTOP, 217, 80, 53, 15, IdSkipAll, L"Skip &All");
	INT_PTR result = dialog.run(owner, [](HWND hwnd, UINT message, WPARAM wParam, LPARAM) -> INT_PTR {
		if (message == WM_INITDIALOG)
		{
			MessageBeep(MB_ICONWARNING);
			return TRUE;
		}
		if (message == WM_COMMAND)
		{
			int id = LOWORD(wParam);
			if (id == IdBrowse || id == IdSkip || id == IdSkipAll)
			{
				EndDialog(hwnd, id);
				return TRUE;
			}
			if (id == IDCANCEL)
			{
				EndDialog(hwnd, IdSkip);
				return TRUE;
			}
		}
		return FALSE;
	});
	if (result == IdBrowse)
		return MissingChoice::Browse;
	return result == IdSkipAll ? MissingChoice::SkipAll : MissingChoice::Skip;
}

bool fields(HWND owner, const std::wstring &title, std::vector<Field> &values)
{
	short rows = (short)values.size();
	short height = (short)(rows * 18 + 40);
	Template dialog(title, 220, height);
	for (short i = 0; i < rows; ++i)
	{
		short y = (short)(10 + i * 18);
		dialog.add(ClassStatic, SS_LEFT, 10, (short)(y + 2), 80, 10, 0xffff, values[i].label);
		DWORD style = ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP;
		dialog.add(ClassEdit, style, 92, y, 118, 13, (WORD)(IdFieldBase + i));
	}
	dialog.add(ClassButton, BS_DEFPUSHBUTTON | WS_TABSTOP, 106, (short)(height - 22), 50, 14, IDOK, L"OK");
	dialog.add(ClassButton, BS_PUSHBUTTON | WS_TABSTOP, 160, (short)(height - 22), 50, 14, IDCANCEL, L"Cancel");
	INT_PTR result = dialog.run(owner, [&values](HWND hwnd, UINT message, WPARAM wParam, LPARAM) -> INT_PTR {
		if (message == WM_INITDIALOG)
		{
			for (size_t i = 0; i < values.size(); ++i)
				SetDlgItemTextW(hwnd, (int)(IdFieldBase + i), values[i].value.c_str());
			HWND first = GetDlgItem(hwnd, IdFieldBase);
			SetFocus(first);
			SendMessageW(first, EM_SETSEL, 0, -1);
			return FALSE;
		}
		if (message == WM_COMMAND && LOWORD(wParam) == IDOK)
		{
			for (size_t i = 0; i < values.size(); ++i)
			{
				std::wstring text = windowText(GetDlgItem(hwnd, (int)(IdFieldBase + i)));
				if (values[i].numeric)
				{
					wchar_t *end = nullptr;
					wcstod(text.c_str(), &end);
					if (text.empty() || (end && *end))
					{
						MessageBeep(MB_ICONWARNING);
						HWND edit = GetDlgItem(hwnd, (int)(IdFieldBase + i));
						SetFocus(edit);
						SendMessageW(edit, EM_SETSEL, 0, -1);
						return TRUE;
					}
				}
				values[i].value = text;
			}
			EndDialog(hwnd, IDOK);
			return TRUE;
		}
		return FALSE;
	});
	return result == IDOK;
}

bool input(HWND owner, const std::wstring &title, const std::wstring &prompt, std::wstring &value)
{
	std::vector<Field> values(1);
	values[0].label = prompt;
	values[0].value = value;
	if (!fields(owner, title, values))
		return false;
	value = values[0].value;
	return true;
}

int pickEntry(HWND owner, const std::wstring &title, const std::wstring &prompt, const std::vector<std::wstring> &entries, int selected)
{
	Template dialog(title, 260, 220);
	dialog.add(ClassStatic, SS_LEFT, 10, 8, 240, 10, 0xffff, prompt);
	dialog.add(ClassListBox, LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_BORDER | WS_TABSTOP, 10, 20, 240, 172, IdList);
	dialog.add(ClassButton, BS_DEFPUSHBUTTON | WS_TABSTOP, 146, 198, 50, 14, IDOK, L"Open");
	dialog.add(ClassButton, BS_PUSHBUTTON | WS_TABSTOP, 200, 198, 50, 14, IDCANCEL, L"Cancel");
	int chosen = -1;
	INT_PTR result = dialog.run(owner, [&](HWND hwnd, UINT message, WPARAM wParam, LPARAM) -> INT_PTR {
		HWND list = GetDlgItem(hwnd, IdList);
		if (message == WM_INITDIALOG)
		{
			for (const std::wstring &entry : entries)
				SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)entry.c_str());
			SendMessageW(list, LB_SETCURSEL, selected, 0);
			SetFocus(list);
			return FALSE;
		}
		if (message == WM_COMMAND)
		{
			bool accept = LOWORD(wParam) == IDOK || (LOWORD(wParam) == IdList && HIWORD(wParam) == LBN_DBLCLK);
			if (accept)
			{
				chosen = (int)SendMessageW(list, LB_GETCURSEL, 0, 0);
				if (chosen >= 0)
					EndDialog(hwnd, IDOK);
				return TRUE;
			}
		}
		return FALSE;
	});
	return result == IDOK ? chosen : -1;
}

namespace
{

LRESULT CALLBACK codeEditProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR)
{
	if (message == WM_GETDLGCODE)
		return DefSubclassProc(hwnd, message, wParam, lParam) | DLGC_WANTTAB;
	if (message == WM_KEYDOWN && wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000))
	{
		SendMessageW(hwnd, EM_SETSEL, 0, -1);
		return 0;
	}
	if (message == WM_CHAR && wParam == 1)
		return 0;
	return DefSubclassProc(hwnd, message, wParam, lParam);
}

std::wstring toEditText(const std::wstring &text)
{
	std::wstring out;
	out.reserve(text.size() + text.size() / 20);
	for (size_t i = 0; i < text.size(); ++i)
	{
		if (text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r'))
			out.push_back(L'\r');
		out.push_back(text[i]);
	}
	return out;
}

}

bool scriptEditor(HWND owner, const std::wstring &title, std::vector<TextFile> &files,
	const std::function<bool(std::vector<TextFile> &files, std::wstring &message, int &file, int &line)> &apply)
{
	enum
	{
		IdFiles = 300,
		IdCode,
		IdStatus,
	};
	Template dialog(title, 640, 400, WS_THICKFRAME | WS_MAXIMIZEBOX);
	dialog.add(ClassListBox, LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_HSCROLL | WS_BORDER | WS_TABSTOP, 6, 6, 150, 362, IdFiles);
	dialog.add(ClassEdit, ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_WANTRETURN | ES_NOHIDESEL | WS_VSCROLL | WS_HSCROLL | WS_BORDER | WS_TABSTOP,
		162, 6, 472, 362, IdCode);
	dialog.add(ClassStatic, SS_LEFT | SS_NOPREFIX, 6, 374, 470, 20, IdStatus);
	dialog.add(ClassButton, BS_DEFPUSHBUTTON | WS_TABSTOP, 480, 378, 90, 14, IDOK, L"Compile && Apply");
	dialog.add(ClassButton, BS_PUSHBUTTON | WS_TABSTOP, 576, 378, 58, 14, IDCANCEL, L"Cancel");

	int current = -1;
	HFONT font = nullptr;
	std::vector<std::wstring> loaded(files.size());
	for (size_t i = 0; i < files.size(); ++i)
		loaded[i] = toEditText(files[i].text);
	auto label = [&](int index) { return (files[index].changed ? L"* " : L"   ") + files[index].name; };

	INT_PTR result = dialog.run(owner, [&](HWND hwnd, UINT message, WPARAM wParam, LPARAM) -> INT_PTR {
		HWND list = GetDlgItem(hwnd, IdFiles);
		HWND code = GetDlgItem(hwnd, IdCode);
		HWND status = GetDlgItem(hwnd, IdStatus);
		auto store = [&]() {
			if (current < 0)
				return;
			if (!SendMessageW(code, EM_GETMODIFY, 0, 0))
				return;
			loaded[current] = windowText(code);
			SendMessageW(code, EM_SETMODIFY, FALSE, 0);
			if (!files[current].changed)
			{
				files[current].changed = true;
				SendMessageW(list, LB_DELETESTRING, current, 0);
				SendMessageW(list, LB_INSERTSTRING, current, (LPARAM)label(current).c_str());
				SendMessageW(list, LB_SETCURSEL, current, 0);
			}
		};
		auto show = [&](int index) {
			store();
			current = index;
			SendMessageW(list, LB_SETCURSEL, index, 0);
			SetWindowTextW(code, loaded[index].c_str());
			SendMessageW(code, EM_SETMODIFY, FALSE, 0);
		};
		auto layout = [&]() {
			RECT client;
			GetClientRect(hwnd, &client);
			RECT unit = { 0, 0, 4, 8 };
			MapDialogRect(hwnd, &unit);
			int margin = unit.right * 6 / 4;
			int buttonHeight = unit.bottom * 14 / 8;
			int bottom = client.bottom - margin - buttonHeight - margin;
			int listWidth = std::min<int>(unit.right * 150 / 4, (client.right - 3 * margin) / 3);
			MoveWindow(list, margin, margin, listWidth, bottom - margin, TRUE);
			MoveWindow(code, 2 * margin + listWidth, margin, client.right - 3 * margin - listWidth, bottom - margin, TRUE);
			int applyWidth = unit.right * 90 / 4, cancelWidth = unit.right * 58 / 4;
			int y = client.bottom - margin - buttonHeight;
			MoveWindow(GetDlgItem(hwnd, IDCANCEL), client.right - margin - cancelWidth, y, cancelWidth, buttonHeight, TRUE);
			MoveWindow(GetDlgItem(hwnd, IDOK), client.right - 2 * margin - cancelWidth - applyWidth, y, applyWidth, buttonHeight, TRUE);
			MoveWindow(status, margin, bottom + margin / 2, client.right - 4 * margin - cancelWidth - applyWidth, client.bottom - bottom - margin, TRUE);
		};
		switch (message)
		{
		case WM_INITDIALOG:
		{
			HDC screen = GetDC(hwnd);
			int dpi = GetDeviceCaps(screen, LOGPIXELSY);
			ReleaseDC(hwnd, screen);
			font = CreateFontW(-MulDiv(10, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
				OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
			SendMessageW(code, WM_SETFONT, (WPARAM)font, TRUE);
			SendMessageW(code, EM_SETLIMITTEXT, 0x7ffffffe, 0);
			DWORD tabs = 12;
			SendMessageW(code, EM_SETTABSTOPS, 1, (LPARAM)&tabs);
			SetWindowSubclass(code, codeEditProc, 1, 0);
			int widest = 0;
			HDC dc = GetDC(list);
			HGDIOBJ old = SelectObject(dc, (HFONT)SendMessageW(list, WM_GETFONT, 0, 0));
			for (int i = 0; i < (int)files.size(); ++i)
			{
				SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)label(i).c_str());
				SIZE size;
				std::wstring text = label(i);
				GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &size);
				widest = std::max<int>(widest, size.cx + 8);
			}
			SelectObject(dc, old);
			ReleaseDC(list, dc);
			SendMessageW(list, LB_SETHORIZONTALEXTENT, widest, 0);
			SetWindowTextW(status, L"Edit a class, then Compile && Apply. Scripts are compiled with JPEXS; only changed classes are recompiled.");
			layout();
			if (!files.empty())
				show(0);
			SetFocus(code);
			return FALSE;
		}
		case WM_SIZE:
			layout();
			return TRUE;
		case WM_DESTROY:
			RemoveWindowSubclass(code, codeEditProc, 1);
			if (font)
				DeleteObject(font);
			return FALSE;
		case WM_COMMAND:
			if (LOWORD(wParam) == IdFiles && HIWORD(wParam) == LBN_SELCHANGE)
			{
				int index = (int)SendMessageW(list, LB_GETCURSEL, 0, 0);
				if (index >= 0 && index != current)
					show(index);
				return TRUE;
			}
			if (LOWORD(wParam) == IDCANCEL)
			{
				store();
				bool any = std::any_of(files.begin(), files.end(), [](const TextFile &f) { return f.changed; });
				if (any && MessageBoxW(hwnd, L"Discard your script changes?", kAppTitle, MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
					return TRUE;
				EndDialog(hwnd, IDCANCEL);
				return TRUE;
			}
			if (LOWORD(wParam) == IDOK)
			{
				store();
				if (!std::any_of(files.begin(), files.end(), [](const TextFile &f) { return f.changed; }))
				{
					EndDialog(hwnd, IDCANCEL);
					return TRUE;
				}
				for (size_t i = 0; i < files.size(); ++i)
				{
					files[i].text.clear();
					for (wchar_t c : loaded[i])
						if (c != L'\r')
							files[i].text.push_back(c);
				}
				SetWindowTextW(status, L"Compiling...");
				HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
				EnableWindow(hwnd, FALSE);
				std::wstring text;
				int file = -1, line = -1;
				bool ok = apply(files, text, file, line);
				EnableWindow(hwnd, TRUE);
				SetCursor(previous);
				if (ok)
				{
					EndDialog(hwnd, IDOK);
					return TRUE;
				}
				SetWindowTextW(status, text.c_str());
				MessageBeep(MB_ICONWARNING);
				if (file >= 0 && file < (int)files.size())
				{
					if (file != current)
						show(file);
					if (line > 0)
					{
						int start = (int)SendMessageW(code, EM_LINEINDEX, line - 1, 0);
						if (start >= 0)
						{
							int length = (int)SendMessageW(code, EM_LINELENGTH, start, 0);
							SendMessageW(code, EM_SETSEL, start, start + length);
							SendMessageW(code, EM_SCROLLCARET, 0, 0);
						}
					}
				}
				SetFocus(code);
				return TRUE;
			}
			return FALSE;
		}
		return FALSE;
	});
	return result == IDOK;
}

void manageWorkspaces(HWND owner, std::vector<std::wstring> &names,
	const std::function<bool(const std::wstring &, const std::wstring &)> &rename,
	const std::function<void(const std::wstring &)> &remove)
{
	Template dialog(L"Manage Workspaces", 230, 150);
	dialog.add(ClassListBox, LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_BORDER | WS_TABSTOP, 10, 10, 150, 130, IdList);
	dialog.add(ClassButton, BS_PUSHBUTTON | WS_TABSTOP, 168, 10, 52, 14, IdRename, L"&Rename...");
	dialog.add(ClassButton, BS_PUSHBUTTON | WS_TABSTOP, 168, 28, 52, 14, IdDelete, L"&Delete");
	dialog.add(ClassButton, BS_DEFPUSHBUTTON | WS_TABSTOP, 168, 126, 52, 14, IDOK, L"OK");
	dialog.run(owner, [&](HWND hwnd, UINT message, WPARAM wParam, LPARAM) -> INT_PTR {
		HWND list = GetDlgItem(hwnd, IdList);
		auto fill = [&](int select) {
			SendMessageW(list, LB_RESETCONTENT, 0, 0);
			for (const std::wstring &name : names)
				SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)name.c_str());
			if (!names.empty())
				SendMessageW(list, LB_SETCURSEL, select < (int)names.size() ? select : (int)names.size() - 1, 0);
			EnableWindow(GetDlgItem(hwnd, IdRename), !names.empty());
			EnableWindow(GetDlgItem(hwnd, IdDelete), !names.empty());
		};
		if (message == WM_INITDIALOG)
		{
			fill(0);
			return TRUE;
		}
		if (message != WM_COMMAND)
			return FALSE;
		int index = (int)SendMessageW(list, LB_GETCURSEL, 0, 0);
		switch (LOWORD(wParam))
		{
		case IDOK:
			EndDialog(hwnd, IDOK);
			return TRUE;
		case IdRename:
			if (index >= 0)
			{
				std::wstring name = names[index];
				if (input(hwnd, L"Rename Workspace", L"Name:", name) && !name.empty() && name != names[index] && rename(names[index], name))
				{
					names[index] = name;
					fill(index);
				}
			}
			return TRUE;
		case IdDelete:
			if (index >= 0)
			{
				std::wstring prompt = L"Delete the workspace \"" + names[index] + L"\"?";
				if (MessageBoxW(hwnd, prompt.c_str(), L"Manage Workspaces", MB_YESNO | MB_ICONQUESTION) == IDYES)
				{
					remove(names[index]);
					names.erase(names.begin() + index);
					fill(index);
				}
			}
			return TRUE;
		default:
			return FALSE;
		}
	});
}

void about(HWND owner)
{
	Template dialog(L"About LCE UI Editor", 230, 108);
	dialog.add(ClassStatic, SS_LEFT, 10, 10, 210, 10, 0xffff, L"LCE UI Editor 1.1");
	dialog.add(ClassStatic, SS_LEFT, 10, 22, 210, 10, 0xffff, L"Created by ByteBukkit");
	dialog.add(ClassStatic, SS_LEFT, 10, 38, 210, 44, 0xffff,
		L"Editor for FUI and SWF files used by Minecraft: Legacy Console Edition. "
		L"Opens them directly or from .arc archives and resolves imported libraries. Not affiliated with Mojang, Microsoft, 4J Studios or Adobe.");
	dialog.add(ClassButton, BS_DEFPUSHBUTTON | WS_TABSTOP, 170, 86, 50, 14, IDOK, L"OK");
	dialog.run(owner, [](HWND hwnd, UINT message, WPARAM wParam, LPARAM) -> INT_PTR {
		if (message == WM_INITDIALOG)
			return TRUE;
		if (message == WM_COMMAND && LOWORD(wParam) == IDOK)
		{
			EndDialog(hwnd, IDOK);
			return TRUE;
		}
		return FALSE;
	});
}

std::wstring openFile(HWND owner, const wchar_t *title, const wchar_t *filter, const std::wstring &initialDir)
{
	wchar_t buffer[MAX_PATH * 4] = {};
	OPENFILENAMEW ofn = { sizeof(ofn) };
	ofn.hwndOwner = owner;
	ofn.lpstrFilter = filter;
	ofn.lpstrFile = buffer;
	ofn.nMaxFile = (DWORD)(sizeof(buffer) / sizeof(buffer[0]));
	ofn.lpstrTitle = title;
	ofn.lpstrInitialDir = initialDir.empty() ? nullptr : initialDir.c_str();
	ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
	return GetOpenFileNameW(&ofn) ? std::wstring(buffer) : std::wstring();
}

std::wstring saveFile(HWND owner, const wchar_t *title, const wchar_t *filter, const std::wstring &suggested, const wchar_t *extension)
{
	wchar_t buffer[MAX_PATH * 4] = {};
	wcsncpy_s(buffer, suggested.c_str(), _TRUNCATE);
	OPENFILENAMEW ofn = { sizeof(ofn) };
	ofn.hwndOwner = owner;
	ofn.lpstrFilter = filter;
	ofn.lpstrFile = buffer;
	ofn.nMaxFile = (DWORD)(sizeof(buffer) / sizeof(buffer[0]));
	ofn.lpstrTitle = title;
	ofn.lpstrDefExt = extension;
	ofn.Flags = OFN_EXPLORER | OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
	return GetSaveFileNameW(&ofn) ? std::wstring(buffer) : std::wstring();
}

std::wstring chooseFolder(HWND owner, const wchar_t *title)
{
	std::wstring out;
	IFileOpenDialog *dialog = nullptr;
	if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
		return out;
	DWORD options = 0;
	dialog->GetOptions(&options);
	dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
	dialog->SetTitle(title);
	if (SUCCEEDED(dialog->Show(owner)))
	{
		IShellItem *item = nullptr;
		if (SUCCEEDED(dialog->GetResult(&item)))
		{
			wchar_t *path = nullptr;
			if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
			{
				out = path;
				CoTaskMemFree(path);
			}
			item->Release();
		}
	}
	dialog->Release();
	return out;
}

int ask(HWND owner, const std::wstring &text, UINT buttons)
{
	return MessageBoxW(owner, text.c_str(), kAppTitle, buttons);
}

void error(HWND owner, const std::wstring &text)
{
	MessageBoxW(owner, text.c_str(), kAppTitle, MB_OK | MB_ICONERROR);
}


namespace
{

const int IdSaturation = 300;
const int IdHue = 301;
const int IdPreview = 302;
const int IdCustom = 303;
const int IdAddCustom = 304;
const int IdRed = 310;
const int IdGreen = 311;
const int IdBlue = 312;
const int IdHueValue = 313;
const int IdSatValue = 314;
const int IdBright = 315;
const int IdHex = 316;
const int CustomCount = 16;

struct Picker
{
	double hue = 0.0;
	double saturation = 0.0;
	double value = 0.0;
	COLORREF original = 0;
	COLORREF *custom = nullptr;
	bool updating = false;
	HWND dialog = nullptr;
};

int g_nextCustom;

COLORREF fromHsv(double hue, double saturation, double value)
{
	double h = std::fmod(hue, 360.0) / 60.0;
	if (h < 0.0)
		h += 6.0;
	int sector = (int)h;
	double f = h - sector;
	double p = value * (1.0 - saturation);
	double q = value * (1.0 - saturation * f);
	double t = value * (1.0 - saturation * (1.0 - f));
	double r, g, b;
	switch (sector)
	{
	case 0: r = value; g = t; b = p; break;
	case 1: r = q; g = value; b = p; break;
	case 2: r = p; g = value; b = t; break;
	case 3: r = p; g = q; b = value; break;
	case 4: r = t; g = p; b = value; break;
	default: r = value; g = p; b = q; break;
	}
	return RGB((int)(r * 255.0 + 0.5), (int)(g * 255.0 + 0.5), (int)(b * 255.0 + 0.5));
}

void toHsv(COLORREF color, Picker &picker)
{
	double r = GetRValue(color) / 255.0;
	double g = GetGValue(color) / 255.0;
	double b = GetBValue(color) / 255.0;
	double high = std::max(r, std::max(g, b));
	double low = std::min(r, std::min(g, b));
	double delta = high - low;
	picker.value = high;
	picker.saturation = high > 0.0 ? delta / high : 0.0;
	if (delta > 0.0)
	{
		double hue;
		if (high == r)
			hue = std::fmod((g - b) / delta, 6.0);
		else if (high == g)
			hue = (b - r) / delta + 2.0;
		else
			hue = (r - g) / delta + 4.0;
		picker.hue = hue * 60.0;
		if (picker.hue < 0.0)
			picker.hue += 360.0;
	}
}

COLORREF current(const Picker &picker)
{
	return fromHsv(picker.hue, picker.saturation, picker.value);
}

void blit(HDC hdc, const RECT &rect, const std::function<COLORREF(int, int, int, int)> &color)
{
	int width = rect.right - rect.left;
	int height = rect.bottom - rect.top;
	if (width <= 0 || height <= 0)
		return;
	BITMAPINFO info = {};
	info.bmiHeader.biSize = sizeof(info.bmiHeader);
	info.bmiHeader.biWidth = width;
	info.bmiHeader.biHeight = -height;
	info.bmiHeader.biPlanes = 1;
	info.bmiHeader.biBitCount = 32;
	std::vector<DWORD> pixels((size_t)width * height);
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x)
		{
			COLORREF c = color(x, y, width, height);
			pixels[(size_t)y * width + x] = (GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c);
		}
	SetDIBitsToDevice(hdc, rect.left, rect.top, width, height, 0, 0, 0, height, pixels.data(), &info, DIB_RGB_COLORS);
}

void outline(HDC hdc, const RECT &rect, COLORREF color)
{
	HBRUSH brush = CreateSolidBrush(color);
	FrameRect(hdc, &rect, brush);
	DeleteObject(brush);
}

void solid(HDC hdc, const RECT &rect, COLORREF color)
{
	HBRUSH brush = CreateSolidBrush(color);
	FillRect(hdc, &rect, brush);
	DeleteObject(brush);
}

RECT customCell(const RECT &client, int index)
{
	int width = client.right - client.left;
	return { width * index / CustomCount, 0, width * (index + 1) / CustomCount, client.bottom };
}

void paintPart(HWND hwnd, HDC hdc, const Picker &picker)
{
	RECT client;
	GetClientRect(hwnd, &client);
	switch (GetDlgCtrlID(hwnd))
	{
	case IdSaturation:
	{
		double hue = picker.hue;
		blit(hdc, client, [hue](int x, int y, int w, int h) {
			return fromHsv(hue, x / (double)std::max(1, w - 1), 1.0 - y / (double)std::max(1, h - 1));
		});
		int x = (int)(picker.saturation * (client.right - 1) + 0.5);
		int y = (int)((1.0 - picker.value) * (client.bottom - 1) + 0.5);
		HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
		HPEN dark = CreatePen(PS_SOLID, 1, RGB(0, 0, 0));
		HPEN light = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
		HGDIOBJ oldPen = SelectObject(hdc, dark);
		Ellipse(hdc, x - 6, y - 6, x + 7, y + 7);
		SelectObject(hdc, light);
		Ellipse(hdc, x - 5, y - 5, x + 6, y + 6);
		SelectObject(hdc, oldPen);
		SelectObject(hdc, oldBrush);
		DeleteObject(dark);
		DeleteObject(light);
		outline(hdc, client, RGB(64, 64, 64));
		break;
	}
	case IdHue:
	{
		RECT strip = { client.left + 4, client.top, client.right - 4, client.bottom };
		solid(hdc, client, GetSysColor(COLOR_BTNFACE));
		blit(hdc, strip, [](int, int y, int, int h) { return fromHsv(y * 360.0 / std::max(1, h - 1), 1.0, 1.0); });
		outline(hdc, strip, RGB(64, 64, 64));
		int y = (int)(picker.hue / 360.0 * (client.bottom - 1) + 0.5);
		for (int i = 0; i < 4; ++i)
		{
			RECT left = { client.left + i, y - (3 - i), client.left + i + 1, y + (4 - i) };
			RECT right = { client.right - i - 1, y - (3 - i), client.right - i, y + (4 - i) };
			solid(hdc, left, RGB(32, 32, 32));
			solid(hdc, right, RGB(32, 32, 32));
		}
		break;
	}
	case IdPreview:
	{
		RECT top = client;
		top.bottom = client.bottom / 2;
		RECT bottom = client;
		bottom.top = top.bottom;
		solid(hdc, top, current(picker));
		solid(hdc, bottom, picker.original);
		outline(hdc, client, RGB(64, 64, 64));
		break;
	}
	case IdCustom:
	{
		solid(hdc, client, GetSysColor(COLOR_BTNFACE));
		COLORREF now = current(picker);
		for (int i = 0; i < CustomCount; ++i)
		{
			RECT cell = customCell(client, i);
			InflateRect(&cell, -1, -1);
			solid(hdc, cell, picker.custom ? picker.custom[i] : RGB(255, 255, 255));
			outline(hdc, cell, picker.custom && picker.custom[i] == now ? RGB(0, 120, 215) : RGB(96, 96, 96));
		}
		break;
	}
	default:
		break;
	}
}

void refresh(Picker &picker, int skip);

void pick(HWND hwnd, Picker &picker, POINT point)
{
	RECT client;
	GetClientRect(hwnd, &client);
	double fx = std::max(0.0, std::min(1.0, point.x / (double)std::max(1L, client.right - 1)));
	double fy = std::max(0.0, std::min(1.0, point.y / (double)std::max(1L, client.bottom - 1)));
	switch (GetDlgCtrlID(hwnd))
	{
	case IdSaturation:
		picker.saturation = fx;
		picker.value = 1.0 - fy;
		break;
	case IdHue:
		picker.hue = std::min(fy * 360.0, 359.999);
		break;
	case IdCustom:
	{
		if (!picker.custom || point.x < 0 || point.x >= client.right)
			return;
		int index = std::max(0, std::min(CustomCount - 1, (int)(point.x * CustomCount / std::max(1L, client.right))));
		toHsv(picker.custom[index], picker);
		break;
	}
	case IdPreview:
		if (point.y < client.bottom / 2)
			return;
		toHsv(picker.original, picker);
		break;
	default:
		return;
	}
	refresh(picker, 0);
}

LRESULT CALLBACK partProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data)
{
	Picker &picker = *reinterpret_cast<Picker *>(data);
	switch (message)
	{
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		HDC hdc = BeginPaint(hwnd, &ps);
		paintPart(hwnd, hdc, picker);
		EndPaint(hwnd, &ps);
		return 0;
	}
	case WM_LBUTTONDOWN:
		SetCapture(hwnd);
		pick(hwnd, picker, { (short)LOWORD(lParam), (short)HIWORD(lParam) });
		return 0;
	case WM_MOUSEMOVE:
		if (GetCapture() == hwnd && GetDlgCtrlID(hwnd) != IdCustom && GetDlgCtrlID(hwnd) != IdPreview)
			pick(hwnd, picker, { (short)LOWORD(lParam), (short)HIWORD(lParam) });
		return 0;
	case WM_LBUTTONUP:
		if (GetCapture() == hwnd)
			ReleaseCapture();
		return 0;
	case WM_SETCURSOR:
		SetCursor(LoadCursorW(nullptr, GetDlgCtrlID(hwnd) == IdSaturation ? IDC_CROSS : IDC_HAND));
		return TRUE;
	default:
		break;
	}
	return DefSubclassProc(hwnd, message, wParam, lParam);
}

void setNumber(HWND dialog, int id, int value, int skip)
{
	if (id != skip)
		SetDlgItemInt(dialog, id, value, FALSE);
}

void refresh(Picker &picker, int skip)
{
	COLORREF color = current(picker);
	picker.updating = true;
	setNumber(picker.dialog, IdRed, GetRValue(color), skip);
	setNumber(picker.dialog, IdGreen, GetGValue(color), skip);
	setNumber(picker.dialog, IdBlue, GetBValue(color), skip);
	setNumber(picker.dialog, IdHueValue, (int)(picker.hue + 0.5) % 360, skip);
	setNumber(picker.dialog, IdSatValue, (int)(picker.saturation * 100.0 + 0.5), skip);
	setNumber(picker.dialog, IdBright, (int)(picker.value * 100.0 + 0.5), skip);
	if (skip != IdHex)
	{
		wchar_t hex[16];
		swprintf(hex, 16, L"%02X%02X%02X", GetRValue(color), GetGValue(color), GetBValue(color));
		SetDlgItemTextW(picker.dialog, IdHex, hex);
	}
	picker.updating = false;
	const int parts[] = { IdSaturation, IdHue, IdPreview, IdCustom };
	for (int id : parts)
		InvalidateRect(GetDlgItem(picker.dialog, id), nullptr, FALSE);
}

int clampedInt(HWND dialog, int id, int maximum)
{
	BOOL ok = FALSE;
	int value = (int)GetDlgItemInt(dialog, id, &ok, FALSE);
	return ok ? std::min(value, maximum) : 0;
}

void edited(Picker &picker, int id)
{
	HWND dialog = picker.dialog;
	if (id == IdRed || id == IdGreen || id == IdBlue)
	{
		toHsv(RGB(clampedInt(dialog, IdRed, 255), clampedInt(dialog, IdGreen, 255), clampedInt(dialog, IdBlue, 255)), picker);
	}
	else if (id == IdHueValue || id == IdSatValue || id == IdBright)
	{
		picker.hue = clampedInt(dialog, IdHueValue, 359);
		picker.saturation = clampedInt(dialog, IdSatValue, 100) / 100.0;
		picker.value = clampedInt(dialog, IdBright, 100) / 100.0;
	}
	else if (id == IdHex)
	{
		std::wstring text = windowText(GetDlgItem(dialog, IdHex));
		if (!text.empty() && text[0] == L'#')
			text.erase(0, 1);
		wchar_t *end = nullptr;
		unsigned long value = wcstoul(text.c_str(), &end, 16);
		if (text.size() != 6 || (end && *end))
			return;
		toHsv(RGB((value >> 16) & 0xff, (value >> 8) & 0xff, value & 0xff), picker);
	}
	else
	{
		return;
	}
	refresh(picker, id);
}

}

bool pickColor(HWND owner, COLORREF &color, COLORREF *custom)
{
	Template dialog(L"Color Picker", 300, 192);
	dialog.add(ClassStatic, SS_NOTIFY, 10, 10, 150, 150, IdSaturation);
	dialog.add(ClassStatic, SS_NOTIFY, 164, 8, 18, 154, IdHue);
	dialog.add(ClassStatic, SS_LEFT, 192, 10, 40, 9, 0xffff, L"New");
	dialog.add(ClassStatic, SS_NOTIFY, 192, 20, 44, 36, IdPreview);
	dialog.add(ClassStatic, SS_LEFT, 192, 58, 44, 9, 0xffff, L"Current");
	const wchar_t *rgbLabels[] = { L"&R:", L"&G:", L"&B:" };
	const wchar_t *hsvLabels[] = { L"&H:", L"&S:", L"&V:" };
	for (short i = 0; i < 3; ++i)
	{
		short y = (short)(74 + i * 17);
		dialog.add(ClassStatic, SS_LEFT, 192, (short)(y + 2), 12, 9, 0xffff, rgbLabels[i]);
		dialog.add(ClassEdit, ES_NUMBER | ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 204, y, 32, 13, (WORD)(IdRed + i));
		dialog.add(ClassStatic, SS_LEFT, 246, (short)(y + 2), 12, 9, 0xffff, hsvLabels[i]);
		dialog.add(ClassEdit, ES_NUMBER | ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 258, y, 32, 13, (WORD)(IdHueValue + i));
	}
	dialog.add(ClassStatic, SS_LEFT, 192, 127, 12, 9, 0xffff, L"#");
	dialog.add(ClassEdit, ES_UPPERCASE | ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 204, 125, 50, 13, IdHex);
	dialog.add(ClassButton, BS_PUSHBUTTON | WS_TABSTOP, 192, 145, 98, 14, IdAddCustom, L"&Add to Custom Colors");
	dialog.add(ClassStatic, SS_LEFT, 10, 166, 150, 9, 0xffff, L"Custom colors:");
	dialog.add(ClassStatic, SS_NOTIFY, 10, 176, 172, 10, IdCustom);
	dialog.add(ClassButton, BS_DEFPUSHBUTTON | WS_TABSTOP, 192, 172, 47, 14, IDOK, L"OK");
	dialog.add(ClassButton, BS_PUSHBUTTON | WS_TABSTOP, 243, 172, 47, 14, IDCANCEL, L"Cancel");

	Picker picker;
	picker.original = color;
	picker.custom = custom;
	toHsv(color, picker);
	INT_PTR result = dialog.run(owner, [&](HWND hwnd, UINT message, WPARAM wParam, LPARAM) -> INT_PTR {
		const int parts[] = { IdSaturation, IdHue, IdPreview, IdCustom };
		if (message == WM_INITDIALOG)
		{
			picker.dialog = hwnd;
			for (int id : parts)
				SetWindowSubclass(GetDlgItem(hwnd, id), partProc, 1, reinterpret_cast<DWORD_PTR>(&picker));
			SendDlgItemMessageW(hwnd, IdHex, EM_SETLIMITTEXT, 7, 0);
			for (int id = IdRed; id <= IdBright; ++id)
				SendDlgItemMessageW(hwnd, id, EM_SETLIMITTEXT, 3, 0);
			EnableWindow(GetDlgItem(hwnd, IdAddCustom), custom != nullptr);
			refresh(picker, 0);
			return TRUE;
		}
		if (message == WM_DESTROY)
		{
			for (int id : parts)
				RemoveWindowSubclass(GetDlgItem(hwnd, id), partProc, 1);
			return FALSE;
		}
		if (message == WM_COMMAND)
		{
			int id = LOWORD(wParam);
			if (HIWORD(wParam) == EN_CHANGE && !picker.updating)
			{
				edited(picker, id);
				return TRUE;
			}
			if (HIWORD(wParam) == EN_KILLFOCUS && id >= IdRed && id <= IdHex)
			{
				refresh(picker, 0);
				return TRUE;
			}
			if (id == IdAddCustom && custom)
			{
				custom[g_nextCustom] = current(picker);
				g_nextCustom = (g_nextCustom + 1) % CustomCount;
				InvalidateRect(GetDlgItem(hwnd, IdCustom), nullptr, FALSE);
				return TRUE;
			}
			if (id == IDOK)
			{
				EndDialog(hwnd, IDOK);
				return TRUE;
			}
		}
		return FALSE;
	});
	if (result != IDOK)
		return false;
	color = current(picker);
	return true;
}

}
