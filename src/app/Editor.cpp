#include "Editor.h"

#include "Commands.h"
#include "Edits.h"
#include "Scripts.h"
#include "Util.h"
#include "../fui/Image.h"
#include "../fui/Swf.h"
#include "../fui/TimelineEdit.h"
#include "../panels/Panels.h"
#include "../panels/StagePanel.h"
#include "../ui/Dialogs.h"
#include "../ui/Splash.h"
#include "../ui/StartPage.h"
#include "../ui/Theme.h"
#include "../../res/resource.h"

#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwctype>

namespace
{

const wchar_t *kWindowClass = L"LceUiEditorMain";
const wchar_t *kAppTitle = L"LCE UI Editor";
const UINT_PTR kPlaybackTimer = 1;
const int kMaxRecent = 10;
const int kMaxLibraryDirectories = 20;
const size_t kMaxLogLines = 4000;
const int kFill = 10000;
const float kPi = 3.14159265358979f;

const wchar_t *kOpenFilter = L"UI documents (*.fui;*.swf;*.arc)\0*.fui;*.swf;*.arc\0FUI files (*.fui)\0*.fui\0SWF movies (*.swf)\0*.swf\0Archives (*.arc)\0*.arc\0All files (*.*)\0*.*\0";
const wchar_t *kSaveFilter = L"FUI files (*.fui)\0*.fui\0SWF movies (*.swf)\0*.swf\0All files (*.*)\0*.*\0";
const wchar_t *kSaveSwfFilter = L"SWF movies (*.swf)\0*.swf\0FUI files (*.fui)\0*.fui\0All files (*.*)\0*.*\0";
const wchar_t *kArchiveFilter = L"Archives (*.arc)\0*.arc\0All files (*.*)\0*.*\0";
const wchar_t *kImageFilter = L"Images (*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.gif)\0*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.gif\0All files (*.*)\0*.*\0";
const wchar_t *kPngFilter = L"PNG image (*.png)\0*.png\0";
const wchar_t *kJpegFilter = L"JPEG image (*.jpg)\0*.jpg\0";

const wchar_t *kPresets[] = { L"DKS", L"Animator", L"Classic", L"Debug", L"Designer", L"Developer", L"Essentials", L"Small Screen" };

struct PanelEntry
{
	const wchar_t *id;
	const wchar_t *title;
};

const PanelEntry kPanelMenu[] = {
	{ L"actions", L"Actions" },
	{ L"align", L"Align" },
	{ L"color", L"Color" },
	{ L"info", L"Info" },
	{ L"library", L"Library" },
	{ L"output", L"Output" },
	{ L"project", L"Project" },
	{ L"properties", L"Properties" },
	{ L"swatches", L"Swatches" },
	{ L"timeline", L"Timeline" },
	{ L"tools", L"Tools" },
	{ L"transform", L"Transform" },
};

Editor *g_editor = nullptr;

std::wstring lower(std::wstring text)
{
	for (wchar_t &c : text)
		c = (wchar_t)towlower(c);
	return text;
}

bool sameText(const std::wstring &a, const std::wstring &b)
{
	return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

std::wstring number(double value)
{
	wchar_t buffer[64];
	swprintf(buffer, 64, L"%g", value);
	return buffer;
}

std::wstring sanitize(const std::string &name)
{
	std::wstring out = widen(name);
	for (wchar_t &c : out)
	{
		if (c < 32 || wcschr(L"<>:\"/\\|?*", c))
			c = L'_';
	}
	return out;
}

int findEntry(const fui::Archive &archive, const std::string &name)
{
	int index = archive.find(name);
	if (index >= 0)
		return index;
	for (int i = 0; i < (int)archive.entries.size(); ++i)
	{
		const std::string &entry = archive.entries[i].name;
		size_t slash = entry.find_last_of("\\/");
		std::string base = slash == std::string::npos ? entry : entry.substr(slash + 1);
		if (_stricmp(base.c_str(), name.c_str()) == 0)
			return i;
	}
	return -1;
}

std::vector<std::string> libraryNames(const std::string &name)
{
	size_t dot = name.find_last_of('.');
	std::string base = dot == std::string::npos ? name : name.substr(0, dot);
	std::string extension = dot == std::string::npos ? std::string() : name.substr(dot);
	std::vector<std::string> extensions = { extension };
	if (_stricmp(extension.c_str(), ".swf") == 0)
		extensions.push_back(".fui");
	else if (_stricmp(extension.c_str(), ".fui") == 0)
		extensions.push_back(".swf");
	std::vector<std::string> bases = { base };
	if (_stricmp(base.c_str(), "platformskinHD") == 0)
		bases.insert(bases.end(), { "skinHDWin", "skinHDDurango", "skinHDOrbis", "skinHDNX" });
	else if (_stricmp(base.c_str(), "platformskin") == 0)
		bases.insert(bases.end(), { "skinWin", "skinPS3", "skinVita", "skinWiiU", "skinNX" });
	std::vector<std::string> names;
	for (const std::string &e : extensions)
		for (const std::string &b : bases)
			names.push_back(b + e);
	return names;
}

bool passToAccelerator(const MSG &msg)
{
	if (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN)
		return true;
	HWND focus = GetFocus();
	wchar_t className[16] = {};
	if (!focus || !GetClassNameW(focus, className, 16) || _wcsicmp(className, L"Edit") != 0)
		return true;
	if (!(GetKeyState(VK_CONTROL) & 0x8000))
		return msg.wParam >= VK_F1 && msg.wParam <= VK_F24;
	switch (msg.wParam)
	{
	case 'A':
	case 'C':
	case 'V':
	case 'X':
	case 'Y':
	case 'Z':
	case VK_LEFT:
	case VK_RIGHT:
	case VK_UP:
	case VK_DOWN:
	case VK_HOME:
	case VK_END:
	case VK_BACK:
	case VK_DELETE:
		return false;
	}
	return true;
}

std::wstring keyName(WORD key)
{
	if (key >= VK_F1 && key <= VK_F24)
		return L"F" + std::to_wstring(key - VK_F1 + 1);
	if ((key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z'))
		return std::wstring(1, (wchar_t)key);
	switch (key)
	{
	case VK_RETURN: return L"Enter";
	case VK_DELETE: return L"Del";
	case VK_BACK: return L"Backspace";
	case VK_TAB: return L"Tab";
	case VK_UP: return L"Up";
	case VK_DOWN: return L"Down";
	case VK_LEFT: return L"Left";
	case VK_RIGHT: return L"Right";
	case VK_OEM_PLUS: return L"=";
	case VK_OEM_MINUS: return L"-";
	case VK_OEM_COMMA: return L",";
	case VK_OEM_PERIOD: return L".";
	case VK_OEM_7: return L"'";
	}
	return L"?";
}

HMENU popup(HMENU parent, const wchar_t *text)
{
	HMENU menu = CreatePopupMenu();
	AppendMenuW(parent, MF_POPUP, (UINT_PTR)menu, text);
	return menu;
}

void separator(HMENU menu)
{
	AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
}

void clearMenu(HMENU menu, int from)
{
	while (GetMenuItemCount(menu) > from)
		DeleteMenu(menu, from, MF_BYPOSITION);
}

std::string group(std::initializer_list<const char *> ids)
{
	std::string out = "G 0 0 " + std::to_string(ids.size());
	for (const char *id : ids)
	{
		out += ' ';
		out += id;
	}
	return out;
}

std::string split(bool vertical, std::initializer_list<std::pair<int, std::string>> children)
{
	std::string out = std::string("S ") + (vertical ? "1 " : "0 ") + std::to_string(children.size());
	for (const auto &child : children)
		out += ' ' + std::to_string(child.first >= kFill ? kFill : theme::scale(child.first)) + ' ' + child.second;
	return out;
}

std::wstring appDirectory()
{
	PWSTR known = nullptr;
	std::wstring out;
	if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &known)))
		out = known;
	CoTaskMemFree(known);
	out += L"\\LCE UI Editor";
	CreateDirectoryW(out.c_str(), nullptr);
	return out;
}

int selectedTimeline(const Document &doc)
{
	if (doc.selectionKind == SelectionKind::Instances && doc.selection.size() == 1)
	{
		fui::Instance *child = doc.childAtDepth(doc.selection[0]);
		if (child && child->isTimeline() && child->object.file == &doc.file)
			return child->object.index;
	}
	if (doc.selectionKind == SelectionKind::LibraryItem && doc.libraryItem.file == &doc.file && doc.libraryItem.type == fui::ObjectType::Timeline)
		return doc.libraryItem.index;
	return -1;
}

int selectedText(const Document *doc)
{
	if (!doc || doc->selectionKind != SelectionKind::Instances || doc->selection.size() != 1)
		return -1;
	fui::Instance *child = doc->childAtDepth(doc->selection[0]);
	if (!child || child->object.file != &doc->file || child->object.type != fui::ObjectType::EditText)
		return -1;
	return child->object.index;
}

int selectedBitmap(const Document *doc)
{
	if (!doc || doc->selectionKind != SelectionKind::LibraryItem || doc->libraryItem.type != fui::ObjectType::Bitmap)
		return -1;
	return doc->libraryItem.index;
}

bool hasInstances(const Document *doc)
{
	return doc && doc->selectionKind == SelectionKind::Instances && !doc->selection.empty();
}

void transformAroundCenter(Document &doc, Renderer &renderer, const fui::Matrix &operation)
{
	fui::Rect bounds = edits::selectionBounds(doc, renderer);
	float cx = (bounds.minX + bounds.maxX) * 0.5f;
	float cy = (bounds.minY + bounds.maxY) * 0.5f;
	fui::Matrix around = fui::Matrix::translation(cx, cy) * operation * fui::Matrix::translation(-cx, -cy);
	edits::transformSelection(doc, [&](const fui::Matrix &matrix) { return around * matrix; });
}

int objectCount(const fui::File &file, fui::ObjectType type)
{
	switch (type)
	{
	case fui::ObjectType::Shape: return (int)file.shapes.size();
	case fui::ObjectType::Timeline: return (int)file.timelines.size();
	case fui::ObjectType::Bitmap: return (int)file.bitmaps.size();
	case fui::ObjectType::Reference: return (int)file.references.size();
	case fui::ObjectType::EditText: return (int)file.edittexts.size();
	default: return -1;
	}
}

}

Editor &app()
{
	return *g_editor;
}

Editor::Editor()
	: m_hwnd(nullptr), m_accelerators(nullptr), m_active(-1), m_untitled(0), m_tool(Tool::Selection), m_strokeColor(RGB(0, 0, 0)),
	  m_fillColor(RGB(255, 0, 0)), m_strokeEnabled(true), m_fillEnabled(true), m_strokeWidth(1.0f), m_brushSize(10.0f), m_clipboardFile(nullptr),
	  m_pasteCount(0), m_frameClipboardFile(nullptr), m_playing(false),
	  m_wholeMovie(false), m_loop(true), m_frameRate(30.0), m_timer(0), m_showMissing(true), m_showGrid(false),
	  m_showPasteboard(true), m_showBounds(false), m_alignToStage(false), m_dragActive(false), m_panelsHidden(false),
	  m_recentMenu(nullptr), m_workspaceMenu(nullptr), m_windowMenu(nullptr), m_windowFixed(0)
{
	g_editor = this;
}

Editor::~Editor()
{
	if (m_accelerators)
		DestroyAcceleratorTable(m_accelerators);
	if (g_editor == this)
		g_editor = nullptr;
}

bool Editor::create(HINSTANCE instance, int show, const std::vector<std::wstring> &files)
{
	WNDCLASSEXW wc = { sizeof(wc) };
	wc.style = CS_DBLCLKS;
	wc.lpfnWndProc = windowProc;
	wc.hInstance = instance;
	wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP));
	wc.hIconSm = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
	wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	wc.lpszClassName = kWindowClass;
	if (!RegisterClassExW(&wc))
		return false;

	loadSettings();
	buildAccelerators();
	HMENU menu = buildMenu();

	m_hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, kWindowClass, kAppTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
		CW_USEDEFAULT, CW_USEDEFAULT, theme::scale(1440), theme::scale(900), nullptr, nullptr, instance, this);
	if (!m_hwnd)
		return false;

	m_menuBar.create(m_hwnd, menu);
	m_menuBar.onWorkspace = [this](POINT screen) { workspaceMenu(screen); };
	m_menuBar.onSearch = [this](const std::wstring &text) {
		m_librarySearch = text;
		if (!text.empty() && !m_dock.isVisible(L"library"))
			m_dock.showPanel(L"library");
		notify(Change_Library);
	};
	m_dock.create(m_hwnd);
	addPanels();
	applyWorkspace(m_workspace, false);
	m_renderer.setShowMissing(m_showMissing);
	splash::close();

	int x, y, width, height, maximized;
	std::wstring placement = setting(L"Window", L"Placement");
	bool minimized = show == SW_SHOWMINIMIZED || show == SW_SHOWMINNOACTIVE || show == SW_MINIMIZE;
	if (swscanf(placement.c_str(), L"%d %d %d %d %d", &x, &y, &width, &height, &maximized) == 5 && width > 200 && height > 150)
	{
		WINDOWPLACEMENT wp = { sizeof(wp) };
		wp.rcNormalPosition = { x, y, x + width, y + height };
		wp.showCmd = minimized ? show : (maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
		SetWindowPlacement(m_hwnd, &wp);
	}
	else
	{
		ShowWindow(m_hwnd, minimized ? show : SW_SHOWMAXIMIZED);
	}
	layout();
	UpdateWindow(m_hwnd);

	updateTitle();
	notify(Change_All);
	log(L"Ready.");
	for (const std::wstring &file : files)
		openPath(file);
	if (files.empty() && setting(L"Editor", L"ShowWelcome", L"1") == L"1")
		showWelcome();
	return true;
}

int Editor::run()
{
	MSG msg;
	while (GetMessageW(&msg, nullptr, 0, 0) > 0)
	{
		if (m_accelerators && passToAccelerator(msg) && TranslateAcceleratorW(m_hwnd, m_accelerators, &msg))
			continue;
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}
	return (int)msg.wParam;
}

Document *Editor::document() const
{
	return m_active >= 0 && m_active < (int)m_documents.size() ? m_documents[m_active].get() : nullptr;
}

void Editor::activate(int index)
{
	if (index < 0 || index >= (int)m_documents.size())
		return;
	stopPlayback();
	m_active = index;
	Document &doc = *m_documents[index];
	m_renderer.setResolver(&doc.libraries);
	if (!doc.scene)
		doc.rebuildScene();
	notify(Change_All);
}

StagePanel *Editor::stage() const
{
	return static_cast<StagePanel *>(m_dock.panel(L"stage"));
}

void Editor::notify(int changes)
{
	if (changes & Change_Document)
		updateTitle();
	m_dock.refresh(changes);
}

void Editor::beginEdit()
{
	Document *doc = document();
	if (!doc)
		return;
	stopPlayback();
	doc->checkpoint();
}

void Editor::edited(int changes)
{
	Document *doc = document();
	if (!doc)
		return;
	doc->markDirty();
	doc->rebuildScene();
	notify(changes | Change_Document | Change_Content);
}

void Editor::log(const std::wstring &text)
{
	size_t start = 0;
	while (start <= text.size())
	{
		size_t end = text.find(L'\n', start);
		if (end == std::wstring::npos)
			end = text.size();
		m_log.push_back(text.substr(start, end - start));
		start = end + 1;
	}
	if (m_log.size() > kMaxLogLines)
		m_log.erase(m_log.begin(), m_log.begin() + (m_log.size() - kMaxLogLines));
	if (Panel *output = m_dock.panel(L"output"))
		output->refresh(Change_View);
}

void Editor::setTool(Tool tool)
{
	m_tool = tool;
	notify(Change_View);
}

void Editor::setStrokeColor(COLORREF color, bool enabled)
{
	m_strokeColor = color;
	m_strokeEnabled = enabled;
	notify(Change_View);
}

void Editor::setFillColor(COLORREF color, bool enabled)
{
	m_fillColor = color;
	m_fillEnabled = enabled;
	notify(Change_View);
}

void Editor::setStrokeWidth(float width)
{
	m_strokeWidth = std::max(0.1f, std::min(width, 200.0f));
	notify(Change_View);
}

void Editor::setBrushSize(float size)
{
	m_brushSize = std::max(1.0f, std::min(size, 200.0f));
	notify(Change_View);
}

