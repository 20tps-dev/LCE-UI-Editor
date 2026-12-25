#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace startpage
{

enum class Choice
{
	None,
	New,
	NewSwf,
	Open,
	OpenArchive,
	Recent,
	Shortcuts,
	About,
};

Choice show(HWND owner, const std::vector<std::wstring> &recent, bool &dontShow, std::wstring &path);

}
