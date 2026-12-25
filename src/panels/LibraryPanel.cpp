#include "Panels.h"

#include "../app/Commands.h"
#include "../app/Editor.h"
#include "../app/Util.h"
#include "../render/Renderer.h"
#include "../ui/Theme.h"

#include <windowsx.h>

#include <algorithm>
#include <cwctype>
#include <set>

namespace
{

struct Row
{
	enum class Kind
	{
		Group,
		Folder,
		Item,
		Missing,
	};

	Kind kind = Kind::Item;
	int level = 0;
	std::wstring key;
	std::wstring name;
	std::wstring type;
	std::wstring info;
	theme::Glyph icon = theme::Glyph::None;
	LibraryItem item;
	int library = -1;
	bool open = false;
};

std::wstring lower(std::wstring text)
{
	for (wchar_t &c : text)
		c = (wchar_t)towlower(c);
	return text;
}

theme::Glyph glyphFor(fui::ObjectType type)
{
	switch (type)
	{
	case fui::ObjectType::Timeline: return theme::Glyph::Timeline;
	case fui::ObjectType::Bitmap: return theme::Glyph::Bitmap;
	case fui::ObjectType::Shape: return theme::Glyph::Shape;
	case fui::ObjectType::EditText: return theme::Glyph::Text;
	case fui::ObjectType::Reference: return theme::Glyph::Reference;
	default: return theme::Glyph::Shape;
	}
}

class LibraryPanel : public Panel
{
public:
	LibraryPanel() : Panel(L"library", L"Library"), m_scroll(0), m_pressed(-1), m_pressPoint{}, m_dragging(false), m_dirty(true), m_document(nullptr) {}

	void refresh(int changes) override
	{
		Document *doc = app().document();
		if (changes == Change_Frame && doc == m_document)
			return;
		if (doc != m_document || (changes & (Change_Library | Change_Document | Change_Content)))
		{
			if (doc != m_document)
				m_scroll = 0;
			m_document = doc;
			m_dirty = true;
		}
		invalidate();
	}

	SIZE preferredSize() const override { return { 280, 380 }; }

protected:
	void paint(HDC hdc, const RECT &client) override
	{
		theme::fill(hdc, client, theme::PanelBody);
		if (m_dirty)
			rebuildRows();
		Document *doc = app().document();
		paintPreview(hdc, doc);
		paintColumns(hdc);
		paintRows(hdc, doc);
	}

	LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam) override
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		switch (message)
		{
		case WM_LBUTTONDOWN:
			SetFocus(m_hwnd);
			mouseDown(point);
			return 0;
		case WM_LBUTTONDBLCLK:
			doubleClick(point);
			return 0;
		case WM_MOUSEMOVE:
			mouseMove(point);
			return 0;
		case WM_LBUTTONUP:
			mouseUp();
			return 0;
		case WM_CAPTURECHANGED:
			if ((HWND)lParam != m_hwnd && m_dragging)
			{
				m_dragging = false;
				app().endLibraryDrag(false);
			}
			return 0;
		case WM_SETCURSOR:
			if (m_dragging)
			{
				SetCursor(LoadCursorW(nullptr, IDC_HAND));
				return TRUE;
			}
			break;
		case WM_KEYDOWN:
			if (wParam == VK_ESCAPE && m_dragging)
			{
				m_dragging = false;
				app().endLibraryDrag(false);
				ReleaseCapture();
				return 0;
			}
			if (wParam == VK_UP || wParam == VK_DOWN)
			{
				moveSelection(wParam == VK_UP ? -1 : 1);
				return 0;
			}
			if (wParam == VK_RETURN)
			{
				int index = selectedRow();
				if (index >= 0)
					activateRow(index);
				return 0;
			}
			if (wParam == VK_F2)
			{
				app().command(Cmd_RenameSymbol);
				return 0;
			}
			break;
		case WM_GETDLGCODE:
			return DLGC_WANTARROWS;
		case WM_RBUTTONDOWN:
			contextMenu(point);
			return 0;
		case WM_MOUSEWHEEL:
			m_scroll -= GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA * rowHeight() * 3;
			clampScroll();
			invalidate();
			return 0;
		default:
			break;
		}
		return Panel::handle(message, wParam, lParam);
	}