void Editor::togglePlayback(bool wholeMovie)
{
	if (m_playing)
	{
		bool restart = wholeMovie != m_wholeMovie;
		stopPlayback();
		if (!restart)
			return;
	}
	Document *doc = document();
	if (!doc)
		return;

	fui::ObjectRef object;
	object.file = &doc->file;
	object.type = fui::ObjectType::Timeline;
	object.index = wholeMovie ? 0 : doc->currentTimeline();
	m_preview = fui::makeInstance(object);
	int start = wholeMovie ? 0 : doc->frame;
	if (!wholeMovie && start >= doc->frameCount() - 1)
		start = 0;
	fui::buildFrame(*m_preview, start, doc->libraries, true);
	m_preview->frame = start;
	m_preview->playing = true;
	m_preview->started = true;

	m_wholeMovie = wholeMovie;
	m_playing = true;
	if (!wholeMovie)
		doc->frame = start;
	m_timer = SetTimer(m_hwnd, kPlaybackTimer, (UINT)std::max(1.0, 1000.0 / m_frameRate), nullptr);
	if (wholeMovie)
		log(L"Testing " + widen(doc->displayName()) + L" at " + number(m_frameRate) + L" fps.");
	notify(Change_Frame | Change_View);
}

void Editor::stopPlayback()
{
	if (!m_playing)
		return;
	KillTimer(m_hwnd, kPlaybackTimer);
	m_timer = 0;
	m_playing = false;
	m_preview.reset();
	if (Document *doc = document())
		doc->setFrame(doc->frame);
	notify(Change_Frame | Change_View);
}

void Editor::setFrameRate(double fps)
{
	m_frameRate = std::max(1.0, std::min(fps, 120.0));
	if (m_playing)
		m_timer = SetTimer(m_hwnd, kPlaybackTimer, (UINT)std::max(1.0, 1000.0 / m_frameRate), nullptr);
}

void Editor::tick()
{
	Document *doc = document();
	if (!doc || !m_preview)
	{
		stopPlayback();
		return;
	}
	if (m_wholeMovie)
	{
		fui::advancePlayback(*m_preview, doc->libraries);
	}
	else
	{
		int next = m_preview->frame + 1;
		if (next >= m_preview->frameCount())
		{
			if (!m_loop)
			{
				stopPlayback();
				return;
			}
			next = 0;
		}
		for (auto &child : m_preview->children)
			fui::advancePlayback(*child, doc->libraries);
		fui::buildFrame(*m_preview, next, doc->libraries, next == 0);
		m_preview->frame = next;
		doc->frame = next;
	}
	notify(Change_Frame);
}

void Editor::stepFrame(int delta)
{
	Document *doc = document();
	if (!doc)
		return;
	stopPlayback();
	doc->setFrame(doc->frame + delta);
	notify(Change_Frame);
}

void Editor::beginLibraryDrag(const LibraryItem &item)
{
	m_dragItem = item;
	m_dragActive = item.valid();
}

void Editor::endLibraryDrag(bool drop)
{
	if (!m_dragActive)
		return;
	m_dragActive = false;
	StagePanel *target = stage();
	if (!drop || !target || !target->hwnd())
		return;
	POINT point;
	GetCursorPos(&point);
	HWND under = WindowFromPoint(point);
	if (under == target->hwnd() || IsChild(target->hwnd(), under))
		target->dropItem(m_dragItem, point);
}

void Editor::editSymbol(int timelineIndex)
{
	Document *doc = document();
	if (!doc || timelineIndex <= 0 || timelineIndex >= (int)doc->file.timelines.size())
		return;
	stopPlayback();
	doc->enterTimeline(timelineIndex);
	notify(Change_All);
}

void Editor::selectLibraryItem(const LibraryItem &item)
{
	Document *doc = document();
	if (!doc)
		return;
	doc->selectLibraryItem(item);
	notify(Change_Selection | Change_Library);
}

bool Editor::openPath(const std::wstring &path)
{
	if (path.empty())
		return false;
	size_t bar = path.find(L'|');
	if (bar != std::wstring::npos)
		return openArchiveEntry(path.substr(0, bar), narrow(path.substr(bar + 1)));
	if (extensionOf(path) == L"arc")
		return openArchive(path);

	for (int i = 0; i < (int)m_documents.size(); ++i)
	{
		if (!m_documents[i]->fromArchive() && sameText(m_documents[i]->path, path))
		{
			activate(i);
			return true;
		}
	}

	std::vector<uint8_t> data;
	if (!readFile(path, data))
	{
		dialogs::error(m_hwnd, L"Could not read \"" + path + L"\".");
		return false;
	}
	std::unique_ptr<Document> doc(new Document());
	doc->path = path;
	setSetting(L"Editor", L"LastDirectory", directoryOf(path));
	if (!loadDocument(std::move(doc), data))
		return false;
	addRecent(path);
	return true;
}

bool Editor::openArchive(const std::wstring &path)
{
	bool inUse = false;
	for (const auto &doc : m_documents)
		inUse = inUse || sameText(doc->archivePath, path);
	if (!inUse)
		m_archives.erase(lower(path));

	std::shared_ptr<fui::Archive> source = archive(path);
	if (!source)
	{
		dialogs::error(m_hwnd, L"\"" + path + L"\" is not a readable archive.");
		return false;
	}
	std::vector<std::wstring> names;
	std::vector<int> indices;
	bool anySwf = false, anyOther = false;
	for (int i = 0; i < (int)source->entries.size(); ++i)
	{
		if (fui::isDocumentExtension(narrow(extensionOf(widen(source->entries[i].name)))))
		{
			names.push_back(widen(source->entries[i].name));
			indices.push_back(i);
			(extensionOf(names.back()) == L"swf" ? anySwf : anyOther) = true;
		}
	}
	if (names.empty())
	{
		dialogs::error(m_hwnd, L"\"" + fileNameOf(path) + L"\" does not contain any FUI or SWF files.");
		return false;
	}
	setSetting(L"Editor", L"LastDirectory", directoryOf(path));
	int pick = dialogs::pickEntry(m_hwnd, L"Open from Archive",
		fileNameOf(path) + L" contains " + std::to_wstring(names.size()) + (anySwf && anyOther ? L" FUI and SWF files" : anySwf ? L" SWF files" : L" FUI files") + L". Choose one to open:", names);
	if (pick < 0)
		return false;
	return openArchiveEntry(path, source->entries[indices[pick]].name);
}

bool Editor::openArchiveEntry(const std::wstring &archivePath, const std::string &entry)
{
	for (int i = 0; i < (int)m_documents.size(); ++i)
	{
		const Document &doc = *m_documents[i];
		if (doc.fromArchive() && sameText(doc.archivePath, archivePath) && _stricmp(doc.archiveEntry.c_str(), entry.c_str()) == 0)
		{
			activate(i);
			return true;
		}
	}
	std::shared_ptr<fui::Archive> source = archive(archivePath);
	if (!source)
	{
		dialogs::error(m_hwnd, L"\"" + archivePath + L"\" is not a readable archive.");
		return false;
	}
	int index = source->find(entry);
	std::vector<uint8_t> data;
	if (index < 0 || !source->extract(index, data))
	{
		dialogs::error(m_hwnd, L"Could not extract \"" + widen(entry) + L"\" from \"" + fileNameOf(archivePath) + L"\".");
		return false;
	}
	std::unique_ptr<Document> doc(new Document());
	doc->archivePath = archivePath;
	doc->archiveEntry = source->entries[index].name;
	if (!loadDocument(std::move(doc), data))
		return false;
	addRecent(archivePath + L"|" + widen(source->entries[index].name));
	return true;
}

bool Editor::loadDocument(std::unique_ptr<Document> doc, const std::vector<uint8_t> &data)
{
	std::string error;
	if (!doc->load(data, doc->displayName(), &error))
	{
		dialogs::error(m_hwnd, L"Could not open \"" + widen(doc->displayName()) + L"\".\n\n" + widen(error));
		return false;
	}
	stopPlayback();
	Document &loaded = *doc;
	m_documents.push_back(std::move(doc));
	m_active = (int)m_documents.size() - 1;
	m_renderer.setResolver(&loaded.libraries);
	if (loaded.format == fui::SourceFormat::Fui)
		log(L"Opened " + widen(loaded.displayName()) + L" (" + formatBytes(data.size()) + L", " +
			(loaded.file.bigEndian ? L"big-endian" : L"little-endian") + L").");
	else
		log(L"Opened " + widen(loaded.displayName()) + L" (" + formatBytes(data.size()) + L", " + widen(fui::formatName(loaded.format)) + L").");
	for (const std::string &warning : fui::conversionWarnings(loaded.file))
		log(L"  Note: " + widen(warning));
	reloadLibraries(loaded);
	activate(m_active);
	return true;
}

std::shared_ptr<fui::Archive> Editor::archive(const std::wstring &path)
{
	std::wstring key = lower(path);
	auto it = m_archives.find(key);
	if (it != m_archives.end())
		return it->second;
	std::vector<uint8_t> data;
	if (!readFile(path, data))
		return nullptr;
	std::shared_ptr<fui::Archive> loaded = std::make_shared<fui::Archive>();
	std::string error;
	if (!loaded->load(data, &error))
	{
		log(L"Could not read archive " + path + L": " + widen(error));
		return nullptr;
	}
	m_archives[key] = loaded;
	return loaded;
}

bool Editor::readLibraryFile(const std::wstring &path, const std::string &name, LibraryLocation &location)
{
	if (extensionOf(path) == L"arc")
	{
		std::shared_ptr<fui::Archive> source = archive(path);
		if (!source)
			return false;
		int index = findEntry(*source, name);
		if (index < 0 || !source->extract(index, location.data))
			return false;
		location.path.clear();
		location.archivePath = path;
		return true;
	}
	if (!fileExists(path) || !readFile(path, location.data))
		return false;
	location.path = path;
	location.archivePath.clear();
	return true;
}

std::vector<std::wstring> Editor::libraryDirectories() const
{
	std::vector<std::wstring> out;
	for (int i = 0; i < kMaxLibraryDirectories; ++i)
	{
		std::wstring dir = setting(L"LibraryDirs", L"Dir" + std::to_wstring(i));
		if (!dir.empty())
			out.push_back(dir);
	}
	return out;
}

void Editor::rememberLibrary(const std::wstring &name, const std::wstring &path)
{
	setSetting(L"Libraries", lower(name), path);
	std::wstring dir = directoryOf(path);
	std::vector<std::wstring> dirs = libraryDirectories();
	dirs.erase(std::remove_if(dirs.begin(), dirs.end(), [&](const std::wstring &d) { return sameText(d, dir); }), dirs.end());
	if (extensionOf(path) != L"arc")
		dirs.insert(dirs.begin(), dir);
	for (int i = 0; i < kMaxLibraryDirectories; ++i)
		setSetting(L"LibraryDirs", L"Dir" + std::to_wstring(i), i < (int)dirs.size() ? dirs[i] : std::wstring());
}

#ifdef __EMSCRIPTEN__
namespace
{

// A web page cannot look in the folder a file came from, so the folder is asked for once per document.
bool g_askedForFolder = false;

std::wstring findInFolder(const std::wstring &folder, const std::wstring &name, int depth)
{
	std::wstring direct = folder + L"\\" + name;
	if (fileExists(direct))
		return direct;
	if (depth <= 0)
		return std::wstring();
	std::vector<std::wstring> children;
	WIN32_FIND_DATAW data;
	HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &data);
	if (find != INVALID_HANDLE_VALUE)
	{
		do
		{
			if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(data.cFileName, L".") != 0 && wcscmp(data.cFileName, L"..") != 0)
				children.push_back(folder + L"\\" + data.cFileName);
		} while (FindNextFileW(find, &data));
		FindClose(find);
	}
	for (const std::wstring &child : children)
	{
		std::wstring found = findInFolder(child, name, depth - 1);
		if (!found.empty())
			return found;
	}
	return std::wstring();
}

}
#endif

LocateResult Editor::locate(Document &doc, const std::string &name, const std::string &requestedBy, LibraryLocation &location)
{
	std::vector<std::string> names = libraryNames(name);
	for (const std::string &candidate : names)
	{
		if (doc.fromArchive() && readLibraryFile(doc.archivePath, candidate, location))
			return LocateResult::Found;
	}

	std::vector<std::wstring> directories;
	auto addDirectory = [&](const std::wstring &dir) {
		if (dir.empty())
			return;
		for (const std::wstring &existing : directories)
		{
			if (sameText(existing, dir))
				return;
		}
		directories.push_back(dir);
	};
	addDirectory(directoryOf(doc.fromArchive() ? doc.archivePath : doc.path));
	for (int i = 0; i < doc.libraries.count(); ++i)
	{
		const LibrarySet::Library &library = doc.libraries.library(i);
		if (!library.loaded || _stricmp(library.name.c_str(), requestedBy.c_str()) != 0)
			continue;
		for (const std::string &candidate : names)
		{
			if (!library.archivePath.empty() && readLibraryFile(library.archivePath, candidate, location))
				return LocateResult::Found;
		}
		addDirectory(directoryOf(library.path));
	}

	std::wstring wideName = widen(name);
	const LibrarySet::Library *wanted = doc.libraries.find(name);
	std::wstring shownName = wanted ? widen(doc.libraries.label(*wanted)) : wideName;
	std::wstring shownRequester = widen(wanted ? doc.libraries.requesterLabel(*wanted) : requestedBy);
	for (const std::wstring &dir : directories)
	{
		for (const std::string &candidate : names)
		{
			if (readLibraryFile(dir + L"\\" + widen(candidate), candidate, location))
				return LocateResult::Found;
		}
	}
	std::wstring remembered = setting(L"Libraries", lower(wideName));
	if (!remembered.empty() && readLibraryFile(remembered, name, location))
		return LocateResult::Found;
	for (const std::wstring &dir : libraryDirectories())
	{
		for (const std::string &candidate : names)
		{
			if (readLibraryFile(dir + L"\\" + widen(candidate), candidate, location))
				return LocateResult::Found;
		}
	}

#ifdef __EMSCRIPTEN__
	if (!g_askedForFolder)
	{
		g_askedForFolder = true;
		if (dialogs::ask(m_hwnd, L"\"" + shownName + L"\" was not found, and other libraries may be missing as well.\n\n"
			L"A web page cannot look in the folder a file came from, so choose that folder once. The folder picker opens next to the file you chose, "
			L"and the libraries in it are found automatically from then on.", MB_OKCANCEL | MB_ICONQUESTION) == IDOK)
		{
			std::wstring folder = dialogs::chooseFolder(m_hwnd, L"Choose the folder with your libraries");
			if (!folder.empty())
			{
				std::vector<std::wstring> dirs = libraryDirectories();
				dirs.erase(std::remove_if(dirs.begin(), dirs.end(), [&](const std::wstring &d) { return sameText(d, folder); }), dirs.end());
				dirs.insert(dirs.begin(), folder);
				for (int i = 0; i < kMaxLibraryDirectories; ++i)
					setSetting(L"LibraryDirs", L"Dir" + std::to_wstring(i), i < (int)dirs.size() ? dirs[i] : std::wstring());
				for (const std::string &candidate : names)
				{
					std::wstring found = findInFolder(folder, widen(candidate), 2);
					if (!found.empty() && readLibraryFile(found, candidate, location))
					{
						rememberLibrary(wideName, found);
						return LocateResult::Found;
					}
				}
			}
		}
	}
#endif

	for (;;)
	{
		dialogs::MissingChoice choice = dialogs::missingLibrary(m_hwnd, shownName, shownRequester);
		if (choice == dialogs::MissingChoice::Skip)
			return LocateResult::Skipped;
		if (choice == dialogs::MissingChoice::SkipAll)
			return LocateResult::SkipAll;
		std::wstring path = dialogs::openFile(m_hwnd, (L"Locate " + shownName).c_str(), kOpenFilter,
			directories.empty() ? std::wstring() : directories.front());
		if (path.empty())
			continue;
		if (readLibraryFile(path, name, location))
		{
			rememberLibrary(wideName, path);
			return LocateResult::Found;
		}
		dialogs::error(m_hwnd, extensionOf(path) == L"arc" ? L"\"" + fileNameOf(path) + L"\" does not contain " + shownName + L"."
			: L"Could not read \"" + path + L"\".");
	}
}

void Editor::reloadLibraries(Document &doc)
{
#ifdef __EMSCRIPTEN__
	g_askedForFolder = false;
#endif
	stopPlayback();
	doc.scene.reset();
	if (doc.libraryItem.file && doc.libraryItem.file != &doc.file)
		doc.selectLibraryItem(LibraryItem());
	doc.libraries.clear();
	doc.libraries.load(doc.file, doc.displayName(), doc.format, [this, &doc](const std::string &name, const std::string &requestedBy, LibraryLocation &location) {
		return locate(doc, name, requestedBy, location);
	});
	doc.rebuildScene();
	m_renderer.trimCache();

	for (int i = 0; i < doc.libraries.count(); ++i)
	{
		const LibrarySet::Library &library = doc.libraries.library(i);
		std::wstring source = library.archivePath.empty() ? library.path : library.archivePath;
		if (library.loaded)
			log(L"  Library " + widen(doc.libraries.label(library)) + L" loaded from " + source + L".");
		else if (!library.error.empty())
			log(L"  Library " + widen(doc.libraries.label(library)) + L" could not be parsed: " + widen(library.error));
		else
			log(L"  Library " + widen(doc.libraries.label(library)) + L" is missing (imported by " + widen(doc.libraries.requesterLabel(library)) + L").");
	}
	notify(Change_Library | Change_Content);
}

