#include "Edits.h"

#include "Commands.h"
#include "../fui/TimelineEdit.h"
#include "../render/Renderer.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>

namespace edits
{

namespace
{

fui::TimelineEvent *eventAt(Document &doc, const fui::EventLocation &location)
{
	if (!location.valid())
		return nullptr;
	return &doc.timeline().frames[location.frame].events[location.event];
}

fui::Rect emptyRect()
{
	return { FLT_MAX, -FLT_MAX, FLT_MAX, -FLT_MAX };
}

void unite(fui::Rect &target, const fui::Rect &rect)
{
	target.minX = std::min(target.minX, rect.minX);
	target.maxX = std::max(target.maxX, rect.maxX);
	target.minY = std::min(target.minY, rect.minY);
	target.maxY = std::max(target.maxY, rect.maxY);
}

bool hasArea(const fui::Rect &rect)
{
	return rect.maxX >= rect.minX && rect.maxY >= rect.minY;
}

void translate(Document &doc, int depth, float dx, float dy)
{
	fui::Instance *child = doc.childAtDepth(depth);
	if (!child || (dx == 0.0f && dy == 0.0f))
		return;
	fui::Matrix matrix = child->matrix;
	matrix.translateX += dx;
	matrix.translateY += dy;
	setMatrix(doc, depth, matrix);
}

}

fui::TimelineEvent *placement(Document &doc, int depth)
{
	return eventAt(doc, fui::findPlacement(doc.timeline(), depth, doc.frame));
}

fui::TimelineEvent *propertyKey(Document &doc, int depth, uint8_t property)
{
	return eventAt(doc, fui::findPropertyKey(doc.timeline(), depth, doc.frame, property));
}

bool transformWholeInstance = true;

namespace
{

void carryTransform(fui::Timeline &timeline, int depth, int keyFrame, int keyEvent, const fui::Matrix &change)
{
	fui::EventLocation place = fui::findPlacement(timeline, depth, keyFrame);
	if (!place.valid())
		return;
	for (int f = place.frame; f < (int)timeline.frames.size(); ++f)
	{
		std::vector<fui::TimelineEvent> &events = timeline.frames[f].events;
		for (int e = 0; e < (int)events.size(); ++e)
		{
			fui::TimelineEvent &event = events[e];
			if (event.depth != depth || (f == place.frame && e < place.event))
				continue;
			bool start = f == place.frame && e == place.event;
			if (!start && (event.eventType & (fui::Event_Remove | fui::Event_Place)))
				return;
			if (f == keyFrame && e == keyEvent)
				continue;
			if (event.eventType & fui::Event_Matrix)
				event.matrix = event.matrix * change;
		}
	}
}

}

bool setMatrix(Document &doc, int depth, const fui::Matrix &matrix)
{
	fui::EventLocation location = fui::findPropertyKey(doc.timeline(), depth, doc.frame, fui::Event_Matrix);
	fui::TimelineEvent *event = eventAt(doc, location);
	if (!event)
		return false;
	fui::Matrix previous = (event->eventType & fui::Event_Matrix) ? event->matrix : fui::Matrix::identity();
	float det = previous.scaleX * previous.scaleY - previous.rotateSkew0 * previous.rotateSkew1;
	if (transformWholeInstance && std::fabs(det) > 1e-12f && previous != matrix)
		carryTransform(doc.timeline(), depth, location.frame, location.event, previous.inverse() * matrix);
	event->eventType |= fui::Event_Matrix;
	event->matrix = matrix;
	if (fui::Instance *child = doc.childAtDepth(depth))
		child->matrix = matrix;
	doc.markDirty();
	return true;
}

bool setColorTransform(Document &doc, int depth, const fui::ColorTransform &colorTransform)
{
	fui::TimelineEvent *event = propertyKey(doc, depth, fui::Event_ColorTransform);
	if (!event)
		return false;
	event->eventType |= fui::Event_ColorTransform;
	event->colorTransform = colorTransform;
	if (fui::Instance *child = doc.childAtDepth(depth))
		child->colorTransform = colorTransform;
	doc.markDirty();
	return true;
}

bool setInstanceName(Document &doc, int depth, const std::string &name)
{
	fui::TimelineEvent *event = placement(doc, depth);
	if (!event)
		return false;
	event->nameIndex = (int16_t)doc.file.internEventName(name);
	if (fui::Instance *child = doc.childAtDepth(depth))
		child->name = name;
	doc.markDirty();
	return true;
}

bool setClipDepth(Document &doc, int depth, int clipDepth)
{
	fui::TimelineEvent *event = placement(doc, depth);
	if (!event)
		return false;
	event->clipDepth = (uint16_t)std::max(0, clipDepth);
	doc.markDirty();
	doc.rebuildScene();
	return true;
}

void transformSelection(Document &doc, const std::function<fui::Matrix(const fui::Matrix &)> &transform)
{
	for (int depth : doc.selection)
	{
		fui::Instance *child = doc.childAtDepth(depth);
		if (child)
			setMatrix(doc, depth, transform(child->matrix));
	}
}

fui::Rect instanceBounds(Document &doc, Renderer &renderer, int depth)
{
	fui::Instance *child = doc.childAtDepth(depth);
	if (!child)
		return emptyRect();
	fui::Rect local = renderer.localBounds(*child);
	if (!hasArea(local))
		local = { -4.0f, 4.0f, -4.0f, 4.0f };
	return child->matrix.transformRect(local);
}

fui::Rect selectionBounds(Document &doc, Renderer &renderer)
{
	fui::Rect bounds = emptyRect();
	for (int depth : doc.selection)
	{
		fui::Rect rect = instanceBounds(doc, renderer, depth);
		if (hasArea(rect))
			unite(bounds, rect);
	}
	return bounds;
}

fui::Rect stageRect(const Document &doc)
{
	return doc.file.header.frameSize;
}

int placeItem(Document &doc, const LibraryItem &item, float x, float y)
{
	if (!item.valid())
		return -1;
	fui::Timeline &timeline = doc.timeline();
	fui::TimelineEvent event{};
	event.eventType = fui::Event_Place | fui::Event_Matrix | fui::Event_ColorTransform;
	event.nameIndex = -1;
	event.colorTransform = fui::ColorTransform::identity();

	if (item.file == &doc.file)
	{
		if (item.type == fui::ObjectType::Timeline && item.index == doc.currentTimeline())
			return -1;
		event.objectType = (uint8_t)item.type;
		event.index = (uint16_t)item.index;
	}
	else
	{
		int libraryIndex = doc.libraries.indexOf(item.file);
		if (libraryIndex < 0 || item.symbol < 0)
			return -1;
		std::string symbol = item.file->symbolName(item.symbol);
		std::vector<int> imports = doc.libraries.importsOf(&doc.file);
		int importIndex = -1;
		for (int i = 0; i < (int)imports.size(); ++i)
		{
			if (imports[i] == libraryIndex)
				importIndex = i;
		}
		if (importIndex < 0)
			importIndex = addImport(doc, doc.libraries.library(libraryIndex).name);
		int reference = -1;
		for (int i = 0; i < (int)doc.file.references.size(); ++i)
		{
			if (fui::fixedString(doc.file.references[i].name) == symbol)
				reference = i;
		}
		if (reference < 0)
		{
			fui::Reference added{};
			added.symbolIndex = -1;
			fui::setFixedString(added.name, symbol);
			added.fileIndex = importIndex;
			doc.file.references.push_back(added);
			reference = (int)doc.file.references.size() - 1;
		}
		event.objectType = (uint8_t)fui::ObjectType::Reference;
		event.index = (uint16_t)reference;
	}

	int depth = -1;
	if (doc.activeDepth > 0 && !fui::isOccupied(timeline, doc.activeDepth, doc.frame) &&
		fui::findEventAtDepth(timeline.frames[doc.frame], doc.activeDepth) < 0)
		depth = doc.activeDepth;
	if (depth < 0)
	{
		depth = fui::nextFreeDepth(timeline);
		for (int extra : doc.extraLayers())
			depth = std::max(depth, extra + 1);
	}
	event.depth = (uint16_t)depth;
	event.matrix = fui::Matrix::translation(x, y);
	timeline.frames[doc.frame].events.push_back(event);
	doc.extraLayers().erase(depth);
	doc.markDirty();
	doc.rebuildScene();
	return depth;
}

bool removeInstance(Document &doc, int depth)
{
	fui::Timeline &timeline = doc.timeline();
	fui::clearKeyframe(timeline, depth, doc.frame);
	if (fui::isOccupied(timeline, depth, doc.frame))
		fui::insertBlankKeyframe(timeline, depth, doc.frame);
	doc.markDirty();
	return true;
}

void removeSelection(Document &doc)
{
	std::vector<int> depths = doc.selection;
	for (int depth : depths)
		removeInstance(doc, depth);
	doc.clearSelection();
	doc.rebuildScene();
}

void align(Document &doc, Renderer &renderer, int command, bool toStage)
{
	if (doc.selection.empty())
		return;
	fui::Rect target = toStage || doc.selection.size() == 1 ? stageRect(doc) : selectionBounds(doc, renderer);
	for (int depth : doc.selection)
	{
		fui::Rect bounds = instanceBounds(doc, renderer, depth);
		if (!hasArea(bounds))
			continue;
		float dx = 0.0f;
		float dy = 0.0f;
		switch (command)
		{
		case Cmd_AlignLeft: dx = target.minX - bounds.minX; break;
		case Cmd_AlignRight: dx = target.maxX - bounds.maxX; break;
		case Cmd_AlignCenterH: dx = (target.minX + target.maxX - bounds.minX - bounds.maxX) * 0.5f; break;
		case Cmd_AlignTop: dy = target.minY - bounds.minY; break;
		case Cmd_AlignBottom: dy = target.maxY - bounds.maxY; break;
		case Cmd_AlignCenterV: dy = (target.minY + target.maxY - bounds.minY - bounds.maxY) * 0.5f; break;
		default: break;
		}
		translate(doc, depth, dx, dy);
	}
}

void distribute(Document &doc, Renderer &renderer, bool horizontal)
{
	if (doc.selection.size() < 3)
		return;
	struct Entry
	{
		int depth;
		float center;
	};
	std::vector<Entry> entries;
	for (int depth : doc.selection)
	{
		fui::Rect bounds = instanceBounds(doc, renderer, depth);
		float center = horizontal ? (bounds.minX + bounds.maxX) * 0.5f : (bounds.minY + bounds.maxY) * 0.5f;
		entries.push_back({ depth, center });
	}
	std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) { return a.center < b.center; });
	float first = entries.front().center;
	float step = (entries.back().center - first) / (float)(entries.size() - 1);
	for (size_t i = 1; i + 1 < entries.size(); ++i)
	{
		float delta = first + step * (float)i - entries[i].center;
		translate(doc, entries[i].depth, horizontal ? delta : 0.0f, horizontal ? 0.0f : delta);
	}
}

