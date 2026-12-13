#include "FuiFile.h"

#include <algorithm>
#include <cstddef>

namespace fui
{

namespace
{

inline void swap4(void *p)
{
	uint8_t *b = static_cast<uint8_t *>(p);
	std::swap(b[0], b[3]);
	std::swap(b[1], b[2]);
}

inline void swap2(void *p)
{
	uint8_t *b = static_cast<uint8_t *>(p);
	std::swap(b[0], b[1]);
}

void swapRect(Rect &r)
{
	swap4(&r.minX); swap4(&r.maxX); swap4(&r.minY); swap4(&r.maxY);
}

void swapMatrix(Matrix &m)
{
	swap4(&m.scaleX); swap4(&m.rotateSkew0); swap4(&m.rotateSkew1); swap4(&m.scaleY); swap4(&m.translateX); swap4(&m.translateY);
}

void swapItem(Header &h)
{
	swap4(&h.unknown);
	swap4(&h.contentSize);
	int32_t *counts = &h.timelineCount;
	for (int i = 0; i < 15; ++i)
		swap4(&counts[i]);
	swapRect(h.frameSize);
}

void swapItem(TimelineRecord &t)
{
	swap4(&t.symbolIndex); swap2(&t.frameIndex); swap2(&t.frameCount); swap2(&t.actionIndex); swap2(&t.actionCount);
	swapRect(t.rect);
}

void swapItem(TimelineAction &a)
{
	swap2(&a.frameIndex);
}

void swapItem(ShapeRecord &s)
{
	swap4(&s.symbolIndex); swap4(&s.componentIndex); swap4(&s.componentCount);
	swapRect(s.rect);
}

void swapItem(ShapeComponentRecord &c)
{
	swap4(&c.fill.type); swap4(&c.fill.bitmapIndex);
	swapMatrix(c.fill.matrix);
	swap4(&c.vertIndex); swap4(&c.vertCount);
}

void swapItem(Vert &v)
{
	swap4(&v.x); swap4(&v.y);
}

void swapItem(FrameRecord &f)
{
	swap4(&f.eventIndex); swap4(&f.eventCount);
}

void swapItem(TimelineEvent &e)
{
	swap2(&e.depth); swap2(&e.index); swap2(&e.clipDepth); swap2(&e.nameIndex);
	swapMatrix(e.matrix);
	float *ct = &e.colorTransform.redAdd;
	for (int i = 0; i < 8; ++i)
		swap4(&ct[i]);
}

void swapItem(EventName &) {}
void swapItem(ImportAsset &) {}

void swapItem(Reference &r)
{
	swap4(&r.symbolIndex); swap4(&r.fileIndex);
}

void swapItem(EditText &t)
{
	swap4(&t.unknown);
	swapRect(t.rect);
	swap4(&t.fontId); swap4(&t.fontScale);
	swap4(&t.alignment); swap4(&t.unknown3); swap4(&t.unknown4); swap4(&t.unknown5); swap4(&t.unknown6); swap4(&t.unknown7);
}

void swapItem(FontName &f)
{
	swap4(&f.id);
}

void swapItem(Symbol &s)
{
	swap4(&s.objectType); swap4(&s.index);
}

void swapItem(Bitmap &b)
{
	int32_t *fields = &b.symbolIndex;
	for (int i = 0; i < 8; ++i)
		swap4(&fields[i]);
}

class Reader
{
public:
	Reader(const uint8_t *data, size_t size, bool bigEndian) : m_data(data), m_size(size), m_pos(0), m_bigEndian(bigEndian), m_ok(true) {}

	template <typename T>
	std::vector<T> take(int32_t count)
	{
		std::vector<T> out;
		if (count < 0 || (size_t)count * sizeof(T) > m_size - m_pos)
		{
			m_ok = false;
			return out;
		}
		out.resize(count);
		if (count)
			memcpy(out.data(), m_data + m_pos, count * sizeof(T));
		m_pos += count * sizeof(T);
		if (m_bigEndian)
		{
			for (T &item : out)
				swapItem(item);
		}
		return out;
	}

	size_t position() const { return m_pos; }
	bool ok() const { return m_ok; }

private:
	const uint8_t *m_data;
	size_t m_size;
	size_t m_pos;
	bool m_bigEndian;
	bool m_ok;
};

class Writer
{
public:
	explicit Writer(bool bigEndian) : m_bigEndian(bigEndian) {}

