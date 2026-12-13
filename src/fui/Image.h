#pragma once

#include "FuiFile.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fui
{

struct Pixels
{
	int width = 0;
	int height = 0;
	std::vector<uint32_t> bgra;

	bool empty() const { return bgra.empty(); }
};

bool decodeBitmap(const File &file, int index, Pixels &out);
bool decodeImageFile(const std::vector<uint8_t> &data, Pixels &out);
std::vector<uint8_t> encodePng(const Pixels &pixels);

std::string exportExtension(const File &file, int index);
bool exportBitmap(const File &file, int index, std::vector<uint8_t> &out);
bool importBitmap(File &file, int index, const std::vector<uint8_t> &data, std::string *error);

}