void matchSize(Document &doc, Renderer &renderer, bool width, bool height)
{
	if (doc.selection.size() < 2)
		return;
	float targetWidth = 0.0f;
	float targetHeight = 0.0f;
	for (int depth : doc.selection)
	{
		fui::Rect bounds = instanceBounds(doc, renderer, depth);
		targetWidth = std::max(targetWidth, bounds.width());
		targetHeight = std::max(targetHeight, bounds.height());
	}
	for (int depth : doc.selection)
	{
		fui::Instance *child = doc.childAtDepth(depth);
		fui::Rect bounds = instanceBounds(doc, renderer, depth);
		if (!child || bounds.width() <= 0.0f || bounds.height() <= 0.0f)
			continue;
		float sx = width ? targetWidth / bounds.width() : 1.0f;
		float sy = height ? targetHeight / bounds.height() : 1.0f;
		fui::Matrix matrix = child->matrix;
		float ox = bounds.minX;
		float oy = bounds.minY;
		fui::Matrix scaled = fui::Matrix::translation(ox, oy) * fui::Matrix::scaling(sx, sy) * fui::Matrix::translation(-ox, -oy) * matrix;
		setMatrix(doc, depth, scaled);
	}
}

void arrange(Document &doc, int command)
{
	if (doc.selection.empty())
		return;
	fui::Timeline &timeline = doc.timeline();
	std::vector<int> selected = doc.selection;
	std::vector<int> result;
	for (int depth : selected)
	{
		std::vector<int> depths = doc.layers();
		std::sort(depths.begin(), depths.end());
		auto it = std::find(depths.begin(), depths.end(), depth);
		if (it == depths.end())
		{
			result.push_back(depth);
			continue;
		}
		int position = (int)(it - depths.begin());
		int target = depth;
		switch (command)
		{
		case Cmd_BringForward:
			if (position + 1 < (int)depths.size())
				target = depths[position + 1];
			break;
		case Cmd_SendBackward:
			if (position > 0)
				target = depths[position - 1];
			break;
		case Cmd_BringToFront:
			target = depths.back() + (depths.back() == depth ? 0 : 1);
			break;
		case Cmd_SendToBack:
			if (position > 0)
				target = depths.front() > 1 ? depths.front() - 1 : depths.front();
			break;
		default:
			break;
		}
		if (command == Cmd_SendToBack && target == depths.front() && position > 0)
		{
			for (int p = position; p > 0; --p)
				fui::moveLayer(timeline, depths[p], depths[p - 1]);
			target = depths.front();
		}
		else if (target != depth)
		{
			fui::moveLayer(timeline, depth, target);
		}
		result.push_back(target);
	}
	doc.markDirty();
	doc.rebuildScene();
	doc.select(result);
}

