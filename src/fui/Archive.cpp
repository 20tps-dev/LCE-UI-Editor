#include "Archive.h"

#include "stb_image.h"

#include <cstdlib>
#include <cstring>

extern "C" unsigned char *stbi_zlib_compress(unsigned char *data, int data_len, int *out_len, int quality);

namespace fui
{

namespace
{

class BigEndianReader
{
public:
	BigEndianReader(const std::vector<uint8_t> &data) : m_data(data), m_pos(0), m_ok(true) {}

	int32_t readInt()
	{
		if (m_pos + 4 > m_data.size())
		{
			m_ok = false;
			return 0;
		}
		const uint8_t *p = m_data.data() + m_pos;
		m_pos += 4;
		return (int32_t)((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]);
	}

	std::string readUTF()
	{
		if (m_pos + 2 > m_data.size())
		{
			m_ok = false;
			return std::string();
		}
		size_t length = (size_t)m_data[m_pos] << 8 | m_data[m_pos + 1];
		m_pos += 2;
		if (m_pos + length > m_data.size())
		{
			m_ok = false;
			return std::string();
		}
		std::string out(reinterpret_cast<const char *>(m_data.data() + m_pos), length);
		m_pos += length;
		return out;
	}

	bool ok() const { return m_ok; }

private:
	const std::vector<uint8_t> &m_data;
	size_t m_pos;
	bool m_ok;
};

void writeInt(std::vector<uint8_t> &out, int32_t value)
{
	uint32_t v = (uint32_t)value;
	out.push_back((uint8_t)(v >> 24));
	out.push_back((uint8_t)(v >> 16));
	out.push_back((uint8_t)(v >> 8));
	out.push_back((uint8_t)v);
}

void writeUTF(std::vector<uint8_t> &out, const std::string &value)
{
	out.push_back((uint8_t)(value.size() >> 8));
	out.push_back((uint8_t)value.size());
	out.insert(out.end(), value.begin(), value.end());
}

}

bool Archive::load(const std::vector<uint8_t> &data, std::string *error)
{
	entries.clear();
	BigEndianReader reader(data);
	int32_t count = reader.readInt();
	if (!reader.ok() || count < 0 || count > 0x100000)
	{
		if (error)
			*error = "The archive header is invalid.";
		return false;
	}

	for (int32_t i = 0; i < count; ++i)
	{
		std::string name = reader.readUTF();
		int32_t offset = reader.readInt();
		int32_t size = reader.readInt();
		if (!reader.ok() || offset < 0 || size < 0 || (size_t)offset + size > data.size())
		{
			if (error)
				*error = "The archive index points outside the file.";
			entries.clear();
			return false;
		}
		ArchiveEntry entry;
		entry.compressed = !name.empty() && name[0] == '*';
		entry.name = entry.compressed ? name.substr(1) : name;
		entry.stored.assign(data.begin() + offset, data.begin() + offset + size);
		entries.push_back(std::move(entry));
	}
	return true;
}

std::vector<uint8_t> Archive::save() const
{
	size_t headerSize = 4;
	for (const ArchiveEntry &entry : entries)
		headerSize += 2 + entry.name.size() + (entry.compressed ? 1 : 0) + 8;

	std::vector<uint8_t> out;
	writeInt(out, (int32_t)entries.size());
	size_t offset = headerSize;
	for (const ArchiveEntry &entry : entries)
	{
		writeUTF(out, entry.compressed ? "*" + entry.name : entry.name);
		writeInt(out, (int32_t)offset);
		writeInt(out, (int32_t)entry.stored.size());
		offset += entry.stored.size();
	}
	for (const ArchiveEntry &entry : entries)
		out.insert(out.end(), entry.stored.begin(), entry.stored.end());
	return out;
}

int Archive::find(const std::string &name) const
{
	for (int i = 0; i < (int)entries.size(); ++i)
	{
		if (_stricmp(entries[i].name.c_str(), name.c_str()) == 0)
			return i;
	}
	return -1;
}

bool Archive::extract(int index, std::vector<uint8_t> &out) const
{
	if (index < 0 || index >= (int)entries.size())
		return false;
	const ArchiveEntry &entry = entries[index];
	if (!entry.compressed)
	{
		out = entry.stored;
		return true;
	}
	if (entry.stored.size() < 4)
		return false;
	const uint8_t *p = entry.stored.data();
	uint32_t length = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
	out.resize(length);
	int written = stbi_zlib_decode_buffer(reinterpret_cast<char *>(out.data()), (int)length,
		reinterpret_cast<const char *>(p + 4), (int)entry.stored.size() - 4);
	if (written < 0)
	{
		out.clear();
		return false;
	}
	out.resize(written);
	return true;
}

void Archive::replace(int index, const std::vector<uint8_t> &data)
{
	if (index < 0 || index >= (int)entries.size())
		return;
	ArchiveEntry &entry = entries[index];
	if (!entry.compressed)
	{
		entry.stored = data;
		return;
	}
	int compressedLength = 0;
	unsigned char *compressed = stbi_zlib_compress(const_cast<unsigned char *>(data.data()), (int)data.size(), &compressedLength, 8);
	entry.stored.clear();
	writeInt(entry.stored, (int32_t)data.size());
	entry.stored.insert(entry.stored.end(), compressed, compressed + compressedLength);
	free(compressed);
}

int Archive::add(const std::string &name, const std::vector<uint8_t> &data)
{
	ArchiveEntry entry;
	entry.name = name;
	entry.compressed = false;
	entry.stored = data;
	entries.push_back(std::move(entry));
	return (int)entries.size() - 1;
}

}
