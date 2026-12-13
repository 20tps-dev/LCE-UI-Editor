#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace dialogs
{

enum class MissingChoice
{
	Browse,
	Skip,
	SkipAll,
};

struct Field
{
	std::wstring label;
	std::wstring value;
	bool numeric = false;
};

MissingChoice missingLibrary(HWND owner, const std::wstring &name, const std::wstring &requestedBy);
bool fields(HWND owner, const std::wstring &title, std::vector<Field> &values);
bool input(HWND owner, const std::wstring &title, const std::wstring &prompt, std::wstring &value);
int pickEntry(HWND owner, const std::wstring &title, const std::wstring &prompt, const std::vector<std::wstring> &entries, int selected = 0);
void manageWorkspaces(HWND owner, std::vector<std::wstring> &names,
	const std::function<bool(const std::wstring &from, const std::wstring &to)> &rename,
	const std::function<void(const std::wstring &name)> &remove);
void about(HWND owner);

struct TextFile
{
	std::wstring name;
	std::wstring text;
	bool changed = false;
};

bool scriptEditor(HWND owner, const std::wstring &title, std::vector<TextFile> &files,
	const std::function<bool(std::vector<TextFile> &files, std::wstring &message, int &file, int &line)> &apply);
bool pickColor(HWND owner, COLORREF &color, COLORREF *custom = nullptr);

std::wstring openFile(HWND owner, const wchar_t *title, const wchar_t *filter, const std::wstring &initialDir = std::wstring());
std::wstring saveFile(HWND owner, const wchar_t *title, const wchar_t *filter, const std::wstring &suggested, const wchar_t *extension);
std::wstring chooseFolder(HWND owner, const wchar_t *title);

int ask(HWND owner, const std::wstring &text, UINT buttons);
void error(HWND owner, const std::wstring &text);

}
