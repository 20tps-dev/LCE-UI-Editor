// Files, settings, clipboard, resources and the remaining system calls.
//
// Paths look like Windows paths. Files picked on the page live under C:\Files, and the editor's own settings under
// C:\Users\Web\AppData\Roaming, which the page keeps in the browser's local storage.
#include "window.h"

#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <emscripten.h>

#include <algorithm>

EM_JS_DEPS(lce_kernel, "$UTF32ToString,$stringToUTF32,$lengthBytesUTF32,$stringToNewUTF8,$UTF8ToString");

// Files the page has learned about since the last call: path, size (-1 for a folder), and a malloc'ed copy if it is small and stored.
EM_JS(int, js_added, (wchar_t *path, int capacity, int *size, void **data), {
	const f = LCE.added.shift();
	if (!f) return 0;
	stringToUTF32(f.path, path, capacity * 4);
	HEAP32[size >> 2] = f.size;
	let p = 0;
	if (f.bytes) {
		p = _malloc(f.bytes.length || 1);
		HEAPU8.set(f.bytes, p);
	}
	HEAPU32[data >> 2] = p;
	return 1;
});
EM_ASYNC_JS(void, js_restore, (), { await LCE.restore(); });
EM_ASYNC_JS(void *, js_read, (const wchar_t *path, int *size), {
	const bytes = await LCE.read(UTF32ToString(path));
	if (!bytes) return 0;
	const p = _malloc(bytes.length || 1);
	HEAPU8.set(bytes, p);
	HEAP32[size >> 2] = bytes.length;
	return p;
});
EM_ASYNC_JS(int, js_write, (const wchar_t *path, const void *data, int size), {
	return await LCE.write(UTF32ToString(path), HEAPU8.slice(data, data + size)) ? 1 : 0;
});
EM_JS(void, js_store, (const wchar_t *path, const void *data, int size), { LCE.store(UTF32ToString(path), size < 0 ? null : HEAPU8.slice(data, data + size)); });
EM_ASYNC_JS(int, js_open, (const wchar_t *filters, wchar_t *path, int capacity), {
	const chosen = await LCE.open(UTF32ToString(filters));
	if (!chosen) return 0;
	stringToUTF32(chosen, path, capacity * 4);
	return 1;
});
EM_ASYNC_JS(int, js_save, (const wchar_t *filters, const wchar_t *suggested, wchar_t *path, int capacity), {
	const chosen = await LCE.save(UTF32ToString(filters), UTF32ToString(suggested));
	if (chosen === undefined) return -1;
	if (!chosen) return 0;
	stringToUTF32(chosen, path, capacity * 4);
	return 1;
});
EM_ASYNC_JS(int, js_folder, (wchar_t *path, int capacity), {
	const chosen = await LCE.folder();
	if (chosen === undefined) return -1;
	if (!chosen) return 0;
	stringToUTF32(chosen, path, capacity * 4);
	return 1;
});
EM_JS(int, js_dropped, (wchar_t *path, int capacity, int *folder), {
	const f = LCE.dropped.shift();
	if (!f) return 0;
	stringToUTF32(f.path, path, capacity * 4);
	HEAP32[folder >> 2] = f.folder ? 1 : 0;
	return 1;
});
EM_ASYNC_JS(char *, js_paste, (), {
	const text = await LCE.paste();
	return text ? stringToNewUTF8(text) : 0;
});
EM_JS(void, js_copy, (const wchar_t *text), { LCE.copy(UTF32ToString(text)); });
EM_JS(int, js_fullscreen, (), { return document.fullscreenElement ? 1 : 0; });
EM_JS(void, js_toggle_fullscreen, (), {
	if (document.fullscreenElement)
		document.exitFullscreen();
	else
		document.documentElement.requestFullscreen().catch(() => {});
});

