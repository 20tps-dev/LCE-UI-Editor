#pragma once
#include <windows.h>
enum { OFN_OVERWRITEPROMPT = 2, OFN_HIDEREADONLY = 4, OFN_PATHMUSTEXIST = 0x800, OFN_FILEMUSTEXIST = 0x1000, OFN_EXPLORER = 0x80000 };
struct OPENFILENAMEW { DWORD lStructSize; HWND hwndOwner; LPCWSTR lpstrFilter; DWORD nFilterIndex; LPWSTR lpstrFile; DWORD nMaxFile; LPCWSTR lpstrInitialDir, lpstrTitle; DWORD Flags; LPCWSTR lpstrDefExt; };
BOOL GetOpenFileNameW(OPENFILENAMEW *ofn);
BOOL GetSaveFileNameW(OPENFILENAMEW *ofn);
