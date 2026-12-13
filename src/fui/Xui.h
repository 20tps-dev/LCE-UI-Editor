#pragma once

#include "FuiFile.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fui
{

struct Xzp
{
	struct Entry
	{
		std::string name;
		std::vector<uint8_t> data;
	};

	uint32_t unknown = 1;
	std::vector<Entry> entries;

	bool load(const std::vector<uint8_t> &data, std::string *error);
	std::vector<uint8_t> save() const;
	int find(const std::string &name) const;
};

bool isXzpData(const uint8_t *data, size_t size);
bool isXurData(const uint8_t *data, size_t size);
bool isXuiXmlData(const uint8_t *data, size_t size);

bool loadXui(const std::vector<uint8_t> &data, const std::string &name, File &out, std::string *error);
bool saveXur(const File &file, std::vector<uint8_t> &out, std::string *error);
bool saveXuiXml(const File &file, std::vector<uint8_t> &out, std::string *error);
std::vector<std::string> xuiWarnings(const File &file);

}