void Editor::locateLibrary(Document &doc, int libraryIndex)
{
	if (libraryIndex < 0 || libraryIndex >= doc.libraries.count())
		return;
#ifdef __EMSCRIPTEN__
	g_askedForFolder = true;
#endif
	std::string name = doc.libraries.library(libraryIndex).name;
	std::wstring wideName = widen(name);
	std::wstring shownName = widen(doc.libraries.label(doc.libraries.library(libraryIndex)));
	std::wstring path = dialogs::openFile(m_hwnd, (L"Locate " + shownName).c_str(), kOpenFilter,
		directoryOf(doc.fromArchive() ? doc.archivePath : doc.path));
	if (path.empty())
		return;
	LibraryLocation location;
	if (!readLibraryFile(path, name, location))
	{
		dialogs::error(m_hwnd, extensionOf(path) == L"arc" ? L"\"" + fileNameOf(path) + L"\" does not contain " + shownName + L"."
			: L"Could not read \"" + path + L"\".");
		return;
	}
	stopPlayback();
	doc.scene.reset();
	bool ok = doc.libraries.relocate(libraryIndex, location, [this, &doc](const std::string &n, const std::string &by, LibraryLocation &l) {
		return locate(doc, n, by, l);
	});
	if (ok)
	{
		rememberLibrary(wideName, path);
		log(L"Library " + widen(doc.libraries.label(doc.libraries.library(libraryIndex))) + L" located at " + path + L".");
	}
	else
	{
		dialogs::error(m_hwnd, L"\"" + fileNameOf(path) + L"\" is not a valid " + widen(fui::formatName(doc.libraries.library(libraryIndex).format)) + L".\n\n" + widen(doc.libraries.library(libraryIndex).error));
	}
	doc.rebuildScene();
	m_renderer.trimCache();
	notify(Change_Library | Change_Content);
}

bool Editor::saveDocument(Document &doc, bool saveAs)
{
	stopPlayback();
	std::wstring target;
	fui::SourceFormat format = doc.format;
	if (!doc.fromArchive() || saveAs)
	{
		target = doc.path;
		if (saveAs || target.empty())
		{
			std::wstring suggested = doc.fromArchive() ? fileNameOf(widen(doc.archiveEntry)) : (doc.path.empty() ? widen(doc.displayName()) : fileNameOf(doc.path));
			std::wstring extension = widen(fui::formatExtension(format));
			if (format != fui::SourceFormat::Fui && format != fui::SourceFormat::Swf)
				extension = L"fui";
			size_t dot = suggested.find_last_of(L'.');
			if (dot != std::wstring::npos && fui::isDocumentExtension(narrow(lower(suggested.substr(dot + 1)))))
				suggested = suggested.substr(0, dot);
			suggested += L"." + extension;
			target = dialogs::saveFile(m_hwnd, L"Save As", format == fui::SourceFormat::Swf ? kSaveSwfFilter : kSaveFilter, suggested, extension.c_str());
			if (target.empty())
				return false;
			std::wstring chosen = lower(extensionOf(target));
			if (chosen == L"swf")
				format = fui::SourceFormat::Swf;
			else if (chosen == L"fui")
				format = fui::SourceFormat::Fui;
		}
	}
	std::vector<uint8_t> data;
	std::string saveError;
	if (!fui::saveDocument(doc.file, format, data, &saveError))
	{
		dialogs::error(m_hwnd, L"Could not save \"" + widen(doc.displayName()) + L"\" as " + widen(fui::formatName(format)) + L".\n\n" + widen(saveError));
		return false;
	}

	if (doc.fromArchive() && !saveAs)
	{
		std::shared_ptr<fui::Archive> source = archive(doc.archivePath);
		if (!source)
		{
			dialogs::error(m_hwnd, L"Could not read \"" + doc.archivePath + L"\".");
			return false;
		}
		int index = source->find(doc.archiveEntry);
		std::vector<uint8_t> current;
		bool changed = index < 0 || !source->extract(index, current) || current != data;
		if (changed)
		{
			if (index < 0)
				source->add(doc.archiveEntry, data);
			else
				source->replace(index, data);
			if (!writeFile(doc.archivePath, source->save()))
			{
				dialogs::error(m_hwnd, L"Could not write \"" + doc.archivePath + L"\".");
				return false;
			}
		}
		target = doc.archivePath;
	}
	else
	{
		if (!writeFile(target, data))
		{
			dialogs::error(m_hwnd, L"Could not write \"" + target + L"\".");
			return false;
		}
		if (doc.fromArchive())
		{
			doc.archivePath.clear();
			doc.archiveEntry.clear();
		}
		doc.path = target;
		addRecent(target);
	}
	doc.format = format;
	doc.libraries.setRootFormat(format);

	doc.original = data;
	doc.dirty = false;
	doc.history.push_back(SaveRecord{ time(nullptr), data.size(), target });
	log(L"Saved " + widen(doc.displayName()) + L" (" + formatBytes(data.size()) + L").");
	notify(Change_Document | Change_Library);
	return true;
}

bool Editor::confirmClose(Document &doc)
{
	if (!doc.dirty)
		return true;
	int answer = dialogs::ask(m_hwnd, L"Save changes to \"" + widen(doc.displayName()) + L"\" before closing?", MB_YESNOCANCEL | MB_ICONWARNING);
	if (answer == IDCANCEL)
		return false;
	return answer == IDNO || saveDocument(doc, false);
}

bool Editor::closeDocument(int index)
{
	if (index < 0 || index >= (int)m_documents.size())
		return false;
	Document &doc = *m_documents[index];
	if (!confirmClose(doc))
		return false;
	if (index == m_active)
		stopPlayback();
	if (StagePanel *target = stage())
		target->forget(&doc);
	if (m_clipboardFile == &doc.file)
	{
		m_clipboard.clear();
		m_clipboardFile = nullptr;
	}
	if (m_frameClipboardFile == &doc.file)
	{
		m_frameClipboard.clear();
		m_frameClipboardFile = nullptr;
	}
	m_documents.erase(m_documents.begin() + index);
	if (m_documents.empty())
		m_active = -1;
	else if (m_active > index || m_active >= (int)m_documents.size())
		m_active = std::max(0, m_active - 1);
	Document *active = document();
	m_renderer.setResolver(active ? &active->libraries : nullptr);
	m_renderer.trimCache();
	notify(Change_All);
	return true;
}

bool Editor::closeAll()
{
	for (int i = 0; i < (int)m_documents.size(); ++i)
	{
		if (!m_documents[i]->dirty)
			continue;
		if (i != m_active)
			activate(i);
		if (!confirmClose(*m_documents[i]))
			return false;
	}
	stopPlayback();
	if (StagePanel *target = stage())
	{
		for (const auto &doc : m_documents)
			target->forget(doc.get());
	}
	m_documents.clear();
	m_archives.clear();
	m_active = -1;
	m_renderer.setResolver(nullptr);
	m_renderer.trimCache();
	notify(Change_All);
	return true;
}

void Editor::newDocument(bool swf)
{
	std::wstring name = L"Untitled-" + std::to_wstring(m_untitled + 1);
	std::vector<dialogs::Field> values = {
		{ L"Width (px)", L"1280", true },
		{ L"Height (px)", L"720", true },
		{ L"Library name", name, false },
	};
	if (!dialogs::fields(m_hwnd, swf ? L"New SWF Document" : L"New FUI Document", values))
		return;
	float width = (float)_wtof(values[0].value.c_str());
	float height = (float)_wtof(values[1].value.c_str());
	if (width < 1.0f || height < 1.0f)
	{
		dialogs::error(m_hwnd, L"The stage size must be at least 1 x 1.");
		return;
	}
	if (!values[2].value.empty())
		name = values[2].value;
	++m_untitled;
	stopPlayback();
	std::unique_ptr<Document> doc(new Document());
	doc->createNew(width, height, narrow(name) + ".swf");
	if (swf)
		doc->format = fui::SourceFormat::Swf;
	doc->untitledName = narrow(name);
	Document &created = *doc;
	m_documents.push_back(std::move(doc));
	m_active = (int)m_documents.size() - 1;
	reloadLibraries(created);
	activate(m_active);
}

void Editor::addRecent(const std::wstring &path)
{
#ifdef __EMSCRIPTEN__
	return;
#endif
	std::vector<std::wstring> files = recentFiles();
	files.erase(std::remove_if(files.begin(), files.end(), [&](const std::wstring &f) { return sameText(f, path); }), files.end());
	files.insert(files.begin(), path);
	for (int i = 0; i < kMaxRecent; ++i)
		setSetting(L"Recent", L"File" + std::to_wstring(i), i < (int)files.size() ? files[i] : std::wstring());
}

std::vector<std::wstring> Editor::recentFiles() const
{
	std::vector<std::wstring> files;
#ifdef __EMSCRIPTEN__
	return files;
#endif
	for (int i = 0; i < kMaxRecent; ++i)
	{
		std::wstring file = setting(L"Recent", L"File" + std::to_wstring(i));
		if (!file.empty())
			files.push_back(file);
	}
	return files;
}

void Editor::showWelcome()
{
	bool dontShow = setting(L"Editor", L"ShowWelcome", L"1") != L"1";
	std::wstring path;
	startpage::Choice choice = startpage::show(m_hwnd, recentFiles(), dontShow, path);
	setSetting(L"Editor", L"ShowWelcome", dontShow ? L"0" : L"1");
	switch (choice)
	{
	case startpage::Choice::New:
		command(Cmd_New);
		break;
	case startpage::Choice::NewSwf:
		command(Cmd_NewSwf);
		break;
	case startpage::Choice::Open:
		command(Cmd_Open);
		break;
	case startpage::Choice::OpenArchive:
		command(Cmd_OpenArchive);
		break;
	case startpage::Choice::Recent:
		openPath(path);
		break;
	case startpage::Choice::Shortcuts:
		command(Cmd_ShortcutHelp);
		break;
	case startpage::Choice::About:
		command(Cmd_About);
		break;
	default:
		break;
	}
}

std::wstring Editor::settingsPath() const
{
	return appDirectory() + L"\\settings.ini";
}

std::wstring Editor::workspaceDir() const
{
	std::wstring dir = appDirectory() + L"\\workspaces";
	CreateDirectoryW(dir.c_str(), nullptr);
	return dir;
}

std::wstring Editor::setting(const wchar_t *section, const std::wstring &key, const std::wstring &fallback) const
{
	std::vector<wchar_t> buffer(32768);
	GetPrivateProfileStringW(section, key.c_str(), fallback.c_str(), buffer.data(), (DWORD)buffer.size(), settingsPath().c_str());
	return buffer.data();
}

void Editor::setSetting(const wchar_t *section, const std::wstring &key, const std::wstring &value)
{
	WritePrivateProfileStringW(section, key.c_str(), value.empty() ? nullptr : value.c_str(), settingsPath().c_str());
}

void Editor::loadSettings()
{
	m_workspace = setting(L"Editor", L"Workspace", kPresets[0]);
	if (setting(L"Editor", L"LayoutVersion") != L"2")
	{
		setSetting(L"Layouts", kPresets[0], std::wstring());
		setSetting(L"Editor", L"LayoutVersion", L"2");
	}
	m_frameRate = std::max(1.0, std::min(_wtof(setting(L"Editor", L"FrameRate", L"30").c_str()), 120.0));
	m_loop = setting(L"Editor", L"Loop", L"1") == L"1";
	edits::transformWholeInstance = setting(L"Editor", L"TransformAllFrames", L"1") == L"1";
	m_showMissing = setting(L"Editor", L"ShowMissing", L"1") == L"1";
	m_showGrid = setting(L"Editor", L"ShowGrid", L"0") == L"1";
	m_showPasteboard = setting(L"Editor", L"ShowPasteboard", L"1") == L"1";
	m_showBounds = setting(L"Editor", L"ShowBounds", L"0") == L"1";
	m_alignToStage = setting(L"Editor", L"AlignToStage", L"0") == L"1";
	m_strokeColor = (COLORREF)wcstoul(setting(L"Tools", L"Stroke", L"0").c_str(), nullptr, 10);
	m_fillColor = (COLORREF)wcstoul(setting(L"Tools", L"Fill", std::to_wstring(RGB(255, 0, 0))).c_str(), nullptr, 10);
	m_strokeEnabled = setting(L"Tools", L"StrokeOn", L"1") == L"1";
	m_fillEnabled = setting(L"Tools", L"FillOn", L"1") == L"1";
	m_strokeWidth = std::max(0.1f, std::min((float)_wtof(setting(L"Tools", L"StrokeWidth", L"1").c_str()), 200.0f));
	m_brushSize = std::max(1.0f, std::min((float)_wtof(setting(L"Tools", L"BrushSize", L"10").c_str()), 200.0f));
}

void Editor::saveSettings()
{
	setSetting(L"Editor", L"Workspace", m_workspace);
	setSetting(L"Editor", L"FrameRate", number(m_frameRate));
	setSetting(L"Editor", L"Loop", m_loop ? L"1" : L"0");
	setSetting(L"Editor", L"TransformAllFrames", edits::transformWholeInstance ? L"1" : L"0");
	setSetting(L"Editor", L"ShowMissing", m_showMissing ? L"1" : L"0");
	setSetting(L"Editor", L"ShowGrid", m_showGrid ? L"1" : L"0");
	setSetting(L"Editor", L"ShowPasteboard", m_showPasteboard ? L"1" : L"0");
	setSetting(L"Editor", L"ShowBounds", m_showBounds ? L"1" : L"0");
	setSetting(L"Editor", L"AlignToStage", m_alignToStage ? L"1" : L"0");
	setSetting(L"Tools", L"Stroke", std::to_wstring(m_strokeColor));
	setSetting(L"Tools", L"Fill", std::to_wstring(m_fillColor));
	setSetting(L"Tools", L"StrokeOn", m_strokeEnabled ? L"1" : L"0");
	setSetting(L"Tools", L"FillOn", m_fillEnabled ? L"1" : L"0");
	setSetting(L"Tools", L"StrokeWidth", number(m_strokeWidth));
	setSetting(L"Tools", L"BrushSize", number(m_brushSize));
	setSetting(L"Layouts", m_workspace, widen(m_panelsHidden ? m_hiddenLayout : m_dock.serialize()));

	WINDOWPLACEMENT wp = { sizeof(wp) };
	if (GetWindowPlacement(m_hwnd, &wp))
	{
		const RECT &r = wp.rcNormalPosition;
		wchar_t buffer[96];
		swprintf(buffer, 96, L"%d %d %d %d %d", r.left, r.top, r.right - r.left, r.bottom - r.top, wp.showCmd == SW_SHOWMAXIMIZED ? 1 : 0);
		setSetting(L"Window", L"Placement", buffer);
	}
}

