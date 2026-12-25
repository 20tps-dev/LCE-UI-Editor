#include "Library.h"
#include <cstring>

namespace
{

bool sameName(const std::string &a, const std::string &b)
{
	return _stricmp(a.c_str(), b.c_str()) == 0;
}

}

void LibrarySet::clear()
{
	m_libraries.clear();
	m_imports.clear();
}

bool LibrarySet::parse(Library &library, const LibraryLocation &location)
{
	library.path = location.path;
	library.archivePath = location.archivePath;
	library.error.clear();
	library.format = fui::detectFormat(library.name, location.data);
	library.loaded = fui::loadDocument(location.data, library.name, library.format, library.file, &library.error);
	return library.loaded;
}

int LibrarySet::ensureLibrary(const std::string &name, const std::string &requestedBy, const Locator &locator, bool &skipAll)
{
	for (size_t i = 0; i < m_libraries.size(); ++i)
	{
		if (sameName(m_libraries[i]->name, name))
			return (int)i;
	}

	m_libraries.emplace_back(new Library());
	int index = (int)m_libraries.size() - 1;
	Library &library = *m_libraries.back();
	library.name = name;
	library.requestedBy = requestedBy;

	if (skipAll)
		return index;

	LibraryLocation location;
	LocateResult result = locator(name, requestedBy, location);
	if (result == LocateResult::SkipAll)
		skipAll = true;
	if (result != LocateResult::Found || !parse(library, location))
		return index;

	linkImports(library.file, name, locator, skipAll);
	return index;
}

void LibrarySet::linkImports(const fui::File &file, const std::string &fileName, const Locator &locator, bool &skipAll)
{
	std::vector<int> imports;
	for (int i = 0; i < (int)file.importAssets.size(); ++i)
	{
		std::string name = file.importLibraryFile(i);
		imports.push_back(name.empty() ? -1 : ensureLibrary(name, fileName, locator, skipAll));
	}
	m_imports[&file] = imports;
}

void LibrarySet::load(const fui::File &root, const std::string &rootName, fui::SourceFormat rootFormat, const Locator &locator)
{
	m_rootName = rootName;
	m_rootFormat = rootFormat;
	bool skipAll = false;
	linkImports(root, rootName, locator, skipAll);
}

bool LibrarySet::relocate(int index, const LibraryLocation &location, const Locator &locator)
{
	if (index < 0 || index >= (int)m_libraries.size())
		return false;
	Library &library = *m_libraries[index];
	m_imports.erase(&library.file);
	if (!parse(library, location))
		return false;
	bool skipAll = false;
	linkImports(library.file, library.name, locator, skipAll);
	return true;
}

int LibrarySet::indexOf(const fui::File *file) const
{
	for (size_t i = 0; i < m_libraries.size(); ++i)
	{
		if (&m_libraries[i]->file == file)
			return (int)i;
	}
	return -1;
}

int LibrarySet::missingCount() const
{
	int missing = 0;
	for (const auto &library : m_libraries)
	{
		if (!library->loaded)
			++missing;
	}
	return missing;
}

const LibrarySet::Library *LibrarySet::find(const std::string &name) const
{
	for (const auto &library : m_libraries)
	{
		if (sameName(library->name, name))
			return library.get();
	}
	return nullptr;
}

std::string LibrarySet::label(const Library &library) const
{
	fui::SourceFormat format = library.format;
	if (!library.loaded)
	{
		const Library *requester = sameName(library.requestedBy, m_rootName) ? nullptr : find(library.requestedBy);
		format = requester ? requester->format : m_rootFormat;
	}
	return fui::withFormatExtension(library.name, format);
}

std::string LibrarySet::requesterLabel(const Library &library) const
{
	const Library *requester = sameName(library.requestedBy, m_rootName) ? nullptr : find(library.requestedBy);
	return requester ? label(*requester) : library.requestedBy;
}

std::string LibrarySet::importLabel(const fui::File *file, int importIndex) const
{
	auto it = m_imports.find(file);
	if (it != m_imports.end() && importIndex >= 0 && importIndex < (int)it->second.size() && it->second[importIndex] >= 0)
		return label(*m_libraries[it->second[importIndex]]);
	return file ? file->importLibraryFile(importIndex) : std::string();
}

std::vector<int> LibrarySet::importsOf(const fui::File *file) const
{
	auto it = m_imports.find(file);
	return it != m_imports.end() ? it->second : std::vector<int>();
}

fui::ObjectRef LibrarySet::resolveReference(const fui::File *file, int referenceIndex) const
{
	if (!file || referenceIndex < 0 || referenceIndex >= (int)file->references.size())
		return fui::ObjectRef();
	auto it = m_imports.find(file);
	if (it == m_imports.end())
		return fui::ObjectRef();

	std::string name = fui::fixedString(file->references[referenceIndex].name);
	for (int libraryIndex : it->second)
	{
		if (libraryIndex < 0 || !m_libraries[libraryIndex]->loaded)
			continue;
		const fui::File &library = m_libraries[libraryIndex]->file;
		int symbol = library.findSymbol(name);
		if (symbol >= 0)
			return fui::resolveSymbol(library, symbol, *this);
	}
	return fui::ObjectRef();
}
