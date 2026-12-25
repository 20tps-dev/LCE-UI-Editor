#pragma once
#include <windows.h>
UINT DragQueryFileW(HDROP drop, UINT index, LPWSTR buffer, UINT count);
void DragFinish(HDROP drop);
LPWSTR *CommandLineToArgvW(LPCWSTR command, int *count);
enum SHSTOCKICONID { SIID_DOCNOASSOC = 0, SIID_FOLDEROPEN = 4, SIID_ZIPFILE = 105, SIID_HELP = 23, SIID_INFO = 79 };
enum { SHGSI_ICON = 0x100, SHGSI_SMALLICON = 1 };
struct SHSTOCKICONINFO { DWORD cbSize; HICON hIcon; int iSysImageIndex, iIcon; WCHAR szPath[MAX_PATH]; };
HRESULT SHGetStockIconInfo(SHSTOCKICONID id, UINT flags, SHSTOCKICONINFO *info);
