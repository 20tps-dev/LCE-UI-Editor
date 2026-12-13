#pragma once

#include "FuiFile.h"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace fui
{

struct SwfTag
{
	uint16_t code = 0;
	std::vector<uint8_t> body;
};

struct SwfOriginal
{
	uint16_t id = 0;
	std::vector<SwfTag> tags;
	std::vector<std::pair<uint16_t, uint64_t>> deps;
};

struct SwfPlaceExtra
{
	bool hasClassName = false;
	std::string className;
	bool hasFilters = false;
	std::vector<uint8_t> filters;
	bool hasBlendMode = false;
	uint8_t blendMode = 0;
	bool hasCacheAsBitmap = false;
	uint8_t cacheAsBitmap = 0;
	bool hasVisible = false;
	uint8_t visible = 1;
	bool hasBackground = false;
	uint32_t background = 0;
	bool hasClipActions = false;
	std::vector<uint8_t> clipActions;
};

struct SwfSource
{
	uint8_t version = 10;
	char compression = 'C';
	uint16_t frameRate = 30 << 8;
	std::vector<SwfTag> headerTags;
	std::vector<SwfTag> rawDefinitions;
	std::set<uint16_t> reservedIds;
	std::vector<std::pair<uint16_t, std::string>> rawSymbols;
	std::set<std::string> idReferences;
	std::map<uint16_t, uint32_t> idOrder;
	std::vector<std::string> sceneNames;
	std::vector<uint32_t> sceneOffsets;
	bool hadSceneData = false;
	bool usedExportAssets = false;
	bool usedSymbolClass = false;
	std::map<int, std::vector<SwfTag>> rootFrameTags;
	std::unordered_map<uint64_t, std::vector<SwfOriginal>> originals;
	std::map<uint64_t, SwfPlaceExtra> placeExtras;
	std::map<uint16_t, std::vector<SwfTag>> fontTags;
	std::vector<uint16_t> originalIds[8];
	std::set<uint64_t> generatedBitmaps;
	std::vector<std::string> warnings;
};

bool isSwfData(const uint8_t *data, size_t size);
bool loadSwf(const std::vector<uint8_t> &data, const std::string &fileName, File &out, std::string *error);
bool saveSwf(const File &file, std::vector<uint8_t> &out, std::string *error);

bool replaceScripts(File &file, const std::vector<uint8_t> &compiled, std::string *error);

uint64_t fingerprintShape(const File &file, int index);
uint64_t fingerprintBitmap(const File &file, int index);
uint64_t fingerprintEditText(const File &file, int index);
uint64_t fingerprintTimeline(const File &file, int index);
uint64_t fingerprintReference(const File &file, int index);
uint64_t fingerprintFont(const File &file, int index);

}
