#include "Formats.h"

#include "Swf.h"
#include "Xui.h"

#include <cctype>

namespace fui
{

namespace
{

std::string lowerExtension(const std::string &name)
{
	size_t dot = name.find_last_of('.');
	size_t slash = name.find_last_of("\\/");
	if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
		return std::string();
	std::string ext = name.substr(dot + 1);
	for (char &c : ext)
		c = (char)tolower((unsigned char)c);
	return ext;
}

}

SourceFormat detectFormat(const std::string &name, const std::vector<uint8_t> &data)
{
	if (isSwfData(data.data(), data.size()))
		return SourceFormat::Swf;
	if (isXurData(data.data(), data.size()))
		return SourceFormat::Xur;
	if (isXuiXmlData(data.data(), data.size()))
		return SourceFormat::Xui;
	std::string ext = lowerExtension(name);
	if (ext == "swf")
		return SourceFormat::Swf;
	if (ext == "xur")
		return SourceFormat::Xur;
	if (ext == "xui")
		return SourceFormat::Xui;
	return SourceFormat::Fui;
}

const char *formatExtension(SourceFormat format)
{
	switch (format)
	{
	case SourceFormat::Swf: return "swf";
	case SourceFormat::Xur: return "xur";
	case SourceFormat::Xui: return "xui";
	default: return "fui";
	}
}

const char *formatName(SourceFormat format)
{
	switch (format)
	{
	case SourceFormat::Swf: return "SWF movie";
	case SourceFormat::Xur: return "XUI binary scene";
	case SourceFormat::Xui: return "XUI scene";
	default: return "FUI file";
	}
}

std::string withFormatExtension(const std::string &name, SourceFormat format)
{
	std::string out = name;
	if (isDocumentExtension(lowerExtension(name)))
		out.resize(out.find_last_of('.'));
	return out + "." + formatExtension(format);
}

bool isDocumentExtension(const std::string &extension)
{
	std::string ext = extension;
	for (char &c : ext)
		c = (char)tolower((unsigned char)c);
	if (!ext.empty() && ext[0] == '.')
		ext.erase(0, 1);
	return ext == "fui" || ext == "swf" || ext == "xur" || ext == "xui";
}

bool loadDocument(const std::vector<uint8_t> &data, const std::string &name, SourceFormat format, File &out, std::string *error)
{
	switch (format)
	{
	case SourceFormat::Swf:
		return loadSwf(data, name, out, error);
	case SourceFormat::Xur:
	case SourceFormat::Xui:
		return loadXui(data, name, out, error);
	default:
		return out.load(data.data(), data.size(), error);
	}
}

bool saveDocument(const File &file, SourceFormat format, std::vector<uint8_t> &out, std::string *error)
{
	switch (format)
	{
	case SourceFormat::Swf:
		return saveSwf(file, out, error);
	case SourceFormat::Xur:
		return saveXur(file, out, error);
	case SourceFormat::Xui:
		return saveXuiXml(file, out, error);
	default:
		out = file.save();
		return true;
	}
}

std::vector<std::string> conversionWarnings(const File &file)
{
	std::vector<std::string> out;
	if (file.swf)
		out = file.swf->warnings;
	if (file.xui)
	{
		std::vector<std::string> more = xuiWarnings(file);
		out.insert(out.end(), more.begin(), more.end());
	}
	return out;
}

}