namespace
{

struct Node
{
	std::wstring path;
	bool folder = false;
	bool loaded = true;
	int size = 0;
	std::shared_ptr<std::vector<BYTE>> data;
};

struct OpenFile
{
	std::shared_ptr<std::vector<BYTE>> data;
	std::wstring path;
	size_t position = 0;
	bool writing = false;
};

struct Search { std::vector<Node> found; size_t next = 0; };

std::map<std::wstring, Node> g_files;
const wchar_t *kAppData = L"C:\\Users\\Web\\AppData\\Roaming";

std::wstring keyOf(std::wstring path)
{
	for (wchar_t &c : path)
		c = c == L'/' ? L'\\' : (wchar_t)towlower(c);
	while (path.size() > 3 && path.back() == L'\\')
		path.pop_back();
	return path;
}

std::wstring parentOf(const std::wstring &path)
{
	size_t slash = path.find_last_of(L"\\/");
	return slash == std::wstring::npos ? L"" : path.substr(0, slash);
}

bool ours(const std::wstring &path)
{
	return keyOf(path).compare(0, wcslen(kAppData), keyOf(kAppData)) == 0;
}

Node &addNode(const std::wstring &path, bool folder)
{
	for (std::wstring up = parentOf(path); up.size() > 2; up = parentOf(up))
	{
		Node &n = g_files[keyOf(up)];
		if (n.path.empty())
		{
			n.path = up;
			n.folder = true;
		}
	}
	Node &n = g_files[keyOf(path)];
	n.path = path;
	n.folder = folder;
	return n;
}

void collect()
{
	wchar_t path[1024];
	int size;
	void *data;
	while (js_added(path, 1024, &size, &data))
	{
		Node &n = addNode(path, size < 0);
		n.size = std::max(0, size);
		n.loaded = data != nullptr;
		n.data.reset();
		if (data)
		{
			n.data = std::make_shared<std::vector<BYTE>>((BYTE *)data, (BYTE *)data + size);
			free(data);
		}
	}
}

void ready()
{
	static bool done = false;
	if (done)
		return;
	done = true;
	addNode(kAppData, true);
	js_restore();
	collect();
}

Node *findNode(const std::wstring &path)
{
	ready();
	auto it = g_files.find(keyOf(path));
	return it == g_files.end() ? nullptr : &it->second;
}

bool load(const std::wstring &path)
{
	Node *n = findNode(path);
	if (!n || n->folder)
		return false;
	if (n->loaded && n->data)
		return true;
	int size = 0;
	void *data = js_read(n->path.c_str(), &size);
	n = findNode(path);
	if (!data || !n)
		return false;
	n->data = std::make_shared<std::vector<BYTE>>((BYTE *)data, (BYTE *)data + size);
	free(data);
	// Files on disk are read again next time, because another program may have changed them.
	n->loaded = false;
	n->size = size;
	return true;
}

// Puts a finished file where it belongs: browser storage, the disk, or a download.
bool commit(const std::wstring &path)
{
	Node *n = findNode(path);
	if (!n || !n->data)
		return false;
	n->size = (int)n->data->size();
	if (ours(path))
	{
		js_store(n->path.c_str(), n->data->data(), n->size);
		return true;
	}
	std::shared_ptr<std::vector<BYTE>> data = n->data;
	return js_write(n->path.c_str(), data->data(), (int)data->size()) != 0;
}

bool temporary(const std::wstring &path)
{
	std::wstring key = keyOf(path);
	return key.size() > 7 && key.compare(key.size() - 7, 7, L".saving") == 0;
}

std::wstring filterText(LPCWSTR filter)
{
	// Pairs of description and patterns, one per line.
	std::wstring out;
	for (const wchar_t *p = filter; p && *p; p += wcslen(p) + 1)
		out += std::wstring(p) + L"\n";
	return out;
}

}

HANDLE CreateFileW(LPCWSTR path, DWORD access, DWORD, SECURITY_ATTRIBUTES *, DWORD disposition, DWORD, HANDLE)
{
	OpenFile *file = new OpenFile();
	file->path = path;
	file->writing = (access & GENERIC_WRITE) != 0;
	if (file->writing && disposition == CREATE_ALWAYS)
	{
		ready();
		file->data = std::make_shared<std::vector<BYTE>>();
		return file;
	}
	if (!load(path))
	{
		delete file;
		return INVALID_HANDLE_VALUE;
	}
	file->data = findNode(path)->data;
	return file;
}

