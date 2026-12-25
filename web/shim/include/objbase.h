#pragma once
#include <windows.h>
enum { COINIT_APARTMENTTHREADED = 2, CLSCTX_INPROC_SERVER = 1 };
HRESULT CoInitializeEx(void *reserved, DWORD flags);
void CoUninitialize();
void CoTaskMemFree(void *memory);
struct IUnknown { virtual ULONG AddRef() = 0; virtual ULONG Release() = 0; virtual ~IUnknown() {} };
struct IStream : IUnknown { virtual const BYTE *data() const = 0; virtual UINT size() const = 0; };
