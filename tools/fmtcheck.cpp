
#include "../src/fui/Formats.h"
#include "../src/fui/Image.h"
#include "../src/fui/Swf.h"
#include "../src/fui/Xui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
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

std::string lowerExt(const std::filesystem::path &path)
{
	std::string ext = path.extension().u8string();
	for (char &c : ext)
		c = (char)tolower((unsigned char)c);
	return ext;
}

int g_checked = 0;
int g_failed = 0;
bool g_verbose = false;
bool g_export = false;

size_t eventCount(const fui::File &f)
{
	size_t n = 0;
	for (const auto &t : f.timelines)
		for (const auto &fr : t.frames)
			n += fr.events.size();
	return n;
}

size_t frameCount(const fui::File &f)
{
	size_t n = 0;
	for (const auto &t : f.timelines)
		n += t.frames.size();
	return n;
}

std::string summary(const fui::File &f)
{
	char buffer[256];
	snprintf(buffer, sizeof(buffer), "tl %zu fr %zu ev %zu sh %zu bmp %zu txt %zu font %zu sym %zu ref %zu imp %zu",
		f.timelines.size(), frameCount(f), eventCount(f), f.shapes.size(), f.bitmaps.size(), f.edittexts.size(),
		f.fontNames.size(), f.symbols.size(), f.references.size(), f.importAssets.size());
	return buffer;
}

void printEvent(const fui::File &f, const fui::TimelineEvent &e)
{
	printf("        type %d obj %d/%d depth %d name '%s' m [%g %g %g %g %g %g] clip %d ratio %d\n", e.eventType, e.objectType, e.index, e.depth,
		f.eventName(e.nameIndex).c_str(), e.matrix.scaleX, e.matrix.rotateSkew0, e.matrix.rotateSkew1, e.matrix.scaleY, e.matrix.translateX, e.matrix.translateY, e.clipDepth, e.ratio);
}

void diffTimelines(const fui::File &a, const fui::File &b)
{
	for (size_t t = 0; t < a.timelines.size() && t < b.timelines.size(); ++t)
	{
		const auto &ta = a.timelines[t], &tb = b.timelines[t];
		for (size_t f = 0; f < ta.frames.size() && f < tb.frames.size(); ++f)
		{
			if (ta.frames[f].events.size() == tb.frames[f].events.size())
				continue;
			printf("      timeline %zu frame %zu: %zu vs %zu events\n", t, f, ta.frames[f].events.size(), tb.frames[f].events.size());
			printf("      before:\n");
			for (const auto &e : ta.frames[f].events)
				printEvent(a, e);
			printf("      after:\n");
			for (const auto &e : tb.frames[f].events)
				printEvent(b, e);
			return;
		}
	}
}

bool sameDocument(const fui::File &a, const fui::File &b, std::string &why)
{
	if (g_verbose && eventCount(a) != eventCount(b))
		diffTimelines(a, b);
	if (summary(a) != summary(b))
	{
		why = "structure " + summary(a) + " vs " + summary(b);
		return false;
	}
	for (size_t i = 0; i < a.timelines.size(); ++i)
		if (fui::fingerprintTimeline(a, (int)i) != fui::fingerprintTimeline(b, (int)i))
		{
			why = "timeline " + std::to_string(i);
			return false;
		}
	for (size_t i = 0; i < a.edittexts.size(); ++i)
		if (fui::fingerprintEditText(a, (int)i) != fui::fingerprintEditText(b, (int)i))
		{
			why = "text " + std::to_string(i);
			return false;
		}
	for (size_t i = 0; i < a.bitmaps.size(); ++i)
		if (fui::fingerprintBitmap(a, (int)i) != fui::fingerprintBitmap(b, (int)i))
		{
			why = "bitmap " + std::to_string(i);
			return false;
		}
	for (size_t i = 0; i < a.shapes.size(); ++i)
	{
		if (a.shapes[i].components.size() != b.shapes[i].components.size())
		{
			why = "shape " + std::to_string(i) + " components";
			return false;
		}
	}
	for (size_t i = 0; i < a.symbols.size(); ++i)
		if (fui::fixedString(a.symbols[i].name) != fui::fixedString(b.symbols[i].name))
		{
			why = "symbol " + std::to_string(i);
			return false;
		}
	return true;
}

const fui::Matrix kIdentity = fui::Matrix::identity();

bool near(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance * std::max(1.0f, std::fabs(a)); }

