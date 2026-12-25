#include "app/Editor.h"
#include "ui/Splash.h"
#include "ui/Theme.h"

#include <windows.h>
#include <gdiplus.h>
#include <objbase.h>
#include <shellapi.h>

#include <string>
#include <vector>

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show)
{
	int count = 0;
	wchar_t **arguments = CommandLineToArgvW(GetCommandLineW(), &count);
	std::vector<std::wstring> files;
	for (int i = 1; arguments && i < count; ++i)
	{
		wchar_t full[MAX_PATH * 4];
		DWORD length = GetFullPathNameW(arguments[i], MAX_PATH * 4, full, nullptr);
		files.push_back(length > 0 && length < MAX_PATH * 4 ? std::wstring(full, length) : std::wstring(arguments[i]));
	}
	LocalFree(arguments);

	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	Gdiplus::GdiplusStartupInput startup;
	ULONG_PTR token = 0;
	Gdiplus::GdiplusStartup(&token, &startup, nullptr);
	theme::initialize();
#ifndef __EMSCRIPTEN__
	splash::show();
#endif

	int result = 1;
	{
		Editor editor;
		if (editor.create(instance, show, files))
			result = editor.run();
	}

	splash::close();
	theme::shutdown();
	Gdiplus::GdiplusShutdown(token);
	CoUninitialize();
	return result;
}
