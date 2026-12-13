#include "Xui.h"

#include <cctype>
#include <cstring>

namespace fui
{

namespace
{

uint32_t readU32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
void putU32(std::vector<uint8_t> &out, uint32_t v)
{
	for (int i = 3; i >= 0; --i)
		out.push_back((uint8_t)(v >> (8 * i)));
}
void putU16(std::vector<uint8_t> &out, uint16_t v)
{
	out.push_back((uint8_t)(v >> 8));
	out.push_back((uint8_t)v);
}

}

bool isXzpData(const uint8_t *data, size_t size) { return size >= 22 && memcmp(data, "XUIZ", 4) == 0; }
bool isXurData(const uint8_t *data, size_t size) { return size >= 20 && memcmp(data, "XUIB", 4) == 0; }

bool isXuiXmlData(const uint8_t *data, size_t size)
{
	size_t n = size < 512 ? size : 512;
	std::string head;
	for (size_t i = 0; i < n; ++i)
		if (data[i])
			head.push_back((char)tolower(data[i]));
	return head.find("<xuiscene") != std::string::npos || head.find("<xui") != std::string::npos;
}

bool Xzp::load(const std::vector<uint8_t> &data, std::string *error)
{
	auto fail = [error](const char *message) {
		if (error)
			*error = message;
		return false;
	};
	if (!isXzpData(data.data(), data.size()))
		return fail("The file is not an XZP package.");
	unknown = readU32(&data[12]);
	uint32_t count = (uint32_t)data[20] << 8 | data[21];
	size_t p = 22;
	struct Raw
	{
		std::string name;
		uint32_t offset, size;
	};
	std::vector<Raw> raw;
	for (uint32_t i = 0; i < count; ++i)
	{
		if (p + 9 > data.size())
			return fail("The package table is damaged.");
		Raw r;
		r.size = readU32(&data[p]);
		r.offset = readU32(&data[p + 4]);
		int length = data[p + 8];
		p += 9;
		if (p + length * 2 > data.size())
			return fail("The package table is damaged.");
		for (int k = 0; k < length; ++k)
		{
			uint16_t c = (uint16_t)(data[p + k * 2] << 8 | data[p + k * 2 + 1]);
			r.name.push_back(c < 0x80 ? (char)c : '?');
		}
		p += length * 2;
		raw.push_back(r);
	}
	entries.clear();
	for (const Raw &r : raw)
	{
		if (p + (size_t)r.offset + r.size > data.size())
			return fail("A package entry lies outside the file.");
		entries.push_back({ r.name, std::vector<uint8_t>(data.begin() + p + r.offset, data.begin() + p + r.offset + r.size) });
	}
	return true;
}

std::vector<uint8_t> Xzp::save() const
{
	std::vector<uint8_t> table;
	uint32_t offset = 0;
	for (const Entry &e : entries)
	{
		putU32(table, (uint32_t)e.data.size());
		putU32(table, offset);
		size_t length = e.name.size() > 255 ? 255 : e.name.size();
		table.push_back((uint8_t)length);
		for (size_t i = 0; i < length; ++i)
			putU16(table, (uint8_t)e.name[i]);
		offset += (uint32_t)e.data.size();
	}
	std::vector<uint8_t> out = { 'X', 'U', 'I', 'Z' };
	putU32(out, 1);
	size_t total = 22 + table.size() + offset;
	putU32(out, (uint32_t)total);
	putU32(out, unknown);
	putU32(out, (uint32_t)table.size());
	putU16(out, (uint16_t)entries.size());
	out.insert(out.end(), table.begin(), table.end());
	for (const Entry &e : entries)
		out.insert(out.end(), e.data.begin(), e.data.end());
	return out;
}

int Xzp::find(const std::string &name) const
{
	for (size_t i = 0; i < entries.size(); ++i)
	{
		const std::string &a = entries[i].name;
		if (a.size() != name.size())
			continue;
		bool same = true;
		for (size_t k = 0; k < a.size() && same; ++k)
			same = tolower((unsigned char)a[k]) == tolower((unsigned char)name[k]);
		if (same)
			return (int)i;
	}
	return -1;
}

bool loadXui(const std::vector<uint8_t> &, const std::string &, File &, std::string *error)
{
	if (error)
		*error = "XUI scenes are not supported yet.";
	return false;
}

bool saveXur(const File &, std::vector<uint8_t> &, std::string *error)
{
	if (error)
		*error = "XUI scenes are not supported yet.";
	return false;
}

bool saveXuiXml(const File &, std::vector<uint8_t> &, std::string *error)
{
	if (error)
		*error = "XUI scenes are not supported yet.";
	return false;
}

std::vector<std::string> xuiWarnings(const File &) { return {}; }

}
