#include "SetupResource.h"

#include <windows.h>
#include <commctrl.h>
#include <gdiplus.h>
#include <knownfolders.h>
#include <objbase.h>
#include <prsht.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>

#include <memory>
#include <string>
#include <vector>

namespace
{

const wchar_t *kTitle = L"LCE UI Editor Setup";
const wchar_t *kProgId = L"LceUiEditor.Document";
const wchar_t *kSwfProgId = L"LceUiEditor.Swf";
const wchar_t *kUninstallKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\LceUiEditor";
const wchar_t *kExeName = L"LCEUIEditor.exe";
const wchar_t *kUninstallerName = L"uninstall.exe";
const wchar_t *kShortcutName = L"LCE UI Editor.lnk";

struct State
{
	std::wstring folder;
	bool startMenu = true;
	bool desktop = false;
	bool associate = true;
	bool installed = false;
	HFONT titleFont = nullptr;
};

State g_state;

std::wstring knownFolder(REFKNOWNFOLDERID id)
{
	PWSTR path = nullptr;
	std::wstring out;
	if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &path)))
		out = path;
	CoTaskMemFree(path);
	return out;
}

std::wstring join(const std::wstring &folder, const std::wstring &name)
{
	if (folder.empty() || folder.back() == L'\\' || folder.back() == L'/')
		return folder + name;
	return folder + L"\\" + name;
}

std::wstring modulePath()
{
	wchar_t path[MAX_PATH * 4];
	DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH * 4);
	return std::wstring(path, length);
}

std::wstring windowText(HWND hwnd)
{
	int length = GetWindowTextLengthW(hwnd);
	std::wstring out(length, L'\0');
	if (length > 0)
		GetWindowTextW(hwnd, &out[0], length + 1);
	return out;
}

bool resource(int id, const void *&data, DWORD &size)
{
	HRSRC info = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
	HGLOBAL handle = info ? LoadResource(nullptr, info) : nullptr;
	data = handle ? LockResource(handle) : nullptr;
	size = info ? SizeofResource(nullptr, info) : 0;
	return data && size;
}

std::unique_ptr<Gdiplus::Bitmap> logo()
{
	const void *data = nullptr;
	DWORD size = 0;
	if (!resource(IDR_SETUP_LOGO, data, size))
		return nullptr;
	IStream *stream = SHCreateMemStream(static_cast<const BYTE *>(data), size);
	if (!stream)
		return nullptr;
	std::unique_ptr<Gdiplus::Bitmap> bitmap(Gdiplus::Bitmap::FromStream(stream));
	stream->Release();
	if (bitmap && bitmap->GetLastStatus() != Gdiplus::Ok)
		bitmap.reset();
	return bitmap;
}

HBITMAP watermark()
{
	const int width = 164;
	const int height = 314;
	Gdiplus::Bitmap canvas(width, height, PixelFormat32bppRGB);
	Gdiplus::Graphics graphics(&canvas);
	graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
	graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
	graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
	Gdiplus::LinearGradientBrush back(Gdiplus::Point(0, 0), Gdiplus::Point(0, height), Gdiplus::Color(255, 46, 48, 54), Gdiplus::Color(255, 18, 19, 22));
	graphics.FillRectangle(&back, 0, 0, width, height);
	Gdiplus::SolidBrush accent(Gdiplus::Color(255, 58, 120, 200));
	graphics.FillRectangle(&accent, width - 3, 0, 3, height);
	std::unique_ptr<Gdiplus::Bitmap> picture = logo();
	if (picture)
		graphics.DrawImage(picture.get(), (width - 112) / 2, 44, 112, 112);
	Gdiplus::FontFamily family(L"Segoe UI");
	Gdiplus::Font title(&family, 18.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
	Gdiplus::Font subtitle(&family, 11.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
	Gdiplus::StringFormat center;
	center.SetAlignment(Gdiplus::StringAlignmentCenter);
	Gdiplus::SolidBrush white(Gdiplus::Color(255, 240, 242, 246));
	Gdiplus::SolidBrush blue(Gdiplus::Color(255, 140, 180, 230));
	graphics.DrawString(L"LCE UI Editor", -1, &title, Gdiplus::RectF(0.0f, 170.0f, (float)width, 28.0f), &center, &white);
	graphics.DrawString(L"Version 1.1", -1, &subtitle, Gdiplus::RectF(0.0f, 198.0f, (float)width, 18.0f), &center, &blue);
	HBITMAP out = nullptr;
	canvas.GetHBITMAP(Gdiplus::Color(255, 0, 0, 0), &out);
	return out;
}

HBITMAP header()
{
	const int size = 49;
	Gdiplus::Bitmap canvas(size, size, PixelFormat32bppRGB);
	Gdiplus::Graphics graphics(&canvas);
	graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
	graphics.Clear(Gdiplus::Color(255, 255, 255, 255));
	std::unique_ptr<Gdiplus::Bitmap> picture = logo();
	if (picture)
		graphics.DrawImage(picture.get(), 2, 2, size - 4, size - 4);
	HBITMAP out = nullptr;
	canvas.GetHBITMAP(Gdiplus::Color(255, 255, 255, 255), &out);
	return out;
}

bool setValue(HKEY root, const std::wstring &key, const wchar_t *name, const std::wstring &value)
{
	HKEY handle = nullptr;
	if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &handle, nullptr) != ERROR_SUCCESS)
		return false;
	LONG result = RegSetValueExW(handle, name, 0, REG_SZ, reinterpret_cast<const BYTE *>(value.c_str()), (DWORD)((value.size() + 1) * sizeof(wchar_t)));
	RegCloseKey(handle);
	return result == ERROR_SUCCESS;
}

