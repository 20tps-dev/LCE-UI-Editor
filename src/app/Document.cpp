#include "Document.h"

#include "../fui/TimelineEdit.h"

#include <algorithm>

namespace
{

const size_t kUndoLimit = 200;

std::string narrow(const std::wstring &text)
{
	std::string out;
	for (wchar_t c : text)
		out.push_back(c < 0x80 ? (char)c : '?');
	return out;
}

}

fui::ObjectRef LibraryItem::object() const
{
	fui::ObjectRef out;
	if (!valid())
		return out;
	out.file = file;
	out.type = type;
	out.index = index;
	return out;
}

Document::Document()
	: dirty(false), frame(0), activeDepth(-1), targetFrame(0), anchorFrame(0), anchorDepth(-1), selectionKind(SelectionKind::None)
{
}

bool Document::load(const std::vector<uint8_t> &data, const std::string &name, std::string *error)
{
	fui::SourceFormat detected = fui::detectFormat(name, data);
	if (!fui::loadDocument(data, name, detected, file, error))
		return false;
	format = detected;
	if (file.timelines.empty())
	{
		if (error)
			*error = "The file has no root timeline.";
		return false;
	}
	original = data;
	contexts.clear();
	frame = 0;
	clearSelection();
	return true;
}

bool Document::serialize(std::vector<uint8_t> &out, std::string *error) const
{
	return fui::saveDocument(file, format, out, error);
}

void Document::createNew(float width, float height, const std::string &swfName)
{
	file = fui::File::createEmpty(width, height, swfName);
	format = fui::SourceFormat::Fui;
	original.clear();
	contexts.clear();
	frame = 0;
	clearSelection();
}

std::string Document::displayName() const
{
	if (!archiveEntry.empty())
		return archiveEntry;
	if (!path.empty())
	{
		size_t slash = path.find_last_of(L"\\/");
		return narrow(slash == std::wstring::npos ? path : path.substr(slash + 1));
	}
	return untitledName;
}

std::string Document::libraryName() const
{
	std::string name = displayName();
	size_t dot = name.find_last_of('.');
	if (dot != std::string::npos)
		name.resize(dot);
	return name;
}

int Document::currentTimeline() const
{
	return contexts.empty() ? 0 : contexts.back();
}

fui::Timeline &Document::timeline()
{
	return file.timelines[currentTimeline()];
}

const fui::Timeline &Document::timeline() const
{
	return file.timelines[currentTimeline()];
}

std::string Document::contextName(int level) const
{
	if (level <= 0)
		return "Scene 1";
	int index = contexts[level - 1];
	int symbol = file.symbolForObject(fui::ObjectType::Timeline, index);
	return symbol >= 0 ? file.symbolName(symbol) : file.objectDisplayName(fui::ObjectType::Timeline, index);
}

void Document::enterTimeline(int timelineIndex)
{
	if (timelineIndex <= 0 || timelineIndex >= (int)file.timelines.size())
		return;
	contexts.push_back(timelineIndex);
	frame = 0;
	clearSelection();
	rebuildScene();
}

void Document::exitTo(int level)
{
	level = std::max(0, std::min(level, (int)contexts.size()));
	if (level == (int)contexts.size())
		return;
	contexts.resize(level);
	frame = 0;
	clearSelection();
	rebuildScene();
}

void Document::setFrame(int value)
{
	frame = std::max(0, std::min(value, frameCount() - 1));
	targetFrame = frame;
	rebuildScene();
}

void Document::rebuildScene()
{
	validateState();
	fui::ObjectRef object;
	object.file = &file;
	object.type = fui::ObjectType::Timeline;
	object.index = currentTimeline();
	if (!scene || !(scene->object == object))
		scene = fui::makeInstance(object);
	fui::buildFrame(*scene, frame, libraries, true);
	scene->frame = frame;
	scene->playing = false;
}