int newSymbol(Document &doc, const std::string &name)
{
	fui::Timeline timeline{};
	timeline.record.symbolIndex = (int32_t)doc.file.symbols.size();
	timeline.frames.push_back(fui::Frame{});
	doc.file.timelines.push_back(timeline);
	fui::Symbol symbol{};
	fui::setFixedString(symbol.name, name);
	symbol.objectType = (int32_t)fui::ObjectType::Timeline;
	symbol.index = (int32_t)doc.file.timelines.size() - 1;
	doc.file.symbols.push_back(symbol);
	doc.markDirty();
	return symbol.index;
}

bool renameSymbol(Document &doc, int symbolIndex, const std::string &name)
{
	if (symbolIndex < 0 || symbolIndex >= (int)doc.file.symbols.size() || name.empty())
		return false;
	if (doc.file.findSymbol(name) >= 0)
		return false;
	fui::setFixedString(doc.file.symbols[symbolIndex].name, name);
	doc.markDirty();
	return true;
}

// Import tables name libraries with .swf even inside FUI files, because that is what the game looks up.
std::string importDisplayName(const Document &doc, int importIndex)
{
	std::string name = fui::fixedString(doc.file.importAssets[importIndex].name);
	return doc.format == fui::SourceFormat::Fui ? fui::withFormatExtension(name, doc.format) : name;
}