bool setNumber(HKEY root, const std::wstring &key, const wchar_t *name, DWORD value)
{
	HKEY handle = nullptr;
	if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &handle, nullptr) != ERROR_SUCCESS)
		return false;
	LONG result = RegSetValueExW(handle, name, 0, REG_DWORD, reinterpret_cast<const BYTE *>(&value), sizeof(value));
	RegCloseKey(handle);
	return result == ERROR_SUCCESS;
}

std::wstring getValue(HKEY root, const std::wstring &key, const wchar_t *name)
{
	wchar_t buffer[MAX_PATH * 4];
	DWORD size = sizeof(buffer);
	if (RegGetValueW(root, key.c_str(), name, RRF_RT_REG_SZ, nullptr, buffer, &size) != ERROR_SUCCESS)
		return std::wstring();
	return buffer;
}

bool shortcut(const std::wstring &link, const std::wstring &target, const std::wstring &folder)
{
	IShellLinkW *shell = nullptr;
	if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell))))
		return false;
	shell->SetPath(target.c_str());
	shell->SetWorkingDirectory(folder.c_str());
	shell->SetIconLocation(target.c_str(), 0);
	shell->SetDescription(L"FUI and SWF editor for Legacy Console Edition");
	IPersistFile *file = nullptr;
	bool ok = SUCCEEDED(shell->QueryInterface(IID_PPV_ARGS(&file))) && SUCCEEDED(file->Save(link.c_str(), TRUE));
	if (file)
		file->Release();
	shell->Release();
	return ok;
}

bool writeFile(const std::wstring &path, const void *data, DWORD size)
{
	HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE)
		return false;
	DWORD written = 0;
	bool ok = WriteFile(file, data, size, &written, nullptr) && written == size;
	CloseHandle(file);
	return ok;
}

bool retry(HWND owner, const std::wstring &text)
{
	return MessageBoxW(owner, text.c_str(), kTitle, MB_RETRYCANCEL | MB_ICONERROR) == IDRETRY;
}

void log(HWND page, const std::wstring &text, int progress)
{
	SetDlgItemTextW(page, IDC_STATUS, text.c_str());
	HWND list = GetDlgItem(page, IDC_LOG);
	int index = (int)SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)text.c_str());
	SendMessageW(list, LB_SETTOPINDEX, index, 0);
	SendDlgItemMessageW(page, IDC_PROGRESS, PBM_SETPOS, progress, 0);
	UpdateWindow(page);
	MSG msg;
	while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
	{
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}
}