std::vector<std::wstring> Editor::workspaceNames() const
{
	std::vector<std::wstring> names(std::begin(kPresets), std::end(kPresets));
	std::vector<std::wstring> custom;
	WIN32_FIND_DATAW data;
	HANDLE find = FindFirstFileW((workspaceDir() + L"\\*.layout").c_str(), &data);
	if (find != INVALID_HANDLE_VALUE)
	{
		do
		{
			std::wstring name = data.cFileName;
			name.resize(name.size() - 7);
			bool preset = false;
			for (const std::wstring &existing : names)
				preset = preset || sameText(existing, name);
			if (!preset)
				custom.push_back(name);
		} while (FindNextFileW(find, &data));
		FindClose(find);
	}
	std::sort(custom.begin(), custom.end(), [](const std::wstring &a, const std::wstring &b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
	names.insert(names.end(), custom.begin(), custom.end());
	return names;
}

std::string Editor::presetLayout(const std::wstring &name) const
{
	std::string root;
	if (name == L"Animator")
		root = split(false, { { 270, split(true, { { kFill, group({ "library", "project" }) }, { 260, group({ "properties" }) } }) },
			{ kFill, split(true, { { kFill, group({ "stage" }) }, { 280, group({ "timeline", "output" }) } }) },
			{ 64, group({ "tools" }) } });
	else if (name == L"Classic")
		root = split(false, { { 64, group({ "tools" }) },
			{ kFill, split(true, { { 200, group({ "timeline" }) }, { kFill, group({ "stage" }) }, { 180, group({ "properties", "output" }) } }) },
			{ 270, split(true, { { 180, group({ "color", "swatches" }) }, { 200, group({ "align", "info", "transform" }) }, { kFill, group({ "library", "project" }) } }) } });
	else if (name == L"Debug")
		root = split(false, { { kFill, split(true, { { kFill, group({ "stage" }) }, { 260, group({ "output", "timeline" }) } }) },
			{ 300, split(true, { { kFill, group({ "properties", "library" }) }, { 220, group({ "actions" }) } }) },
			{ 64, group({ "tools" }) } });
	else if (name == L"Designer")
		root = split(false, { { kFill, split(true, { { kFill, group({ "stage" }) }, { 200, group({ "timeline", "output" }) } }) },
			{ 270, split(true, { { 180, group({ "color", "swatches" }) }, { 200, group({ "align", "info", "transform" }) }, { kFill, group({ "properties", "library" }) } }) },
			{ 64, group({ "tools" }) } });
	else if (name == L"Developer")
		root = split(false, { { kFill, split(true, { { kFill, group({ "stage" }) }, { 240, group({ "actions", "output", "timeline" }) } }) },
			{ 300, split(true, { { kFill, group({ "properties" }) }, { 260, group({ "library", "project" }) } }) },
			{ 64, group({ "tools" }) } });
	else if (name == L"Essentials")
		root = split(false, { { kFill, split(true, { { kFill, group({ "stage" }) }, { 200, group({ "timeline", "output" }) } }) },
			{ 290, split(true, { { kFill, group({ "properties", "library" }) }, { 200, group({ "color", "swatches" }) } }) },
			{ 64, group({ "tools" }) } });
	else if (name == L"Small Screen")
		root = split(false, { { kFill, split(true, { { kFill, group({ "stage" }) }, { 170, group({ "timeline", "output" }) } }) },
			{ 250, group({ "properties", "library", "project" }) },
			{ 48, group({ "tools" }) } });
	else
		root = split(false, { { 250, split(true, { { 120, group({ "tools" }) }, { kFill, group({ "properties" }) } }) },
			{ kFill, split(true, { { kFill, group({ "stage" }) }, { 170, group({ "timeline", "output" }) } }) },
			{ 270, split(true, { { 380, group({ "library", "project" }) }, { 220, group({ "align", "info", "transform" }) }, { 220, group({ "color", "swatches" }) } }) } });
	return "R " + root;
}

bool Editor::customLayout(const std::wstring &name, std::string &layout) const
{
	std::vector<uint8_t> data;
	if (!readFile(workspaceDir() + L"\\" + name + L".layout", data) || data.empty())
		return false;
	layout.assign(data.begin(), data.end());
	return true;
}

void Editor::saveCustomLayout(const std::wstring &name)
{
	std::string layout = m_panelsHidden ? m_hiddenLayout : m_dock.serialize();
	writeFile(workspaceDir() + L"\\" + name + L".layout", std::vector<uint8_t>(layout.begin(), layout.end()));
}

void Editor::applyWorkspace(const std::wstring &name, bool reset)
{
	if (!m_workspace.empty() && !reset && !sameText(name, m_workspace) && m_hwnd)
		setSetting(L"Layouts", m_workspace, widen(m_panelsHidden ? m_hiddenLayout : m_dock.serialize()));

	std::wstring chosen = name;
	std::vector<std::wstring> names = workspaceNames();
	if (std::none_of(names.begin(), names.end(), [&](const std::wstring &n) { return sameText(n, chosen); }))
		chosen = kPresets[0];

	if (reset)
		setSetting(L"Layouts", chosen, std::wstring());
	std::string saved = narrow(setting(L"Layouts", chosen));
	if (saved.empty() && !customLayout(chosen, saved))
		saved = presetLayout(chosen);

	m_panelsHidden = false;
	m_hiddenLayout.clear();
	if (!m_dock.deserialize(saved))
		m_dock.deserialize(presetLayout(chosen));
	if (!m_dock.isVisible(L"stage"))
		m_dock.showPanel(L"stage");
	m_workspace = chosen;
	m_menuBar.setWorkspace(chosen);
	layout();
	m_dock.refresh(Change_All);
}

void Editor::fillWorkspaceMenu(HMENU menu) const
{
	clearMenu(menu, 0);
	std::vector<std::wstring> names = workspaceNames();
	for (int i = 0; i < (int)names.size() && Cmd_WorkspaceBase + i <= Cmd_WorkspaceLast; ++i)
		AppendMenuW(menu, MF_STRING | (sameText(names[i], m_workspace) ? MF_CHECKED : 0), Cmd_WorkspaceBase + i, names[i].c_str());
	separator(menu);
	AppendMenuW(menu, MF_STRING, Cmd_ResetWorkspace, (L"Reset '" + m_workspace + L"'").c_str());
	AppendMenuW(menu, MF_STRING, Cmd_NewWorkspace, L"New Workspace...");
	AppendMenuW(menu, MF_STRING, Cmd_ManageWorkspaces, L"Manage Workspaces...");
}

void Editor::workspaceMenu(POINT screen)
{
	HMENU menu = CreatePopupMenu();
	fillWorkspaceMenu(menu);
	int id = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_NONOTIFY, screen.x, screen.y, m_hwnd, nullptr);
	DestroyMenu(menu);
	if (id)
		command(id);
}

void Editor::buildAccelerators()
{
	const BYTE C = FCONTROL, S = FSHIFT, A = FALT;
	m_shortcuts = {
		{ 'N', C, Cmd_New }, { 'O', C, Cmd_Open }, { 'O', C | S, Cmd_OpenArchive }, { 'W', C, Cmd_Close }, { 'W', C | A, Cmd_CloseAll },
		{ 'S', C, Cmd_Save }, { 'S', C | S, Cmd_SaveAs }, { 'R', C, Cmd_ImportImage }, { 'Q', C, Cmd_Exit },
		{ 'Z', C, Cmd_Undo }, { 'Y', C, Cmd_Redo }, { VK_DELETE, 0, Cmd_Delete }, { 'A', C, Cmd_SelectAll }, { 'A', C | S, Cmd_Deselect },
		{ 'F', C, Cmd_FindSymbol }, { 'E', C, Cmd_EditSymbol }, { 'E', C | S, Cmd_EditDocument },
		{ VK_OEM_PLUS, C, Cmd_ZoomIn }, { VK_OEM_MINUS, C, Cmd_ZoomOut }, { '1', C, Cmd_Zoom100 }, { '4', C, Cmd_Zoom400 },
		{ '2', C, Cmd_ZoomFit }, { '3', C, Cmd_ShowAll }, { VK_OEM_7, C, Cmd_ShowGrid }, { 'W', C | S, Cmd_ShowPasteboard },
		{ 'X', C, Cmd_Cut }, { 'C', C, Cmd_Copy }, { 'V', C, Cmd_Paste }, { 'V', C | S, Cmd_PasteInPlace }, { 'D', C, Cmd_Duplicate },
		{ 'C', C | A, Cmd_CopyFrames }, { 'X', C | A, Cmd_CutFrames }, { 'V', C | A, Cmd_PasteFrames }, { 'A', C | A, Cmd_SelectAllFrames },
		{ VK_F8, 0, Cmd_ConvertToSymbol }, { 'B', C, Cmd_BreakApart },
		{ VK_F8, C, Cmd_NewSymbol }, { VK_F5, 0, Cmd_InsertFrame }, { VK_F5, S, Cmd_RemoveFrames }, { VK_F6, 0, Cmd_InsertKeyframe },
		{ VK_F7, 0, Cmd_InsertBlankKeyframe }, { VK_F6, S, Cmd_ClearKeyframe },
		{ 'J', C, Cmd_DocumentSettings }, { 'S', C | A, Cmd_ScaleRotate }, { '9', C | S, Cmd_Rotate90CW }, { '7', C | S, Cmd_Rotate90CCW },
		{ 'Z', C | S, Cmd_RemoveTransform }, { VK_UP, C | S, Cmd_BringToFront }, { VK_UP, C, Cmd_BringForward },
		{ VK_DOWN, C, Cmd_SendBackward }, { VK_DOWN, C | S, Cmd_SendToBack },
		{ '1', C | A, Cmd_AlignLeft }, { '2', C | A, Cmd_AlignCenterH }, { '3', C | A, Cmd_AlignRight }, { '4', C | A, Cmd_AlignTop },
		{ '5', C | A, Cmd_AlignCenterV }, { '6', C | A, Cmd_AlignBottom }, { '8', C | A, Cmd_AlignToStage },
		{ 'L', C | S, Cmd_TextAlignLeft }, { 'C', C | S, Cmd_TextAlignCenter }, { 'R', C | S, Cmd_TextAlignRight },
		{ VK_RETURN, 0, Cmd_Play }, { VK_RETURN, C, Cmd_TestMovie }, { VK_OEM_COMMA, S, Cmd_Rewind }, { VK_OEM_PERIOD, S, Cmd_GotoEnd },
		{ VK_OEM_PERIOD, 0, Cmd_StepForward }, { VK_OEM_COMMA, 0, Cmd_StepBackward },
		{ VK_TAB, C, Cmd_NextDocument }, { VK_TAB, C | S, Cmd_PreviousDocument }, { VK_F4, 0, Cmd_HidePanels }, { VK_F1, 0, Cmd_ShortcutHelp },
		{ 'V', 0, Cmd_ToolSelection }, { 'Q', 0, Cmd_ToolTransform }, { 'H', 0, Cmd_ToolHand }, { 'Z', 0, Cmd_ToolZoom },
		{ 'A', 0, Cmd_ToolSubselection }, { 'L', 0, Cmd_ToolLasso }, { 'P', 0, Cmd_ToolPen }, { 'T', 0, Cmd_ToolText }, { 'N', 0, Cmd_ToolLine },
		{ 'R', 0, Cmd_ToolRectangle }, { 'O', 0, Cmd_ToolOval }, { 'Y', 0, Cmd_ToolPencil }, { 'B', 0, Cmd_ToolBrush },
		{ 'K', 0, Cmd_ToolPaintBucket }, { 'I', 0, Cmd_ToolEyedropper }, { 'E', 0, Cmd_ToolEraser }, { 'X', 0, Cmd_SwapColors },
		{ 'D', 0, Cmd_DefaultColors },
	};
	const struct
	{
		const wchar_t *id;
		WORD key;
		BYTE flags;
	} panelKeys[] = {
		{ L"actions", VK_F9, 0 }, { L"align", 'K', C }, { L"color", VK_F9, S }, { L"info", 'I', C }, { L"library", 'L', C },
		{ L"output", VK_F2, 0 }, { L"project", VK_F8, S }, { L"properties", VK_F3, C }, { L"swatches", VK_F9, C },
		{ L"timeline", 'T', C | A }, { L"tools", VK_F2, C }, { L"transform", 'T', C },
	};
	for (const auto &entry : panelKeys)
	{
		for (int i = 0; i < (int)(sizeof(kPanelMenu) / sizeof(kPanelMenu[0])); ++i)
		{
			if (wcscmp(kPanelMenu[i].id, entry.id) == 0)
				m_shortcuts.push_back({ entry.key, entry.flags, Cmd_PanelBase + i });
		}
	}

	std::vector<ACCEL> table;
	for (const Accelerator &shortcut : m_shortcuts)
		table.push_back({ (BYTE)(FVIRTKEY | shortcut.flags), shortcut.key, (WORD)shortcut.command });
	m_accelerators = CreateAcceleratorTableW(table.data(), (int)table.size());
}

std::wstring Editor::shortcutText(int command) const
{
	for (const Accelerator &shortcut : m_shortcuts)
	{
		if (shortcut.command != command)
			continue;
		std::wstring text;
		if (shortcut.flags & FCONTROL)
			text += L"Ctrl+";
		if (shortcut.flags & FALT)
			text += L"Alt+";
		if (shortcut.flags & FSHIFT)
			text += L"Shift+";
		return text + keyName(shortcut.key);
	}
	return std::wstring();
}

void Editor::appendItem(HMENU menu, int command, const std::wstring &text)
{
	std::wstring shortcut = shortcutText(command);
	std::wstring caption = shortcut.empty() ? text : text + L"\t" + shortcut;
	AppendMenuW(menu, MF_STRING, command, caption.c_str());
	std::wstring name;
	for (wchar_t c : text)
	{
		if (c != L'&')
			name.push_back(c);
	}
	while (!name.empty() && name.back() == L'.')
		name.pop_back();
	m_commandNames[command] = name;
}

HMENU Editor::buildMenu()
{
	HMENU bar = CreateMenu();

	HMENU file = popup(bar, L"&File");
	appendItem(file, Cmd_New, L"&New FUI Document...");
	appendItem(file, Cmd_NewSwf, L"New &SWF Document...");
	appendItem(file, Cmd_Open, L"&Open...");
	appendItem(file, Cmd_OpenArchive, L"Open from &Archive...");
#ifndef __EMSCRIPTEN__
	m_recentMenu = popup(file, L"Open &Recent");
#endif
	separator(file);
	appendItem(file, Cmd_Close, L"&Close");
	appendItem(file, Cmd_CloseAll, L"Close A&ll");
	separator(file);
	appendItem(file, Cmd_Save, L"&Save");
	appendItem(file, Cmd_SaveAs, L"Save &As...");
	appendItem(file, Cmd_SaveAll, L"Save A&ll");
	appendItem(file, Cmd_Revert, L"Re&vert");
	separator(file);
	HMENU import = popup(file, L"&Import");
	appendItem(import, Cmd_ImportImage, L"&Replace Bitmap...");
	appendItem(import, Cmd_AddImport, L"Add &Library Import...");
	HMENU exportMenu = popup(file, L"&Export");
	appendItem(exportMenu, Cmd_ExportImage, L"Export &Bitmap...");
	appendItem(exportMenu, Cmd_ExportAllImages, L"Export &All Bitmaps...");
	appendItem(exportMenu, Cmd_ExportFrame, L"Export &Frame as PNG...");
	separator(file);
	appendItem(file, Cmd_Exit, L"E&xit");

	HMENU edit = popup(bar, L"&Edit");
	appendItem(edit, Cmd_Undo, L"&Undo");
	appendItem(edit, Cmd_Redo, L"&Redo");
	separator(edit);
	appendItem(edit, Cmd_Cut, L"Cu&t");
	appendItem(edit, Cmd_Copy, L"&Copy");
	appendItem(edit, Cmd_Paste, L"&Paste");
	appendItem(edit, Cmd_PasteInPlace, L"Paste in &Place");
	appendItem(edit, Cmd_Delete, L"Cl&ear");
	separator(edit);
	appendItem(edit, Cmd_Duplicate, L"&Duplicate");
	appendItem(edit, Cmd_SelectAll, L"Select &All");
	appendItem(edit, Cmd_Deselect, L"Deselect A&ll");
	separator(edit);
	HMENU timelineEdit = popup(edit, L"&Timeline");
	appendItem(timelineEdit, Cmd_RemoveFrames, L"&Remove Frames");
	separator(timelineEdit);
	appendItem(timelineEdit, Cmd_CutFrames, L"Cu&t Frames");
	appendItem(timelineEdit, Cmd_CopyFrames, L"&Copy Frames");
	appendItem(timelineEdit, Cmd_PasteFrames, L"&Paste Frames");
	appendItem(timelineEdit, Cmd_ClearKeyframe, L"Clear &Keyframe");
	separator(timelineEdit);
	appendItem(timelineEdit, Cmd_SelectAllFrames, L"Select &All Frames");
	separator(edit);
	appendItem(edit, Cmd_FindSymbol, L"&Find Symbol...");
	separator(edit);
	appendItem(edit, Cmd_EditSymbol, L"Edit &Symbol");
	appendItem(edit, Cmd_EditDocument, L"Edit &Document");
	appendItem(edit, Cmd_ExitSymbol, L"E&xit Symbol");

	HMENU view = popup(bar, L"&View");
	appendItem(view, Cmd_ZoomIn, L"Zoom &In");
	appendItem(view, Cmd_ZoomOut, L"Zoom &Out");
	HMENU magnification = popup(view, L"&Magnification");
	appendItem(magnification, Cmd_Zoom100, L"&100%");
	appendItem(magnification, Cmd_Zoom200, L"&200%");
	appendItem(magnification, Cmd_Zoom400, L"&400%");
	separator(magnification);
	appendItem(magnification, Cmd_ZoomFit, L"Show &Frame");
	appendItem(magnification, Cmd_ShowAll, L"Show &All");
	separator(view);
	appendItem(view, Cmd_ShowPasteboard, L"&Pasteboard");
	appendItem(view, Cmd_ShowGrid, L"&Grid");
	appendItem(view, Cmd_ShowBounds, L"Instance &Bounds");
	appendItem(view, Cmd_ShowMissing, L"&Missing Symbol Placeholders");

	HMENU insert = popup(bar, L"&Insert");
	appendItem(insert, Cmd_NewSymbol, L"New &Symbol...");
	separator(insert);
	HMENU timeline = popup(insert, L"&Timeline");
	appendItem(timeline, Cmd_NewLayer, L"&Layer");
	appendItem(timeline, Cmd_DeleteLayer, L"&Delete Layer");
	separator(timeline);
	appendItem(timeline, Cmd_InsertFrame, L"&Frame");
	appendItem(timeline, Cmd_RemoveFrames, L"&Remove Frame");
	appendItem(timeline, Cmd_InsertKeyframe, L"&Keyframe");
	appendItem(timeline, Cmd_InsertBlankKeyframe, L"&Blank Keyframe");
	appendItem(timeline, Cmd_ClearKeyframe, L"&Clear Keyframe");
	separator(timeline);
	appendItem(timeline, Cmd_FrameLabel, L"Frame &Label...");
	appendItem(timeline, Cmd_AddAction, L"&Action...");
	separator(insert);
	appendItem(insert, Cmd_AddImport, L"Library &Import...");

	HMENU modify = popup(bar, L"&Modify");
	appendItem(modify, Cmd_DocumentSettings, L"&Document...");
	separator(modify);
	appendItem(modify, Cmd_TransformAllFrames, L"&Transform Applies to All Frames");
	separator(modify);
	appendItem(modify, Cmd_ConvertToSymbol, L"&Convert to Symbol...");
	appendItem(modify, Cmd_BreakApart, L"&Break Apart");
	separator(modify);
	appendItem(modify, Cmd_RenameSymbol, L"&Rename Symbol...");
	appendItem(modify, Cmd_InstanceName, L"&Instance Name...");
	separator(modify);
	HMENU transform = popup(modify, L"&Transform");
	appendItem(transform, Cmd_ScaleRotate, L"Scale and &Rotate...");
	appendItem(transform, Cmd_Rotate90CW, L"Rotate 90° &CW");
	appendItem(transform, Cmd_Rotate90CCW, L"Rotate 90° CC&W");
	separator(transform);
	appendItem(transform, Cmd_FlipVertical, L"Flip &Vertical");
	appendItem(transform, Cmd_FlipHorizontal, L"Flip &Horizontal");
	separator(transform);
	appendItem(transform, Cmd_RemoveTransform, L"Remove &Transform");
	HMENU arrange = popup(modify, L"&Arrange");
	appendItem(arrange, Cmd_BringToFront, L"Bring to &Front");
	appendItem(arrange, Cmd_BringForward, L"Bring F&orward");
	appendItem(arrange, Cmd_SendBackward, L"Send B&ackward");
	appendItem(arrange, Cmd_SendToBack, L"Send to &Back");
	HMENU align = popup(modify, L"Ali&gn");
	appendItem(align, Cmd_AlignLeft, L"&Left");
	appendItem(align, Cmd_AlignCenterH, L"Hori&zontal Center");
	appendItem(align, Cmd_AlignRight, L"&Right");
	appendItem(align, Cmd_AlignTop, L"&Top");
	appendItem(align, Cmd_AlignCenterV, L"&Vertical Center");
	appendItem(align, Cmd_AlignBottom, L"&Bottom");
	separator(align);
	appendItem(align, Cmd_AlignToStage, L"To &Stage");

	HMENU text = popup(bar, L"&Text");
	HMENU textAlign = popup(text, L"&Align");
	appendItem(textAlign, Cmd_TextAlignLeft, L"Align &Left");
	appendItem(textAlign, Cmd_TextAlignCenter, L"Align &Center");
	appendItem(textAlign, Cmd_TextAlignRight, L"Align &Right");
	appendItem(text, Cmd_TextEdit, L"&Edit Text...");

	HMENU commands = popup(bar, L"&Commands");
	appendItem(commands, Cmd_VerifyRoundTrip, L"&Verify Round Trip");
	appendItem(commands, Cmd_DocumentReport, L"Document &Report");
	separator(commands);
	appendItem(commands, Cmd_EditActionScript, L"Edit &ActionScript...");
	separator(commands);
	appendItem(commands, Cmd_ReloadLibraries, L"Re&load Libraries");
	appendItem(commands, Cmd_LocateLibraries, L"&Locate Library...");
	appendItem(commands, Cmd_ClearLibraryPaths, L"&Forget Library Locations");

	HMENU control = popup(bar, L"C&ontrol");
	appendItem(control, Cmd_Play, L"&Play");
	appendItem(control, Cmd_Rewind, L"&Rewind");
	appendItem(control, Cmd_GotoEnd, L"Go To &End");
	appendItem(control, Cmd_StepForward, L"Step &Forward One Frame");
	appendItem(control, Cmd_StepBackward, L"Step &Backward One Frame");
	separator(control);
	appendItem(control, Cmd_TestMovie, L"&Test Movie");
	separator(control);
	appendItem(control, Cmd_LoopPlayback, L"&Loop Playback");

	HMENU debug = popup(bar, L"&Debug");
	appendItem(debug, Cmd_ValidateReferences, L"&Validate References");
	appendItem(debug, Cmd_DumpHeader, L"Dump &Header");
	separator(debug);
	appendItem(debug, Cmd_ClearOutput, L"&Clear Output");

	m_windowMenu = popup(bar, L"&Window");
	appendItem(m_windowMenu, Cmd_HidePanels, L"&Hide Panels");
	separator(m_windowMenu);
	m_workspaceMenu = popup(m_windowMenu, L"&Workspaces");
	separator(m_windowMenu);
	for (int i = 0; i < (int)(sizeof(kPanelMenu) / sizeof(kPanelMenu[0])); ++i)
		appendItem(m_windowMenu, Cmd_PanelBase + i, kPanelMenu[i].title);
	m_windowFixed = GetMenuItemCount(m_windowMenu);

	HMENU help = popup(bar, L"&Help");
	appendItem(help, Cmd_Welcome, L"&Welcome Screen");
	appendItem(help, Cmd_ShortcutHelp, L"&Keyboard Shortcuts");
	separator(help);
	appendItem(help, Cmd_About, L"&About LCE UI Editor");

	m_commandNames[Cmd_ResetWorkspace] = L"Reset Workspace";
	m_commandNames[Cmd_NewWorkspace] = L"New Workspace";
	m_commandNames[Cmd_ManageWorkspaces] = L"Manage Workspaces";
	return bar;
}

void Editor::initMenu(HMENU menu)
{
	if (menu == m_recentMenu)
	{
		clearMenu(menu, 0);
		std::vector<std::wstring> files = recentFiles();
		for (int i = 0; i < (int)files.size(); ++i)
		{
			std::wstring caption = L"&" + std::to_wstring((i + 1) % 10) + L"  " + files[i];
			size_t bar = caption.find(L'|');
			if (bar != std::wstring::npos)
				caption.replace(bar, 1, L" › ");
			AppendMenuW(menu, MF_STRING, Cmd_RecentBase + i, caption.c_str());
		}
		if (files.empty())
			AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"(Empty)");
		separator(menu);
		AppendMenuW(menu, MF_STRING | (files.empty() ? MF_GRAYED : 0), Cmd_ClearRecent, L"&Clear Recent");
		return;
	}
	if (menu == m_workspaceMenu)
	{
		fillWorkspaceMenu(menu);
		return;
	}
	if (menu == m_windowMenu)
	{
		clearMenu(menu, m_windowFixed);
		if (!m_documents.empty())
			separator(menu);
		for (int i = 0; i < (int)m_documents.size() && Cmd_DocumentBase + i <= Cmd_DocumentLast; ++i)
		{
			std::wstring caption = widen(m_documents[i]->displayName()) + (m_documents[i]->dirty ? L"*" : L"");
			AppendMenuW(menu, MF_STRING, Cmd_DocumentBase + i, caption.c_str());
		}
	}

	int count = GetMenuItemCount(menu);
	for (int i = 0; i < count; ++i)
	{
		UINT id = GetMenuItemID(menu, i);
		if (id == 0 || id == (UINT)-1)
			continue;
		EnableMenuItem(menu, i, MF_BYPOSITION | (enabled((int)id) ? MF_ENABLED : MF_GRAYED));
		CheckMenuItem(menu, i, MF_BYPOSITION | (checked((int)id) ? MF_CHECKED : MF_UNCHECKED));
	}
}

