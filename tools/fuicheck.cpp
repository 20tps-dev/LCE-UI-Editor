#include "../src/fui/Archive.h"
#include "../src/fui/FuiFile.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{

bool readAll(const std::filesystem::path &path, std::vector<uint8_t> &data)
{
	std::ifstream stream(path, std::ios::binary);
	if (!stream)
		return false;
	data.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
	return true;
}

bool hasExtension(const std::string &name, const char *extension)
{
	size_t length = strlen(extension);
	if (name.size() < length)
		return false;
	for (size_t i = 0; i < length; ++i)
	{
		if (tolower((unsigned char)name[name.size() - length + i]) != extension[i])
			return false;
	}
	return true;
}

int g_checked = 0;
int g_failed = 0;

void check(const std::string &label, const std::vector<uint8_t> &data)
{
	++g_checked;
	fui::File file;
	std::string error;
	if (!file.load(data.data(), data.size(), &error))
	{
		++g_failed;
		printf("FAIL load  %s: %s\n", label.c_str(), error.c_str());
		return;
	}
	std::vector<uint8_t> saved = file.save();
	if (saved != data)
	{
		++g_failed;
		size_t at = 0;
		while (at < saved.size() && at < data.size() && saved[at] == data[at])
			++at;
		printf("FAIL bytes %s: original %zu, saved %zu, first difference at 0x%zx\n", label.c_str(), data.size(), saved.size(), at);
		return;
	}
	printf("ok         %s (%zu bytes, %zu timelines, %zu bitmaps)\n", label.c_str(), data.size(), file.timelines.size(), file.bitmaps.size());
}

void checkArchive(const std::filesystem::path &path, const std::vector<uint8_t> &data)
{
	fui::Archive archive;
	std::string error;
	if (!archive.load(data, &error))
	{
		++g_failed;
		printf("FAIL arc   %s: %s\n", path.u8string().c_str(), error.c_str());
		return;
	}
	if (archive.save() != data)
		printf("note       %s: archive container does not re-save byte-identical\n", path.u8string().c_str());
	for (int i = 0; i < (int)archive.entries.size(); ++i)
	{
		if (!hasExtension(archive.entries[i].name, ".fui"))
			continue;
		std::vector<uint8_t> entry;
		if (!archive.extract(i, entry))
		{
			++g_checked;
			++g_failed;
			printf("FAIL extract %s : %s\n", path.u8string().c_str(), archive.entries[i].name.c_str());
			continue;
		}
		check(path.filename().u8string() + " : " + archive.entries[i].name, entry);
	}
}

void visit(const std::filesystem::path &path)
{
	std::error_code code;
	if (std::filesystem::is_directory(path, code))
	{
		for (const auto &entry : std::filesystem::recursive_directory_iterator(path, code))
		{
			if (entry.is_regular_file(code))
				visit(entry.path());
		}
		return;
	}
	std::string name = path.u8string();
	bool fui = hasExtension(name, ".fui");
	bool arc = hasExtension(name, ".arc");
	if (!fui && !arc)
		return;
	std::vector<uint8_t> data;
	if (!readAll(path, data))
	{
		++g_checked;
		++g_failed;
		printf("FAIL read  %s\n", name.c_str());
		return;
	}
	if (fui)
		check(name, data);
	else
		checkArchive(path, data);
}

}

int wmain(int argc, wchar_t **argv)
{
	if (argc < 2)
	{
		printf("usage: fuicheck <file.fui | file.arc | directory>...\n");
		return 2;
	}
	for (int i = 1; i < argc; ++i)
		visit(argv[i]);
	printf("\n%d checked, %d failed\n", g_checked, g_failed);
	return g_failed == 0 ? 0 : 1;
}