bool similarDocument(const fui::File &a, const fui::File &b, std::string &why)
{
	auto withoutRefs = [](const fui::File &f) {
		std::string s = summary(f);
		return s.substr(0, s.find(" ref "));
	};
	if (withoutRefs(a) != withoutRefs(b))
	{
		why = "structure " + summary(a) + " vs " + summary(b);
		return false;
	}
	for (size_t t = 0; t < a.timelines.size(); ++t)
	{
		const auto &ta = a.timelines[t], &tb = b.timelines[t];
		for (size_t f = 0; f < ta.frames.size(); ++f)
		{
			if (ta.frames[f].label() != tb.frames[f].label() || ta.frames[f].events.size() != tb.frames[f].events.size())
			{
				why = "timeline " + std::to_string(t) + " frame " + std::to_string(f) + " label/count";
				return false;
			}
			for (size_t e = 0; e < ta.frames[f].events.size(); ++e)
			{
				const auto &x = ta.frames[f].events[e], &y = tb.frames[f].events[e];
				char buffer[256];
				snprintf(buffer, sizeof buffer, "timeline %zu frame %zu event %zu (depth %d): ", t, f, e, x.depth);
				std::string where = buffer;
				bool place = (x.eventType & fui::Event_Place) != 0;
				bool sameObject = !place || (x.objectType == y.objectType &&
					(x.objectType == (uint8_t)fui::ObjectType::Reference
						? x.index < a.references.size() && y.index < b.references.size() &&
							fui::fixedString(a.references[x.index].name) == fui::fixedString(b.references[y.index].name)
						: x.index == y.index));
				const uint8_t core = fui::Event_Place | fui::Event_Remove;
				bool sameType = (x.eventType & core) == (y.eventType & core) &&
					((x.eventType & fui::Event_Matrix) == (y.eventType & fui::Event_Matrix) || (place && ((x.eventType | y.eventType) & fui::Event_Matrix) &&
						memcmp(&((x.eventType & fui::Event_Matrix) ? x.matrix : y.matrix), &kIdentity, sizeof kIdentity) == 0)) &&
					((x.eventType & fui::Event_ColorTransform) == (y.eventType & fui::Event_ColorTransform) || place);
				if (!sameType || !sameObject || x.depth != y.depth || x.clipDepth != y.clipDepth ||
					(place && a.eventName(x.nameIndex) != b.eventName(y.nameIndex)))
				{
					snprintf(buffer, sizeof buffer, "type %d/%d obj %d/%d idx %d/%d clip %d/%d name '%s'/'%s'", x.eventType, y.eventType, x.objectType, y.objectType,
						x.index, y.index, x.clipDepth, y.clipDepth, a.eventName(x.nameIndex).c_str(), b.eventName(y.nameIndex).c_str());
					why = where + buffer;
					return false;
				}
				if (x.eventType & fui::Event_Matrix)
				{
					const auto &m = x.matrix, &n = y.matrix;
					if (!near(m.scaleX, n.scaleX, 1e-4f) || !near(m.scaleY, n.scaleY, 1e-4f) || !near(m.rotateSkew0, n.rotateSkew0, 1e-4f) ||
						!near(m.rotateSkew1, n.rotateSkew1, 1e-4f) || std::fabs(m.translateX - n.translateX) > 0.051f || std::fabs(m.translateY - n.translateY) > 0.051f)
					{
						snprintf(buffer, sizeof buffer, "matrix [%g %g %g %g %g %g] vs [%g %g %g %g %g %g]", m.scaleX, m.rotateSkew0, m.rotateSkew1, m.scaleY, m.translateX,
							m.translateY, n.scaleX, n.rotateSkew0, n.rotateSkew1, n.scaleY, n.translateX, n.translateY);
						why = where + buffer;
						return false;
					}
				}
				if (x.eventType & fui::Event_ColorTransform)
				{
					const float *c = &x.colorTransform.redAdd, *d = &y.colorTransform.redAdd;
					for (int k = 0; k < 8; ++k)
						if (std::fabs(c[k] - d[k]) > (k < 4 ? 1.01f / 255 : 1.01f / 256))
						{
							snprintf(buffer, sizeof buffer, "cx[%d] %g vs %g", k, c[k], d[k]);
							why = where + buffer;
							return false;
						}
				}
			}
		}
	}
	for (size_t i = 0; i < a.edittexts.size(); ++i)
	{
		const auto &x = a.edittexts[i], &y = b.edittexts[i];
		if (std::string(x.htmlTextFormat) != y.htmlTextFormat || x.fontId != y.fontId || !near(x.fontScale, y.fontScale, 1e-3f) ||
			((unsigned)x.alignment < 4 && x.alignment != y.alignment) ||
			std::fabs(x.rect.minX - y.rect.minX) > 0.051f || std::fabs(x.rect.maxX - y.rect.maxX) > 0.051f || std::fabs(x.rect.minY - y.rect.minY) > 0.051f ||
			std::fabs(x.rect.maxY - y.rect.maxY) > 0.051f || memcmp(&x.color, &y.color, sizeof x.color) != 0)
		{
			char buffer[400];
			snprintf(buffer, sizeof buffer, "text %zu: font %d/%d scale %g/%g align %d/%d rect %g,%g,%g,%g / %g,%g,%g,%g color %08x/%08x html %s", i, x.fontId, y.fontId,
				x.fontScale, y.fontScale, x.alignment, y.alignment, x.rect.minX, x.rect.maxX, x.rect.minY, x.rect.maxY, y.rect.minX, y.rect.maxX, y.rect.minY,
				y.rect.maxY, *(const uint32_t *)&x.color, *(const uint32_t *)&y.color, std::string(x.htmlTextFormat) == y.htmlTextFormat ? "same" : "differs");
			why = buffer;
			return false;
		}
	}
	for (size_t i = 0; i < a.bitmaps.size(); ++i)
	{
		fui::Pixels p, q;
		bool pa = fui::decodeBitmap(a, (int)i, p), pb = fui::decodeBitmap(b, (int)i, q);
		if (pa != pb || p.width != q.width || p.height != q.height)
		{
			why = "bitmap " + std::to_string(i) + " size";
			return false;
		}
		int worst = 0;
		for (size_t k = 0; k < p.bgra.size(); ++k)
		{
			uint32_t x = p.bgra[k], y = q.bgra[k];
			int alpha = x >> 24;
			if (!alpha && !(y >> 24))
				continue;
			for (int shift = 0; shift < 32; shift += 8)
			{
				int diff = std::abs((int)(x >> shift & 255) - (int)(y >> shift & 255));
				worst = std::max(worst, shift == 24 ? diff : diff * alpha / 255);
			}
		}
		bool jpeg = a.bitmaps[i].format >= 6;
		if (worst > (jpeg ? 255 : 2))
		{
			why = "bitmap " + std::to_string(i) + " pixels differ by " + std::to_string(worst) + " (format " + std::to_string(a.bitmaps[i].format) + " -> " +
				std::to_string(b.bitmaps[i].format) + ")";
			return false;
		}
	}
	for (size_t i = 0; i < a.symbols.size(); ++i)
		if (fui::fixedString(a.symbols[i].name) != fui::fixedString(b.symbols[i].name))
		{
			why = "symbol " + std::to_string(i);
			return false;
		}
	return true;
}