bool Editor::enabled(int id) const
{
	Document *doc = document();
	if ((id >= Cmd_ToolSelection && id <= Cmd_ToolEraser) || (id >= Cmd_RecentBase && id <= Cmd_RecentLast) || (id >= Cmd_PanelBase && id <= Cmd_PanelLast) ||
		(id >= Cmd_WorkspaceBase && id <= Cmd_WorkspaceLast) || (id >= Cmd_DocumentBase && id <= Cmd_DocumentLast))
		return true;

	switch (id)
	{
	case Cmd_New:
	case Cmd_NewSwf:
	case Cmd_Open:
	case Cmd_OpenArchive:
	case Cmd_Exit:
	case Cmd_ClearRecent:
	case Cmd_About:
	case Cmd_ShortcutHelp:
	case Cmd_Welcome:
	case Cmd_ResetWorkspace:
	case Cmd_NewWorkspace:
	case Cmd_ManageWorkspaces:
	case Cmd_HidePanels:
	case Cmd_ClearOutput:
	case Cmd_ClearLibraryPaths:
	case Cmd_ShowMissing:
	case Cmd_ShowGrid:
	case Cmd_ShowPasteboard:
	case Cmd_ShowBounds:
	case Cmd_AlignToStage:
	case Cmd_LoopPlayback:
	case Cmd_TransformAllFrames:
	case Cmd_SwapColors:
	case Cmd_DefaultColors:
		return true;
	case Cmd_Save:
		return doc && (doc->dirty || (doc->path.empty() && !doc->fromArchive()));
	case Cmd_SaveAll:
		return std::any_of(m_documents.begin(), m_documents.end(), [](const std::unique_ptr<Document> &d) { return d->dirty; });
	case Cmd_Revert:
		return doc && doc->dirty && !doc->original.empty();
	case Cmd_EditActionScript:
		return doc && doc->format == fui::SourceFormat::Swf && doc->file.swf != nullptr;
	case Cmd_Undo:
		return doc && doc->canUndo();
	case Cmd_Redo:
		return doc && doc->canRedo();
	case Cmd_Cut:
	case Cmd_Copy:
	case Cmd_Duplicate:
	case Cmd_ConvertToSymbol:
	case Cmd_Delete:
	case Cmd_ScaleRotate:
	case Cmd_Rotate90CW:
	case Cmd_Rotate90CCW:
	case Cmd_FlipHorizontal:
	case Cmd_FlipVertical:
	case Cmd_RemoveTransform:
	case Cmd_BringToFront:
	case Cmd_BringForward:
	case Cmd_SendBackward:
	case Cmd_SendToBack:
		return hasInstances(doc);
	case Cmd_AlignLeft:
	case Cmd_AlignCenterH:
	case Cmd_AlignRight:
	case Cmd_AlignTop:
	case Cmd_AlignCenterV:
	case Cmd_AlignBottom:
		return hasInstances(doc) && (m_alignToStage || doc->selection.size() > 1);
	case Cmd_InstanceName:
		return hasInstances(doc) && doc->selection.size() == 1;
	case Cmd_EditSymbol:
		return doc && selectedTimeline(*doc) > 0;
	case Cmd_EditDocument:
	case Cmd_ExitSymbol:
		return doc && !doc->contexts.empty();
	case Cmd_Paste:
	case Cmd_PasteInPlace:
		return doc && !m_clipboard.empty() && m_clipboardFile == &doc->file;
	case Cmd_BreakApart:
		return hasInstances(doc) && std::any_of(doc->selection.begin(), doc->selection.end(), [doc](int depth) {
			fui::Instance *child = doc->childAtDepth(depth);
			return child && child->isTimeline() && !child->children.empty();
		});
	case Cmd_PasteFrames:
		return doc && doc->activeDepth >= 0 && !m_frameClipboard.empty() && m_frameClipboardFile == &doc->file;
	case Cmd_SelectAllFrames:
		return doc && !doc->layers().empty();
	case Cmd_DeleteLayer:
	case Cmd_InsertKeyframe:
	case Cmd_InsertBlankKeyframe:
	case Cmd_ClearKeyframe:
	case Cmd_CopyFrames:
	case Cmd_CutFrames:
		return doc && doc->activeDepth >= 0;
	case Cmd_RemoveFrames:
		return doc && doc->frameCount() > 1;
	case Cmd_RenameSymbol:
		return doc && doc->selectionKind == SelectionKind::LibraryItem && doc->libraryItem.file == &doc->file && doc->libraryItem.symbol >= 0;
	case Cmd_ImportImage:
		return doc && !doc->file.bitmaps.empty();
	case Cmd_ExportImage:
		return doc && (!doc->file.bitmaps.empty() || selectedBitmap(doc) >= 0);
	case Cmd_ExportAllImages:
		return doc && !doc->file.bitmaps.empty();
	case Cmd_TextAlignLeft:
	case Cmd_TextAlignCenter:
	case Cmd_TextAlignRight:
	case Cmd_TextEdit:
		return selectedText(doc) >= 0;
	case Cmd_LocateLibraries:
		return doc && doc->libraries.count() > 0;
	case Cmd_NextDocument:
	case Cmd_PreviousDocument:
		return m_documents.size() > 1;
	case Cmd_GotoEnd:
	case Cmd_StepForward:
		return doc && doc->frameCount() > 1;
	}
	return doc != nullptr;
}

bool Editor::checked(int id) const
{
	if (id >= Cmd_PanelBase && id <= Cmd_PanelLast)
	{
		int index = id - Cmd_PanelBase;
		return index < (int)(sizeof(kPanelMenu) / sizeof(kPanelMenu[0])) && m_dock.isVisible(kPanelMenu[index].id);
	}
	if (id >= Cmd_WorkspaceBase && id <= Cmd_WorkspaceLast)
	{
		std::vector<std::wstring> names = workspaceNames();
		int index = id - Cmd_WorkspaceBase;
		return index < (int)names.size() && sameText(names[index], m_workspace);
	}
	if (id >= Cmd_DocumentBase && id <= Cmd_DocumentLast)
		return id - Cmd_DocumentBase == m_active;
	if (id >= Cmd_ToolSelection && id <= Cmd_ToolEraser)
		return m_tool == (Tool)(id - Cmd_ToolSelection);

	Document *doc = document();
	int textIndex = selectedText(doc);
	switch (id)
	{
	case Cmd_ShowMissing: return m_showMissing;
	case Cmd_ShowGrid: return m_showGrid;
	case Cmd_ShowPasteboard: return m_showPasteboard;
	case Cmd_ShowBounds: return m_showBounds;
	case Cmd_AlignToStage: return m_alignToStage;
	case Cmd_LoopPlayback: return m_loop;
	case Cmd_TransformAllFrames: return edits::transformWholeInstance;
	case Cmd_HidePanels: return m_panelsHidden;
	case Cmd_Play: return m_playing && !m_wholeMovie;
	case Cmd_TestMovie: return m_playing && m_wholeMovie;
	case Cmd_TextAlignLeft: return textIndex >= 0 && doc->file.edittexts[textIndex].alignment == 0;
	case Cmd_TextAlignRight: return textIndex >= 0 && doc->file.edittexts[textIndex].alignment == 1;
	case Cmd_TextAlignCenter: return textIndex >= 0 && doc->file.edittexts[textIndex].alignment == 2;
	}
	return false;
}