BOOL ReadFile(HANDLE handle, LPVOID buffer, DWORD count, DWORD *read, void *)
{
	OpenFile *file = static_cast<OpenFile *>(handle);
	DWORD length = std::min<DWORD>(count, file->data->size() - file->position);
	if (length)
		memcpy(buffer, file->data->data() + file->position, length);
	file->position += length;
	*read = length;
	return TRUE;
}

BOOL WriteFile(HANDLE handle, LPCVOID buffer, DWORD count, DWORD *written, void *)
{
	OpenFile *file = static_cast<OpenFile *>(handle);
	file->data->insert(file->data->end(), (const BYTE *)buffer, (const BYTE *)buffer + count);
	*written = count;
	return TRUE;
}

BOOL GetFileSizeEx(HANDLE handle, LARGE_INTEGER *size)
{
	size->QuadPart = static_cast<OpenFile *>(handle)->data->size();
	return TRUE;
}

BOOL CloseHandle(HANDLE handle)
{
	OpenFile *file = static_cast<OpenFile *>(handle);
	BOOL ok = TRUE;
	if (file->writing)
	{
		Node &n = addNode(file->path, false);
		n.data = file->data;
		n.size = (int)file->data->size();
		n.loaded = true;
		if (!temporary(file->path))
			ok = commit(file->path);
	}
	delete file;
	return ok;
}

BOOL DeleteFileW(LPCWSTR path)
{
	Node *n = findNode(path);
	if (!n || n->folder)
		return FALSE;
	if (ours(path))
		js_store(n->path.c_str(), nullptr, -1);
	g_files.erase(keyOf(path));
	return TRUE;
}

BOOL MoveFileExW(LPCWSTR from, LPCWSTR to, DWORD flags)
{
	if (!load(from) || (!(flags & MOVEFILE_REPLACE_EXISTING) && findNode(to)))
		return FALSE;
	std::shared_ptr<std::vector<BYTE>> data = findNode(from)->data;
	Node *old = findNode(to);
	Node before = old ? *old : Node();
	Node &n = addNode(old ? old->path : to, false);
	n.data = data;
	n.loaded = true;
	if (!commit(to))
	{
		if (before.path.empty())
			g_files.erase(keyOf(to));
		else
			g_files[keyOf(to)] = before;
		return FALSE;
	}
	DeleteFileW(from);
	return TRUE;
}

BOOL MoveFileW(LPCWSTR from, LPCWSTR to) { return MoveFileExW(from, to, 0); }

DWORD GetFileAttributesW(LPCWSTR path)
{
	const Node *n = findNode(path);
	return !n ? INVALID_FILE_ATTRIBUTES : n->folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
}

BOOL CreateDirectoryW(LPCWSTR path, SECURITY_ATTRIBUTES *)
{
	if (findNode(path))
		return FALSE;
	addNode(path, true);
	return TRUE;
}

HANDLE FindFirstFileW(LPCWSTR pattern, WIN32_FIND_DATAW *data)
{
	ready();
	std::wstring key = keyOf(pattern), folder = parentOf(key), name = key.substr(folder.size() + 1);
	std::wstring suffix = name.size() && name[0] == L'*' ? name.substr(1) : name;
	if (suffix == L".*")
		suffix.clear();
	Search *search = new Search();
	for (const auto &entry : g_files)
	{
		if (parentOf(entry.first) == folder && entry.first.size() >= suffix.size() && entry.first.compare(entry.first.size() - suffix.size(), suffix.size(), suffix) == 0)
			search->found.push_back(entry.second);
	}
	if (!FindNextFileW(search, data))
	{
		delete search;
		return INVALID_HANDLE_VALUE;
	}
	return search;
}

BOOL FindNextFileW(HANDLE find, WIN32_FIND_DATAW *data)
{
	Search *search = static_cast<Search *>(find);
	if (search->next >= search->found.size())
		return FALSE;
	const Node &n = search->found[search->next++];
	*data = {};
	data->dwFileAttributes = n.folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
	data->nFileSizeLow = n.size;
	wcsncpy_s(data->cFileName, n.path.substr(parentOf(n.path).size() + 1).c_str(), _TRUNCATE);
	return TRUE;
}

BOOL FindClose(HANDLE find)
{
	delete static_cast<Search *>(find);
	return TRUE;
}

