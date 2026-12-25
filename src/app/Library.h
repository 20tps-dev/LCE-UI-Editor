#pragma once

#include "../fui/Formats.h"
#include "../fui/Scene.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct LibraryLocation
{
	std::vector<uint8_t> data;
	std::wstring path;
	std::wstring archivePath;
};

enum class LocateResult
{
	Found,
	Skipped,
	SkipAll,
};

class LibrarySet : public fui::Resolver
{
public:
	struct Library
	{
		std::string name;
		std::string requestedBy;
		std::wstring path;
		std::wstring archivePath;
		std::string error;
		fui::File file;
		fui::SourceFormat format = fui::SourceFormat::Fui;
		bool loaded = false;
	};

	typedef std::function<LocateResult(const std::string &name, const std::string &requestedBy, LibraryLocation &location)> Locator;

	void load(const fui::File &root, const std::string &rootName, fui::SourceFormat rootFormat, const Locator &locator);
	bool relocate(int index, const LibraryLocation &location, const Locator &locator);
	void clear();

	fui::ObjectRef resolveReference(const fui::File *file, int referenceIndex) const override;

	int count() const { return (int)m_libraries.size(); }
	const Library &library(int index) const { return *m_libraries[index]; }
	int indexOf(const fui::File *file) const;
	int missingCount() const;
	const Library *find(const std::string &name) const;

	// Library::name is the lookup key and always ends in .fui. These give the name to show, with the extension of the
	// file that was really loaded, or of the file asking for it while it is missing.
	std::string label(const Library &library) const;
	std::string requesterLabel(const Library &library) const;
	std::string importLabel(const fui::File *file, int importIndex) const;
	void setRootFormat(fui::SourceFormat format) { m_rootFormat = format; }
	std::vector<int> importsOf(const fui::File *file) const;

private:
	int ensureLibrary(const std::string &name, const std::string &requestedBy, const Locator &locator, bool &skipAll);
	void linkImports(const fui::File &file, const std::string &fileName, const Locator &locator, bool &skipAll);
	bool parse(Library &library, const LibraryLocation &location);

	std::vector<std::unique_ptr<Library>> m_libraries;
	std::map<const fui::File *, std::vector<int>> m_imports;
	std::string m_rootName;
	fui::SourceFormat m_rootFormat = fui::SourceFormat::Fui;
};