bool install(HWND page)
{
	HWND owner = GetParent(page);
	const std::wstring &folder = g_state.folder;
	std::wstring exe = join(folder, kExeName);
	std::wstring uninstaller = join(folder, kUninstallerName);

	log(page, L"Creating folder " + folder, 5);
	int created = SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
	if (created != ERROR_SUCCESS && created != ERROR_ALREADY_EXISTS && created != ERROR_FILE_EXISTS)
	{
		MessageBoxW(owner, (L"Setup could not create the folder:\n" + folder).c_str(), kTitle, MB_OK | MB_ICONERROR);
		return false;
	}

	const void *data = nullptr;
	DWORD size = 0;
	if (!resource(IDR_PAYLOAD, data, size))
	{
		MessageBoxW(owner, L"The setup package is damaged.", kTitle, MB_OK | MB_ICONERROR);
		return false;
	}
	log(page, L"Extracting " + exe, 20);
	while (!writeFile(exe, data, size))
	{
		if (!retry(owner, L"Setup could not write:\n" + exe + L"\n\nClose LCE UI Editor if it is running, then click Retry."))
			return false;
	}

	log(page, L"Installing uninstaller " + uninstaller, 45);
	std::wstring self = modulePath();
	if (lstrcmpiW(self.c_str(), uninstaller.c_str()) != 0)
		CopyFileW(self.c_str(), uninstaller.c_str(), FALSE);

	if (g_state.startMenu)
	{
		std::wstring link = join(knownFolder(FOLDERID_Programs), kShortcutName);
		log(page, L"Creating shortcut " + link, 55);
		shortcut(link, exe, folder);
	}
	if (g_state.desktop)
	{
		std::wstring link = join(knownFolder(FOLDERID_Desktop), kShortcutName);
		log(page, L"Creating shortcut " + link, 62);
		shortcut(link, exe, folder);
	}

	if (g_state.associate)
	{
		log(page, L"Registering .fui and .swf file types", 72);
		std::wstring classes = L"Software\\Classes\\";
		setValue(HKEY_CURRENT_USER, classes + L".fui", nullptr, kProgId);
		setValue(HKEY_CURRENT_USER, classes + L".fui\\OpenWithProgids", kProgId, L"");
		setValue(HKEY_CURRENT_USER, classes + kProgId, nullptr, L"FUI Document");
		setValue(HKEY_CURRENT_USER, classes + kProgId + L"\\DefaultIcon", nullptr, L"\"" + exe + L"\",-102");
		setValue(HKEY_CURRENT_USER, classes + kProgId + L"\\shell\\open\\command", nullptr, L"\"" + exe + L"\" \"%1\"");
		setValue(HKEY_CURRENT_USER, classes + L"Applications\\LCEUIEditor.exe\\shell\\open\\command", nullptr, L"\"" + exe + L"\" \"%1\"");
		setValue(HKEY_CURRENT_USER, classes + L"Applications\\LCEUIEditor.exe\\SupportedTypes", L".fui", L"");
		setValue(HKEY_CURRENT_USER, classes + L"Applications\\LCEUIEditor.exe\\SupportedTypes", L".swf", L"");
		setValue(HKEY_CURRENT_USER, classes + L".swf", nullptr, kSwfProgId);
		setValue(HKEY_CURRENT_USER, classes + L".swf\\OpenWithProgids", kSwfProgId, L"");
		setValue(HKEY_CURRENT_USER, classes + kSwfProgId, nullptr, L"SWF Movie");
		setValue(HKEY_CURRENT_USER, classes + kSwfProgId + L"\\DefaultIcon", nullptr, L"\"" + exe + L"\",-103");
		setValue(HKEY_CURRENT_USER, classes + kSwfProgId + L"\\shell\\open\\command", nullptr, L"\"" + exe + L"\" \"%1\"");
		SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
	}

	log(page, L"Registering uninstall information", 88);
	std::wstring key = kUninstallKey;
	setValue(HKEY_CURRENT_USER, key, L"DisplayName", L"LCE UI Editor");
	setValue(HKEY_CURRENT_USER, key, L"DisplayVersion", L"1.1");
	setValue(HKEY_CURRENT_USER, key, L"DisplayIcon", L"\"" + exe + L"\",0");
	setValue(HKEY_CURRENT_USER, key, L"InstallLocation", folder);
	setValue(HKEY_CURRENT_USER, key, L"UninstallString", L"\"" + uninstaller + L"\" /uninstall");
	setNumber(HKEY_CURRENT_USER, key, L"NoModify", 1);
	setNumber(HKEY_CURRENT_USER, key, L"NoRepair", 1);
	setNumber(HKEY_CURRENT_USER, key, L"EstimatedSize", size / 1024 * 2);

	log(page, L"Installation complete.", 100);
	return true;
}

