#pragma once
#include <objbase.h>
enum KNOWNFOLDERID { FOLDERID_RoamingAppData };
HRESULT SHGetKnownFolderPath(KNOWNFOLDERID folder, DWORD flags, HANDLE token, PWSTR *path);