private:
	int rowHeight() const { return theme::scale(18); }
	int previewHeight() const { return theme::scale(110); }
	int columnsTop() const { return previewHeight(); }
	int rowsTop() const { return previewHeight() + theme::scale(20); }
	int typeColumn() const { return std::max(theme::scale(120), (int)(clientRect().right * 50 / 100)); }
	int infoColumn() const { return typeColumn() + theme::scale(70); }

	bool isOpen(const std::wstring &key, bool byDefault) const { return byDefault != (m_toggled.count(key) != 0); }

	void rebuildRows()
	{
		m_dirty = false;
		m_rows.clear();
		Document *doc = m_document;
		if (!doc)
			return;
		std::wstring filter = lower(app().librarySearch());
		addFile(*doc, doc->file, widen(doc->libraryName()), L"doc", -1, true, filter);
		for (int i = 0; i < doc->libraries.count(); ++i)
		{
			const LibrarySet::Library &library = doc->libraries.library(i);
			std::wstring key = L"lib:" + widen(library.name);
			if (!library.loaded)
			{
				Row row;
				row.kind = Row::Kind::Missing;
				row.name = widen(doc->libraries.label(library));
				row.type = L"Missing";
				row.info = library.error.empty() ? L"Requested by " + widen(doc->libraries.requesterLabel(library)) : widen(library.error);
				row.icon = theme::Glyph::Close;
				row.library = i;
				row.key = key;
				m_rows.push_back(row);
				continue;
			}
			addFile(*doc, library.file, widen(doc->libraries.label(library)), key, i, false, filter);
		}
		clampScroll();
	}

	void addFile(Document &doc, const fui::File &file, const std::wstring &name, const std::wstring &key, int library, bool openByDefault, const std::wstring &filter)
	{
		Row group;
		group.kind = Row::Kind::Group;
		group.name = name;
		group.type = library < 0 ? L"Document" : L"Library";
		group.info = library < 0 ? std::wstring() : (doc.libraries.library(library).path.empty() ? std::wstring() : doc.libraries.library(library).path);
		group.icon = theme::Glyph::Library;
		group.key = key;
		group.library = library;
		group.open = isOpen(key, openByDefault) || !filter.empty();
		size_t groupIndex = m_rows.size();
		m_rows.push_back(group);
		size_t before = m_rows.size();

		struct Folder
		{
			fui::ObjectType type;
			const wchar_t *name;
			int count;
			int first;
		};
		const Folder folders[] = {
			{ fui::ObjectType::Timeline, L"Symbols", (int)file.timelines.size(), 1 },
			{ fui::ObjectType::Bitmap, L"Bitmaps", (int)file.bitmaps.size(), 0 },
			{ fui::ObjectType::Shape, L"Shapes", (int)file.shapes.size(), 0 },
			{ fui::ObjectType::EditText, L"Text", (int)file.edittexts.size(), 0 },
			{ fui::ObjectType::Reference, L"References", (int)file.references.size(), 0 },
		};
		for (const Folder &folder : folders)
		{
			std::vector<Row> items;
			for (int i = folder.first; i < folder.count; ++i)
			{
				Row row;
				row.kind = Row::Kind::Item;
				row.level = 2;
				row.item.file = &file;
				row.item.type = folder.type;
				row.item.index = i;
				row.item.symbol = file.symbolForObject(folder.type, i);
				row.name = widen(row.item.symbol >= 0 ? file.symbolName(row.item.symbol) : file.objectDisplayName(folder.type, i));
				if (!filter.empty() && lower(row.name).find(filter) == std::wstring::npos)
					continue;
				row.type = widen(fui::objectTypeName(folder.type));
				row.info = describe(doc, file, folder.type, i);
				row.icon = glyphFor(folder.type);
				items.push_back(row);
			}
			if (items.empty())
				continue;
			std::sort(items.begin(), items.end(), [](const Row &a, const Row &b) { return lower(a.name) < lower(b.name); });
			Row header;
			header.kind = Row::Kind::Folder;
			header.level = 1;
			header.key = key + L"/" + folder.name;
			header.name = folder.name;
			header.type = L"Folder";
			header.info = std::to_wstring(items.size()) + L" items";
			header.icon = theme::Glyph::Folder;
			header.open = isOpen(header.key, folder.type == fui::ObjectType::Timeline) || !filter.empty();
			if (!group.open)
				continue;
			m_rows.push_back(header);
			if (header.open)
				m_rows.insert(m_rows.end(), items.begin(), items.end());
		}

		if (group.open && !file.fontNames.empty() && filter.empty())
		{
			Row header;
			header.kind = Row::Kind::Folder;
			header.level = 1;
			header.key = key + L"/Fonts";
			header.name = L"Fonts";
			header.type = L"Folder";
			header.info = std::to_wstring(file.fontNames.size()) + L" fonts";
			header.icon = theme::Glyph::Folder;
			header.open = isOpen(header.key, false);
			m_rows.push_back(header);
			if (header.open)
			{
				for (const fui::FontName &font : file.fontNames)
				{
					Row row;
					row.kind = Row::Kind::Item;
					row.level = 2;
					row.name = widen(fui::fixedString(font.fontName));
					row.type = L"Font";
					row.info = L"id " + std::to_wstring(font.id);
					row.icon = theme::Glyph::Font;
					m_rows.push_back(row);
				}
			}
		}
		if (!filter.empty() && m_rows.size() == before)
			m_rows.erase(m_rows.begin() + groupIndex);
	}

	static std::wstring describe(Document &doc, const fui::File &file, fui::ObjectType type, int index)
	{
		switch (type)
		{
		case fui::ObjectType::Timeline:
			return std::to_wstring(file.timelines[index].frames.size()) + L" frames";
		case fui::ObjectType::Bitmap:
		{
			const fui::Bitmap &bitmap = file.bitmaps[index];
			return std::to_wstring(bitmap.width) + L"x" + std::to_wstring(bitmap.height) + L" " + widen(fui::bitmapFormatName(bitmap.format));
		}
		case fui::ObjectType::Shape:
			return std::to_wstring(file.shapes[index].components.size()) + L" parts";
		case fui::ObjectType::EditText:
			return Renderer::editTextPlain(file.edittexts[index]);
		case fui::ObjectType::Reference:
		{
			const fui::Reference &reference = file.references[index];
			fui::ObjectRef target = doc.libraries.resolveReference(&file, index);
			std::wstring where = widen(doc.libraries.importLabel(&file, reference.fileIndex));
			return (target.valid() ? L"" : L"Missing: ") + where;
		}
		default:
			return std::wstring();
		}
	}

	void clampScroll()
	{
		RECT client = clientRect();
		int visible = client.bottom - rowsTop();
		int content = (int)m_rows.size() * rowHeight();
		m_scroll = std::max(0, std::min(m_scroll, content - visible));
	}

	int rowAt(POINT point) const
	{
		if (point.y < rowsTop())
			return -1;
		int index = (point.y - rowsTop() + m_scroll) / rowHeight();
		return index >= 0 && index < (int)m_rows.size() ? index : -1;
	}

	bool isSelected(const Row &row, Document *doc) const
	{
		if (!doc || doc->selectionKind != SelectionKind::LibraryItem || row.kind != Row::Kind::Item || !row.item.valid())
			return false;
		const LibraryItem &item = doc->libraryItem;
		return item.file == row.item.file && item.type == row.item.type && item.index == row.item.index;
	}

	int selectedRow() const
	{
		for (int i = 0; i < (int)m_rows.size(); ++i)
		{
			if (isSelected(m_rows[i], m_document))
				return i;
		}
		return -1;
	}

	void paintPreview(HDC hdc, Document *doc)
	{
		RECT area = { 0, 0, clientRect().right, previewHeight() };
		theme::fill(hdc, area, theme::FieldBack);
		theme::line(hdc, area.left, area.bottom - 1, area.right, area.bottom - 1, theme::PanelBorder);
		if (!doc)
			return;
		RECT count = { theme::scale(6), theme::scale(4), area.right - theme::scale(6), theme::scale(20) };
		int items = 0;
		for (const Row &row : m_rows)
		{
			if (row.kind == Row::Kind::Item)
				++items;
		}
		theme::text(hdc, std::to_wstring(items) + L" items", count, theme::TextDim, DT_LEFT | DT_TOP | DT_SINGLELINE);
		if (doc->selectionKind != SelectionKind::LibraryItem || !doc->libraryItem.valid())
			return;
		fui::ObjectRef object = doc->libraryItem.object();
		Gdiplus::Graphics g(hdc);
		g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
		g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
		int pad = theme::scale(12);
		Gdiplus::RectF target((float)pad, (float)theme::scale(18), (float)(area.right - pad * 2), (float)(area.bottom - theme::scale(18) - pad / 2));
		if (target.Width > 4 && target.Height > 4)
			app().renderer().drawObjectPreview(g, object, target);
	}

	void paintColumns(HDC hdc)
	{
		RECT client = clientRect();
		RECT bar = { 0, columnsTop(), client.right, rowsTop() };
		theme::fill(hdc, bar, theme::SectionBack);
		theme::line(hdc, 0, bar.bottom - 1, client.right, bar.bottom - 1, theme::PanelBorder);
		RECT name = { theme::scale(6), bar.top, typeColumn() - theme::scale(4), bar.bottom };
		RECT type = { typeColumn(), bar.top, infoColumn() - theme::scale(4), bar.bottom };
		RECT info = { infoColumn(), bar.top, client.right - theme::scale(4), bar.bottom };
		theme::text(hdc, L"Name", name, theme::TextDim, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
		theme::text(hdc, L"Type", type, theme::TextDim, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
		theme::text(hdc, L"Info", info, theme::TextDim, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
		theme::line(hdc, typeColumn() - theme::scale(2), bar.top + theme::scale(3), typeColumn() - theme::scale(2), bar.bottom - theme::scale(3), theme::PanelBorder);
		theme::line(hdc, infoColumn() - theme::scale(2), bar.top + theme::scale(3), infoColumn() - theme::scale(2), bar.bottom - theme::scale(3), theme::PanelBorder);
	}

	void paintRows(HDC hdc, Document *doc)
	{
		RECT client = clientRect();
		if (!doc)
		{
			RECT empty = { 0, rowsTop() + theme::scale(8), client.right, rowsTop() + theme::scale(28) };
			theme::text(hdc, L"No document open.", empty, theme::TextDim, DT_CENTER | DT_SINGLELINE);
			return;
		}
		int saved = SaveDC(hdc);
		IntersectClipRect(hdc, 0, rowsTop(), client.right, client.bottom);
		int first = m_scroll / rowHeight();
		for (int i = first; i < (int)m_rows.size(); ++i)
		{
			int top = rowsTop() + i * rowHeight() - m_scroll;
			if (top > client.bottom)
				break;
			const Row &row = m_rows[i];
			RECT line = { 0, top, client.right, top + rowHeight() };
			bool selected = isSelected(row, doc);
			COLORREF ink = theme::Text;
			if (selected)
			{
				theme::fill(hdc, line, theme::Selection);
				ink = theme::SelectionText;
			}
			else if (row.kind == Row::Kind::Group)
			{
				theme::fill(hdc, line, theme::SectionBack);
			}
			if (row.kind == Row::Kind::Missing)
				ink = RGB(220, 70, 60);
			int x = theme::scale(4) + row.level * theme::scale(14);
			if (row.kind == Row::Kind::Group || row.kind == Row::Kind::Folder)
			{
				RECT arrow = { x, top, x + theme::scale(12), top + rowHeight() };
				theme::glyph(hdc, row.open ? theme::Glyph::Expanded : theme::Glyph::Collapsed, arrow, ink);
			}
			x += theme::scale(12);
			RECT icon = { x, top, x + theme::scale(16), top + rowHeight() };
			theme::glyph(hdc, row.icon, icon, ink);
			x += theme::scale(18);
			RECT name = { x, top, typeColumn() - theme::scale(4), top + rowHeight() };
			theme::text(hdc, row.name, name, ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
				row.kind == Row::Kind::Group ? theme::boldFont() : nullptr);
			RECT type = { typeColumn(), top, infoColumn() - theme::scale(4), top + rowHeight() };
			theme::text(hdc, row.type, type, selected ? ink : theme::TextDim, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
			RECT info = { infoColumn(), top, client.right - theme::scale(4), top + rowHeight() };
			theme::text(hdc, row.info, info, selected ? ink : theme::TextDim, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
		}
		RestoreDC(hdc, saved);
	}

	void toggle(const Row &row)
	{
		if (!m_toggled.erase(row.key))
			m_toggled.insert(row.key);
		m_dirty = true;
		invalidate();
	}

	void mouseDown(POINT point)
	{
		int index = rowAt(point);
		m_pressed = index;
		m_pressPoint = point;
		if (index < 0)
			return;
		const Row &row = m_rows[index];
		if (row.kind == Row::Kind::Group || row.kind == Row::Kind::Folder)
		{
			toggle(row);
			m_pressed = -1;
			return;
		}
		if (row.kind == Row::Kind::Item && row.item.valid())
		{
			app().selectLibraryItem(row.item);
			SetCapture(m_hwnd);
		}
	}

	void mouseMove(POINT point)
	{
		if (m_pressed < 0 || m_dragging || !(GetKeyState(VK_LBUTTON) & 0x8000))
			return;
		if (std::abs(point.x - m_pressPoint.x) <= theme::scale(4) && std::abs(point.y - m_pressPoint.y) <= theme::scale(4))
			return;
		if (m_pressed >= (int)m_rows.size())
			return;
		const Row &row = m_rows[m_pressed];
		if (row.kind != Row::Kind::Item || !row.item.valid())
			return;
		m_dragging = true;
		app().beginLibraryDrag(row.item);
		SetCursor(LoadCursorW(nullptr, IDC_HAND));
	}

	void mouseUp()
	{
		bool dragging = m_dragging;
		m_dragging = false;
		m_pressed = -1;
		if (GetCapture() == m_hwnd)
			ReleaseCapture();
		if (dragging)
			app().endLibraryDrag(true);
	}

	void doubleClick(POINT point)
	{
		int index = rowAt(point);
		if (index < 0)
			return;
		const Row &row = m_rows[index];
		if (row.kind == Row::Kind::Group || row.kind == Row::Kind::Folder)
		{
			toggle(row);
			return;
		}
		activateRow(index);
	}

	void activateRow(int index)
	{
		Document *doc = app().document();
		const Row &row = m_rows[index];
		if (!doc)
			return;
		if (row.kind == Row::Kind::Missing)
		{
			app().locateLibrary(*doc, row.library);
			return;
		}
		if (row.kind != Row::Kind::Item || !row.item.valid())
			return;
		if (row.item.file == &doc->file && row.item.type == fui::ObjectType::Timeline)
			app().editSymbol(row.item.index);
		else if (row.item.file == &doc->file && row.item.type == fui::ObjectType::Bitmap)
			app().replaceBitmap(*doc, row.item.index);
	}

	void moveSelection(int delta)
	{
		int current = selectedRow();
		for (int i = current + delta; i >= 0 && i < (int)m_rows.size(); i += delta)
		{
			if (m_rows[i].kind != Row::Kind::Item || !m_rows[i].item.valid())
				continue;
			app().selectLibraryItem(m_rows[i].item);
			int top = i * rowHeight();
			int visible = clientRect().bottom - rowsTop();
			if (top < m_scroll)
				m_scroll = top;
			else if (top + rowHeight() > m_scroll + visible)
				m_scroll = top + rowHeight() - visible;
			clampScroll();
			invalidate();
			return;
		}
	}

	void contextMenu(POINT point)
	{
		Document *doc = app().document();
		if (!doc)
			return;
		int index = rowAt(point);
		Row row = index >= 0 ? m_rows[index] : Row();
		if (row.kind == Row::Kind::Item && row.item.valid())
			app().selectLibraryItem(row.item);
		bool own = row.item.file == &doc->file;
		enum
		{
			Menu_Edit = 1,
			Menu_Rename,
			Menu_ExportImage,
			Menu_ReplaceImage,
			Menu_ExportAll,
			Menu_CopyName,
			Menu_Locate,
			Menu_Reload,
			Menu_NewSymbol,
			Menu_ExpandAll,
			Menu_CollapseAll,
		};
		HMENU menu = CreatePopupMenu();
		auto add = [menu](int id, const wchar_t *text, bool enabled) { AppendMenuW(menu, MF_STRING | (enabled ? 0 : MF_GRAYED), id, text); };
		bool item = row.kind == Row::Kind::Item && row.item.valid();
		add(Menu_Edit, L"Edit", item && own && row.item.type == fui::ObjectType::Timeline);
		add(Menu_Rename, L"Rename...", item && own && row.item.symbol >= 0);
		add(Menu_CopyName, L"Copy Name", !row.name.empty());
		AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
		add(Menu_ExportImage, L"Export Image...", item && row.item.type == fui::ObjectType::Bitmap);
		add(Menu_ReplaceImage, L"Replace Image...", item && own && row.item.type == fui::ObjectType::Bitmap);
		add(Menu_ExportAll, L"Export All Images...", true);
		AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
		add(Menu_NewSymbol, L"New Symbol...", true);
		AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
		add(Menu_Locate, L"Locate Library...", row.library >= 0);
		add(Menu_Reload, L"Reload Libraries", doc->libraries.count() > 0);
		AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
		add(Menu_ExpandAll, L"Expand All Folders", true);
		add(Menu_CollapseAll, L"Collapse All Folders", true);
		POINT screen = point;
		ClientToScreen(m_hwnd, &screen);
		int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, m_hwnd, nullptr);
		DestroyMenu(menu);
		switch (chosen)
		{
		case Menu_Edit:
			app().editSymbol(row.item.index);
			break;
		case Menu_Rename:
			app().command(Cmd_RenameSymbol);
			break;
		case Menu_ExportImage:
			app().exportBitmap(*row.item.file, row.item.index);
			break;
		case Menu_ReplaceImage:
			app().replaceBitmap(*doc, row.item.index);
			break;
		case Menu_ExportAll:
		{
			const fui::File *file = &doc->file;
			if (row.item.file)
				file = row.item.file;
			else if (row.library >= 0 && doc->libraries.library(row.library).loaded)
				file = &doc->libraries.library(row.library).file;
			app().exportAllBitmaps(*file);
			break;
		}
		case Menu_CopyName:
			copyText(row.name);
			break;
		case Menu_Locate:
			app().locateLibrary(*doc, row.library);
			break;
		case Menu_Reload:
			app().reloadLibraries(*doc);
			break;
		case Menu_NewSymbol:
			app().command(Cmd_NewSymbol);
			break;
		case Menu_ExpandAll:
		case Menu_CollapseAll:
			setAllFolders(chosen == Menu_ExpandAll);
			break;
		default:
			break;
		}
	}

	void setAllFolders(bool open)
	{
		m_dirty = true;
		rebuildRows();
		for (int pass = 0; pass < 2; ++pass)
		{
			for (const Row &row : m_rows)
			{
				if ((row.kind == Row::Kind::Group || row.kind == Row::Kind::Folder) && row.open != open)
				{
					if (!m_toggled.erase(row.key))
						m_toggled.insert(row.key);
				}
			}
			rebuildRows();
		}
		invalidate();
	}

	void copyText(const std::wstring &text)
	{
		if (!OpenClipboard(m_hwnd))
			return;
		EmptyClipboard();
		size_t bytes = (text.size() + 1) * sizeof(wchar_t);
		HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
		if (memory)
		{
			memcpy(GlobalLock(memory), text.c_str(), bytes);
			GlobalUnlock(memory);
			if (!SetClipboardData(CF_UNICODETEXT, memory))
				GlobalFree(memory);
		}
		CloseClipboard();
	}

	std::vector<Row> m_rows;
	std::set<std::wstring> m_toggled;
	int m_scroll;
	int m_pressed;
	POINT m_pressPoint;
	bool m_dragging;
	bool m_dirty;
	Document *m_document;
};

}

std::unique_ptr<Panel> createLibraryPanel()
{
	return std::unique_ptr<Panel>(new LibraryPanel());
}