DWORD GetFullPathNameW(LPCWSTR path, DWORD count, LPWSTR buffer, LPWSTR *)
{
	std::wstring full = path;
	if (full.size() < 2 || full[1] != L':')
		full = L"C:\\Files\\" + full;
	if (full.size() + 1 > count)
		return (DWORD)full.size() + 1;
	wcscpy(buffer, full.c_str());
	return (DWORD)full.size();
}

DWORD GetTempPathW(DWORD, LPWSTR buffer)
{
	wcscpy(buffer, L"C:\\Temp\\");
	return 8;
}

// Settings files

namespace
{

typedef std::vector<std::pair<std::wstring, std::vector<std::pair<std::wstring, std::wstring>>>> Ini;

Ini readIni(LPCWSTR path)
{
	Ini out;
	if (!load(path))
		return out;
	const std::vector<BYTE> &data = *findNode(path)->data;
	std::wstring text;
	if (data.size() >= 2 && data[0] == 0xff && data[1] == 0xfe)
	{
		for (size_t i = 2; i + 1 < data.size(); i += 2)
			text += (wchar_t)(data[i] | (data[i + 1] << 8));
	}
	else
	{
		int length = MultiByteToWideChar(CP_UTF8, 0, (const char *)data.data(), (int)data.size(), nullptr, 0);
		text.resize(length);
		MultiByteToWideChar(CP_UTF8, 0, (const char *)data.data(), (int)data.size(), &text[0], length);
	}
	size_t at = 0;
	while (at < text.size())
	{
		size_t end = std::min(text.find(L'\n', at), text.size());
		std::wstring line = text.substr(at, end - at);
		at = end + 1;
		while (!line.empty() && line.back() == L'\r')
			line.pop_back();
		if (line.size() > 2 && line[0] == L'[' && line.back() == L']')
		{
			out.push_back({ line.substr(1, line.size() - 2), {} });
			continue;
		}
		size_t equals = line.find(L'=');
		if (equals != std::wstring::npos && !out.empty())
			out.back().second.push_back({ line.substr(0, equals), line.substr(equals + 1) });
	}
	return out;
}

DWORD copyText(const std::wstring &text, LPWSTR buffer, DWORD count)
{
	if (!count)
		return 0;
	DWORD length = std::min<DWORD>(count - 1, text.size());
	wmemcpy(buffer, text.c_str(), length);
	buffer[length] = 0;
	return length;
}

}

DWORD GetPrivateProfileStringW(LPCWSTR section, LPCWSTR key, LPCWSTR fallback, LPWSTR buffer, DWORD count, LPCWSTR path)
{
	for (const auto &s : readIni(path))
	{
		if (_wcsicmp(s.first.c_str(), section))
			continue;
		if (!key)
		{
			std::wstring names;
			for (const auto &value : s.second)
				names += value.first + std::wstring(1, 0);
			return copyText(names, buffer, count);
		}
		for (const auto &value : s.second)
		{
			if (!_wcsicmp(value.first.c_str(), key))
				return copyText(value.second, buffer, count);
		}
	}
	return copyText(fallback ? fallback : L"", buffer, count);
}

BOOL WritePrivateProfileStringW(LPCWSTR section, LPCWSTR key, LPCWSTR value, LPCWSTR path)
{
	Ini ini = readIni(path);
	auto s = std::find_if(ini.begin(), ini.end(), [&](const auto &e) { return !_wcsicmp(e.first.c_str(), section); });
	if (!key)
	{
		if (s != ini.end())
			ini.erase(s);
	}
	else
	{
		if (s == ini.end())
		{
			if (!value)
				return TRUE;
			ini.push_back({ section, {} });
			s = ini.end() - 1;
		}
		auto v = std::find_if(s->second.begin(), s->second.end(), [&](const auto &e) { return !_wcsicmp(e.first.c_str(), key); });
		if (v == s->second.end() && value)
			s->second.push_back({ key, value });
		else if (v != s->second.end() && value)
			v->second = value;
		else if (v != s->second.end())
			s->second.erase(v);
	}
	std::wstring text;
	for (const auto &part : ini)
	{
		text += L"[" + part.first + L"]\r\n";
		for (const auto &entry : part.second)
			text += entry.first + L"=" + entry.second + L"\r\n";
	}
	int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
	Node &n = addNode(path, false);
	n.data = std::make_shared<std::vector<BYTE>>(length);
	n.loaded = true;
	WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), (char *)n.data->data(), length, nullptr, nullptr);
	return commit(path);
}