void fail(const std::string &label, const std::string &message)
{
	++g_failed;
	printf("FAIL %s: %s\n", label.c_str(), message.c_str());
}

void checkDocument(const std::filesystem::path &path, const std::vector<uint8_t> &data, fui::SourceFormat format, const std::string &label)
{
	++g_checked;
	fui::File file;
	std::string error;
	if (!fui::loadDocument(data, label, format, file, &error))
	{
		fail(label, "load: " + error);
		return;
	}

	std::vector<uint8_t> saved;
	if (!fui::saveDocument(file, format, saved, &error))
	{
		fail(label, "save: " + error);
		return;
	}
	fui::File again;
	if (!fui::loadDocument(saved, label, format, again, &error))
	{
		fail(label, "reload: " + error);
		return;
	}
	std::string why;
	if (!sameDocument(file, again, why))
	{
		fail(label, "round trip differs: " + why);
		return;
	}
	bool identical = saved == data;

	std::vector<uint8_t> second;
	fui::saveDocument(again, format, second, &error);
	bool stable = second == saved;

	std::vector<uint8_t> fuiBytes = file.save();
	fui::File asFui;
	if (!asFui.load(fuiBytes.data(), fuiBytes.size(), &error))
	{
		fail(label, "FUI export does not load: " + error);
		return;
	}

	fui::File edited = file;
	for (auto &t : edited.timelines)
		for (auto &fr : t.frames)
			for (auto &ev : fr.events)
				if (ev.eventType & fui::Event_Matrix)
					ev.matrix.translateX += 1.0f;
	for (auto &t : edited.edittexts)
		t.fontScale += 1.0f;
	for (auto &s : edited.shapes)
		for (auto &c : s.components)
			for (auto &v : c.verts)
				v.x += 0.5f;
	std::vector<uint8_t> editedBytes;
	if (!fui::saveDocument(edited, format, editedBytes, &error))
	{
		fail(label, "edited save: " + error);
		return;
	}
	fui::File editedAgain;
	if (!fui::loadDocument(editedBytes, label, format, editedAgain, &error))
	{
		fail(label, "edited reload: " + error);
		return;
	}
	if (summary(editedAgain) != summary(edited))
	{
		if (g_verbose)
			diffTimelines(edited, editedAgain);
		fail(label, "edited structure " + summary(edited) + " vs " + summary(editedAgain));
		return;
	}

	std::string note;
	if (format == fui::SourceFormat::Swf)
	{
		std::filesystem::path pair = path;
		pair.replace_extension(".fui");
		std::vector<uint8_t> pairData;
		if (std::filesystem::exists(pair) && readAll(pair, pairData))
		{
			fui::File reference;
			if (reference.load(pairData.data(), pairData.size(), &error))
				note = "\n      ours " + summary(file) + "\n      fui  " + summary(reference);
		}
	}
	printf("ok   %s (%zu -> %zu bytes%s%s) %s%s\n", label.c_str(), data.size(), saved.size(), identical ? ", identical" : "",
		stable ? "" : ", NOT STABLE", g_verbose ? summary(file).c_str() : "", g_verbose ? note.c_str() : "");
	if (file.swf && g_verbose)
		for (const std::string &w : file.swf->warnings)
			printf("      warning: %s\n", w.c_str());
}

