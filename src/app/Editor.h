#pragma once

#include "Document.h"
#include "../fui/Archive.h"
#include "../render/Renderer.h"
#include "../ui/Dock.h"
#include "../ui/MenuBar.h"

#include <windows.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

class StagePanel;

enum class Tool
{
	Selection,
	Transform,
	Hand,
	Zoom,
	Subselection,
	Lasso,
	Pen,
	Text,
	Line,
	Rectangle,
	Oval,
	Pencil,
	Brush,
	PaintBucket,
	Eyedropper,
	Eraser,
};

class Editor
{
public:
	Editor();
	~Editor();

	bool create(HINSTANCE instance, int show, const std::vector<std::wstring> &files);
	int run();
	HWND hwnd() const { return m_hwnd; }

	Document *document() const;
	int documentCount() const { return (int)m_documents.size(); }
	Document &documentAt(int index) const { return *m_documents[index]; }
	int activeIndex() const { return m_active; }
	void activate(int index);

	Renderer &renderer() { return m_renderer; }
	Dock &dock() { return m_dock; }
	StagePanel *stage() const;

	void notify(int changes);
	void command(int id);
	bool enabled(int id) const;
	bool checked(int id) const;
	void beginEdit();
	void edited(int changes);

	void log(const std::wstring &text);
	const std::vector<std::wstring> &logLines() const { return m_log; }

	Tool tool() const { return m_tool; }
	void setTool(Tool tool);
	COLORREF strokeColor() const { return m_strokeColor; }
	COLORREF fillColor() const { return m_fillColor; }
	bool strokeEnabled() const { return m_strokeEnabled; }
	bool fillEnabled() const { return m_fillEnabled; }
	float strokeWidth() const { return m_strokeWidth; }
	float brushSize() const { return m_brushSize; }
	void setStrokeColor(COLORREF color, bool enabled);
	void setFillColor(COLORREF color, bool enabled);
	void setStrokeWidth(float width);
	void setBrushSize(float size);

	bool playing() const { return m_playing; }
	fui::Instance *preview() const { return m_playing ? m_preview.get() : nullptr; }
	void togglePlayback(bool wholeMovie);
	void stopPlayback();
	double frameRate() const { return m_frameRate; }
	void setFrameRate(double fps);

	bool showMissing() const { return m_showMissing; }
	bool showGrid() const { return m_showGrid; }
	bool showPasteboard() const { return m_showPasteboard; }
	bool showBounds() const { return m_showBounds; }
	bool alignToStage() const { return m_alignToStage; }
	void setAlignToStage(bool value) { m_alignToStage = value; }

	const std::wstring &librarySearch() const { return m_librarySearch; }
	void beginLibraryDrag(const LibraryItem &item);
	bool libraryDragActive() const { return m_dragActive; }
	void endLibraryDrag(bool drop);

	bool openPath(const std::wstring &path);
	bool openArchive(const std::wstring &path);
	bool openArchiveEntry(const std::wstring &archivePath, const std::string &entry);
	bool saveDocument(Document &doc, bool saveAs);
	bool closeDocument(int index);
	void newDocument(bool swf = false);

	void reloadLibraries(Document &doc);
	void locateLibrary(Document &doc, int libraryIndex);
	std::shared_ptr<fui::Archive> archive(const std::wstring &path);

	bool exportBitmap(const fui::File &file, int bitmapIndex);
	bool replaceBitmap(Document &doc, int bitmapIndex);
	void exportAllBitmaps(const fui::File &file);

	void editSymbol(int timelineIndex);
	void selectLibraryItem(const LibraryItem &item);

	std::wstring workspace() const { return m_workspace; }
	std::vector<std::wstring> workspaceNames() const;
	void applyWorkspace(const std::wstring &name, bool reset);

private:
	struct Accelerator
	{
		WORD key;
		BYTE flags;
		int command;
	};

	HMENU buildMenu();
	void appendItem(HMENU menu, int command, const std::wstring &text);
	std::wstring shortcutText(int command) const;
	void buildAccelerators();
	void initMenu(HMENU menu);
	void layout();
	void updateTitle();
	void addPanels();
	void addRecent(const std::wstring &path);
	std::vector<std::wstring> recentFiles() const;
	void showWelcome();

	std::wstring settingsPath() const;
	std::wstring workspaceDir() const;
	std::wstring setting(const wchar_t *section, const std::wstring &key, const std::wstring &fallback = std::wstring()) const;
	void setSetting(const wchar_t *section, const std::wstring &key, const std::wstring &value);
	void loadSettings();
	void saveSettings();

	std::string presetLayout(const std::wstring &name) const;
	bool customLayout(const std::wstring &name, std::string &layout) const;
	void saveCustomLayout(const std::wstring &name);
	void fillWorkspaceMenu(HMENU menu) const;
	void workspaceMenu(POINT screen);

	LocateResult locate(Document &doc, const std::string &name, const std::string &requestedBy, LibraryLocation &location);
	bool readLibraryFile(const std::wstring &path, const std::string &name, LibraryLocation &location);
	std::vector<std::wstring> libraryDirectories() const;
	void rememberLibrary(const std::wstring &name, const std::wstring &path);
	bool loadDocument(std::unique_ptr<Document> doc, const std::vector<uint8_t> &data);
	bool confirmClose(Document &doc);
	bool closeAll();

	void tick();
	void stepFrame(int delta);
	void verifyRoundTrip(Document &doc);
	void editActionScript(Document &doc);
	void validateReferences(Document &doc);
	void dumpHeader(Document &doc);
	void documentSettings(Document &doc);
	void scaleRotate(Document &doc);
	void exportFrame(Document &doc);
	void documentReport(Document &doc);
	void findSymbol(Document &doc);

	LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
	static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

	HWND m_hwnd;
	HACCEL m_accelerators;
	std::vector<Accelerator> m_shortcuts;
	std::map<int, std::wstring> m_commandNames;
	MenuBar m_menuBar;
	Dock m_dock;
	Renderer m_renderer;
	std::vector<std::unique_ptr<Document>> m_documents;
	std::map<std::wstring, std::shared_ptr<fui::Archive>> m_archives;
	int m_active;
	int m_untitled;

	std::vector<std::wstring> m_log;
	Tool m_tool;
	COLORREF m_strokeColor;
	COLORREF m_fillColor;
	bool m_strokeEnabled;
	bool m_fillEnabled;
	float m_strokeWidth;
	float m_brushSize;
	std::vector<fui::TimelineEvent> m_clipboard;
	const fui::File *m_clipboardFile;
	int m_pasteCount;
	std::vector<std::vector<fui::TimelineEvent>> m_frameClipboard;
	std::vector<int> m_frameClipboardDepths;
	const fui::File *m_frameClipboardFile;
	bool m_playing;
	bool m_wholeMovie;
	bool m_loop;
	double m_frameRate;
	std::unique_ptr<fui::Instance> m_preview;
	UINT_PTR m_timer;

	bool m_showMissing;
	bool m_showGrid;
	bool m_showPasteboard;
	bool m_showBounds;
	bool m_alignToStage;
	std::wstring m_librarySearch;
	LibraryItem m_dragItem;
	bool m_dragActive;

	std::wstring m_workspace;
	bool m_panelsHidden;
	std::string m_hiddenLayout;
	HMENU m_recentMenu;
	HMENU m_workspaceMenu;
	HMENU m_windowMenu;
	int m_windowFixed;
};

Editor &app();
