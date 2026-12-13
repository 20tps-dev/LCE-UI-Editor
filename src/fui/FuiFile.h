#pragma once

#include "FuiTypes.h"

#include <memory>
#include <string>
#include <vector>

namespace fui
{

struct Frame
{
	FrameRecord record;
	std::vector<TimelineEvent> events;

	std::string label() const { return fixedString(record.frameName); }
};

struct Timeline
{
	TimelineRecord record;
	std::vector<Frame> frames;
	std::vector<TimelineAction> actions;
};

struct ShapeComponent
{
	ShapeComponentRecord record;
	std::vector<Vert> verts;
};

struct Shape
{
	ShapeRecord record;
	std::vector<ShapeComponent> components;
};

typedef std::shared_ptr<const std::vector<uint8_t>> ImageBlob;

struct SwfSource;
struct XuiSource;

class File
{
public:
	File();

	bool load(const uint8_t *data, size_t size, std::string *error);
	std::vector<uint8_t> save() const;

	static File createEmpty(float width, float height, const std::string &swfName);

	const uint8_t *bitmapData(int index) const;
	int bitmapDataSize(int index) const;
	void replaceBitmapData(int index, const std::vector<uint8_t> &data, int32_t format, int32_t width, int32_t height, int32_t zlibDataOffset);
	size_t imageBlobSize() const { return m_images ? m_images->size() : 0; }
	int32_t appendImageData(const std::vector<uint8_t> &data);

	int findSymbol(const std::string &name) const;
	int symbolForObject(ObjectType type, int index) const;
	std::string symbolName(int symbolIndex) const;
	std::string objectDisplayName(ObjectType type, int index) const;
	std::string eventName(int nameIndex) const;
	int internEventName(const std::string &name);
	std::string importLibraryFile(int importIndex) const;

	Header header;
	bool bigEndian;

	std::vector<Timeline> timelines;
	std::vector<EventName> eventNames;
	std::vector<Shape> shapes;
	std::vector<Reference> references;
	std::vector<EditText> edittexts;
	std::vector<FontName> fontNames;
	std::vector<Symbol> symbols;
	std::vector<ImportAsset> importAssets;
	std::vector<Bitmap> bitmaps;

	std::shared_ptr<const SwfSource> swf;
	std::shared_ptr<const XuiSource> xui;

private:
	ImageBlob m_images;
};

}
