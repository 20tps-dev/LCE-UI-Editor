#include "Panels.h"

#include "DocumentForm.h"
#include "../app/Commands.h"
#include "../app/Util.h"

namespace
{

class ProjectPanel : public DocumentForm
{
public:
	ProjectPanel() : DocumentForm(L"project", L"Project") {}

	SIZE preferredSize() const override { return { 280, 320 }; }

protected:
	void build() override
	{
		buildDocuments();
		Document *doc = app().document();
		if (!doc)
			return;
		buildLibraries(*doc);
		buildImports(*doc);
		if (doc->fromArchive())
			buildArchive(*doc);
	}

private:
	void buildDocuments()
	{
		section(L"DOCUMENTS");
		if (!expanded())
			return;
		if (app().documentCount() == 0)
		{
			row();
			label(L"No documents open.", 0, theme::TextDim);
		}
		for (int i = 0; i < app().documentCount(); ++i)
		{
			Document &doc = app().documentAt(i);
			std::wstring name = widen(doc.displayName());
			if (doc.dirty)
				name += L" *";
			row();
			if (i == app().activeIndex())
				label(name, availableWidth() - theme::scale(70), theme::HotText, theme::boldFont());
			else
				label(name, availableWidth() - theme::scale(70));
			button(i == app().activeIndex() ? L"Active" : L"Show", [i]() { app().activate(i); }, theme::scale(64), theme::Glyph::None, i != app().activeIndex());
			row();
			std::wstring where = doc.fromArchive() ? doc.archivePath + L" : " + widen(doc.archiveEntry) : doc.path;
			label(where.empty() ? L"Not saved" : where, 0, theme::TextDim, theme::smallFont());
		}
	}

	void buildLibraries(Document &doc)
	{
		section(L"LIBRARIES");
		if (!expanded())
			return;
		LibrarySet &libraries = doc.libraries;
		if (libraries.count() == 0)
		{
			row();
			label(L"This document imports no libraries.", 0, theme::TextDim);
		}
		for (int i = 0; i < libraries.count(); ++i)
		{
			const LibrarySet::Library &library = libraries.library(i);
			row();
			label(widen(libraries.label(library)), availableWidth() - theme::scale(70), library.loaded ? theme::Text : RGB(220, 70, 60), theme::boldFont());
			button(L"Locate...", [&doc, i]() { app().locateLibrary(doc, i); }, theme::scale(64));
			row();
			std::wstring status;
			if (library.loaded)
				status = library.archivePath.empty() ? library.path : library.archivePath + L" : " + library.path;
			else
				status = library.error.empty() ? L"Missing" : L"Missing: " + widen(library.error);
			label(status, 0, theme::TextDim, theme::smallFont());
			if (!library.requestedBy.empty())
			{
				row();
				label(L"Requested by " + widen(libraries.requesterLabel(library)), 0, theme::TextDim, theme::smallFont());
			}
		}
		row();
		button(L"Reload All", [&doc]() { app().reloadLibraries(doc); }, theme::scale(90), theme::Glyph::None, libraries.count() > 0);
		button(L"Locate Missing", []() { app().command(Cmd_LocateLibraries); }, theme::scale(110), theme::Glyph::None, libraries.missingCount() > 0);
	}

	void buildImports(Document &doc)
	{
		section(L"IMPORTS");
		if (!expanded())
			return;
		for (int i = 0; i < (int)doc.file.importAssets.size(); ++i)
		{
			row();
			std::wstring name = widen(edits::importDisplayName(doc, i));
			text(L"", name, [&doc, i, name](const std::wstring &value) {
				if (value.empty() || value == name)
					return;
				edits::renameImport(doc, i, narrow(value));
				app().edited(Change_Library);
				app().reloadLibraries(doc);
			}, availableWidth() - theme::scale(70));
			button(L"Remove", [&doc, i]() {
				app().beginEdit();
				edits::removeImport(doc, i);
				app().edited(Change_Library);
				app().reloadLibraries(doc);
			}, theme::scale(64), theme::Glyph::Trash);
		}
		row();
		button(L"Add Import...", []() { app().command(Cmd_AddImport); }, theme::scale(110), theme::Glyph::Plus);
	}

	void buildArchive(Document &doc)
	{
		section(L"ARCHIVE", true);
		if (!expanded())
			return;
		row();
		value(L"Archive", fileNameOf(doc.archivePath));
		row();
		value(L"Entry", widen(doc.archiveEntry));
		row();
		value(L"Path", doc.archivePath);
	}
};

}

std::unique_ptr<Panel> createProjectPanel()
{
	return std::unique_ptr<Panel>(new ProjectPanel());
}
