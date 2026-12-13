#pragma once

#include <windows.h>

#include <string>

namespace tooltip
{

void hover(HWND owner, const std::wstring &text);
void hide();

}
