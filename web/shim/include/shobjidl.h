#pragma once
#include <objbase.h>
enum { FOS_PICKFOLDERS = 0x20, FOS_FORCEFILESYSTEM = 0x40 };
enum SIGDN { SIGDN_FILESYSPATH };
enum CLSID { CLSID_FileOpenDialog };
struct IShellItem : IUnknown { virtual HRESULT GetDisplayName(SIGDN kind, PWSTR *name) = 0; };
struct IFileOpenDialog : IUnknown
{
	virtual HRESULT GetOptions(DWORD *options) = 0;
	virtual HRESULT SetOptions(DWORD options) = 0;
	virtual HRESULT SetTitle(LPCWSTR title) = 0;
	virtual HRESULT Show(HWND owner) = 0;
	virtual HRESULT GetResult(IShellItem **item) = 0;
};
HRESULT CoCreateInstance(CLSID id, void *outer, DWORD context, IFileOpenDialog **out);
#define IID_PPV_ARGS(out) (out)