void titleFont(HWND page)
{
	if (!g_state.titleFont)
	{
		HDC dc = GetDC(page);
		int height = -MulDiv(12, GetDeviceCaps(dc, LOGPIXELSY), 72);
		ReleaseDC(page, dc);
		g_state.titleFont = CreateFontW(height, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
			CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
	}
	SendDlgItemMessageW(page, IDC_TITLE, WM_SETFONT, (WPARAM)g_state.titleFont, TRUE);
}

void showSpace(HWND page)
{
	const void *data = nullptr;
	DWORD size = 0;
	resource(IDR_PAYLOAD, data, size);
	wchar_t required[32];
	StrFormatByteSizeW((LONGLONG)size * 2, required, 32);
	std::wstring text = L"Space required: " + std::wstring(required);
	std::wstring folder = windowText(GetDlgItem(page, IDC_PATH));
	ULARGE_INTEGER available = {};
	wchar_t root[MAX_PATH] = {};
	lstrcpynW(root, folder.c_str(), MAX_PATH);
	PathStripToRootW(root);
	if (root[0] && GetDiskFreeSpaceExW(root, &available, nullptr, nullptr))
	{
		wchar_t free[32];
		StrFormatByteSizeW((LONGLONG)available.QuadPart, free, 32);
		text += L"        Space available: " + std::wstring(free);
	}
	SetDlgItemTextW(page, IDC_SPACE, text.c_str());
}

std::wstring browse(HWND owner, const std::wstring &initial)
{
	IFileOpenDialog *dialog = nullptr;
	if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
		return std::wstring();
	DWORD options = 0;
	dialog->GetOptions(&options);
	dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
	dialog->SetTitle(L"Select the folder to install LCE UI Editor into");
	IShellItem *folder = nullptr;
	std::wstring parent = initial;
	PathRemoveFileSpecW(&parent[0]);
	parent.resize(wcslen(parent.c_str()));
	if (SUCCEEDED(SHCreateItemFromParsingName(parent.c_str(), nullptr, IID_PPV_ARGS(&folder))))
	{
		dialog->SetFolder(folder);
		folder->Release();
	}
	std::wstring out;
	if (SUCCEEDED(dialog->Show(owner)))
	{
		IShellItem *item = nullptr;
		if (SUCCEEDED(dialog->GetResult(&item)))
		{
			PWSTR path = nullptr;
			if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
				out = path;
			CoTaskMemFree(path);
			item->Release();
		}
	}
	dialog->Release();
	if (!out.empty() && lstrcmpiW(PathFindFileNameW(out.c_str()), L"LCE UI Editor") != 0)
		out = join(out, L"LCE UI Editor");
	return out;
}

INT_PTR CALLBACK welcomeProc(HWND hwnd, UINT message, WPARAM, LPARAM lParam)
{
	if (message == WM_INITDIALOG)
	{
		titleFont(hwnd);
		return TRUE;
	}
	if (message == WM_NOTIFY && reinterpret_cast<NMHDR *>(lParam)->code == PSN_SETACTIVE)
	{
		PropSheet_SetWizButtons(GetParent(hwnd), PSWIZB_NEXT);
		return TRUE;
	}
	return FALSE;
}

INT_PTR CALLBACK destinationProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_INITDIALOG:
		SetDlgItemTextW(hwnd, IDC_PATH, g_state.folder.c_str());
		SHAutoComplete(GetDlgItem(hwnd, IDC_PATH), SHACF_FILESYS_DIRS);
		showSpace(hwnd);
		return TRUE;
	case WM_COMMAND:
		if (LOWORD(wParam) == IDC_BROWSE)
		{
			std::wstring picked = browse(GetParent(hwnd), windowText(GetDlgItem(hwnd, IDC_PATH)));
			if (!picked.empty())
				SetDlgItemTextW(hwnd, IDC_PATH, picked.c_str());
			return TRUE;
		}
		if (LOWORD(wParam) == IDC_PATH && HIWORD(wParam) == EN_CHANGE)
		{
			showSpace(hwnd);
			bool valid = !windowText(GetDlgItem(hwnd, IDC_PATH)).empty();
			PropSheet_SetWizButtons(GetParent(hwnd), PSWIZB_BACK | (valid ? PSWIZB_NEXT : 0));
			return TRUE;
		}
		break;
	case WM_NOTIFY:
	{
		NMHDR *header = reinterpret_cast<NMHDR *>(lParam);
		if (header->code == PSN_SETACTIVE)
		{
			PropSheet_SetWizButtons(GetParent(hwnd), PSWIZB_BACK | PSWIZB_NEXT);
			return TRUE;
		}
		if (header->code == PSN_WIZNEXT)
		{
			std::wstring folder = windowText(GetDlgItem(hwnd, IDC_PATH));
			while (!folder.empty() && (folder.back() == L'\\' || folder.back() == L'/' || folder.back() == L' '))
				folder.pop_back();
			if (folder.empty() || PathIsRelativeW(folder.c_str()))
			{
				MessageBoxW(GetParent(hwnd), L"Please enter a full path for the destination folder.", kTitle, MB_OK | MB_ICONWARNING);
				SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, -1);
				return TRUE;
			}
			g_state.folder = folder;
		}
		break;
	}
	default:
		break;
	}
	return FALSE;
}

