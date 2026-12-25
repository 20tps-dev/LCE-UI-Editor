#pragma once

#include "FuiFile.h"

#include <string>
#include <vector>

namespace fui
{

enum class SourceFormat
{
	Fui,
	Swf,
	Xur,
	Xui,
};

SourceFormat detectFormat(const std::string &name, const std::vector<uint8_t> &data);
const char *formatExtension(SourceFormat format);
const char *formatName(SourceFormat format);
std::string withFormatExtension(const std::string &name, SourceFormat format);
bool isDocumentExtension(const std::string &extension);

bool loadDocument(const std::vector<uint8_t> &data, const std::string &name, SourceFormat format, File &out, std::string *error);
bool saveDocument(const File &file, SourceFormat format, std::vector<uint8_t> &out, std::string *error);

std::vector<std::string> conversionWarnings(const File &file);

}
