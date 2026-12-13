#include "Scripts.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace scripts
{

namespace
{

namespace fs = std::filesystem;

bool writeBytes(const fs::path &path, const void *data, size_t size)
{
	std::error_code code;
	fs::create_directories(path.parent_path(), code);
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	out.write(static_cast<const char *>(data), (std::streamsize)size);
	return (bool)out;
}

bool readBytes(const fs::path &path, std::string &out)
{
	std::ifstream in(path, std::ios::binary);
	if (!in)
		return false;
	out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	return true;
}

std::string plain(const std::string &text)
{
	std::string out;
	for (size_t i = 0; i < text.size(); ++i)
	{
		if (text[i] == '\x1b' && i + 1 < text.size() && text[i + 1] == '[')
		{
			i += 2;
			while (i < text.size() && !isalpha((unsigned char)text[i]))
				++i;
			continue;
		}
		if (text[i] != '\r')
			out.push_back(text[i]);
	}
	return out;
}

int run(const std::wstring &exe, const std::vector<std::wstring> &args, const std::wstring &logPath, std::string &output)
{
	std::wstring command = L"\"" + exe + L"\"";
	for (const std::wstring &arg : args)
		command += L" \"" + arg + L"\"";

	SECURITY_ATTRIBUTES security = { sizeof(security), nullptr, TRUE };
	HANDLE log = CreateFileW(logPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &security, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (log == INVALID_HANDLE_VALUE)
		return -1;
	STARTUPINFOW startup = { sizeof(startup) };
	startup.dwFlags = STARTF_USESTDHANDLES;
	startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
	startup.hStdOutput = log;
	startup.hStdError = log;
	PROCESS_INFORMATION process = {};
	std::wstring directory = fs::path(exe).parent_path().wstring();
	BOOL started = CreateProcessW(nullptr, &command[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, directory.c_str(), &startup, &process);
	CloseHandle(log);
	if (!started)
		return -1;
	DWORD waited = 0;
	const DWORD limit = 10 * 60 * 1000;
	while (WaitForSingleObject(process.hProcess, 100) == WAIT_TIMEOUT)
	{
		MSG msg;
		while (PeekMessageW(&msg, nullptr, WM_PAINT, WM_PAINT, PM_REMOVE))
			DispatchMessageW(&msg);
		waited += 100;
		if (waited > limit)
		{
			TerminateProcess(process.hProcess, 1);
			break;
		}
	}
	DWORD code = (DWORD)-1;
	GetExitCodeProcess(process.hProcess, &code);
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	std::string raw;
	readBytes(logPath, raw);
	output = plain(raw);
	return waited > limit ? -1 : (int)code;
}

std::string compilerMessages(const std::string &output)
{
	std::string out;
	size_t start = 0;
	while (start < output.size())
	{
		size_t end = output.find('\n', start);
		if (end == std::string::npos)
			end = output.size();
		std::string line = output.substr(start, end - start);
		if (line.rfind("SEVERE:", 0) == 0 || line.rfind("WARNING:", 0) == 0 || line.find("rror") != std::string::npos)
			out += line + "\n";
		start = end + 1;
	}
	if (out.empty())
	{
		size_t from = output.size() > 1500 ? output.size() - 1500 : 0;
		out = output.substr(from);
	}
	return out;
}

}

Workspace::Workspace()
{
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	static int counter = 0;
	m_dir = std::wstring(temp) + L"LceUiEditorScripts\\" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(++counter);
	std::error_code code;
	fs::remove_all(m_dir, code);
	fs::create_directories(m_dir, code);
}

Workspace::~Workspace()
{
	std::error_code code;
	fs::remove_all(m_dir, code);
}

std::wstring findDecompiler(const std::wstring &configured)
{
	std::error_code code;
	if (!configured.empty() && fs::is_regular_file(configured, code))
		return configured;
	std::vector<std::wstring> roots;
	wchar_t buffer[MAX_PATH];
	for (const wchar_t *variable : { L"ProgramFiles", L"ProgramFiles(x86)", L"ProgramW6432", L"LOCALAPPDATA" })
		if (GetEnvironmentVariableW(variable, buffer, MAX_PATH))
			roots.push_back(buffer);
	for (const std::wstring &root : roots)
		for (const wchar_t *folder : { L"FFDec", L"JPEXS Free Flash Decompiler", L"Programs\\FFDec" })
		{
			fs::path candidate = fs::path(root) / folder / L"ffdec-cli.exe";
			if (fs::is_regular_file(candidate, code))
				return candidate.wstring();
		}
	return std::wstring();
}

bool exportScripts(const std::wstring &decompiler, const std::vector<uint8_t> &swf, const Workspace &workspace,
	std::vector<Script> &out, std::string &error)
{
	fs::path dir = workspace.dir();
	fs::path input = dir / L"movie.swf";
	if (!writeBytes(input, swf.data(), swf.size()))
	{
		error = "Could not write a temporary copy of the movie.";
		return false;
	}
	std::error_code code;
	fs::remove_all(dir / L"export", code);
	std::string output;
	int result = run(decompiler, { L"-export", L"script", (dir / L"export").wstring(), input.wstring() }, (dir / L"export.log").wstring(), output);
	if (result != 0)
	{
		error = result < 0 ? "JPEXS could not be started (or did not finish)." : "JPEXS could not decompile the movie:\n" + compilerMessages(output);
		return false;
	}
	fs::path root = dir / L"export" / L"scripts";
	out.clear();
	if (!fs::is_directory(root, code))
		return true;
	for (const auto &entry : fs::recursive_directory_iterator(root, code))
	{
		if (!entry.is_regular_file(code) || _wcsicmp(entry.path().extension().c_str(), L".as") != 0)
			continue;
		Script script;
		script.path = fs::relative(entry.path(), root, code).wstring();
		script.className = script.path.substr(0, script.path.size() - 3);
		std::replace(script.className.begin(), script.className.end(), L'\\', L'.');
		std::replace(script.className.begin(), script.className.end(), L'/', L'.');
		readBytes(entry.path(), script.text);
		out.push_back(std::move(script));
	}
	std::sort(out.begin(), out.end(), [](const Script &a, const Script &b) { return a.className < b.className; });
	return true;
}

bool importScripts(const std::wstring &decompiler, const Workspace &workspace, const std::vector<Script> &changed,
	std::vector<uint8_t> &compiled, std::string &error, int &errorScript, int &errorLine)
{
	errorScript = -1;
	errorLine = -1;
	fs::path dir = workspace.dir();
	std::error_code code;
	fs::path imports = dir / L"import";
	fs::remove_all(imports, code);
	for (const Script &script : changed)
		if (!writeBytes(imports / script.path, script.text.data(), script.text.size()))
		{
			error = "Could not write a temporary script file.";
			return false;
		}
	fs::path output = dir / L"compiled.swf";
	fs::remove(output, code);
	std::string log;
	int result = run(decompiler, { L"-importScript", (dir / L"movie.swf").wstring(), output.wstring(), imports.wstring() }, (dir / L"import.log").wstring(), log);
	std::string bytes;
	if (result != 0 || !readBytes(output, bytes) || bytes.empty())
	{
		error = result < 0 ? "JPEXS could not be started (or did not finish)." : compilerMessages(log);
		size_t at = error.find("on line ");
		if (at != std::string::npos)
			errorLine = atoi(error.c_str() + at + 8);
		std::wstring wide(error.begin(), error.end());
		for (size_t i = 0; i < changed.size(); ++i)
		{
			std::wstring needle = changed[i].path;
			std::wstring haystack = wide;
			std::transform(needle.begin(), needle.end(), needle.begin(), ::towlower);
			std::transform(haystack.begin(), haystack.end(), haystack.begin(), ::towlower);
			if (haystack.find(needle) != std::wstring::npos)
				errorScript = (int)i;
		}
		if (error.empty())
			error = "The scripts did not compile.";
		return false;
	}
	compiled.assign(bytes.begin(), bytes.end());
	error.clear();
	return true;
}

}
