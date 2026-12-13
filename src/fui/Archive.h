#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace fui
{

struct ArchiveEntry
{
	std::string name;
	bool compressed;
	std::vector<uint8_t> stored;
};

class Archive
{
public:
	bool load(const std::vector<uint8_t> &data, std::string *error);
	std::vector<uint8_t> save() const;

	int find(const std::string &name) const;
	bool extract(int index, std::vector<uint8_t> &out) const;
	void replace(int index, const std::vector<uint8_t> &data);
	int add(const std::string &name, const std::vector<uint8_t> &data);

	std::vector<ArchiveEntry> entries;
};

}
