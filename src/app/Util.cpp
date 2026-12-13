#include "Util.h"

#include <windows.h>

#include <cwctype>

std::wstring widen(const std::string &text)
{
	if (text.empty())
		return std::wstring();
	int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0);
	UINT codePage = CP_UTF8;
	if (length <= 0)
	{
		codePage = CP_ACP;
		length = MultiByteToWideChar(codePage, 0, text.data(), (int)text.size(), nullptr, 0);
	}
	std::wstring out(length, L'\0');
	MultiByteToWideChar(codePage, 0, text.data(), (int)text.size(), &out[0], length);
	return out;
}

std::string narrow(const std::wstring &text)
{
	if (text.empty())
		return std::string();
	int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
	std::string out(length, '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), &out[0], length, nullptr, nullptr);
	return out;
}

std::wstring fileNameOf(const std::wstring &path)
{
	size_t slash = path.find_last_of(L"\\/");
	return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring directoryOf(const std::wstring &path)
{
	size_t slash = path.find_last_of(L"\\/");
	return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

std::wstring extensionOf(const std::wstring &path)
{
	std::wstring name = fileNameOf(path);
	size_t dot = name.find_last_of(L'.');
	if (dot == std::wstring::npos)
		return std::wstring();
	std::wstring out = name.substr(dot + 1);
	for (wchar_t &c : out)
		c = (wchar_t)towlower(c);
	return out;
}

bool fileExists(const std::wstring &path)
{
	DWORD attributes = GetFileAttributesW(path.c_str());
	return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool readFile(const std::wstring &path, std::vector<uint8_t> &data)
{
	HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE)
		return false;
	LARGE_INTEGER size;
	bool ok = GetFileSizeEx(file, &size) && size.QuadPart < 0x7fffffff;
	if (ok)
	{
		data.resize((size_t)size.QuadPart);
		DWORD read = 0;
		ok = data.empty() || (ReadFile(file, data.data(), (DWORD)data.size(), &read, nullptr) && read == data.size());
	}
	CloseHandle(file);
	return ok;
}

bool writeFile(const std::wstring &path, const std::vector<uint8_t> &data)
{
	std::wstring temporary = path + L".saving";
	HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE)
		return false;
	DWORD written = 0;
	bool ok = data.empty() || (WriteFile(file, data.data(), (DWORD)data.size(), &written, nullptr) && written == data.size());
	CloseHandle(file);
	if (ok)
		ok = MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
	if (!ok)
		DeleteFileW(temporary.c_str());
	return ok;
}

std::wstring formatBytes(size_t bytes)
{
	wchar_t buffer[64];
	if (bytes < 1024)
		swprintf(buffer, 64, L"%zu bytes", bytes);
	else if (bytes < 1024 * 1024)
		swprintf(buffer, 64, L"%.1f KB", bytes / 1024.0);
	else
		swprintf(buffer, 64, L"%.2f MB", bytes / (1024.0 * 1024.0));
	return buffer;
}