fui::Instance *Document::childAtDepth(int depth) const
{
	if (!scene)
		return nullptr;
	for (const auto &child : scene->children)
	{
		if (child->depth == depth)
			return child.get();
	}
	return nullptr;
}

void Document::select(const std::vector<int> &depths)
{
	selection = depths;
	selectionKind = depths.empty() ? SelectionKind::None : SelectionKind::Instances;
	if (!depths.empty())
		activeDepth = depths.back();
}

void Document::selectFrame(int frameIndex, int depth, bool extend)
{
	selection.clear();
	bool keep = extend && selectionKind == SelectionKind::Frame;
	selectionKind = SelectionKind::Frame;
	activeDepth = depth;
	setFrame(frameIndex);
	targetFrame = std::max(0, frameIndex);
	if (!keep)
	{
		anchorFrame = targetFrame;
		anchorDepth = depth;
	}
}

int Document::rangeFirst() const
{
	return selectionKind == SelectionKind::Frame ? std::min(anchorFrame, targetFrame) : frame;
}

int Document::rangeLast() const
{
	return selectionKind == SelectionKind::Frame ? std::max(anchorFrame, targetFrame) : frame;
}

std::vector<int> Document::rangeDepths() const
{
	if (activeDepth < 0)
		return {};
	std::vector<int> depths = layers();
	auto from = std::find(depths.begin(), depths.end(), anchorDepth);
	auto to = std::find(depths.begin(), depths.end(), activeDepth);
	if (selectionKind != SelectionKind::Frame || from == depths.end() || to == depths.end())
		return { activeDepth };
	if (from > to)
		std::swap(from, to);
	return std::vector<int>(from, to + 1);
}

void Document::selectLibraryItem(const LibraryItem &item)
{
	libraryItem = item;
	selection.clear();
	selectionKind = item.valid() ? SelectionKind::LibraryItem : SelectionKind::None;
}

void Document::clearSelection()
{
	selection.clear();
	selectionKind = SelectionKind::None;
}

bool Document::isSelected(int depth) const
{
	return std::find(selection.begin(), selection.end(), depth) != selection.end();
}

std::vector<int> Document::layers() const
{
	std::vector<int> depths = fui::layerDepths(timeline());
	auto extra = m_extra.find(currentTimeline());
	if (extra != m_extra.end())
	{
		for (int depth : extra->second)
		{
			if (std::find(depths.begin(), depths.end(), depth) == depths.end())
				depths.push_back(depth);
		}
		std::sort(depths.rbegin(), depths.rend());
	}
	return depths;
}

Document::Snapshot Document::snapshot() const
{
	return Snapshot{ file, contexts, frame, selection, dirty };
}

void Document::restore(Snapshot &state)
{
	file = state.file;
	contexts = state.contexts;
	frame = state.frame;
	selection = state.selection;
	selectionKind = selection.empty() ? SelectionKind::None : SelectionKind::Instances;
	dirty = state.dirty;
	libraryItem = LibraryItem();
	scene.reset();
	rebuildScene();
}

void Document::checkpoint()
{
	m_undo.push_back(snapshot());
	if (m_undo.size() > kUndoLimit)
		m_undo.erase(m_undo.begin());
	m_redo.clear();
	dirty = true;
}

void Document::undo()
{
	if (m_undo.empty())
		return;
	m_redo.push_back(snapshot());
	Snapshot state = std::move(m_undo.back());
	m_undo.pop_back();
	restore(state);
}

void Document::redo()
{
	if (m_redo.empty())
		return;
	m_undo.push_back(snapshot());
	Snapshot state = std::move(m_redo.back());
	m_redo.pop_back();
	restore(state);
	dirty = true;
}

void Document::validateState()
{
	while (!contexts.empty() && contexts.back() >= (int)file.timelines.size())
		contexts.pop_back();
	frame = std::max(0, std::min(frame, frameCount() - 1));
}
