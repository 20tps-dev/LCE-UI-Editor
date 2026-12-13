#pragma once

#include "Panel.h"

#include <windows.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

class Dock
{
public:
	Dock();
	~Dock();

	void create(HWND host);
	void addPanel(std::unique_ptr<Panel> panel);
	Panel *panel(const std::wstring &id) const;
	const std::vector<std::unique_ptr<Panel>> &panels() const { return m_panels; }

	void layout(const RECT &area);
	void relayout();
	void refresh(int changes);

	bool isVisible(const std::wstring &id) const;
	void showPanel(const std::wstring &id);
	void hidePanel(const std::wstring &id);

	std::string serialize() const;
	bool deserialize(const std::string &text);

	bool hostMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT &result);

private:
	struct Node
	{
		bool split = false;
		bool vertical = false;
		std::vector<std::unique_ptr<Node>> children;
		std::vector<int> weights;
		Node *parent = nullptr;

		std::vector<Panel *> panels;
		int active = 0;
		bool collapsed = false;
		int expandedHeight = 0;
		HWND hwnd = nullptr;
		HWND floating = nullptr;
		RECT rect = {};
	};

	enum class DropKind
	{
		None,
		Tab,
		Left,
		Right,
		Top,
		Bottom,
		RootLeft,
		RootRight,
		RootTop,
		RootBottom,
		Float,
	};

	struct DropTarget
	{
		DropKind kind = DropKind::None;
		Node *node = nullptr;
		RECT preview = {};
	};

	struct Splitter
	{
		RECT rect;
		Node *node;
		int index;
	};

	std::unique_ptr<Node> makeGroup(const std::vector<Panel *> &panels);
	void createGroupWindow(Node *node, HWND parent);
	void destroyWindows(Node *node);
	void layoutNode(Node *node, const RECT &rect);
	void layoutGroup(Node *node);
	std::vector<int> childSizes(const Node *split, int available) const;
	int headerHeight(const Node *group) const;
	bool headerless(const Node *group) const;

	Node *findGroup(Node *node, const Panel *panel) const;
	Node *groupOf(const Panel *panel) const;
	void collectGroups(Node *node, std::vector<Node *> &out) const;
	std::vector<Node *> allGroups() const;
	Node *rootOf(Node *node) const;
	int indexInParent(const Node *node) const;

	void detachPanel(Panel *panel);
	void prune(Node *group);
	void collapseSplit(Node *split);
	void replaceInParent(Node *node, std::unique_ptr<Node> replacement);
	std::unique_ptr<Node> swapNode(Node *node, std::unique_ptr<Node> replacement);
	void destroyGroupWindow(Node *group);
	void layoutFloating(Node *group);
	void setActive(Node *group, int index);
	void toggleCollapsed(Node *group);

	Node *createFloating(const std::vector<Panel *> &panels, const RECT &screenRect);
	DropTarget dropTarget(POINT screen, const Node *source, bool wholeGroup) const;
	RECT floatRect(POINT screen, const Node *source, bool wholeGroup) const;
	void snapFloating(const Node *group, RECT &rect) const;
	Node *tearOff(Node *group, POINT screen);
	void applyDrop(const DropTarget &target, const std::vector<Panel *> &panels, Node *source, POINT screen);
	void showPreview(const RECT *rect);
	DropKind dockedKind(const Node *group) const;
	void rememberSize(const Node *group);
	bool rememberedSize(const std::vector<Panel *> &panels, DropKind kind, int &size) const;

	void paintGroup(Node *group, HDC hdc, const RECT &client);
	int tabAt(Node *group, POINT point) const;
	RECT tabRect(Node *group, int index, HDC hdc) const;
	RECT menuButtonRect(Node *group) const;
	RECT closeButtonRect(Node *group) const;
	void groupMenu(Node *group, POINT screen);
	LRESULT groupMessage(Node *group, UINT message, WPARAM wParam, LPARAM lParam);
	LRESULT floatingMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

	void writeNode(const Node *node, std::string &out) const;
	std::unique_ptr<Node> readNode(const std::vector<std::string> &tokens, size_t &pos, std::vector<Panel *> &used);
	void clearLayout();

	static LRESULT CALLBACK groupProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
	static LRESULT CALLBACK floatingProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
	static LRESULT CALLBACK previewProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

	HWND m_host;
	RECT m_area;
	std::vector<std::unique_ptr<Panel>> m_panels;
	std::unique_ptr<Node> m_root;
	std::vector<std::unique_ptr<Node>> m_floating;
	std::vector<Splitter> m_splitters;

	int m_activeSplitter;
	int m_splitterStart;
	std::vector<int> m_splitterSizes;

	Node *m_dragGroup;
	int m_dragTab;
	bool m_dragging;
	bool m_dragWhole;
	POINT m_dragStart;
	RECT m_dragWindowStart;
	DropTarget m_dropTarget;
	HWND m_preview;
	std::map<std::wstring, int> m_dockSizes;
	int m_hotTab;
	Node *m_hotGroup;
};