void renameImport(Document &doc, int importIndex, const std::string &libraryFile)
{
	std::string name = doc.format == fui::SourceFormat::Fui ? fui::withFormatExtension(libraryFile, fui::SourceFormat::Swf) : libraryFile;
	fui::setFixedString(doc.file.importAssets[importIndex].name, name);
}

int addImport(Document &doc, const std::string &libraryFile)
{
	std::string name = libraryFile;
	size_t dot = name.find_last_of('.');
	if (dot != std::string::npos)
		name.resize(dot);
	name += ".swf";
	for (int i = 0; i < (int)doc.file.importAssets.size(); ++i)
	{
		if (_stricmp(fui::fixedString(doc.file.importAssets[i].name).c_str(), name.c_str()) == 0)
			return i;
	}
	fui::ImportAsset asset{};
	fui::setFixedString(asset.name, name);
	doc.file.importAssets.push_back(asset);
	doc.markDirty();
	return (int)doc.file.importAssets.size() - 1;
}

void removeImport(Document &doc, int importIndex)
{
	if (importIndex < 0 || importIndex >= (int)doc.file.importAssets.size())
		return;
	doc.file.importAssets.erase(doc.file.importAssets.begin() + importIndex);
	for (fui::Reference &reference : doc.file.references)
	{
		if (reference.fileIndex > importIndex)
			--reference.fileIndex;
	}
	doc.markDirty();
}