// File dialogs

BOOL GetOpenFileNameW(OPENFILENAMEW *ofn)
{
	ready();
	wchar_t path[1024];
	present();
	if (!js_open(filterText(ofn->lpstrFilter).c_str(), path, 1024))
		return FALSE;
	collect();
	copyText(path, ofn->lpstrFile, ofn->nMaxFile);
	return TRUE;
}

BOOL GetSaveFileNameW(OPENFILENAMEW *ofn)
{
	ready();
	wchar_t path[1024];
	present();
	int result = js_save(filterText(ofn->lpstrFilter).c_str(), ofn->lpstrFile, path, 1024);
	if (result == 0)
		return FALSE;
	std::wstring chosen = path;
	if (result < 0)
	{
		// No save dialog in this browser: ask for a name and download the file when it is written.
		std::wstring name = ofn->lpstrFile, folder = parentOf(name);
		if (!folder.empty())
			name.erase(0, folder.size() + 1);
		if (!promptText(ofn->hwndOwner, ofn->lpstrTitle, L"File name:", name))
			return FALSE;
		chosen = L"C:\\Downloads\\" + name;
	}
	size_t dot = chosen.find_last_of(L".\\");
	if (ofn->lpstrDefExt && (dot == std::wstring::npos || chosen[dot] != L'.'))
		chosen += std::wstring(L".") + ofn->lpstrDefExt;
	copyText(chosen, ofn->lpstrFile, ofn->nMaxFile);
	return TRUE;
}