INT_PTR CALLBACK optionsProc(HWND hwnd, UINT message, WPARAM, LPARAM lParam)
{
	if (message == WM_INITDIALOG)
	{
		CheckDlgButton(hwnd, IDC_STARTMENU, g_state.startMenu ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(hwnd, IDC_DESKTOP, g_state.desktop ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(hwnd, IDC_ASSOCIATE, g_state.associate ? BST_CHECKED : BST_UNCHECKED);
		return TRUE;
	}
	if (message == WM_NOTIFY)
	{
		NMHDR *header = reinterpret_cast<NMHDR *>(lParam);
		if (header->code == PSN_SETACTIVE)
		{
			PropSheet_SetWizButtons(GetParent(hwnd), PSWIZB_BACK | PSWIZB_NEXT);
			return TRUE;
		}
		if (header->code == PSN_WIZNEXT)
		{
			g_state.startMenu = IsDlgButtonChecked(hwnd, IDC_STARTMENU) == BST_CHECKED;
			g_state.desktop = IsDlgButtonChecked(hwnd, IDC_DESKTOP) == BST_CHECKED;
			g_state.associate = IsDlgButtonChecked(hwnd, IDC_ASSOCIATE) == BST_CHECKED;
		}
	}
	return FALSE;
}

INT_PTR CALLBACK installingProc(HWND hwnd, UINT message, WPARAM, LPARAM lParam)
{
	switch (message)
	{
	case WM_INITDIALOG:
		SendDlgItemMessageW(hwnd, IDC_PROGRESS, PBM_SETRANGE32, 0, 100);
		return TRUE;
	case WM_NOTIFY:
		if (reinterpret_cast<NMHDR *>(lParam)->code == PSN_SETACTIVE)
		{
			PropSheet_SetWizButtons(GetParent(hwnd), 0);
			EnableWindow(GetDlgItem(GetParent(hwnd), IDCANCEL), FALSE);
			PostMessageW(hwnd, WM_APP, 0, 0);
			return TRUE;
		}
		break;
	case WM_APP:
		SendDlgItemMessageW(hwnd, IDC_LOG, LB_RESETCONTENT, 0, 0);
		g_state.installed = install(hwnd);
		EnableWindow(GetDlgItem(GetParent(hwnd), IDCANCEL), TRUE);
		PropSheet_SetWizButtons(GetParent(hwnd), PSWIZB_NEXT);
		PropSheet_PressButton(GetParent(hwnd), PSBTN_NEXT);
		return TRUE;
	default:
		break;
	}
	return FALSE;
}

INT_PTR CALLBACK finishProc(HWND hwnd, UINT message, WPARAM, LPARAM lParam)
{
	if (message == WM_INITDIALOG)
	{
		titleFont(hwnd);
		CheckDlgButton(hwnd, IDC_LAUNCH, BST_CHECKED);
		return TRUE;
	}
	if (message == WM_NOTIFY)
	{
		NMHDR *header = reinterpret_cast<NMHDR *>(lParam);
		if (header->code == PSN_SETACTIVE)
		{
			if (!g_state.installed)
			{
				SetDlgItemTextW(hwnd, IDC_TITLE, L"LCE UI Editor Setup Was Interrupted");
				SetDlgItemTextW(hwnd, IDC_FINISHTEXT, L"Setup did not finish installing LCE UI Editor. Nothing further was changed.\n\nClick Finish to exit Setup, then run Setup again to retry.");
				CheckDlgButton(hwnd, IDC_LAUNCH, BST_UNCHECKED);
				ShowWindow(GetDlgItem(hwnd, IDC_LAUNCH), SW_HIDE);
			}
			PropSheet_SetWizButtons(GetParent(hwnd), PSWIZB_FINISH);
			EnableWindow(GetDlgItem(GetParent(hwnd), IDCANCEL), FALSE);
			return TRUE;
		}
		if (header->code == PSN_WIZFINISH && g_state.installed && IsDlgButtonChecked(hwnd, IDC_LAUNCH) == BST_CHECKED)
		{
			std::wstring exe = join(g_state.folder, kExeName);
			ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, g_state.folder.c_str(), SW_SHOWNORMAL);
		}
	}
	return FALSE;
}

PROPSHEETPAGEW page(int id, DLGPROC proc, const wchar_t *title, const wchar_t *subtitle)
{
	PROPSHEETPAGEW out = { sizeof(out) };
	out.hInstance = GetModuleHandleW(nullptr);
	out.pszTemplate = MAKEINTRESOURCEW(id);
	out.pfnDlgProc = proc;
	if (title)
	{
		out.dwFlags = PSP_USEHEADERTITLE | PSP_USEHEADERSUBTITLE;
		out.pszHeaderTitle = title;
		out.pszHeaderSubTitle = subtitle;
	}
	else
	{
		out.dwFlags = PSP_HIDEHEADER;
	}
	return out;
}

int runWizard()
{
	std::wstring existing = getValue(HKEY_CURRENT_USER, kUninstallKey, L"InstallLocation");
	g_state.folder = !existing.empty() ? existing : join(join(knownFolder(FOLDERID_LocalAppData), L"Programs"), L"LCE UI Editor");
	g_state.associate = true;

	PROPSHEETPAGEW pages[] = {
		page(IDD_WELCOME, welcomeProc, nullptr, nullptr),
		page(IDD_DESTINATION, destinationProc, L"Choose Install Location", L"Choose the folder in which to install LCE UI Editor."),
		page(IDD_OPTIONS, optionsProc, L"Select Additional Tasks", L"Which additional tasks should be performed?"),
		page(IDD_INSTALLING, installingProc, L"Installing", L"Please wait while LCE UI Editor is being installed."),
		page(IDD_FINISH, finishProc, nullptr, nullptr),
	};
	HBITMAP mark = watermark();
	HBITMAP banner = header();
	PROPSHEETHEADERW sheet = { sizeof(sheet) };
	sheet.dwFlags = PSH_WIZARD97 | PSH_PROPSHEETPAGE | PSH_WATERMARK | PSH_HEADER | PSH_USEHBMWATERMARK | PSH_USEHBMHEADER | PSH_USEICONID;
	sheet.hInstance = GetModuleHandleW(nullptr);
	sheet.pszIcon = MAKEINTRESOURCEW(IDI_SETUP);
	sheet.pszCaption = kTitle;
	sheet.nPages = ARRAYSIZE(pages);
	sheet.ppsp = pages;
	sheet.hbmWatermark = mark;
	sheet.hbmHeader = banner;
	PropertySheetW(&sheet);
	DeleteObject(mark);
	DeleteObject(banner);
	if (g_state.titleFont)
		DeleteObject(g_state.titleFont);
	return g_state.installed ? 0 : 1;
}

void removeFile(const std::wstring &path)
{
	for (int attempt = 0; attempt < 40 && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; ++attempt)
	{
		if (DeleteFileW(path.c_str()))
			return;
		Sleep(100);
	}
}

int uninstall(const std::wstring &folder)
{
	if (MessageBoxW(nullptr, L"Are you sure you want to completely remove LCE UI Editor and all of its components?", L"LCE UI Editor Uninstall",
		MB_YESNO | MB_ICONQUESTION) != IDYES)
		return 1;

	removeFile(join(folder, kExeName));
	removeFile(join(folder, kUninstallerName));
	RemoveDirectoryW(folder.c_str());
	DeleteFileW(join(knownFolder(FOLDERID_Programs), kShortcutName).c_str());
	DeleteFileW(join(knownFolder(FOLDERID_Desktop), kShortcutName).c_str());

	std::wstring classes = L"Software\\Classes\\";
	if (getValue(HKEY_CURRENT_USER, classes + L".fui", nullptr) == kProgId)
		RegDeleteKeyValueW(HKEY_CURRENT_USER, (classes + L".fui").c_str(), nullptr);
	RegDeleteKeyValueW(HKEY_CURRENT_USER, (classes + L".fui\\OpenWithProgids").c_str(), kProgId);
	RegDeleteTreeW(HKEY_CURRENT_USER, (classes + kProgId).c_str());
	if (getValue(HKEY_CURRENT_USER, classes + L".swf", nullptr) == kSwfProgId)
		RegDeleteKeyValueW(HKEY_CURRENT_USER, (classes + L".swf").c_str(), nullptr);
	RegDeleteKeyValueW(HKEY_CURRENT_USER, (classes + L".swf\\OpenWithProgids").c_str(), kSwfProgId);
	RegDeleteTreeW(HKEY_CURRENT_USER, (classes + kSwfProgId).c_str());
	RegDeleteTreeW(HKEY_CURRENT_USER, (classes + L"Applications\\LCEUIEditor.exe").c_str());
	RegDeleteTreeW(HKEY_CURRENT_USER, kUninstallKey);
	SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);

	MessageBoxW(nullptr, L"LCE UI Editor was successfully removed from your computer.", L"LCE UI Editor Uninstall", MB_OK | MB_ICONINFORMATION);

	std::wstring self = modulePath();
	std::wstring command = L"cmd.exe /c ping -n 3 127.0.0.1 >nul & del /f /q \"" + self + L"\"";
	STARTUPINFOW startup = { sizeof(startup) };
	startup.dwFlags = STARTF_USESHOWWINDOW;
	startup.wShowWindow = SW_HIDE;
	PROCESS_INFORMATION process = {};
	if (CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process))
	{
		CloseHandle(process.hThread);
		CloseHandle(process.hProcess);
	}
	return 0;
}