void visit(const std::filesystem::path &path)
{
	std::error_code code;
	if (std::filesystem::is_directory(path, code))
	{
		for (const auto &entry : std::filesystem::recursive_directory_iterator(path, code))
			if (entry.is_regular_file(code))
				visit(entry.path());
		return;
	}
	std::string ext = lowerExt(path);
	std::vector<uint8_t> data;
	if (ext == ".swf" || ext == ".xur" || ext == ".xui")
	{
		if (!readAll(path, data))
			return;
		fui::SourceFormat format = fui::detectFormat(path.filename().u8string(), data);
		checkDocument(path, data, format, path.u8string());
	}
	else if (ext == ".fui" && g_export)
	{
		if (!readAll(path, data))
			return;
		++g_checked;
		std::string label = path.u8string(), error;
		fui::File file;
		if (!file.load(data.data(), data.size(), &error))
			return fail(label, "fui load: " + error);
		std::vector<uint8_t> swf;
		if (!fui::saveDocument(file, fui::SourceFormat::Swf, swf, &error))
			return fail(label, "swf export: " + error);
		fui::File back;
		if (!fui::loadDocument(swf, "x.swf", fui::SourceFormat::Swf, back, &error))
			return fail(label, "swf reload: " + error);
		std::string why;
		if (!similarDocument(file, back, why))
			return fail(label, "fui->swf differs: " + why);
		std::vector<uint8_t> swf2;
		fui::saveDocument(back, fui::SourceFormat::Swf, swf2, &error);
		fui::File back2;
		if (!fui::loadDocument(swf2, "x.swf", fui::SourceFormat::Swf, back2, &error) || !similarDocument(back, back2, why))
			return fail(label, "fui->swf second pass differs: " + why);
		printf("ok   %s (fui %zu -> swf %zu bytes)\n", label.c_str(), data.size(), swf.size());
	}
	else if (ext == ".xzp")
	{
		if (!readAll(path, data))
			return;
		fui::Xzp package;
		std::string error;
		if (!package.load(data, &error))
		{
			++g_checked;
			fail(path.u8string(), "xzp: " + error);
			return;
		}
		if (package.save() != data)
			printf("note %s: package does not re-save byte-identical\n", path.u8string().c_str());
		for (const auto &entry : package.entries)
		{
			std::string name = entry.name;
			std::string lower = name;
			for (char &c : lower)
				c = (char)tolower((unsigned char)c);
			if (lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".xur") == 0)
				checkDocument(path, entry.data, fui::SourceFormat::Xur, path.filename().u8string() + " : " + name);
		}
	}
}

}

int wmain(int argc, wchar_t **argv)
{
	if (argc < 2)
	{
		printf("usage: fmtcheck [-v] [-export] <file | directory>...\n");
		return 2;
	}
	for (int i = 1; i < argc; ++i)
	{
		if (std::wstring(argv[i]) == L"-export")
		{
			g_export = true;
			continue;
		}
		if (std::wstring(argv[i]) == L"-v")
		{
			g_verbose = true;
			continue;
		}
		visit(argv[i]);
	}
	printf("\n%d checked, %d failed\n", g_checked, g_failed);
	return g_failed == 0 ? 0 : 1;
}