namespace
{

struct FolderItem : IShellItem
{
	std::wstring path;
	ULONG AddRef() override { return 1; }
	ULONG Release() override
	{
		delete this;
		return 0;
	}
	HRESULT GetDisplayName(SIGDN, PWSTR *name) override
	{
		*name = wcsdup(path.c_str());
		return S_OK;
	}
};

struct FolderDialog : IFileOpenDialog
{
	std::wstring path;
	ULONG AddRef() override { return 1; }
	ULONG Release() override
	{
		delete this;
		return 0;
	}
	HRESULT GetOptions(DWORD *options) override
	{
		*options = 0;
		return S_OK;
	}
	HRESULT SetOptions(DWORD) override { return S_OK; }
	HRESULT SetTitle(LPCWSTR) override { return S_OK; }
	HRESULT Show(HWND owner) override
	{
		ready();
		wchar_t chosen[1024];
		present();
		int result = js_folder(chosen, 1024);
		if (result == 0)
			return E_FAIL;
		if (result < 0)
		{
			if (messageBox(owner, L"This browser cannot open folders, so the files will be downloaded one by one.", L"LCE UI Editor", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK)
				return E_FAIL;
			wcscpy(chosen, L"C:\\Downloads");
			addNode(chosen, true);
		}
		collect();
		path = chosen;
		return S_OK;
	}
	HRESULT GetResult(IShellItem **item) override
	{
		FolderItem *result = new FolderItem();
		result->path = path;
		*item = result;
		return S_OK;
	}
};

std::vector<std::wstring> g_drop;

}

HRESULT CoCreateInstance(CLSID, void *, DWORD, IFileOpenDialog **out)
{
	*out = new FolderDialog();
	return S_OK;
}

std::vector<std::wstring> takeDroppedFiles()
{
	ready();
	collect();
	std::vector<std::wstring> files, folders;
	wchar_t path[1024];
	int folder;
	while (js_dropped(path, 1024, &folder))
		(folder ? folders : files).push_back(path);
	if (!files.empty() || folders.empty())
		return files;
	// A folder alone: let the user say which of its files to open. The others are then found as libraries.
	std::vector<std::wstring> paths, names;
	std::wstring root = keyOf(folders[0]) + L"\\";
	for (const auto &entry : g_files)
	{
		const std::wstring &key = entry.first;
		std::wstring extension = key.size() > 4 ? key.substr(key.size() - 4) : L"";
		if (entry.second.folder || key.compare(0, root.size(), root) || (extension != L".fui" && extension != L".swf" && extension != L".arc"))
			continue;
		paths.push_back(entry.second.path);
		names.push_back(entry.second.path.substr(root.size()));
	}
	Window *owner = activeWindow();
	if (names.empty())
	{
		messageBox(toHandle(owner), L"There are no FUI, SWF or ARC files in this folder.", L"LCE UI Editor", MB_OK | MB_ICONINFORMATION);
		return files;
	}
	int chosen = pickFromList(toHandle(owner), L"Open from Folder", L"Choose a file. Libraries next to it are found automatically.", names);
	if (chosen >= 0)
		files.push_back(paths[chosen]);
	return files;
}

UINT DragQueryFileW(HDROP, UINT index, LPWSTR buffer, UINT count)
{
	if (index == 0xffffffff)
	{
		g_drop = takeDroppedFiles();
		return (UINT)g_drop.size();
	}
	return index < g_drop.size() ? copyText(g_drop[index], buffer, count) : 0;
}

void DragFinish(HDROP) { g_drop.clear(); }

// Clipboard

bool clipboardText(std::wstring &text)
{
	char *utf8 = js_paste();
	if (!utf8)
		return false;
	int length = MultiByteToWideChar(CP_UTF8, 0, utf8, (int)strlen(utf8), nullptr, 0);
	text.resize(length);
	MultiByteToWideChar(CP_UTF8, 0, utf8, (int)strlen(utf8), &text[0], length);
	free(utf8);
	return true;
}

void setClipboardText(const std::wstring &text) { js_copy(text.c_str()); }

BOOL OpenClipboard(HWND) { return TRUE; }
BOOL EmptyClipboard() { return TRUE; }
BOOL CloseClipboard() { return TRUE; }

HANDLE SetClipboardData(UINT format, HANDLE data)
{
	if (format == CF_UNICODETEXT)
		js_copy((const wchar_t *)data);
	return data;
}

HGLOBAL GlobalAlloc(UINT, size_t size) { return calloc(1, size); }
LPVOID GlobalLock(HGLOBAL memory) { return memory; }
BOOL GlobalUnlock(HGLOBAL) { return TRUE; }

HGLOBAL GlobalFree(HGLOBAL memory)
{
	free(memory);
	return nullptr;
}

HGLOBAL LocalFree(HGLOBAL memory) { return GlobalFree(memory); }

// Resources and icons

HMODULE GetModuleHandleW(LPCWSTR) { return (HMODULE)1; }
HRSRC FindResourceW(HMODULE, LPCWSTR name, LPCWSTR) { return (HRSRC)findResource((int)(ULONG_PTR)name); }
HGLOBAL LoadResource(HMODULE, HRSRC resource) { return resource; }
LPVOID LockResource(HGLOBAL resource) { return resource ? (LPVOID) static_cast<const Resource *>(resource)->data : nullptr; }
DWORD SizeofResource(HMODULE, HRSRC resource) { return reinterpret_cast<const Resource *>(resource)->size; }

HICON LoadIconW(HINSTANCE, LPCWSTR name)
{
	const Resource *resource = findResource((int)(ULONG_PTR)name);
	return resource ? makeIcon(resource->data, resource->size) : nullptr;
}

HANDLE LoadImageW(HINSTANCE instance, LPCWSTR name, UINT, int, int, UINT) { return LoadIconW(instance, name); }
HRESULT SHGetStockIconInfo(SHSTOCKICONID, UINT, SHSTOCKICONINFO *) { return E_FAIL; }

// COM and folders

HRESULT CoInitializeEx(void *, DWORD) { return S_OK; }
void CoUninitialize() {}
void CoTaskMemFree(void *memory) { free(memory); }

HRESULT SHGetKnownFolderPath(KNOWNFOLDERID, DWORD, HANDLE, PWSTR *path)
{
	*path = wcsdup(kAppData);
	return S_OK;
}

// Text

int MultiByteToWideChar(UINT, DWORD, const char *text, int count, LPWSTR buffer, int size)
{
	if (count < 0)
		count = (int)strlen(text) + 1;
	int out = 0;
	for (int i = 0; i < count;)
	{
		unsigned c = (BYTE)text[i++];
		int more = c >= 0xf0 && c < 0xf8 ? 3 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xc0 && c < 0xe0 ? 1 : 0;
		if (c >= 0x80 && !more)
			c = 0xfffd;
		else if (more)
		{
			c &= 0x3f >> more;
			for (; more && i < count && ((BYTE)text[i] & 0xc0) == 0x80; --more)
				c = (c << 6) | ((BYTE)text[i++] & 0x3f);
			if (more)
				c = 0xfffd;
		}
		if (buffer && out < size)
			buffer[out] = (wchar_t)c;
		++out;
	}
	return buffer ? std::min(out, size) : out;
}

int WideCharToMultiByte(UINT, DWORD, LPCWSTR text, int count, char *buffer, int size, const char *, BOOL *)
{
	if (count < 0)
		count = (int)wcslen(text) + 1;
	int out = 0;
	auto put = [&](unsigned c) {
		if (buffer && out < size)
			buffer[out] = (char)c;
		++out;
	};
	for (int i = 0; i < count; ++i)
	{
		unsigned c = (unsigned)text[i];
		if (c < 0x80)
			put(c);
		else if (c < 0x800)
		{
			put(0xc0 | (c >> 6));
			put(0x80 | (c & 0x3f));
		}
		else if (c < 0x10000)
		{
			put(0xe0 | (c >> 12));
			put(0x80 | ((c >> 6) & 0x3f));
			put(0x80 | (c & 0x3f));
		}
		else
		{
			put(0xf0 | (c >> 18));
			put(0x80 | ((c >> 12) & 0x3f));
			put(0x80 | ((c >> 6) & 0x3f));
			put(0x80 | (c & 0x3f));
		}
	}
	return out;
}

DWORD CharUpperBuffW(LPWSTR text, DWORD count)
{
	for (DWORD i = 0; i < count; ++i)
		text[i] = (wchar_t)towupper(text[i]);
	return count;
}

int MulDiv(int number, int numerator, int denominator)
{
	if (!denominator)
		return -1;
	long long product = (long long)number * numerator;
	long long half = denominator / 2;
	return (int)((product + ((product < 0) != (denominator < 0) ? -half : half)) / denominator);
}

// Processes. A page cannot start programs, so these report failure.

DWORD GetCurrentThreadId() { return 1; }
DWORD GetCurrentProcessId() { return 1; }
LPWSTR GetCommandLineW() { return const_cast<LPWSTR>(L"LCEUIEditor.exe"); }

LPWSTR *CommandLineToArgvW(LPCWSTR command, int *count)
{
	LPWSTR *out = (LPWSTR *)malloc(sizeof(LPWSTR));
	out[0] = const_cast<LPWSTR>(command);
	*count = 1;
	return out;
}

DWORD GetEnvironmentVariableW(LPCWSTR, LPWSTR, DWORD) { return 0; }
HANDLE GetStdHandle(DWORD) { return nullptr; }
BOOL CreateProcessW(LPCWSTR, LPWSTR, SECURITY_ATTRIBUTES *, SECURITY_ATTRIBUTES *, BOOL, DWORD, LPVOID, LPCWSTR, STARTUPINFOW *, PROCESS_INFORMATION *) { return FALSE; }
DWORD WaitForSingleObject(HANDLE, DWORD) { return WAIT_OBJECT_0; }
BOOL TerminateProcess(HANDLE, UINT) { return FALSE; }

BOOL GetExitCodeProcess(HANDLE, DWORD *code)
{
	*code = 1;
	return FALSE;
}

EM_JS(void, js_beep, (int serious), { LCE.beep(serious); });

BOOL MessageBeep(UINT type)
{
	js_beep(type == MB_ICONWARNING || type == MB_ICONERROR);
	return TRUE;
}

// Entry point

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show);

int main()
{
	ready();
	int result = wWinMain((HINSTANCE)1, nullptr, nullptr, SW_SHOWNORMAL);
	present();
	EM_ASM({ LCE.closed(); });
	return result;
}

BOOL IsFullscreen() { return js_fullscreen() != 0; }
void ToggleFullscreen() { js_toggle_fullscreen(); }