void Editor::command(int id)
{
	Document *doc = document();
	if (!enabled(id))
	{
		if (id != Cmd_Play && id != Cmd_StepForward && id != Cmd_StepBackward)
			MessageBeep(MB_OK);
		return;
	}

	if (id >= Cmd_ToolSelection && id <= Cmd_ToolEraser)
	{
		setTool((Tool)(id - Cmd_ToolSelection));
		return;
	}
	if (id >= Cmd_RecentBase && id <= Cmd_RecentLast)
	{
		std::vector<std::wstring> files = recentFiles();
		int index = id - Cmd_RecentBase;
		if (index < (int)files.size())
			openPath(files[index]);
		return;
	}
	if (id >= Cmd_PanelBase && id <= Cmd_PanelLast)
	{
		int index = id - Cmd_PanelBase;
		if (index >= (int)(sizeof(kPanelMenu) / sizeof(kPanelMenu[0])))
			return;
		if (m_dock.isVisible(kPanelMenu[index].id))
			m_dock.hidePanel(kPanelMenu[index].id);
		else
			m_dock.showPanel(kPanelMenu[index].id);
		return;
	}
	if (id >= Cmd_WorkspaceBase && id <= Cmd_WorkspaceLast)
	{
		std::vector<std::wstring> names = workspaceNames();
		int index = id - Cmd_WorkspaceBase;
		if (index < (int)names.size())
			applyWorkspace(names[index], false);
		return;
	}
	if (id >= Cmd_DocumentBase && id <= Cmd_DocumentLast)
	{
		activate(id - Cmd_DocumentBase);
		return;
	}

	switch (id)
	{
	case Cmd_New:
		newDocument();
		break;
	case Cmd_NewSwf:
		newDocument(true);
		break;
	case Cmd_Open:
		openPath(dialogs::openFile(m_hwnd, L"Open", kOpenFilter, setting(L"Editor", L"LastDirectory")));
		break;
	case Cmd_OpenArchive:
	{
		std::wstring path = dialogs::openFile(m_hwnd, L"Open from Archive", kArchiveFilter, setting(L"Editor", L"LastDirectory"));
		if (!path.empty())
			openArchive(path);
		break;
	}
	case Cmd_Close:
		closeDocument(m_active);
		break;
	case Cmd_CloseAll:
		closeAll();
		break;
	case Cmd_Save:
		saveDocument(*doc, false);
		break;
	case Cmd_SaveAs:
		saveDocument(*doc, true);
		break;
	case Cmd_SaveAll:
		for (const auto &each : m_documents)
		{
			if (each->dirty && !saveDocument(*each, false))
				break;
		}
		break;
	case Cmd_Revert:
	{
		if (dialogs::ask(m_hwnd, L"Revert \"" + widen(doc->displayName()) + L"\" to the last saved version?", MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
			break;
		beginEdit();
		std::string error;
		if (!fui::loadDocument(doc->original, doc->displayName(), doc->format, doc->file, &error))
		{
			doc->undo();
			dialogs::error(m_hwnd, L"Could not revert: " + widen(error));
			break;
		}
		doc->contexts.clear();
		doc->clearSelection();
		doc->dirty = false;
		reloadLibraries(*doc);
		notify(Change_All);
		break;
	}
	case Cmd_ImportImage:
	{
		int index = selectedBitmap(doc);
		if (index < 0 || doc->libraryItem.file != &doc->file)
		{
			std::vector<std::wstring> names;
			for (int i = 0; i < (int)doc->file.bitmaps.size(); ++i)
				names.push_back(widen(doc->file.objectDisplayName(fui::ObjectType::Bitmap, i)));
			index = dialogs::pickEntry(m_hwnd, L"Replace Bitmap", L"Choose the bitmap to replace:", names);
		}
		if (index >= 0)
			replaceBitmap(*doc, index);
		break;
	}
	case Cmd_ExportImage:
	{
		int index = selectedBitmap(doc);
		if (index >= 0)
		{
			exportBitmap(*doc->libraryItem.file, index);
			break;
		}
		std::vector<std::wstring> names;
		for (int i = 0; i < (int)doc->file.bitmaps.size(); ++i)
			names.push_back(widen(doc->file.objectDisplayName(fui::ObjectType::Bitmap, i)));
		index = dialogs::pickEntry(m_hwnd, L"Export Bitmap", L"Choose the bitmap to export:", names);
		if (index >= 0)
			exportBitmap(doc->file, index);
		break;
	}
	case Cmd_ExportAllImages:
		exportAllBitmaps(doc->file);
		break;
	case Cmd_ExportFrame:
		exportFrame(*doc);
		break;
	case Cmd_DocumentSettings:
		documentSettings(*doc);
		break;
	case Cmd_Exit:
		PostMessageW(m_hwnd, WM_CLOSE, 0, 0);
		break;
	case Cmd_ClearRecent:
		for (int i = 0; i < kMaxRecent; ++i)
			setSetting(L"Recent", L"File" + std::to_wstring(i), std::wstring());
		break;

	case Cmd_Undo:
		stopPlayback();
		doc->undo();
		notify(Change_All);
		break;
	case Cmd_Redo:
		stopPlayback();
		doc->redo();
		notify(Change_All);
		break;
	case Cmd_Delete:
		beginEdit();
		edits::removeSelection(*doc);
		edited(Change_Selection | Change_Frame);
		break;
	case Cmd_Cut:
	case Cmd_Copy:
		m_clipboard = edits::copySelection(*doc);
		m_clipboardFile = &doc->file;
		m_pasteCount = 0;
		if (id == Cmd_Cut)
		{
			beginEdit();
			edits::removeSelection(*doc);
			edited(Change_Selection | Change_Frame);
		}
		break;
	case Cmd_Paste:
	case Cmd_PasteInPlace:
	case Cmd_Duplicate:
	{
		std::vector<fui::TimelineEvent> events = id == Cmd_Duplicate ? edits::copySelection(*doc) : m_clipboard;
		float offset = id == Cmd_PasteInPlace ? 0.0f : id == Cmd_Duplicate ? 10.0f : 10.0f * ++m_pasteCount;
		beginEdit();
		std::vector<int> depths = edits::paste(*doc, events, offset, offset);
		if (!depths.empty())
			doc->select(depths);
		edited(Change_Selection | Change_Frame);
		break;
	}
	case Cmd_ConvertToSymbol:
	{
		std::wstring name = L"Symbol " + std::to_wstring(doc->file.symbols.size() + 1);
		if (!dialogs::input(m_hwnd, L"Convert to Symbol", L"Name:", name) || name.empty())
			break;
		if (doc->file.findSymbol(narrow(name)) >= 0)
		{
			dialogs::error(m_hwnd, L"A symbol named \"" + name + L"\" already exists.");
			break;
		}
		beginEdit();
		int depth = edits::convertToSymbol(*doc, m_renderer, narrow(name));
		if (depth >= 0)
			doc->select({ depth });
		edited(Change_Selection | Change_Frame | Change_Library);
		break;
	}
	case Cmd_BreakApart:
	{
		std::vector<int> selection = doc->selection;
		std::vector<int> result;
		beginEdit();
		for (int depth : selection)
		{
			std::vector<int> parts = edits::breakApart(*doc, depth);
			result.insert(result.end(), parts.begin(), parts.end());
		}
		if (result.empty())
			doc->clearSelection();
		else
			doc->select(result);
		edited(Change_Selection | Change_Frame);
		break;
	}
	case Cmd_CopyFrames:
	case Cmd_CutFrames:
	{
		int first = doc->rangeFirst();
		int last = doc->rangeLast();
		std::vector<int> depths = doc->rangeDepths();
		int target = doc->targetFrame;
		m_frameClipboard = edits::copyFrames(*doc, first, last, depths);
		m_frameClipboardDepths = depths;
		m_frameClipboardFile = &doc->file;
		if (id == Cmd_CutFrames)
		{
			beginEdit();
			edits::clearFrames(*doc, first, last, depths);
			doc->targetFrame = target;
			edited(Change_Frame | Change_Selection);
		}
		doc->targetFrame = target;
		break;
	}
	case Cmd_PasteFrames:
	{
		std::vector<int> range = doc->rangeDepths();
		int first = doc->rangeFirst();
		int offset = range.front() - m_frameClipboardDepths.front();
		beginEdit();
		edits::pasteFrames(*doc, m_frameClipboard, m_frameClipboardDepths, first, offset);
		doc->selectFrame(first, range.front());
		doc->selectFrame(first + (int)m_frameClipboard.size() - 1, m_frameClipboardDepths.back() + offset, true);
		edited(Change_Frame | Change_Selection);
		break;
	}
	case Cmd_SelectAllFrames:
	{
		std::vector<int> depths = doc->layers();
		doc->selectFrame(0, depths.front());
		doc->selectFrame(doc->frameCount() - 1, depths.back(), true);
		notify(Change_Selection | Change_Frame);
		break;
	}
	case Cmd_SelectAll:
	{
		std::vector<int> depths;
		if (doc->scene)
		{
			for (const auto &child : doc->scene->children)
			{
				if (!doc->lockedLayers().count(child->depth) && !doc->hiddenLayers().count(child->depth))
					depths.push_back(child->depth);
			}
		}
		doc->select(depths);
		notify(Change_Selection);
		break;
	}
	case Cmd_Deselect:
		doc->clearSelection();
		notify(Change_Selection);
		break;
	case Cmd_FindSymbol:
		findSymbol(*doc);
		break;
	case Cmd_EditSymbol:
		editSymbol(selectedTimeline(*doc));
		break;
	case Cmd_EditDocument:
		stopPlayback();
		doc->exitTo(0);
		notify(Change_All);
		break;
	case Cmd_ExitSymbol:
		stopPlayback();
		doc->exitTo((int)doc->contexts.size() - 1);
		notify(Change_All);
		break;

	case Cmd_ZoomIn:
	case Cmd_ZoomOut:
	case Cmd_Zoom100:
	case Cmd_Zoom200:
	case Cmd_Zoom400:
	case Cmd_ZoomFit:
	case Cmd_ShowAll:
		if (StagePanel *target = stage())
		{
			if (id == Cmd_ZoomIn)
				target->zoomStep(1);
			else if (id == Cmd_ZoomOut)
				target->zoomStep(-1);
			else if (id == Cmd_Zoom100)
				target->setZoom(1.0);
			else if (id == Cmd_Zoom200)
				target->setZoom(2.0);
			else if (id == Cmd_Zoom400)
				target->setZoom(4.0);
			else if (id == Cmd_ZoomFit)
				target->fitStage();
			else
				target->showAll();
		}
		break;
	case Cmd_ShowMissing:
		m_showMissing = !m_showMissing;
		m_renderer.setShowMissing(m_showMissing);
		notify(Change_View);
		break;
	case Cmd_ShowGrid:
		m_showGrid = !m_showGrid;
		notify(Change_View);
		break;
	case Cmd_ShowPasteboard:
		m_showPasteboard = !m_showPasteboard;
		notify(Change_View);
		break;
	case Cmd_ShowBounds:
		m_showBounds = !m_showBounds;
		notify(Change_View);
		break;

	case Cmd_NewSymbol:
	{
		std::wstring name = L"Symbol " + std::to_wstring(doc->file.symbols.size() + 1);
		if (!dialogs::input(m_hwnd, L"Create New Symbol", L"Name:", name) || name.empty())
			break;
		if (doc->file.findSymbol(narrow(name)) >= 0)
		{
			dialogs::error(m_hwnd, L"A symbol named \"" + name + L"\" already exists.");
			break;
		}
		beginEdit();
		int index = edits::newSymbol(*doc, narrow(name));
		edited(Change_Library);
		editSymbol(index);
		break;
	}
	case Cmd_NewLayer:
	{
		int depth = fui::nextFreeDepth(doc->timeline());
		for (int extra : doc->extraLayers())
			depth = std::max(depth, extra + 1);
		doc->extraLayers().insert(depth);
		doc->activeDepth = depth;
		notify(Change_Frame | Change_Content);
		break;
	}
	case Cmd_DeleteLayer:
		beginEdit();
		fui::removeLayer(doc->timeline(), doc->activeDepth);
		doc->extraLayers().erase(doc->activeDepth);
		doc->clearSelection();
		doc->activeDepth = -1;
		edited(Change_Frame | Change_Selection);
		break;
	case Cmd_InsertFrame:
	{
		int first = doc->rangeFirst();
		int last = doc->rangeLast();
		int target = doc->targetFrame;
		beginEdit();
		if (last >= doc->frameCount())
			fui::ensureFrameCount(doc->timeline(), last + 1);
		else
			fui::insertFrames(doc->timeline(), last, last - first + 1);
		doc->setFrame(target);
		doc->targetFrame = target;
		edited(Change_Frame);
		break;
	}
	case Cmd_RemoveFrames:
	{
		int first = doc->rangeFirst();
		int count = std::min(std::min(doc->rangeLast(), doc->frameCount() - 1) - first + 1, doc->frameCount() - 1);
		if (first >= doc->frameCount() || count <= 0)
		{
			MessageBeep(MB_OK);
			break;
		}
		beginEdit();
		fui::removeFrames(doc->timeline(), first, count);
		if (doc->selectionKind == SelectionKind::Frame && doc->activeDepth >= 0)
			doc->selectFrame(std::min(first, doc->frameCount() - 1), doc->activeDepth);
		else
			doc->setFrame(first);
		edited(Change_Frame | Change_Selection);
		break;
	}
	case Cmd_InsertKeyframe:
	case Cmd_InsertBlankKeyframe:
	case Cmd_ClearKeyframe:
	{
		int first = doc->rangeFirst();
		int last = doc->rangeLast();
		std::vector<int> depths = doc->rangeDepths();
		fui::Timeline &timeline = doc->timeline();
		auto eligible = [&](int depth, int f) {
			if (id == Cmd_ClearKeyframe)
			{
				fui::CellState state = fui::cellState(timeline, depth, f);
				return state == fui::CellState::Keyframe || state == fui::CellState::BlankKeyframe;
			}
			if (f >= doc->frameCount())
				return fui::isOccupied(timeline, depth, f);
			return fui::cellState(timeline, depth, f) == fui::CellState::Span;
		};
		bool any = false;
		for (int depth : depths)
		{
			for (int f = first; f <= last; ++f)
				any = any || eligible(depth, f);
		}
		if (!any)
		{
			MessageBeep(MB_OK);
			break;
		}
		int savedFrame = doc->frame;
		int target = doc->targetFrame;
		beginEdit();
		for (int depth : depths)
		{
			for (int f = first; f <= last; ++f)
			{
				if (!eligible(depth, f))
					continue;
				if (id == Cmd_ClearKeyframe)
				{
					fui::clearKeyframe(timeline, depth, f);
				}
				else if (id == Cmd_InsertBlankKeyframe)
				{
					fui::insertBlankKeyframe(timeline, depth, f);
				}
				else
				{
					fui::ensureFrameCount(timeline, f + 1);
					doc->setFrame(f);
					fui::Instance *child = doc->childAtDepth(depth);
					fui::insertKeyframe(timeline, depth, f, child ? child->matrix : fui::Matrix::identity(),
						child ? child->colorTransform : fui::ColorTransform::identity());
				}
			}
		}
		fui::ensureFrameCount(timeline, last + 1);
		doc->setFrame(id == Cmd_ClearKeyframe ? savedFrame : target);
		doc->targetFrame = target;
		edited(Change_Frame | Change_Selection);
		break;
	}
	case Cmd_FrameLabel:
	{
		std::wstring label = widen(doc->timeline().frames[doc->frame].label());
		if (!dialogs::input(m_hwnd, L"Frame Label", L"Label for frame " + std::to_wstring(doc->frame + 1) + L":", label))
			break;
		beginEdit();
		fui::setFrameLabel(doc->timeline(), doc->frame, narrow(label));
		edited(Change_Frame);
		break;
	}
	case Cmd_AddAction:
		m_dock.showPanel(L"actions");
		break;
	case Cmd_AddImport:
	{
		std::wstring name;
		if (!dialogs::input(m_hwnd, L"Add Library Import",
			doc->format == fui::SourceFormat::Swf ? L"Library file name (for example skinHD.swf):" : L"Library file name (for example skinHD.fui):", name) || name.empty())
			break;
		beginEdit();
		edits::addImport(*doc, narrow(name));
		edited(Change_Library);
		reloadLibraries(*doc);
		break;
	}

	case Cmd_RenameSymbol:
	{
		std::wstring name = widen(doc->file.symbolName(doc->libraryItem.symbol));
		if (!dialogs::input(m_hwnd, L"Rename Symbol", L"Name:", name) || name.empty())
			break;
		if (doc->file.findSymbol(narrow(name)) >= 0)
		{
			dialogs::error(m_hwnd, L"A symbol named \"" + name + L"\" already exists.");
			break;
		}
		beginEdit();
		edits::renameSymbol(*doc, doc->libraryItem.symbol, narrow(name));
		edited(Change_Library);
		break;
	}
	case Cmd_InstanceName:
	{
		fui::Instance *child = doc->childAtDepth(doc->selection[0]);
		std::wstring name = child ? widen(child->name) : std::wstring();
		if (!dialogs::input(m_hwnd, L"Instance Name", L"Name:", name))
			break;
		beginEdit();
		edits::setInstanceName(*doc, doc->selection[0], narrow(name));
		edited(Change_Selection);
		break;
	}
	case Cmd_ScaleRotate:
		scaleRotate(*doc);
		break;
	case Cmd_Rotate90CW:
	case Cmd_Rotate90CCW:
	case Cmd_FlipHorizontal:
	case Cmd_FlipVertical:
	{
		fui::Matrix operation = id == Cmd_Rotate90CW ? fui::Matrix::rotation(kPi * 0.5f)
			: id == Cmd_Rotate90CCW ? fui::Matrix::rotation(-kPi * 0.5f)
			: id == Cmd_FlipHorizontal ? fui::Matrix::scaling(-1.0f, 1.0f)
			: fui::Matrix::scaling(1.0f, -1.0f);
		beginEdit();
		transformAroundCenter(*doc, m_renderer, operation);
		edited(Change_Selection);
		break;
	}
	case Cmd_RemoveTransform:
		beginEdit();
		edits::transformSelection(*doc, [](const fui::Matrix &m) { return fui::Matrix::translation(m.translateX, m.translateY); });
		edited(Change_Selection);
		break;
	case Cmd_BringToFront:
	case Cmd_BringForward:
	case Cmd_SendBackward:
	case Cmd_SendToBack:
		beginEdit();
		edits::arrange(*doc, id);
		edited(Change_Selection | Change_Frame);
		break;
	case Cmd_AlignLeft:
	case Cmd_AlignCenterH:
	case Cmd_AlignRight:
	case Cmd_AlignTop:
	case Cmd_AlignCenterV:
	case Cmd_AlignBottom:
		beginEdit();
		edits::align(*doc, m_renderer, id, m_alignToStage);
		edited(Change_Selection);
		break;
	case Cmd_AlignToStage:
		m_alignToStage = !m_alignToStage;
		notify(Change_View);
		break;

	case Cmd_TextAlignLeft:
	case Cmd_TextAlignCenter:
	case Cmd_TextAlignRight:
	{
		int index = selectedText(doc);
		beginEdit();
		doc->file.edittexts[index].alignment = id == Cmd_TextAlignLeft ? 0 : id == Cmd_TextAlignRight ? 1 : 2;
		edited(Change_Selection);
		break;
	}
	case Cmd_TextEdit:
	{
		int index = selectedText(doc);
		std::wstring value = widen(fui::fixedString(doc->file.edittexts[index].htmlTextFormat));
		if (!dialogs::input(m_hwnd, L"Edit Text", L"Text (HTML formatting is kept as typed):", value))
			break;
		beginEdit();
		fui::setFixedString(doc->file.edittexts[index].htmlTextFormat, narrow(value));
		edited(Change_Selection);
		break;
	}

	case Cmd_VerifyRoundTrip:
		verifyRoundTrip(*doc);
		break;
	case Cmd_DocumentReport:
		documentReport(*doc);
		break;
	case Cmd_EditActionScript:
		if (doc->format == fui::SourceFormat::Swf && doc->file.swf)
			editActionScript(*doc);
		break;
	case Cmd_ReloadLibraries:
		log(L"Reloading libraries for " + widen(doc->displayName()) + L".");
		reloadLibraries(*doc);
		break;
	case Cmd_LocateLibraries:
	{
		std::vector<std::wstring> names;
		int first = 0;
		for (int i = 0; i < doc->libraries.count(); ++i)
		{
			const LibrarySet::Library &library = doc->libraries.library(i);
			if (!library.loaded && first == 0)
				first = i;
			names.push_back(widen(doc->libraries.label(library)) + (library.loaded ? L"  — " + (library.archivePath.empty() ? library.path : library.archivePath) : L"  — missing"));
		}
		int pick = dialogs::pickEntry(m_hwnd, L"Locate Library", L"Choose the library to locate:", names, first);
		if (pick >= 0)
			locateLibrary(*doc, pick);
		break;
	}
	case Cmd_ClearLibraryPaths:
		WritePrivateProfileStringW(L"Libraries", nullptr, nullptr, settingsPath().c_str());
		WritePrivateProfileStringW(L"LibraryDirs", nullptr, nullptr, settingsPath().c_str());
		log(L"Forgot all remembered library locations.");
		break;

	case Cmd_Play:
		togglePlayback(false);
		break;
	case Cmd_TestMovie:
		togglePlayback(true);
		break;
	case Cmd_Rewind:
		stopPlayback();
		doc->setFrame(0);
		notify(Change_Frame);
		break;
	case Cmd_GotoEnd:
		stopPlayback();
		doc->setFrame(doc->frameCount() - 1);
		notify(Change_Frame);
		break;
	case Cmd_StepForward:
		stepFrame(1);
		break;
	case Cmd_StepBackward:
		stepFrame(-1);
		break;
	case Cmd_LoopPlayback:
		m_loop = !m_loop;
		notify(Change_View);
		break;
	case Cmd_TransformAllFrames:
		edits::transformWholeInstance = !edits::transformWholeInstance;
		log(edits::transformWholeInstance ? L"Transforms now apply to every frame of an instance." : L"Transforms now change only the current keyframe.");
		notify(Change_View);
		break;

	case Cmd_ValidateReferences:
		validateReferences(*doc);
		break;
	case Cmd_DumpHeader:
		dumpHeader(*doc);
		break;
	case Cmd_ClearOutput:
		m_log.clear();
		if (Panel *output = m_dock.panel(L"output"))
			output->refresh(Change_View);
		break;

	case Cmd_ResetWorkspace:
		applyWorkspace(m_workspace, true);
		break;
	case Cmd_NewWorkspace:
	{
		std::wstring name;
		if (!dialogs::input(m_hwnd, L"New Workspace", L"Name:", name) || name.empty())
			break;
		for (wchar_t &c : name)
		{
			if (wcschr(L"<>:\"/\\|?*", c))
				c = L'_';
		}
		saveCustomLayout(name);
		setSetting(L"Layouts", name, std::wstring());
		m_workspace = name;
		m_menuBar.setWorkspace(name);
		break;
	}
	case Cmd_ManageWorkspaces:
	{
		std::vector<std::wstring> custom;
		std::vector<std::wstring> names = workspaceNames();
		custom.assign(names.begin() + (sizeof(kPresets) / sizeof(kPresets[0])), names.end());
		dialogs::manageWorkspaces(m_hwnd, custom,
			[this](const std::wstring &from, const std::wstring &to) {
				std::wstring dir = workspaceDir();
				if (!MoveFileW((dir + L"\\" + from + L".layout").c_str(), (dir + L"\\" + to + L".layout").c_str()))
					return false;
				setSetting(L"Layouts", to, setting(L"Layouts", from));
				setSetting(L"Layouts", from, std::wstring());
				if (sameText(m_workspace, from))
				{
					m_workspace = to;
					m_menuBar.setWorkspace(to);
				}
				return true;
			},
			[this](const std::wstring &name) {
				DeleteFileW((workspaceDir() + L"\\" + name + L".layout").c_str());
				setSetting(L"Layouts", name, std::wstring());
				if (sameText(m_workspace, name))
				{
					m_workspace.clear();
					applyWorkspace(kPresets[0], false);
				}
			});
		break;
	}
	case Cmd_NextDocument:
		activate((m_active + 1) % (int)m_documents.size());
		break;
	case Cmd_PreviousDocument:
		activate((m_active + (int)m_documents.size() - 1) % (int)m_documents.size());
		break;
	case Cmd_HidePanels:
		if (m_panelsHidden)
		{
			m_dock.deserialize(m_hiddenLayout);
			m_panelsHidden = false;
			m_hiddenLayout.clear();
		}
		else
		{
			m_hiddenLayout = m_dock.serialize();
			for (const auto &panel : m_dock.panels())
			{
				if (panel->id() != L"stage")
					m_dock.hidePanel(panel->id());
			}
			m_panelsHidden = true;
		}
		layout();
		break;

	case Cmd_About:
		dialogs::about(m_hwnd);
		break;
	case Cmd_Welcome:
		showWelcome();
		break;
	case Cmd_ShortcutHelp:
	{
		std::vector<std::wstring> entries;
		for (const Accelerator &shortcut : m_shortcuts)
		{
			auto name = m_commandNames.find(shortcut.command);
			if (name != m_commandNames.end())
				entries.push_back(shortcutText(shortcut.command) + L"    " + name->second);
		}
		dialogs::pickEntry(m_hwnd, L"Keyboard Shortcuts", L"Shortcuts follow the Flash Professional defaults where they apply:", entries);
		break;
	}

	case Cmd_SwapColors:
	{
		COLORREF color = m_strokeColor;
		bool enabled = m_strokeEnabled;
		m_strokeColor = m_fillColor;
		m_strokeEnabled = m_fillEnabled;
		setFillColor(color, enabled);
		break;
	}
	case Cmd_DefaultColors:
		m_strokeColor = RGB(0, 0, 0);
		m_strokeEnabled = true;
		setFillColor(RGB(255, 255, 255), true);
		break;
	}
}

bool Editor::exportBitmap(const fui::File &file, int bitmapIndex)
{
	std::vector<uint8_t> data;
	if (!fui::exportBitmap(file, bitmapIndex, data))
	{
		dialogs::error(m_hwnd, L"This bitmap could not be decoded.");
		return false;
	}
	std::wstring extension = widen(fui::exportExtension(file, bitmapIndex));
	std::wstring suggested = sanitize(file.objectDisplayName(fui::ObjectType::Bitmap, bitmapIndex)) + extension;
	bool jpeg = extension == L".jpg";
	std::wstring path = dialogs::saveFile(m_hwnd, L"Export Bitmap", jpeg ? kJpegFilter : kPngFilter, suggested, jpeg ? L"jpg" : L"png");
	if (path.empty())
		return false;
	if (!writeFile(path, data))
	{
		dialogs::error(m_hwnd, L"Could not write \"" + path + L"\".");
		return false;
	}
	log(L"Exported bitmap to " + path + L".");
	return true;
}

bool Editor::replaceBitmap(Document &doc, int bitmapIndex)
{
	std::wstring path = dialogs::openFile(m_hwnd, L"Replace Bitmap", kImageFilter, setting(L"Editor", L"ImageDirectory"));
	if (path.empty())
		return false;
	setSetting(L"Editor", L"ImageDirectory", directoryOf(path));
	std::vector<uint8_t> data;
	if (!readFile(path, data))
	{
		dialogs::error(m_hwnd, L"Could not read \"" + path + L"\".");
		return false;
	}
	fui::File replaced = doc.file;
	std::string error;
	if (!fui::importBitmap(replaced, bitmapIndex, data, &error))
	{
		dialogs::error(m_hwnd, L"Could not import \"" + fileNameOf(path) + L"\".\n\n" + widen(error));
		return false;
	}
	beginEdit();
	doc.file = std::move(replaced);
	m_renderer.trimCache();
	const fui::Bitmap &bitmap = doc.file.bitmaps[bitmapIndex];
	log(L"Replaced " + widen(doc.file.objectDisplayName(fui::ObjectType::Bitmap, bitmapIndex)) + L" with " + fileNameOf(path) +
		L" (" + std::to_wstring(bitmap.width) + L" x " + std::to_wstring(bitmap.height) + L", " + widen(fui::bitmapFormatName(bitmap.format)) + L").");
	edited(Change_Library);
	return true;
}

void Editor::exportAllBitmaps(const fui::File &file)
{
	std::wstring folder = dialogs::chooseFolder(m_hwnd, L"Export All Bitmaps");
	if (folder.empty())
		return;
	int written = 0;
	int failed = 0;
	for (int i = 0; i < (int)file.bitmaps.size(); ++i)
	{
		std::vector<uint8_t> data;
		std::wstring name = sanitize(file.objectDisplayName(fui::ObjectType::Bitmap, i)) + widen(fui::exportExtension(file, i));
		if (fui::exportBitmap(file, i, data) && writeFile(folder + L"\\" + name, data))
			++written;
		else
			++failed;
	}
	log(L"Exported " + std::to_wstring(written) + L" bitmaps to " + folder + (failed ? L" (" + std::to_wstring(failed) + L" failed)." : L"."));
}

void Editor::exportFrame(Document &doc)
{
	fui::Instance *scene = m_playing && m_preview ? m_preview.get() : doc.scene.get();
	if (!scene)
		return;
	fui::Rect rect = edits::stageRect(doc);
	int width = std::max(1, std::min(8192, (int)std::ceil(rect.width())));
	int height = std::max(1, std::min(8192, (int)std::ceil(rect.height())));
	std::wstring suggested = sanitize(doc.libraryName()) + L"_frame" + std::to_wstring(doc.frame + 1) + L".png";
	std::wstring path = dialogs::saveFile(m_hwnd, L"Export Frame", kPngFilter, suggested, L"png");
	if (path.empty())
		return;

	Gdiplus::Bitmap target(width, height, PixelFormat32bppARGB);
	{
		Gdiplus::Graphics g(&target);
		g.Clear(Gdiplus::Color(0, 0, 0, 0));
		g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
		g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
		g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
		m_renderer.drawChildren(g, *scene, fui::Matrix::translation(-rect.minX, -rect.minY), fui::ColorTransform::identity());
	}
	fui::Pixels pixels;
	pixels.width = width;
	pixels.height = height;
	pixels.bgra.resize((size_t)width * height);
	Gdiplus::Rect bounds(0, 0, width, height);
	Gdiplus::BitmapData locked;
	if (target.LockBits(&bounds, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &locked) != Gdiplus::Ok)
	{
		dialogs::error(m_hwnd, L"Could not render the frame.");
		return;
	}
	for (int y = 0; y < height; ++y)
		memcpy(&pixels.bgra[(size_t)y * width], (const uint8_t *)locked.Scan0 + (size_t)y * locked.Stride, (size_t)width * 4);
	target.UnlockBits(&locked);

	if (!writeFile(path, fui::encodePng(pixels)))
	{
		dialogs::error(m_hwnd, L"Could not write \"" + path + L"\".");
		return;
	}
	log(L"Exported frame " + std::to_wstring(doc.frame + 1) + L" to " + path + L".");
}

void Editor::editActionScript(Document &doc)
{
	stopPlayback();
	std::wstring decompiler = scripts::findDecompiler(setting(L"Tools", L"FFDec"));
	if (decompiler.empty())
	{
#ifdef __EMSCRIPTEN__
		dialogs::error(m_hwnd, L"Editing ActionScript needs JPEXS Free Flash Decompiler, which a web page cannot start. Use the Windows version of the editor for this.");
		return;
#endif
		if (dialogs::ask(m_hwnd, L"ActionScript is decompiled and compiled with JPEXS Free Flash Decompiler, which was not found.\n\n"
			L"Locate ffdec-cli.exe in your JPEXS install folder?", MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
			return;
		decompiler = dialogs::openFile(m_hwnd, L"Locate ffdec-cli.exe", L"ffdec-cli.exe\0ffdec-cli.exe\0Programs (*.exe)\0*.exe\0");
		if (decompiler.empty())
			return;
	}
	setSetting(L"Tools", L"FFDec", decompiler);

	std::vector<uint8_t> movie;
	std::string error;
	if (!fui::saveDocument(doc.file, fui::SourceFormat::Swf, movie, &error))
	{
		dialogs::error(m_hwnd, L"Could not prepare the movie for JPEXS.\n\n" + widen(error));
		return;
	}
	scripts::Workspace workspace;
	std::vector<scripts::Script> list;
	log(L"Decompiling ActionScript of " + widen(doc.displayName()) + L" with JPEXS...");
	HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
	bool exported = scripts::exportScripts(decompiler, movie, workspace, list, error);
	SetCursor(previous);
	if (!exported)
	{
		log(L"  " + widen(error));
		dialogs::error(m_hwnd, widen(error));
		return;
	}
	if (list.empty())
	{
		dialogs::error(m_hwnd, L"\"" + widen(doc.displayName()) + L"\" has no ActionScript 3 classes.");
		return;
	}
	log(L"  " + std::to_wstring(list.size()) + L" classes.");

	std::vector<dialogs::TextFile> files;
	for (const scripts::Script &script : list)
		files.push_back({ script.className, widen(script.text), false });
	fui::File result;
	bool applied = dialogs::scriptEditor(m_hwnd, L"ActionScript - " + widen(doc.displayName()), files,
		[&](std::vector<dialogs::TextFile> &edited, std::wstring &message, int &file, int &line) -> bool {
			std::vector<scripts::Script> changed;
			std::vector<int> indices;
			for (size_t i = 0; i < edited.size(); ++i)
				if (edited[i].changed)
				{
					scripts::Script script = list[i];
					script.text = narrow(edited[i].text);
					changed.push_back(script);
					indices.push_back((int)i);
				}
			std::vector<uint8_t> compiled;
			std::string failure;
			int failedScript = -1;
			log(L"Compiling " + std::to_wstring(changed.size()) + L" changed class(es) with JPEXS...");
			if (!scripts::importScripts(decompiler, workspace, changed, compiled, failure, failedScript, line))
			{
				message = widen(failure);
				file = failedScript >= 0 ? indices[failedScript] : -1;
				log(L"  " + message);
				return false;
			}
			result = doc.file;
			if (!fui::replaceScripts(result, compiled, &failure))
			{
				message = widen(failure);
				log(L"  " + message);
				return false;
			}
			return true;
		});
	if (!applied)
		return;
	beginEdit();
	doc.file.swf = result.swf;
	edited(Change_Document);
	log(L"  ActionScript updated. Save to write it into " + widen(doc.displayName()) + L".");
}

void Editor::verifyRoundTrip(Document &doc)
{
	std::vector<uint8_t> saved;
	std::string error;
	fui::File reparsed;
	bool parsed = doc.serialize(saved, &error) && fui::loadDocument(saved, doc.displayName(), doc.format, reparsed, &error);
	std::vector<uint8_t> again;
	bool stable = parsed && fui::saveDocument(reparsed, doc.format, again, nullptr) && again == saved;

	std::wstring report;
	if (doc.original.empty())
	{
		report = L"This document has not been saved yet, so there is nothing on disk to compare against.";
	}
	else if (saved == doc.original)
	{
		report = L"The saved output is byte-identical to the original (" + formatBytes(saved.size()) + L").";
	}
	else
	{
		size_t limit = std::min(saved.size(), doc.original.size());
		size_t offset = 0;
		while (offset < limit && saved[offset] == doc.original[offset])
			++offset;
		wchar_t buffer[160];
		swprintf(buffer, 160, L"The saved output differs from the original at offset 0x%zX (%zu bytes now, %zu bytes originally).", offset, saved.size(), doc.original.size());
		report = buffer;
		if (doc.dirty)
			report += L"\nThe document has unsaved edits, so a difference is expected.";
	}
	report += parsed ? (stable ? L"\nRe-reading the output and saving it again produces the same bytes." : L"\nRe-reading the output and saving it again produces different bytes.")
		: L"\nThe output could not be read back: " + widen(error);

	log(L"Round trip for " + widen(doc.displayName()) + L":");
	log(L"  " + report);
	dialogs::ask(m_hwnd, report, MB_OK | ((saved == doc.original || doc.dirty) && stable ? MB_ICONINFORMATION : MB_ICONWARNING));
}

void Editor::validateReferences(Document &doc)
{
	int problems = 0;
	auto check = [&](const fui::File &file, const std::wstring &name) {
		for (int i = 0; i < (int)file.references.size(); ++i)
		{
			if (!doc.libraries.resolveReference(&file, i).valid())
			{
				log(L"  " + name + L": reference \"" + widen(fui::fixedString(file.references[i].name)) + L"\" does not resolve.");
				++problems;
			}
		}
		for (int t = 0; t < (int)file.timelines.size(); ++t)
		{
			const fui::Timeline &timeline = file.timelines[t];
			for (int f = 0; f < (int)timeline.frames.size(); ++f)
			{
				for (const fui::TimelineEvent &event : timeline.frames[f].events)
				{
					if (!(event.eventType & fui::Event_Place) || (event.eventType & fui::Event_Remove))
						continue;
					int count = objectCount(file, (fui::ObjectType)event.objectType);
					if (count >= 0 && event.index >= count)
					{
						log(L"  " + name + L": " + widen(file.objectDisplayName(fui::ObjectType::Timeline, t)) + L" frame " + std::to_wstring(f + 1) +
							L" places " + widen(fui::objectTypeName((fui::ObjectType)event.objectType)) + L" " + std::to_wstring(event.index) + L", which does not exist.");
						++problems;
					}
				}
			}
		}
		for (int s = 0; s < (int)file.symbols.size(); ++s)
		{
			const fui::Symbol &symbol = file.symbols[s];
			int count = objectCount(file, (fui::ObjectType)symbol.objectType);
			if (count >= 0 && (symbol.index < 0 || symbol.index >= count))
			{
				log(L"  " + name + L": symbol \"" + widen(fui::fixedString(symbol.name)) + L"\" points outside its table.");
				++problems;
			}
		}
	};

	log(L"Validating " + widen(doc.displayName()) + L":");
	check(doc.file, widen(doc.displayName()));
	for (int i = 0; i < doc.libraries.count(); ++i)
	{
		const LibrarySet::Library &library = doc.libraries.library(i);
		if (library.loaded)
		{
			check(library.file, widen(doc.libraries.label(library)));
		}
		else
		{
			log(L"  Library " + widen(doc.libraries.label(library)) + L" is not loaded.");
			++problems;
		}
	}
	log(problems ? L"  " + std::to_wstring(problems) + L" problem(s) found." : L"  No problems found.");
	m_dock.showPanel(L"output");
}

void Editor::dumpHeader(Document &doc)
{
	const fui::Header &h = doc.file.header;
	wchar_t buffer[256];
	log(L"Header of " + widen(doc.displayName()) + L":");
	if (doc.format == fui::SourceFormat::Swf && doc.file.swf)
	{
		const fui::SwfSource &swf = *doc.file.swf;
		swprintf(buffer, 256, L"  SWF version %d, %ls, %g fps, stage x %g..%g, y %g..%g", (int)swf.version,
			swf.compression == 'F' ? L"uncompressed" : L"zlib-compressed", swf.frameRate / 256.0,
			h.frameSize.minX, h.frameSize.maxX, h.frameSize.minY, h.frameSize.maxY);
		log(buffer);
		m_dock.showPanel(L"output");
		return;
	}
	swprintf(buffer, 256, L"  version %u, signature \"%.3S\", %s, unknown 0x%08X, content size %u", h.version, h.signature,
		doc.file.bigEndian ? L"big-endian" : L"little-endian", h.unknown, h.contentSize);
	log(buffer);
	log(L"  swf file name: " + widen(fui::fixedString(h.swfFileName)));
	swprintf(buffer, 256, L"  timelines %d, event names %d, actions %d, shapes %d, shape components %d, verts %d",
		h.timelineCount, h.timelineEventNameCount, h.timelineActionCount, h.shapeCount, h.shapeComponentCount, h.vertCount);
	log(buffer);
	swprintf(buffer, 256, L"  frames %d, events %d, references %d, edit texts %d, symbols %d, bitmaps %d",
		h.timelineFrameCount, h.timelineEventCount, h.referenceCount, h.edittextCount, h.symbolCount, h.bitmapCount);
	log(buffer);
	swprintf(buffer, 256, L"  images size %d, font names %d, imports %d", h.imagesSize, h.fontNameCount, h.importAssetCount);
	log(buffer);
	swprintf(buffer, 256, L"  frame size x %g..%g, y %g..%g", h.frameSize.minX, h.frameSize.maxX, h.frameSize.minY, h.frameSize.maxY);
	log(buffer);
	m_dock.showPanel(L"output");
}

void Editor::documentReport(Document &doc)
{
	const fui::File &file = doc.file;
	size_t frames = 0;
	size_t events = 0;
	for (const fui::Timeline &timeline : file.timelines)
	{
		frames += timeline.frames.size();
		for (const fui::Frame &frame : timeline.frames)
			events += frame.events.size();
	}
	log(L"Report for " + widen(doc.displayName()) + L":");
	log(L"  " + std::to_wstring(file.symbols.size()) + L" symbols, " + std::to_wstring(file.timelines.size()) + L" timelines (" +
		std::to_wstring(frames) + L" frames, " + std::to_wstring(events) + L" events), " + std::to_wstring(file.shapes.size()) + L" shapes");
	log(L"  " + std::to_wstring(file.bitmaps.size()) + L" bitmaps (" + formatBytes(file.imageBlobSize()) + L"), " +
		std::to_wstring(file.edittexts.size()) + L" text fields, " + std::to_wstring(file.fontNames.size()) + L" fonts");
	log(L"  " + std::to_wstring(file.references.size()) + L" references, " + std::to_wstring(file.importAssets.size()) + L" imports, " +
		std::to_wstring(doc.libraries.count() - doc.libraries.missingCount()) + L" of " + std::to_wstring(doc.libraries.count()) + L" libraries loaded");
	for (int i = 0; i < (int)file.importAssets.size(); ++i)
		log(L"    imports " + widen(edits::importDisplayName(doc, i)));
	m_dock.showPanel(L"output");
}

void Editor::findSymbol(Document &doc)
{
	std::vector<std::wstring> names;
	std::vector<LibraryItem> items;
	auto add = [&](const fui::File &file, const std::wstring &source) {
		for (int i = 0; i < (int)file.symbols.size(); ++i)
		{
			LibraryItem item;
			item.file = &file;
			item.symbol = i;
			item.type = (fui::ObjectType)file.symbols[i].objectType;
			item.index = file.symbols[i].index;
			items.push_back(item);
			names.push_back(widen(fui::fixedString(file.symbols[i].name)) + L"  (" + widen(fui::objectTypeName(item.type)) + L", " + source + L")");
		}
	};
	add(doc.file, widen(doc.displayName()));
	for (int i = 0; i < doc.libraries.count(); ++i)
	{
		if (doc.libraries.library(i).loaded)
			add(doc.libraries.library(i).file, widen(doc.libraries.label(doc.libraries.library(i))));
	}
	int pick = dialogs::pickEntry(m_hwnd, L"Find Symbol", L"Symbols in this document and its libraries:", names);
	if (pick < 0)
		return;
	if (!m_dock.isVisible(L"library"))
		m_dock.showPanel(L"library");
	selectLibraryItem(items[pick]);
}

void Editor::documentSettings(Document &doc)
{
	fui::Header &header = doc.file.header;
	std::vector<dialogs::Field> values = {
		{ L"Stage width (px)", number(header.frameSize.width()), true },
		{ L"Stage height (px)", number(header.frameSize.height()), true },
		{ L"Stage left (px)", number(header.frameSize.minX), true },
		{ L"Stage top (px)", number(header.frameSize.minY), true },
		{ L"Preview frame rate (fps)", number(m_frameRate), true },
	};
	bool isFui = doc.format == fui::SourceFormat::Fui;
	if (isFui)
		values.push_back({ L"Source SWF name", widen(fui::fixedString(header.swfFileName)), false });
	if (!dialogs::fields(m_hwnd, L"Document Settings", values))
		return;
	float width = (float)_wtof(values[0].value.c_str());
	float height = (float)_wtof(values[1].value.c_str());
	if (width < 1.0f || height < 1.0f)
	{
		dialogs::error(m_hwnd, L"The stage size must be at least 1 x 1.");
		return;
	}
	setFrameRate(_wtof(values[4].value.c_str()));
	fui::Rect size = { (float)_wtof(values[2].value.c_str()), 0.0f, (float)_wtof(values[3].value.c_str()), 0.0f };
	size.maxX = size.minX + width;
	size.maxY = size.minY + height;
	std::string swfName = isFui ? narrow(values[5].value) : fui::fixedString(header.swfFileName);
	if (memcmp(&size, &header.frameSize, sizeof(size)) == 0 && swfName == fui::fixedString(header.swfFileName))
		return;
	beginEdit();
	fui::Rect &root = doc.file.timelines[0].record.rect;
	if (memcmp(&root, &header.frameSize, sizeof(root)) == 0)
		root = size;
	header.frameSize = size;
	fui::setFixedString(header.swfFileName, swfName);
	edited(Change_View);
}

void Editor::scaleRotate(Document &doc)
{
	std::vector<dialogs::Field> values = {
		{ L"Scale (%)", L"100", true },
		{ L"Rotate (degrees)", L"0", true },
	};
	if (!dialogs::fields(m_hwnd, L"Scale and Rotate", values))
		return;
	float scale = (float)_wtof(values[0].value.c_str()) / 100.0f;
	float degrees = (float)_wtof(values[1].value.c_str());
	if (std::fabs(scale) < 0.0001f)
		return;
	beginEdit();
	transformAroundCenter(doc, m_renderer, fui::Matrix::rotation(degrees * kPi / 180.0f) * fui::Matrix::scaling(scale, scale));
	edited(Change_Selection);
}

void Editor::addPanels()
{
	m_dock.addPanel(createToolsPanel());
	m_dock.addPanel(createTimelinePanel());
	m_dock.addPanel(std::unique_ptr<Panel>(new StagePanel()));
	m_dock.addPanel(createPropertiesPanel());
	m_dock.addPanel(createLibraryPanel());
	m_dock.addPanel(createProjectPanel());
	m_dock.addPanel(createActionsPanel());
	m_dock.addPanel(createAlignPanel());
	m_dock.addPanel(createInfoPanel());
	m_dock.addPanel(createTransformPanel());
	m_dock.addPanel(createColorPanel());
	m_dock.addPanel(createSwatchesPanel());
	m_dock.addPanel(createOutputPanel());
}

void Editor::layout()
{
	if (!m_hwnd || !m_menuBar.hwnd())
		return;
	RECT client;
	GetClientRect(m_hwnd, &client);
	int bar = m_menuBar.height();
	MoveWindow(m_menuBar.hwnd(), 0, 0, client.right, bar, TRUE);
	InvalidateRect(m_menuBar.hwnd(), nullptr, FALSE);
	RECT area = { 0, bar, client.right, std::max<LONG>(bar, client.bottom) };
	m_dock.layout(area);
}

void Editor::updateTitle()
{
	if (!m_hwnd)
		return;
	std::wstring title = kAppTitle;
	if (Document *doc = document())
		title += L" - " + widen(doc->displayName()) + (doc->dirty ? L"*" : L"");
	SetWindowTextW(m_hwnd, title.c_str());
	m_menuBar.setTitle(title);
}

LRESULT Editor::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
	LRESULT result = 0;
	if (m_dock.hostMessage(message, wParam, lParam, result))
		return result;

	switch (message)
	{
	case WM_SIZE:
		layout();
		return 0;
	case WM_NCCALCSIZE:
		if (wParam)
		{
			NCCALCSIZE_PARAMS *params = (NCCALCSIZE_PARAMS *)lParam;
			LONG top = params->rgrc[0].top;
			DefWindowProcW(m_hwnd, message, wParam, lParam);
			params->rgrc[0].top = top;
			if (IsZoomed(m_hwnd))
				params->rgrc[0].top += GetSystemMetrics(SM_CYFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
			return 0;
		}
		break;
	case WM_NCHITTEST:
	{
		LRESULT hit = DefWindowProcW(m_hwnd, message, wParam, lParam);
		if (hit != HTCLIENT)
			return hit;
		POINT point = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
		ScreenToClient(m_hwnd, &point);
		RECT client;
		GetClientRect(m_hwnd, &client);
		int border = GetSystemMetrics(SM_CYFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
		if (!IsZoomed(m_hwnd) && point.y < border)
		{
			if (point.x < border * 2)
				return HTTOPLEFT;
			if (point.x >= client.right - border * 2)
				return HTTOPRIGHT;
			return HTTOP;
		}
		if (point.y < m_menuBar.height())
			return HTCAPTION;
		return hit;
	}
	case WM_GETMINMAXINFO:
	{
		MINMAXINFO *info = (MINMAXINFO *)lParam;
		info->ptMinTrackSize = { theme::scale(640), theme::scale(420) };
		return 0;
	}
	case WM_ERASEBKGND:
	{
		RECT client;
		GetClientRect(m_hwnd, &client);
		theme::fill((HDC)wParam, client, theme::AppBack);
		return 1;
	}
	case WM_COMMAND:
		if (HIWORD(wParam) <= 1)
			command(LOWORD(wParam));
		return 0;
	case WM_INITMENUPOPUP:
		initMenu((HMENU)wParam);
		return 0;
	case WM_SYSCOMMAND:
		if ((wParam & 0xfff0) == SC_KEYMENU && lParam != L' ')
		{
			if (lParam == 0)
				m_menuBar.openMenu(0, true);
			else if (!m_menuBar.openMnemonic((wchar_t)lParam))
				MessageBeep(MB_OK);
			return 0;
		}
		break;
	case WM_TIMER:
		if (wParam == kPlaybackTimer)
			tick();
		return 0;
	case WM_DROPFILES:
	{
		HDROP drop = (HDROP)wParam;
		UINT count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
		std::vector<std::wstring> files;
		for (UINT i = 0; i < count; ++i)
		{
			wchar_t path[MAX_PATH * 4];
			if (DragQueryFileW(drop, i, path, MAX_PATH * 4))
				files.push_back(path);
		}
		DragFinish(drop);
		SetForegroundWindow(m_hwnd);
		for (const std::wstring &file : files)
			openPath(file);
		return 0;
	}
	case WM_CLOSE:
		if (closeAll())
		{
			saveSettings();
			DestroyWindow(m_hwnd);
		}
		return 0;
	case WM_QUERYENDSESSION:
		return std::none_of(m_documents.begin(), m_documents.end(), [](const std::unique_ptr<Document> &d) { return d->dirty; });
	case WM_ENDSESSION:
		if (wParam)
			saveSettings();
		return 0;
	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcW(m_hwnd, message, wParam, lParam);
}

LRESULT CALLBACK Editor::windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	if (message == WM_NCCREATE)
	{
		Editor *editor = (Editor *)((CREATESTRUCTW *)lParam)->lpCreateParams;
		editor->m_hwnd = hwnd;
		SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)editor);
	}
	Editor *editor = (Editor *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
	return editor ? editor->handle(message, wParam, lParam) : DefWindowProcW(hwnd, message, wParam, lParam);
}