	template <typename T>
	void put(T item)
	{
		if (m_bigEndian)
			swapItem(item);
		const uint8_t *bytes = reinterpret_cast<const uint8_t *>(&item);
		m_out.insert(m_out.end(), bytes, bytes + sizeof(T));
	}

	template <typename T>
	void putAll(const std::vector<T> &items)
	{
		for (const T &item : items)
			put(item);
	}

	void putBytes(const uint8_t *data, size_t size)
	{
		m_out.insert(m_out.end(), data, data + size);
	}

	std::vector<uint8_t> &buffer() { return m_out; }

private:
	std::vector<uint8_t> m_out;
	bool m_bigEndian;
};

template <typename T>
bool sliceValid(int64_t start, int64_t count, const std::vector<T> &items)
{
	return start >= 0 && count >= 0 && start + count <= (int64_t)items.size();
}

}

File::File() : header(), bigEndian(false)
{
}

bool File::load(const uint8_t *data, size_t size, std::string *error)
{
	auto fail = [error](const char *message)
	{
		if (error)
			*error = message;
		return false;
	};

	if (size < sizeof(Header))
		return fail("The file is too small to be a FUI file.");
	swf.reset();
	xui.reset();

	Header raw;
	memcpy(&raw, data, sizeof(Header));
	if (memcmp(raw.signature, "IUF", 3) == 0)
		bigEndian = false;
	else if (memcmp(data, "FUI", 3) == 0 && data[3] == 1)
		bigEndian = true;
	else
		return fail("The file does not have a FUI signature.");

	header = raw;
	if (bigEndian)
		swapItem(header);

	Reader reader(data + sizeof(Header), size - sizeof(Header), bigEndian);
	std::vector<TimelineRecord> timelineRecords = reader.take<TimelineRecord>(header.timelineCount);
	std::vector<TimelineAction> actions = reader.take<TimelineAction>(header.timelineActionCount);
	std::vector<ShapeRecord> shapeRecords = reader.take<ShapeRecord>(header.shapeCount);
	std::vector<ShapeComponentRecord> components = reader.take<ShapeComponentRecord>(header.shapeComponentCount);
	std::vector<Vert> verts = reader.take<Vert>(header.vertCount);
	std::vector<FrameRecord> frames = reader.take<FrameRecord>(header.timelineFrameCount);
	std::vector<TimelineEvent> events = reader.take<TimelineEvent>(header.timelineEventCount);
	eventNames = reader.take<EventName>(header.timelineEventNameCount);
	references = reader.take<Reference>(header.referenceCount);
	edittexts = reader.take<EditText>(header.edittextCount);
	fontNames = reader.take<FontName>(header.fontNameCount);
	symbols = reader.take<Symbol>(header.symbolCount);
	importAssets = reader.take<ImportAsset>(header.importAssetCount);
	bitmaps = reader.take<Bitmap>(header.bitmapCount);
	if (!reader.ok())
		return fail("The file is truncated: a section runs past the end of the data.");

	size_t imagesStart = sizeof(Header) + reader.position();
	m_images = std::make_shared<const std::vector<uint8_t>>(data + imagesStart, data + size);

	for (const Bitmap &bitmap : bitmaps)
	{
		if (bitmap.offset < 0 || bitmap.size < 0 || (size_t)bitmap.offset + bitmap.size > m_images->size())
			return fail("A bitmap points outside the image data.");
	}

	timelines.clear();
	timelines.reserve(timelineRecords.size());
	for (const TimelineRecord &record : timelineRecords)
	{
		Timeline timeline;
		timeline.record = record;
		if (!sliceValid(record.frameIndex, record.frameCount, frames) || !sliceValid(record.actionIndex, record.actionCount, actions))
			return fail("A timeline points outside the frame or action tables.");
		for (int i = 0; i < record.frameCount; ++i)
		{
			Frame frame;
			frame.record = frames[record.frameIndex + i];
			if (!sliceValid(frame.record.eventIndex, frame.record.eventCount, events))
				return fail("A frame points outside the event table.");
			frame.events.assign(events.begin() + frame.record.eventIndex, events.begin() + frame.record.eventIndex + frame.record.eventCount);
			timeline.frames.push_back(std::move(frame));
		}
		timeline.actions.assign(actions.begin() + record.actionIndex, actions.begin() + record.actionIndex + record.actionCount);
		timelines.push_back(std::move(timeline));
	}

	shapes.clear();
	shapes.reserve(shapeRecords.size());
	for (const ShapeRecord &record : shapeRecords)
	{
		Shape shape;
		shape.record = record;
		if (!sliceValid(record.componentIndex, record.componentCount, components))
			return fail("A shape points outside the component table.");
		for (int i = 0; i < record.componentCount; ++i)
		{
			ShapeComponent component;
			component.record = components[record.componentIndex + i];
			if (!sliceValid(component.record.vertIndex, component.record.vertCount, verts))
				return fail("A shape component points outside the vertex table.");
			component.verts.assign(verts.begin() + component.record.vertIndex, verts.begin() + component.record.vertIndex + component.record.vertCount);
			shape.components.push_back(std::move(component));
		}
		shapes.push_back(std::move(shape));
	}

	return true;
}

std::vector<uint8_t> File::save() const
{
	std::vector<TimelineRecord> timelineRecords;
	std::vector<TimelineAction> actions;
	std::vector<FrameRecord> frames;
	std::vector<TimelineEvent> events;
	for (const Timeline &timeline : timelines)
	{
		TimelineRecord record = timeline.record;
		record.frameIndex = (int16_t)frames.size();
		record.frameCount = (int16_t)timeline.frames.size();
		record.actionIndex = (int16_t)actions.size();
		record.actionCount = (int16_t)timeline.actions.size();
		timelineRecords.push_back(record);
		for (const Frame &frame : timeline.frames)
		{
			FrameRecord frameRecord = frame.record;
			frameRecord.eventIndex = (int32_t)events.size();
			frameRecord.eventCount = (int32_t)frame.events.size();
			frames.push_back(frameRecord);
			events.insert(events.end(), frame.events.begin(), frame.events.end());
		}
		actions.insert(actions.end(), timeline.actions.begin(), timeline.actions.end());
	}

	std::vector<ShapeRecord> shapeRecords;
	std::vector<ShapeComponentRecord> components;
	std::vector<Vert> verts;
	for (const Shape &shape : shapes)
	{
		ShapeRecord record = shape.record;
		record.componentIndex = (int32_t)components.size();
		record.componentCount = (int32_t)shape.components.size();
		shapeRecords.push_back(record);
		for (const ShapeComponent &component : shape.components)
		{
			ShapeComponentRecord componentRecord = component.record;
			componentRecord.vertIndex = (int32_t)verts.size();
			componentRecord.vertCount = (int32_t)component.verts.size();
			components.push_back(componentRecord);
			verts.insert(verts.end(), component.verts.begin(), component.verts.end());
		}
	}

	Header out = header;
	out.timelineCount = (int32_t)timelineRecords.size();
	out.timelineEventNameCount = (int32_t)eventNames.size();
	out.timelineActionCount = (int32_t)actions.size();
	out.shapeCount = (int32_t)shapeRecords.size();
	out.shapeComponentCount = (int32_t)components.size();
	out.vertCount = (int32_t)verts.size();
	out.timelineFrameCount = (int32_t)frames.size();
	out.timelineEventCount = (int32_t)events.size();
	out.referenceCount = (int32_t)references.size();
	out.edittextCount = (int32_t)edittexts.size();
	out.symbolCount = (int32_t)symbols.size();
	out.bitmapCount = (int32_t)bitmaps.size();
	out.fontNameCount = (int32_t)fontNames.size();
	out.importAssetCount = (int32_t)importAssets.size();

	Writer writer(bigEndian);
	writer.put(out);
	writer.putAll(timelineRecords);
	writer.putAll(actions);
	writer.putAll(shapeRecords);
	writer.putAll(components);
	writer.putAll(verts);
	writer.putAll(frames);
	writer.putAll(events);
	writer.putAll(eventNames);
	writer.putAll(references);
	writer.putAll(edittexts);
	writer.putAll(fontNames);
	writer.putAll(symbols);
	writer.putAll(importAssets);
	writer.putAll(bitmaps);
	if (m_images && !m_images->empty())
		writer.putBytes(m_images->data(), m_images->size());

	std::vector<uint8_t> &buffer = writer.buffer();
	uint32_t contentSize = (uint32_t)(buffer.size() - sizeof(Header));
	if (bigEndian)
		swap4(&contentSize);
	memcpy(buffer.data() + offsetof(Header, contentSize), &contentSize, 4);
	return std::move(buffer);
}

File File::createEmpty(float width, float height, const std::string &swfName)
{
	File file;
	file.header.version = 1;
	memcpy(file.header.signature, "IUF", 3);
	setFixedString(file.header.swfFileName, swfName);
	file.header.frameSize = { 0.0f, width, 0.0f, height };

	Timeline root{};
	root.record.symbolIndex = -1;
	root.frames.push_back(Frame{});
	file.timelines.push_back(root);
	file.m_images = std::make_shared<const std::vector<uint8_t>>();
	return file;
}

const uint8_t *File::bitmapData(int index) const
{
	if (index < 0 || index >= (int)bitmaps.size() || !m_images)
		return nullptr;
	return m_images->data() + bitmaps[index].offset;
}

int File::bitmapDataSize(int index) const
{
	if (index < 0 || index >= (int)bitmaps.size())
		return 0;
	return bitmaps[index].size;
}

void File::replaceBitmapData(int index, const std::vector<uint8_t> &data, int32_t format, int32_t width, int32_t height, int32_t zlibDataOffset)
{
	if (index < 0 || index >= (int)bitmaps.size())
		return;

	Bitmap &target = bitmaps[index];
	const std::vector<uint8_t> &old = *m_images;
	int32_t start = target.offset;
	int32_t end = target.offset + target.size;
	int32_t delta = (int32_t)data.size() - target.size;

	auto blob = std::make_shared<std::vector<uint8_t>>();
	blob->reserve(old.size() + delta);
	blob->insert(blob->end(), old.begin(), old.begin() + start);
	blob->insert(blob->end(), data.begin(), data.end());
	blob->insert(blob->end(), old.begin() + end, old.end());

	for (int i = 0; i < (int)bitmaps.size(); ++i)
	{
		if (i != index && bitmaps[i].offset >= end)
			bitmaps[i].offset += delta;
	}
	target.format = format;
	target.width = width;
	target.height = height;
	target.size = (int32_t)data.size();
	target.zlibDataOffset = zlibDataOffset;
	header.imagesSize += delta;
	m_images = blob;
}

int32_t File::appendImageData(const std::vector<uint8_t> &data)
{
	auto blob = std::make_shared<std::vector<uint8_t>>();
	if (m_images)
		*blob = *m_images;
	int32_t offset = (int32_t)blob->size();
	blob->insert(blob->end(), data.begin(), data.end());
	header.imagesSize = (int32_t)blob->size();
	m_images = blob;
	return offset;
}

int File::findSymbol(const std::string &name) const
{
	for (int i = 0; i < (int)symbols.size(); ++i)
	{
		if (fixedString(symbols[i].name) == name)
			return i;
	}
	return -1;
}

int File::symbolForObject(ObjectType type, int index) const
{
	for (int i = 0; i < (int)symbols.size(); ++i)
	{
		if (symbols[i].objectType == (int32_t)type && symbols[i].index == index)
			return i;
	}
	return -1;
}

std::string File::symbolName(int symbolIndex) const
{
	if (symbolIndex < 0 || symbolIndex >= (int)symbols.size())
		return std::string();
	return fixedString(symbols[symbolIndex].name);
}

std::string File::objectDisplayName(ObjectType type, int index) const
{
	if (type == ObjectType::Reference && index >= 0 && index < (int)references.size())
		return fixedString(references[index].name);
	int symbol = symbolForObject(type, index);
	if (symbol >= 0)
		return symbolName(symbol);
	return std::string(objectTypeName(type)) + " " + std::to_string(index);
}

std::string File::eventName(int nameIndex) const
{
	if (nameIndex < 0 || nameIndex >= (int)eventNames.size())
		return std::string();
	return fixedString(eventNames[nameIndex].name);
}

int File::internEventName(const std::string &name)
{
	if (name.empty())
		return -1;
	for (int i = 0; i < (int)eventNames.size(); ++i)
	{
		if (fixedString(eventNames[i].name) == name)
			return i;
	}
	EventName entry;
	setFixedString(entry.name, name);
	eventNames.push_back(entry);
	return (int)eventNames.size() - 1;
}

std::string File::importLibraryFile(int importIndex) const
{
	if (importIndex < 0 || importIndex >= (int)importAssets.size())
		return std::string();
	std::string name = fixedString(importAssets[importIndex].name);
	size_t dot = name.find_last_of('.');
	if (dot != std::string::npos)
		name.resize(dot);
	return name + ".fui";
}

}