namespace
{

float cross(const fui::Vert &a, const fui::Vert &b, const fui::Vert &c)
{
	return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

float signedArea(const std::vector<fui::Vert> &points)
{
	float area = 0.0f;
	for (size_t i = 0; i < points.size(); ++i)
	{
		const fui::Vert &a = points[i];
		const fui::Vert &b = points[(i + 1) % points.size()];
		area += a.x * b.y - b.x * a.y;
	}
	return area * 0.5f;
}

bool insideTriangle(const fui::Vert &p, const fui::Vert &a, const fui::Vert &b, const fui::Vert &c)
{
	float d0 = cross(a, b, p);
	float d1 = cross(b, c, p);
	float d2 = cross(c, a, p);
	bool negative = d0 < 0 || d1 < 0 || d2 < 0;
	bool positive = d0 > 0 || d1 > 0 || d2 > 0;
	return !(negative && positive);
}

void fan(const std::vector<fui::Vert> &polygon, std::vector<fui::Vert> &out)
{
	for (size_t i = 1; i + 1 < polygon.size(); ++i)
	{
		out.push_back(polygon[0]);
		out.push_back(polygon[i]);
		out.push_back(polygon[i + 1]);
	}
}

std::vector<fui::Vert> clipHalf(const std::vector<fui::Vert> &polygon, const fui::Vert &a, const fui::Vert &b, float sign)
{
	std::vector<fui::Vert> out;
	for (size_t i = 0; i < polygon.size(); ++i)
	{
		const fui::Vert &p = polygon[i];
		const fui::Vert &q = polygon[(i + 1) % polygon.size()];
		float dp = cross(a, b, p) * sign;
		float dq = cross(a, b, q) * sign;
		if (dp >= 0)
			out.push_back(p);
		if ((dp >= 0) != (dq >= 0))
		{
			float t = dp / (dp - dq);
			out.push_back({ p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t });
		}
	}
	return out;
}

fui::Rect vertBounds(const std::vector<fui::Vert> &verts)
{
	fui::Rect bounds = emptyRect();
	for (const fui::Vert &v : verts)
		unite(bounds, { v.x, v.x, v.y, v.y });
	return bounds;
}

void refreshShapeRect(fui::Shape &shape)
{
	fui::Rect bounds = emptyRect();
	for (const fui::ShapeComponent &component : shape.components)
		unite(bounds, vertBounds(component.verts));
	if (hasArea(bounds))
		shape.record.rect = bounds;
}

int componentAt(const fui::Shape &shape, float x, float y)
{
	fui::Vert p = { x, y };
	for (int c = (int)shape.components.size() - 1; c >= 0; --c)
	{
		const std::vector<fui::Vert> &verts = shape.components[c].verts;
		for (size_t v = 0; v + 2 < verts.size(); v += 3)
		{
			if (insideTriangle(p, verts[v], verts[v + 1], verts[v + 2]))
				return c;
		}
	}
	return -1;
}

int freeDepth(Document &doc)
{
	int depth = fui::nextFreeDepth(doc.timeline());
	for (int extra : doc.extraLayers())
		depth = std::max(depth, extra + 1);
	return depth;
}

void replaceAt(Document &doc, int depth, fui::TimelineEvent event)
{
	fui::Timeline &timeline = doc.timeline();
	fui::clearKeyframe(timeline, depth, doc.frame);
	if (fui::isOccupied(timeline, depth, doc.frame))
		fui::insertBlankKeyframe(timeline, depth, doc.frame);
	event.depth = (uint16_t)depth;
	timeline.frames[doc.frame].events.push_back(event);
	doc.extraLayers().erase(depth);
}

int pushEvent(Document &doc, fui::TimelineEvent event)
{
	int depth = freeDepth(doc);
	event.depth = (uint16_t)depth;
	doc.timeline().frames[doc.frame].events.push_back(event);
	doc.extraLayers().erase(depth);
	return depth;
}

}

std::vector<fui::Vert> rectangleOutline(float x0, float y0, float x1, float y1)
{
	return { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };
}

std::vector<fui::Vert> ovalOutline(float x0, float y0, float x1, float y1)
{
	std::vector<fui::Vert> points;
	float cx = (x0 + x1) * 0.5f;
	float cy = (y0 + y1) * 0.5f;
	float rx = fabsf(x1 - x0) * 0.5f;
	float ry = fabsf(y1 - y0) * 0.5f;
	const int segments = 48;
	for (int i = 0; i < segments; ++i)
	{
		float angle = 6.2831853f * i / segments;
		points.push_back({ cx + cosf(angle) * rx, cy + sinf(angle) * ry });
	}
	return points;
}

std::vector<fui::Vert> fillVerts(const std::vector<fui::Vert> &outline)
{
	std::vector<fui::Vert> points;
	for (const fui::Vert &v : outline)
	{
		if (points.empty() || fabsf(points.back().x - v.x) > 1e-3f || fabsf(points.back().y - v.y) > 1e-3f)
			points.push_back(v);
	}
	while (points.size() > 1 && fabsf(points.back().x - points[0].x) <= 1e-3f && fabsf(points.back().y - points[0].y) <= 1e-3f)
		points.pop_back();
	std::vector<fui::Vert> out;
	if (points.size() < 3)
		return out;
	float orientation = signedArea(points) < 0 ? -1.0f : 1.0f;
	std::vector<int> ring;
	for (int i = 0; i < (int)points.size(); ++i)
		ring.push_back(i);
	int guard = (int)(ring.size() * ring.size()) + 16;
	size_t i = 0;
	while (ring.size() > 3 && guard-- > 0)
	{
		size_t count = ring.size();
		const fui::Vert &a = points[ring[(i + count - 1) % count]];
		const fui::Vert &b = points[ring[i % count]];
		const fui::Vert &c = points[ring[(i + 1) % count]];
		bool ear = cross(a, b, c) * orientation > 0;
		for (size_t k = 0; ear && k < count; ++k)
		{
			int index = ring[k];
			if (index == ring[(i + count - 1) % count] || index == ring[i % count] || index == ring[(i + 1) % count])
				continue;
			if (insideTriangle(points[index], a, b, c))
				ear = false;
		}
		if (ear)
		{
			out.push_back(a);
			out.push_back(b);
			out.push_back(c);
			ring.erase(ring.begin() + i % count);
			i = i % ring.size();
		}
		else
		{
			i = (i + 1) % count;
		}
	}
	std::vector<fui::Vert> rest;
	for (int index : ring)
		rest.push_back(points[index]);
	fan(rest, out);
	return out;
}

std::vector<fui::Vert> strokeVerts(const std::vector<fui::Vert> &points, float width, bool closed)
{
	std::vector<fui::Vert> out;
	float r = std::max(0.05f, width * 0.5f);
	auto cap = [&](const fui::Vert &p) {
		const int segments = 12;
		for (int k = 0; k < segments; ++k)
		{
			float a0 = 6.2831853f * k / segments;
			float a1 = 6.2831853f * (k + 1) / segments;
			out.push_back(p);
			out.push_back({ p.x + cosf(a0) * r, p.y + sinf(a0) * r });
			out.push_back({ p.x + cosf(a1) * r, p.y + sinf(a1) * r });
		}
	};
	auto quad = [&](const fui::Vert &a, const fui::Vert &b) {
		float dx = b.x - a.x;
		float dy = b.y - a.y;
		float length = sqrtf(dx * dx + dy * dy);
		if (length < 1e-4f)
			return;
		float nx = -dy / length * r;
		float ny = dx / length * r;
		out.push_back({ a.x + nx, a.y + ny });
		out.push_back({ b.x + nx, b.y + ny });
		out.push_back({ b.x - nx, b.y - ny });
		out.push_back({ a.x + nx, a.y + ny });
		out.push_back({ b.x - nx, b.y - ny });
		out.push_back({ a.x - nx, a.y - ny });
	};
	for (size_t i = 0; i + 1 < points.size(); ++i)
		quad(points[i], points[i + 1]);
	if (closed && points.size() > 2)
		quad(points.back(), points[0]);
	for (const fui::Vert &p : points)
		cap(p);
	return out;
}

int addShape(Document &doc, const std::vector<ShapeFill> &fills)
{
	fui::Rect bounds = emptyRect();
	for (const ShapeFill &fill : fills)
		unite(bounds, vertBounds(fill.verts));
	if (!hasArea(bounds))
		return -1;
	fui::Shape shape{};
	shape.record.symbolIndex = -1;
	shape.record.rect = { 0.0f, bounds.maxX - bounds.minX, 0.0f, bounds.maxY - bounds.minY };
	for (const ShapeFill &fill : fills)
	{
		if (fill.verts.size() < 3)
			continue;
		fui::ShapeComponent component{};
		component.record.fill.type = 1;
		component.record.fill.color = fui::colorToFile(fill.color);
		component.record.fill.bitmapIndex = -1;
		component.record.fill.matrix = fui::Matrix::identity();
		for (const fui::Vert &v : fill.verts)
			component.verts.push_back({ v.x - bounds.minX, v.y - bounds.minY });
		shape.components.push_back(component);
	}
	if (shape.components.empty())
		return -1;
	doc.file.shapes.push_back(shape);
	LibraryItem item;
	item.file = &doc.file;
	item.type = fui::ObjectType::Shape;
	item.index = (int)doc.file.shapes.size() - 1;
	return placeItem(doc, item, bounds.minX, bounds.minY);
}

int addText(Document &doc, float x, float y, const fui::Color &color, const std::string &content)
{
	fui::EditText text{};
	if (!doc.file.edittexts.empty())
	{
		text = doc.file.edittexts[0];
	}
	else
	{
		text.fontId = doc.file.fontNames.empty() ? 0 : doc.file.fontNames[0].id;
		text.fontScale = 16.0f;
	}
	float size = text.fontScale != 0.0f ? text.fontScale : 16.0f;
	float width = std::max(40.0f, size * 0.6f * (float)content.size() + size);
	text.rect = { 0.0f, width, 0.0f, size * 1.4f };
	text.color = fui::colorToFile(color);
	fui::setFixedString(text.htmlTextFormat, content);
	doc.file.edittexts.push_back(text);
	LibraryItem item;
	item.file = &doc.file;
	item.type = fui::ObjectType::EditText;
	item.index = (int)doc.file.edittexts.size() - 1;
	return placeItem(doc, item, x, y);
}

bool sampleColor(Document &doc, int depth, float x, float y, fui::Color &color)
{
	fui::Instance *child = doc.childAtDepth(depth);
	if (!child || !child->object.valid())
		return false;
	const fui::File &file = *child->object.file;
	if (child->object.type == fui::ObjectType::EditText)
	{
		color = fui::colorFromFile(file.edittexts[child->object.index].color);
		return true;
	}
	if (child->object.type != fui::ObjectType::Shape)
		return false;
	float lx, ly;
	child->matrix.inverse().apply(x, y, lx, ly);
	const fui::Shape &shape = file.shapes[child->object.index];
	int c = componentAt(shape, lx, ly);
	if (c < 0 || shape.components[c].record.fill.type != 1)
		return false;
	color = fui::colorFromFile(shape.components[c].record.fill.color);
	return true;
}

bool recolor(Document &doc, int depth, float x, float y, const fui::Color &color)
{
	fui::Instance *child = doc.childAtDepth(depth);
	if (!child || child->object.file != &doc.file)
		return false;
	if (child->object.type == fui::ObjectType::EditText)
	{
		doc.file.edittexts[child->object.index].color = fui::colorToFile(color);
		doc.markDirty();
		return true;
	}
	if (child->object.type != fui::ObjectType::Shape)
		return false;
	float lx, ly;
	child->matrix.inverse().apply(x, y, lx, ly);
	fui::Shape &shape = doc.file.shapes[child->object.index];
	int c = componentAt(shape, lx, ly);
	if (c < 0 || shape.components[c].record.fill.type != 1)
		return false;
	shape.components[c].record.fill.color = fui::colorToFile(color);
	doc.markDirty();
	return true;
}

bool erase(Document &doc, float x, float y, float radius)
{
	bool changed = false;
	std::vector<int> emptied;
	for (int depth : doc.layers())
	{
		if (doc.lockedLayers().count(depth) || doc.hiddenLayers().count(depth))
			continue;
		fui::Instance *child = doc.childAtDepth(depth);
		if (!child || child->object.file != &doc.file || child->object.type != fui::ObjectType::Shape)
			continue;
		const fui::Matrix &m = child->matrix;
		float det = fabsf(m.scaleX * m.scaleY - m.rotateSkew0 * m.rotateSkew1);
		float r = radius / std::max(1e-3f, sqrtf(det));
		float cx, cy;
		m.inverse().apply(x, y, cx, cy);
		std::vector<fui::Vert> circle;
		const int segments = 16;
		for (int k = 0; k < segments; ++k)
		{
			float angle = 6.2831853f * k / segments;
			circle.push_back({ cx + cosf(angle) * r, cy + sinf(angle) * r });
		}
		float sign = signedArea(circle) < 0 ? -1.0f : 1.0f;
		fui::Shape &shape = doc.file.shapes[child->object.index];
		bool touched = false;
		for (fui::ShapeComponent &component : shape.components)
		{
			std::vector<fui::Vert> kept;
			bool hit = false;
			for (size_t v = 0; v + 2 < component.verts.size(); v += 3)
			{
				std::vector<fui::Vert> triangle(component.verts.begin() + v, component.verts.begin() + v + 3);
				fui::Rect box = vertBounds(triangle);
				if (box.maxX < cx - r || box.minX > cx + r || box.maxY < cy - r || box.minY > cy + r)
				{
					kept.insert(kept.end(), triangle.begin(), triangle.end());
					continue;
				}
				std::vector<fui::Vert> remaining = triangle;
				size_t before = kept.size();
				for (int k = 0; k < segments && remaining.size() >= 3; ++k)
				{
					const fui::Vert &a = circle[k];
					const fui::Vert &b = circle[(k + 1) % segments];
					fan(clipHalf(remaining, a, b, -sign), kept);
					remaining = clipHalf(remaining, a, b, sign);
				}
				if (remaining.size() < 3)
				{
					kept.resize(before);
					kept.insert(kept.end(), triangle.begin(), triangle.end());
					continue;
				}
				hit = true;
			}
			if (hit)
			{
				component.verts = kept;
				touched = true;
			}
		}
		if (!touched)
			continue;
		shape.components.erase(std::remove_if(shape.components.begin(), shape.components.end(),
			[](const fui::ShapeComponent &component) { return component.verts.size() < 3; }), shape.components.end());
		if (shape.components.empty())
			emptied.push_back(depth);
		else
			refreshShapeRect(shape);
		changed = true;
	}
	for (int depth : emptied)
		removeInstance(doc, depth);
	if (changed)
	{
		doc.markDirty();
		doc.rebuildScene();
	}
	return changed;
}

std::vector<fui::TimelineEvent> copySelection(Document &doc)
{
	std::vector<fui::TimelineEvent> events;
	std::vector<int> depths = doc.selection;
	std::sort(depths.begin(), depths.end());
	for (int depth : depths)
	{
		fui::TimelineEvent *source = placement(doc, depth);
		fui::Instance *child = doc.childAtDepth(depth);
		if (!source || !child)
			continue;
		fui::TimelineEvent event = *source;
		event.eventType = fui::Event_Place | fui::Event_Matrix | fui::Event_ColorTransform;
		event.matrix = child->matrix;
		event.colorTransform = child->colorTransform;
		event.clipDepth = 0;
		events.push_back(event);
	}
	return events;
}

std::vector<int> paste(Document &doc, const std::vector<fui::TimelineEvent> &events, float dx, float dy)
{
	std::vector<int> depths;
	for (fui::TimelineEvent event : events)
	{
		event.matrix.translateX += dx;
		event.matrix.translateY += dy;
		if (event.nameIndex >= 0 && event.nameIndex < (int)doc.file.eventNames.size())
		{
			std::string name = fui::fixedString(doc.file.eventNames[event.nameIndex].name);
			for (int depth : doc.layers())
			{
				fui::Instance *child = doc.childAtDepth(depth);
				if (child && child->name == name)
					event.nameIndex = -1;
			}
		}
		depths.push_back(pushEvent(doc, event));
	}
	if (!depths.empty())
	{
		doc.markDirty();
		doc.rebuildScene();
	}
	return depths;
}

int convertToSymbol(Document &doc, Renderer &renderer, const std::string &name)
{
	if (doc.selection.empty() || doc.file.findSymbol(name) >= 0)
		return -1;
	fui::Rect bounds = selectionBounds(doc, renderer);
	if (!hasArea(bounds))
		return -1;
	std::vector<fui::TimelineEvent> events = copySelection(doc);
	if (events.empty())
		return -1;
	std::vector<int> depths = doc.selection;
	std::sort(depths.begin(), depths.end());
	int timelineIndex = newSymbol(doc, name);
	fui::Timeline &inner = doc.file.timelines[timelineIndex];
	int innerDepth = 1;
	for (fui::TimelineEvent event : events)
	{
		event.matrix = fui::Matrix::translation(-bounds.minX, -bounds.minY) * event.matrix;
		event.depth = (uint16_t)innerDepth++;
		inner.frames[0].events.push_back(event);
	}
	for (size_t i = 1; i < depths.size(); ++i)
		removeInstance(doc, depths[i]);
	fui::TimelineEvent placed{};
	placed.eventType = fui::Event_Place | fui::Event_Matrix | fui::Event_ColorTransform;
	placed.objectType = (uint8_t)fui::ObjectType::Timeline;
	placed.index = (uint16_t)timelineIndex;
	placed.nameIndex = -1;
	placed.matrix = fui::Matrix::translation(bounds.minX, bounds.minY);
	placed.colorTransform = fui::ColorTransform::identity();
	replaceAt(doc, depths[0], placed);
	doc.markDirty();
	doc.rebuildScene();
	return depths[0];
}

std::vector<int> breakApart(Document &doc, int depth)
{
	std::vector<int> depths;
	fui::Instance *child = doc.childAtDepth(depth);
	if (!child || child->object.file != &doc.file || child->object.type != fui::ObjectType::Timeline)
		return depths;
	const fui::Timeline &inner = doc.file.timelines[child->object.index];
	std::vector<fui::TimelineEvent> events;
	for (const std::unique_ptr<fui::Instance> &grand : child->children)
	{
		fui::EventLocation location = fui::findPlacement(inner, grand->depth, child->frame);
		if (!location.valid())
			continue;
		fui::TimelineEvent event = inner.frames[location.frame].events[location.event];
		event.eventType = fui::Event_Place | fui::Event_Matrix | fui::Event_ColorTransform;
		event.matrix = child->matrix * grand->matrix;
		event.colorTransform = child->colorTransform * grand->colorTransform;
		event.clipDepth = 0;
		events.push_back(event);
	}
	if (events.empty())
		return depths;
	replaceAt(doc, depth, events[0]);
	depths.push_back(depth);
	for (size_t i = 1; i < events.size(); ++i)
		depths.push_back(pushEvent(doc, events[i]));
	doc.markDirty();
	doc.rebuildScene();
	return depths;
}

namespace
{

struct FrameState
{
	bool occupied = false;
	fui::TimelineEvent place{};
};

FrameState frameState(Document &doc, int depth, int frame)
{
	FrameState state;
	fui::Timeline &timeline = doc.timeline();
	if (frame < 0 || frame >= (int)timeline.frames.size())
		return state;
	fui::EventLocation location = fui::findPlacement(timeline, depth, frame);
	if (!location.valid())
		return state;
	state.occupied = true;
	state.place = timeline.frames[location.frame].events[location.event];
	state.place.eventType = fui::Event_Place | fui::Event_Matrix | fui::Event_ColorTransform;
	if (doc.frame != frame)
		doc.setFrame(frame);
	if (fui::Instance *child = doc.childAtDepth(depth))
	{
		state.place.matrix = child->matrix;
		state.place.colorTransform = child->colorTransform;
	}
	return state;
}

void restoreState(Document &doc, int depth, int frame, const FrameState &state)
{
	fui::Timeline &timeline = doc.timeline();
	if (frame >= (int)timeline.frames.size())
		return;
	fui::clearKeyframe(timeline, depth, frame);
	if (fui::isOccupied(timeline, depth, frame))
		fui::insertBlankKeyframe(timeline, depth, frame);
	if (state.occupied)
	{
		fui::TimelineEvent event = state.place;
		event.depth = (uint16_t)depth;
		timeline.frames[frame].events.push_back(event);
	}
}

}

std::vector<std::vector<fui::TimelineEvent>> copyFrames(Document &doc, int first, int last, const std::vector<int> &depths)
{
	fui::Timeline &timeline = doc.timeline();
	last = std::min(last, (int)timeline.frames.size() - 1);
	int saved = doc.frame;
	std::vector<std::vector<fui::TimelineEvent>> frames;
	for (int f = first; f <= last; ++f)
	{
		std::vector<fui::TimelineEvent> events;
		for (int depth : depths)
		{
			if (f == first)
			{
				FrameState state = frameState(doc, depth, f);
				if (state.occupied)
					events.push_back(state.place);
				continue;
			}
			for (const fui::TimelineEvent &event : timeline.frames[f].events)
			{
				if (event.depth == depth)
					events.push_back(event);
			}
		}
		frames.push_back(events);
	}
	if (doc.frame != saved)
		doc.setFrame(saved);
	return frames;
}

void clearFrames(Document &doc, int first, int last, const std::vector<int> &depths)
{
	fui::Timeline &timeline = doc.timeline();
	last = std::min(last, (int)timeline.frames.size() - 1);
	if (first > last)
		return;
	int saved = doc.frame;
	std::vector<FrameState> after;
	for (int depth : depths)
		after.push_back(frameState(doc, depth, last + 1));
	for (size_t i = 0; i < depths.size(); ++i)
	{
		for (int f = first; f <= last; ++f)
			fui::clearKeyframe(timeline, depths[i], f);
		if (fui::isOccupied(timeline, depths[i], first))
			fui::insertBlankKeyframe(timeline, depths[i], first);
		restoreState(doc, depths[i], last + 1, after[i]);
	}
	doc.markDirty();
	doc.setFrame(saved);
}

bool pasteFrames(Document &doc, const std::vector<std::vector<fui::TimelineEvent>> &frames, const std::vector<int> &depths, int first, int depthOffset)
{
	if (frames.empty() || depths.empty())
		return false;
	fui::Timeline &timeline = doc.timeline();
	int last = first + (int)frames.size() - 1;
	int saved = doc.frame;
	std::vector<FrameState> after;
	for (int source : depths)
		after.push_back(frameState(doc, source + depthOffset, last + 1));
	fui::ensureFrameCount(timeline, last + 1);
	bool pasted = false;
	for (size_t i = 0; i < depths.size(); ++i)
	{
		int depth = depths[i] + depthOffset;
		if (depth < 1 || depth > 0xFFFF)
			continue;
		for (int f = first; f <= last; ++f)
			fui::clearKeyframe(timeline, depth, f);
		if (fui::isOccupied(timeline, depth, first))
			fui::insertBlankKeyframe(timeline, depth, first);
		for (size_t k = 0; k < frames.size(); ++k)
		{
			for (fui::TimelineEvent event : frames[k])
			{
				if (event.depth != depths[i])
					continue;
				event.depth = (uint16_t)depth;
				timeline.frames[first + k].events.push_back(event);
			}
		}
		restoreState(doc, depth, last + 1, after[i]);
		doc.extraLayers().erase(depth);
		pasted = true;
	}
	doc.markDirty();
	doc.setFrame(saved);
	return pasted;
}

}
