#pragma once

#include "Library.h"
#include "../fui/Formats.h"

#include <ctime>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

enum ChangeFlags
{
	Change_Document = 0x01,
	Change_Content = 0x02,
	Change_Selection = 0x04,
	Change_Frame = 0x08,
	Change_Library = 0x10,
	Change_View = 0x20,
	Change_All = 0xff,
};

enum class SelectionKind
{
	None,
	Instances,
	Frame,
	LibraryItem,
};

struct LibraryItem
{
	const fui::File *file = nullptr;
	int symbol = -1;
	fui::ObjectType type = fui::ObjectType::Stage;
	int index = -1;

	bool valid() const { return file != nullptr && index >= 0; }
	fui::ObjectRef object() const;
};

struct SaveRecord
{
	time_t time;
	size_t size;
	std::wstring path;
};

class Document
{
public:
	Document();

	bool load(const std::vector<uint8_t> &data, const std::string &name, std::string *error);
	bool serialize(std::vector<uint8_t> &out, std::string *error) const;
	void createNew(float width, float height, const std::string &swfName);

	std::string displayName() const;
	std::string libraryName() const;
	bool fromArchive() const { return !archivePath.empty(); }

	int currentTimeline() const;
	fui::Timeline &timeline();
	const fui::Timeline &timeline() const;
	int frameCount() const { return (int)timeline().frames.size(); }
	std::string contextName(int level) const;
	void enterTimeline(int timelineIndex);
	void exitTo(int level);

	void setFrame(int value);
	void rebuildScene();
	fui::Instance *childAtDepth(int depth) const;

	void select(const std::vector<int> &depths);
	void selectFrame(int frameIndex, int depth, bool extend = false);
	int rangeFirst() const;
	int rangeLast() const;
	std::vector<int> rangeDepths() const;
	void selectLibraryItem(const LibraryItem &item);
	void clearSelection();
	bool isSelected(int depth) const;

	std::set<int> &hiddenLayers() { return m_hidden[currentTimeline()]; }
	std::set<int> &lockedLayers() { return m_locked[currentTimeline()]; }
	std::set<int> &extraLayers() { return m_extra[currentTimeline()]; }
	std::vector<int> layers() const;

	void checkpoint();
	void markDirty() { dirty = true; }
	bool canUndo() const { return !m_undo.empty(); }
	bool canRedo() const { return !m_redo.empty(); }
	void undo();
	void redo();

	fui::File file;
	fui::SourceFormat format = fui::SourceFormat::Fui;
	std::vector<uint8_t> original;
	std::wstring path;
	std::wstring archivePath;
	std::string archiveEntry;
	std::string untitledName;
	bool dirty;

	LibrarySet libraries;
	std::vector<int> contexts;
	int frame;
	int activeDepth;
	int targetFrame;
	int anchorFrame;
	int anchorDepth;
	SelectionKind selectionKind;
	std::vector<int> selection;
	LibraryItem libraryItem;
	std::unique_ptr<fui::Instance> scene;
	std::vector<SaveRecord> history;

private:
	struct Snapshot
	{
		fui::File file;
		std::vector<int> contexts;
		int frame;
		std::vector<int> selection;
		bool dirty;
	};

	Snapshot snapshot() const;
	void restore(Snapshot &state);
	void validateState();

	std::vector<Snapshot> m_undo;
	std::vector<Snapshot> m_redo;
	std::map<int, std::set<int>> m_hidden;
	std::map<int, std::set<int>> m_locked;
	std::map<int, std::set<int>> m_extra;
};