int beginUninstall()
{
	std::wstring self = modulePath();
	std::wstring folder = self;
	PathRemoveFileSpecW(&folder[0]);
	folder.resize(wcslen(folder.c_str()));
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	std::wstring copy = join(temp, L"LCEUIEditorUninstall.exe");
	if (!CopyFileW(self.c_str(), copy.c_str(), FALSE))
		return uninstall(folder);
	std::wstring command = L"\"" + copy + L"\" /uninstall-from \"" + folder + L"\"";
	STARTUPINFOW startup = { sizeof(startup) };
	PROCESS_INFORMATION process = {};
	if (!CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
		return uninstall(folder);
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	return 0;
}

}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	INITCOMMONCONTROLSEX controls = { sizeof(controls), ICC_WIN95_CLASSES | ICC_PROGRESS_CLASS };
	InitCommonControlsEx(&controls);
	Gdiplus::GdiplusStartupInput startup;
	ULONG_PTR token = 0;
	Gdiplus::GdiplusStartup(&token, &startup, nullptr);

	int count = 0;
	wchar_t **arguments = CommandLineToArgvW(GetCommandLineW(), &count);
	int result;
	if (arguments && count >= 3 && lstrcmpiW(arguments[1], L"/uninstall-from") == 0)
		result = uninstall(arguments[2]);
	else if (arguments && count >= 2 && lstrcmpiW(arguments[1], L"/uninstall") == 0)
		result = beginUninstall();
	else
		result = runWizard();
	LocalFree(arguments);

	Gdiplus::GdiplusShutdown(token);
	CoUninitialize();
	return result;
}
