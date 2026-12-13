#include "Dock.h"

#include "Theme.h"
#include "Tooltip.h"

#include <windowsx.h>

#include <algorithm>
#include <numeric>
#include <sstream>
#include <stdexcept>

namespace
{

const wchar_t *kGroupClass = L"LceUiEditorDockGroup";
const wchar_t *kFloatingClass = L"LceUiEditorFloating";
const wchar_t *kPreviewClass = L"LceUiEditorDockPreview";

Dock *g_dock = nullptr;

int gapSize() { return theme::scale(3); }
int floatBorder() { return theme::scale(3); }
int gripSize() { return theme::scale(9); }
int snapDistance() { return theme::scale(10); }
int minimumSize() { return theme::scale(36); }

void registerClasses(WNDPROC group, WNDPROC floating, WNDPROC preview)
{
	static bool registered = false;
	if (registered)
		return;
	WNDCLASSEXW wc = { sizeof(wc) };
	wc.style = CS_DBLCLKS;
	wc.lpfnWndProc = group;
	wc.hInstance = GetModuleHandleW(nullptr);
	wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	wc.lpszClassName = kGroupClass;
	RegisterClassExW(&wc);

	wc.lpfnWndProc = floating;
	wc.lpszClassName = kFloatingClass;
	RegisterClassExW(&wc);

	wc.style = 0;
	wc.lpfnWndProc = preview;
	wc.lpszClassName = kPreviewClass;
	RegisterClassExW(&wc);
	registered = true;
}

std::wstring upper(const std::wstring &value)
{
	std::wstring out = value;
	if (!out.empty())
		CharUpperBuffW(&out[0], (DWORD)out.size());
	return out;
}

std::string narrow(const std::wstring &value)
{
	return std::string(value.begin(), value.end());
}

std::wstring widen(const std::string &value)
{
	return std::wstring(value.begin(), value.end());
}

int width(const RECT &rect) { return rect.right - rect.left; }
int height(const RECT &rect) { return rect.bottom - rect.top; }

}

Dock::Dock()
	: m_host(nullptr), m_area(), m_activeSplitter(-1), m_splitterStart(0), m_dragGroup(nullptr), m_dragTab(-1),
	m_dragging(false), m_dragWhole(false), m_dragStart(), m_dragWindowStart(), m_preview(nullptr), m_hotTab(-1), m_hotGroup(nullptr)
{
	g_dock = this;
}

Dock::~Dock()
{
	clearLayout();
	m_panels.clear();
	if (m_preview)
		DestroyWindow(m_preview);
	g_dock = nullptr;
}

void Dock::create(HWND host)
{
	m_host = host;
	registerClasses(groupProc, floatingProc, previewProc);
	m_preview = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
		kPreviewClass, L"", WS_POPUP, 0, 0, 0, 0, host, nullptr, GetModuleHandleW(nullptr), nullptr);
	SetLayeredWindowAttributes(m_preview, 0, 110, LWA_ALPHA);
}

void Dock::addPanel(std::unique_ptr<Panel> panel)
{
	panel->create(m_host);
	ShowWindow(panel->hwnd(), SW_HIDE);
	m_panels.push_back(std::move(panel));
}

Panel *Dock::panel(const std::wstring &id) const
{
	for (const auto &panel : m_panels)
	{
		if (panel->id() == id)
			return panel.get();
	}
	return nullptr;
}

void Dock::refresh(int changes)
{
	for (const auto &panel : m_panels)
		panel->refresh(changes);
}

std::unique_ptr<Dock::Node> Dock::makeGroup(const std::vector<Panel *> &panels)
{
	std::unique_ptr<Node> node(new Node);
	node->panels = panels;
	createGroupWindow(node.get(), m_host);
	for (Panel *panel : panels)
		SetParent(panel->hwnd(), node->hwnd);
	return node;
}

void Dock::createGroupWindow(Node *node, HWND parent)
{
	node->hwnd = CreateWindowExW(0, kGroupClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
		0, 0, 10, 10, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
	SetWindowLongPtrW(node->hwnd, GWLP_USERDATA, (LONG_PTR)node);
}

void Dock::destroyGroupWindow(Node *group)
{
	if (m_hotGroup == group)
		m_hotGroup = nullptr;
	if (m_dragGroup == group)
		m_dragGroup = nullptr;
	if (group->hwnd)
	{
		SetWindowLongPtrW(group->hwnd, GWLP_USERDATA, 0);
		DestroyWindow(group->hwnd);
		group->hwnd = nullptr;
	}
	if (group->floating)
	{
		SetWindowLongPtrW(group->floating, GWLP_USERDATA, 0);
		DestroyWindow(group->floating);
		group->floating = nullptr;
	}
}

void Dock::destroyWindows(Node *node)
{
	if (node->split)
	{
		for (auto &child : node->children)
			destroyWindows(child.get());
		return;
	}
	for (Panel *panel : node->panels)
	{
		ShowWindow(panel->hwnd(), SW_HIDE);
		SetParent(panel->hwnd(), m_host);
	}
	destroyGroupWindow(node);
}

void Dock::clearLayout()
{
	if (m_root)
		destroyWindows(m_root.get());
	m_root.reset();
	for (auto &floating : m_floating)
		destroyWindows(floating.get());
	m_floating.clear();
	m_splitters.clear();
	m_activeSplitter = -1;
	m_hotGroup = nullptr;
	m_dragGroup = nullptr;
}

bool Dock::headerless(const Node *group) const
{
	return group->panels.size() == 1 && group->panels[0]->headerless() && !group->floating;
}

int Dock::headerHeight(const Node *group) const
{
	return headerless(group) ? 0 : theme::scale(21);
}

void Dock::layout(const RECT &area)
{
	m_area = area;
	relayout();
}

void Dock::relayout()
{
	m_splitters.clear();
	if (m_root)
		layoutNode(m_root.get(), m_area);
	for (auto &floating : m_floating)
		layoutFloating(floating.get());
	if (m_host)
		InvalidateRect(m_host, &m_area, FALSE);
}

void Dock::layoutFloating(Node *group)
{
	RECT client;
	GetClientRect(group->floating, &client);
	int border = floatBorder();
	int top = border + gripSize();
	MoveWindow(group->hwnd, border, top, std::max(0, width(client) - border * 2), std::max(0, height(client) - top - border), TRUE);
	layoutGroup(group);
}

std::vector<int> Dock::childSizes(const Node *split, int available) const
{
	size_t count = split->children.size();
	std::vector<int> sizes(count, 0);
	std::vector<size_t> flexible;
	int fixed = 0;
	for (size_t i = 0; i < count; ++i)
	{
		const Node *child = split->children[i].get();
		if (split->vertical && !child->split && child->collapsed)
		{
			sizes[i] = headerHeight(child);
			fixed += sizes[i];
		}
		else
			flexible.push_back(i);
	}
	if (flexible.empty())
		return sizes;

	int remaining = available - fixed;
	int sum = 0;
	size_t largest = flexible[0];
	for (size_t i : flexible)
	{
		sum += split->weights[i];
		if (split->weights[i] > split->weights[largest])
			largest = i;
	}
	int others = sum - split->weights[largest];
	if (remaining - others >= minimumSize())
	{
		for (size_t i : flexible)
			sizes[i] = split->weights[i];
		sizes[largest] = remaining - others;
		return sizes;
	}

	int used = 0;
	for (size_t i : flexible)
	{
		sizes[i] = sum > 0 ? (int)((long long)remaining * split->weights[i] / sum) : remaining / (int)flexible.size();
		used += sizes[i];
	}
	sizes[flexible.back()] += remaining - used;
	return sizes;
}

void Dock::layoutNode(Node *node, const RECT &rect)
{
	node->rect = rect;
	if (!node->split)
	{
		SetWindowPos(node->hwnd, nullptr, rect.left, rect.top, width(rect), height(rect), SWP_NOZORDER | SWP_NOACTIVATE);
		layoutGroup(node);
		return;
	}

	int gap = gapSize();
	int count = (int)node->children.size();
	int extent = node->vertical ? height(rect) : width(rect);
	std::vector<int> sizes = childSizes(node, extent - gap * (count - 1));
	int position = node->vertical ? rect.top : rect.left;
	for (int i = 0; i < count; ++i)
	{
		RECT child = rect;
		if (node->vertical)
		{
			child.top = position;
			child.bottom = position + std::max(0, sizes[i]);
		}
		else
		{
			child.left = position;
			child.right = position + std::max(0, sizes[i]);
		}
		layoutNode(node->children[i].get(), child);
		position += std::max(0, sizes[i]);
		if (i + 1 < count)
		{
			Splitter splitter;
			splitter.rect = rect;
			if (node->vertical)
			{
				splitter.rect.top = position;
				splitter.rect.bottom = position + gap;
			}
			else
			{
				splitter.rect.left = position;
				splitter.rect.right = position + gap;
			}
			splitter.node = node;
			splitter.index = i;
			m_splitters.push_back(splitter);
			position += gap;
		}
	}
}

void Dock::layoutGroup(Node *node)
{
	if (!node->hwnd)
		return;
	RECT client;
	GetClientRect(node->hwnd, &client);
	int header = headerHeight(node);
	int inset = header > 0 ? 1 : 0;
	for (int i = 0; i < (int)node->panels.size(); ++i)
	{
		HWND panel = node->panels[i]->hwnd();
		if (i == node->active && !node->collapsed)
		{
			SetWindowPos(panel, nullptr, inset, header, std::max(0, width(client) - inset * 2), std::max(0, height(client) - header - inset),
				SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
		}
		else
			ShowWindow(panel, SW_HIDE);
	}
	InvalidateRect(node->hwnd, nullptr, FALSE);
}

Dock::Node *Dock::findGroup(Node *node, const Panel *panel) const
{
	if (!node)
		return nullptr;
	if (!node->split)
		return std::find(node->panels.begin(), node->panels.end(), panel) != node->panels.end() ? node : nullptr;
	for (auto &child : node->children)
	{
		if (Node *found = findGroup(child.get(), panel))
			return found;
	}
	return nullptr;
}

Dock::Node *Dock::groupOf(const Panel *panel) const
{
	if (Node *found = findGroup(m_root.get(), panel))
		return found;
	for (auto &floating : m_floating)
	{
		if (Node *found = findGroup(floating.get(), panel))
			return found;
	}
	return nullptr;
}

void Dock::collectGroups(Node *node, std::vector<Node *> &out) const
{
	if (!node)
		return;
	if (!node->split)
	{
		out.push_back(node);
		return;
	}
	for (auto &child : node->children)
		collectGroups(child.get(), out);
}

std::vector<Dock::Node *> Dock::allGroups() const
{
	std::vector<Node *> out;
	collectGroups(m_root.get(), out);
	for (auto &floating : m_floating)
		out.push_back(floating.get());
	return out;
}

Dock::Node *Dock::rootOf(Node *node) const
{
	while (node->parent)
		node = node->parent;
	return node;
}

int Dock::indexInParent(const Node *node) const
{
	const Node *parent = node->parent;
	for (size_t i = 0; i < parent->children.size(); ++i)
	{
		if (parent->children[i].get() == node)
			return (int)i;
	}
	return -1;
}

bool Dock::isVisible(const std::wstring &id) const
{
	Panel *target = panel(id);
	return target && groupOf(target);
}

void Dock::setActive(Node *group, int index)
{
	group->active = std::max(0, std::min(index, (int)group->panels.size() - 1));
	layoutGroup(group);
}

void Dock::toggleCollapsed(Node *group)
{
	if (group->floating)
	{
		RECT window;
		GetWindowRect(group->floating, &window);
		if (!group->collapsed)
		{
			group->expandedHeight = height(window);
			group->collapsed = true;
			SetWindowPos(group->floating, nullptr, 0, 0, width(window), headerHeight(group) + floatBorder() * 2 + gripSize(), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
		}
		else
		{
			group->collapsed = false;
			SetWindowPos(group->floating, nullptr, 0, 0, width(window), std::max(group->expandedHeight, theme::scale(120)), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
		}
		layoutFloating(group);
		return;
	}
	if (!group->parent || !group->parent->vertical || headerless(group))
		return;
	group->collapsed = !group->collapsed;
	relayout();
}

void Dock::detachPanel(Panel *panel)
{
	Node *group = groupOf(panel);
	if (!group)
		return;
	auto it = std::find(group->panels.begin(), group->panels.end(), panel);
	int index = (int)(it - group->panels.begin());
	group->panels.erase(it);
	if (index < group->active || group->active >= (int)group->panels.size())
		group->active = std::max(0, group->active - 1);
	ShowWindow(panel->hwnd(), SW_HIDE);
	SetParent(panel->hwnd(), m_host);
	if (group->panels.empty())
		prune(group);
	else
		layoutGroup(group);
}

void Dock::prune(Node *group)
{
	if (group->floating)
	{
		destroyGroupWindow(group);
		m_floating.erase(std::remove_if(m_floating.begin(), m_floating.end(),
			[group](const std::unique_ptr<Node> &node) { return node.get() == group; }), m_floating.end());
		return;
	}
	destroyGroupWindow(group);
	Node *parent = group->parent;
	if (!parent)
	{
		m_root.reset();
		return;
	}
	int index = indexInParent(group);
	parent->children.erase(parent->children.begin() + index);
	parent->weights.erase(parent->weights.begin() + index);
	if (parent->children.size() == 1)
		collapseSplit(parent);
}

void Dock::collapseSplit(Node *split)
{
	std::unique_ptr<Node> child = std::move(split->children[0]);
	split->children.clear();
	split->weights.clear();
	replaceInParent(split, std::move(child));
}

void Dock::replaceInParent(Node *node, std::unique_ptr<Node> replacement)
{
	Node *parent = node->parent;
	replacement->parent = parent;
	if (!parent)
	{
		m_root = std::move(replacement);
		return;
	}
	int index = indexInParent(node);
	if (replacement->split && replacement->vertical == parent->vertical)
	{
		int weight = parent->weights[index];
		int sum = std::accumulate(replacement->weights.begin(), replacement->weights.end(), 0);
		std::vector<std::unique_ptr<Node>> children = std::move(replacement->children);
		std::vector<int> weights = replacement->weights;
		parent->children.erase(parent->children.begin() + index);
		parent->weights.erase(parent->weights.begin() + index);
		for (size_t k = 0; k < children.size(); ++k)
		{
			children[k]->parent = parent;
			int share = sum > 0 ? (int)((long long)weight * weights[k] / sum) : weight / (int)children.size();
			parent->children.insert(parent->children.begin() + index + k, std::move(children[k]));
			parent->weights.insert(parent->weights.begin() + index + k, std::max(1, share));
		}
		return;
	}
	parent->children[index] = std::move(replacement);
}

std::unique_ptr<Dock::Node> Dock::swapNode(Node *node, std::unique_ptr<Node> replacement)
{
	Node *parent = node->parent;
	replacement->parent = parent;
	std::unique_ptr<Node> old;
	if (!parent)
	{
		old = std::move(m_root);
		m_root = std::move(replacement);
	}
	else
	{
		int index = indexInParent(node);
		old = std::move(parent->children[index]);
		parent->children[index] = std::move(replacement);
	}
	return old;
}

Dock::Node *Dock::createFloating(const std::vector<Panel *> &panels, const RECT &screenRect)
{
	std::unique_ptr<Node> node(new Node);
	node->panels = panels;
	node->floating = CreateWindowExW(WS_EX_TOOLWINDOW, kFloatingClass, L"", WS_POPUP | WS_CLIPCHILDREN,
		screenRect.left, screenRect.top, width(screenRect), height(screenRect), m_host, nullptr, GetModuleHandleW(nullptr), nullptr);
	SetWindowLongPtrW(node->floating, GWLP_USERDATA, (LONG_PTR)node.get());
	createGroupWindow(node.get(), node->floating);
	for (Panel *panel : panels)
		SetParent(panel->hwnd(), node->hwnd);
	Node *result = node.get();
	m_floating.push_back(std::move(node));
	layoutFloating(result);
	ShowWindow(result->floating, SW_SHOWNOACTIVATE);
	return result;
}

void Dock::showPanel(const std::wstring &id)
{
	Panel *target = panel(id);
	if (!target)
		return;
	if (Node *group = groupOf(target))
	{
		if (group->collapsed)
			toggleCollapsed(group);
		setActive(group, (int)(std::find(group->panels.begin(), group->panels.end(), target) - group->panels.begin()));
		if (group->floating)
			SetWindowPos(group->floating, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
		return;
	}
	RECT host;
	GetWindowRect(m_host, &host);
	SIZE size = target->preferredSize();
	int w = theme::scale(size.cx) + floatBorder() * 2;
	int h = theme::scale(size.cy) + theme::scale(21) + floatBorder() * 2 + gripSize();
	RECT rect = { host.left + (width(host) - w) / 2, host.top + (height(host) - h) / 2, 0, 0 };
	rect.right = rect.left + w;
	rect.bottom = rect.top + h;
	createFloating({ target }, rect);
}

void Dock::hidePanel(const std::wstring &id)
{
	Panel *target = panel(id);
	if (!target)
		return;
	detachPanel(target);
	relayout();
}

Dock::DropTarget Dock::dropTarget(POINT screen, const Node *source, bool wholeGroup) const
{
	DropTarget target;
	if (GetKeyState(VK_CONTROL) & 0x8000)
	{
		target.kind = DropKind::Float;
		target.preview = floatRect(screen, source, wholeGroup);
		return target;
	}
	for (auto it = m_floating.rbegin(); it != m_floating.rend(); ++it)
	{
		Node *group = it->get();
		if (wholeGroup && group == source)
			continue;
		RECT rect;
		GetWindowRect(group->floating, &rect);
		if (!PtInRect(&rect, screen))
			continue;
		if (group == source && source->panels.size() == 1)
			return target;
		RECT strip;
		GetWindowRect(group->hwnd, &strip);
		strip.bottom = strip.top + headerHeight(group);
		strip.top = rect.top;
		if (!PtInRect(&strip, screen))
		{
			target.kind = DropKind::Float;
			target.preview = floatRect(screen, source, wholeGroup);
			return target;
		}
		target.kind = DropKind::Tab;
		target.node = group;
		target.preview = rect;
		return target;
	}

	RECT area = m_area;
	MapWindowPoints(m_host, nullptr, (POINT *)&area, 2);
	if (PtInRect(&area, screen))
	{
		int edge = theme::scale(14);
		int stripWidth = std::min(width(area) / 4, theme::scale(260));
		int stripHeight = std::min(height(area) / 4, theme::scale(220));
		target.preview = area;
		if (screen.x < area.left + edge)
		{
			target.kind = DropKind::RootLeft;
			target.preview.right = area.left + stripWidth;
			return target;
		}
		if (screen.x >= area.right - edge)
		{
			target.kind = DropKind::RootRight;
			target.preview.left = area.right - stripWidth;
			return target;
		}
		if (screen.y < area.top + edge)
		{
			target.kind = DropKind::RootTop;
			target.preview.bottom = area.top + stripHeight;
			return target;
		}
		if (screen.y >= area.bottom - edge)
		{
			target.kind = DropKind::RootBottom;
			target.preview.top = area.bottom - stripHeight;
			return target;
		}

		std::vector<Node *> groups;
		collectGroups(m_root.get(), groups);
		for (Node *group : groups)
		{
			RECT rect;
			GetWindowRect(group->hwnd, &rect);
			if (!PtInRect(&rect, screen))
				continue;
			if (group == source && (wholeGroup || source->panels.size() == 1))
			{
				target.kind = DropKind::None;
				return target;
			}
			target.node = group;
			target.preview = rect;
			if (!headerless(group) && screen.y < rect.top + headerHeight(group))
			{
				target.kind = DropKind::Tab;
				return target;
			}
			int bandX = std::min(theme::scale(48), width(rect) / 4);
			int bandY = std::min(theme::scale(48), height(rect) / 4);
			int distances[4] = { screen.x - rect.left, rect.right - screen.x, screen.y - rect.top, rect.bottom - screen.y };
			int bands[4] = { bandX, bandX, bandY, bandY };
			int nearest = -1;
			for (int i = 0; i < 4; ++i)
			{
				if (distances[i] < bands[i] && (nearest < 0 || distances[i] * bands[nearest] < distances[nearest] * bands[i]))
					nearest = i;
			}
			switch (nearest)
			{
			case 0:
				target.kind = DropKind::Left;
				target.preview.right = rect.left + width(rect) / 2;
				return target;
			case 1:
				target.kind = DropKind::Right;
				target.preview.left = rect.left + width(rect) / 2;
				return target;
			case 2:
				target.kind = DropKind::Top;
				target.preview.bottom = rect.top + height(rect) / 2;
				return target;
			case 3:
				target.kind = DropKind::Bottom;
				target.preview.top = rect.top + height(rect) / 2;
				return target;
			default:
				break;
			}
			break;
		}
	}

	target.kind = DropKind::Float;
	target.node = nullptr;
	target.preview = floatRect(screen, source, wholeGroup);
	return target;
}

RECT Dock::floatRect(POINT screen, const Node *source, bool wholeGroup) const
{
	int w = theme::scale(260);
	int h = theme::scale(300);
	if (source)
	{
		RECT rect;
		GetWindowRect(source->hwnd, &rect);
		if (wholeGroup)
		{
			w = width(rect);
			h = height(rect);
		}
		else if (!source->panels.empty())
		{
			const Panel *panel = source->panels[std::max(0, std::min(m_dragTab, (int)source->panels.size() - 1))];
			SIZE size = panel->preferredSize();
			w = theme::scale(size.cx);
			h = theme::scale(size.cy);
			std::wstring key = panel->id() + L"|" + std::to_wstring((int)DropKind::Float);
			auto fw = m_dockSizes.find(key + L"w");
			auto fh = m_dockSizes.find(key + L"h");
			if (fw != m_dockSizes.end() && fh != m_dockSizes.end())
			{
				w = fw->second - floatBorder() * 2;
				h = fh->second - floatBorder() * 2 - gripSize();
			}
		}
	}
	RECT host;
	GetWindowRect(m_host, &host);
	w = std::max(theme::scale(160), std::min(w, width(host) * 3 / 5));
	h = std::max(theme::scale(80), std::min(h, height(host) * 3 / 5));
	RECT rect = { screen.x - theme::scale(30), screen.y - theme::scale(14), 0, 0 };
	rect.right = rect.left + w + floatBorder() * 2;
	rect.bottom = rect.top + h + floatBorder() * 2 + gripSize();
	return rect;
}

void Dock::snapFloating(const Node *group, RECT &rect) const
{
	std::vector<RECT> edges;
	RECT area = m_area;
	MapWindowPoints(m_host, nullptr, (POINT *)&area, 2);
	edges.push_back(area);
	HMONITOR monitor = MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST);
	MONITORINFO info = { sizeof(info) };
	if (GetMonitorInfoW(monitor, &info))
		edges.push_back(info.rcWork);
	for (const auto &floating : m_floating)
	{
		if (floating.get() == group || !IsWindowVisible(floating->floating))
			continue;
		RECT other;
		GetWindowRect(floating->floating, &other);
		edges.push_back(other);
	}
	int snap = snapDistance();
	int bestX = snap + 1;
	int bestY = snap + 1;
	int moveX = 0;
	int moveY = 0;
	auto consider = [](int from, int to, int &best, int &move) {
		if (std::abs(to - from) < best)
		{
			best = std::abs(to - from);
			move = to - from;
		}
	};
	for (const RECT &edge : edges)
	{
		if (rect.bottom + snap >= edge.top && rect.top - snap <= edge.bottom)
		{
			consider(rect.left, edge.left, bestX, moveX);
			consider(rect.right, edge.right, bestX, moveX);
			consider(rect.left, edge.right, bestX, moveX);
			consider(rect.right, edge.left, bestX, moveX);
		}
		if (rect.right + snap >= edge.left && rect.left - snap <= edge.right)
		{
			consider(rect.top, edge.top, bestY, moveY);
			consider(rect.bottom, edge.bottom, bestY, moveY);
			consider(rect.top, edge.bottom, bestY, moveY);
			consider(rect.bottom, edge.top, bestY, moveY);
		}
	}
	if (bestX <= snap)
		OffsetRect(&rect, moveX, 0);
	if (bestY <= snap)
		OffsetRect(&rect, 0, moveY);
}

Dock::Node *Dock::tearOff(Node *group, POINT screen)
{
	std::vector<Panel *> moving;
	if (m_dragWhole)
		moving = group->panels;
	else if (m_dragTab >= 0 && m_dragTab < (int)group->panels.size())
		moving.push_back(group->panels[m_dragTab]);
	if (moving.empty())
		return nullptr;
	RECT rect = floatRect(screen, group, m_dragWhole);
	rememberSize(group);
	m_dragGroup = nullptr;
	for (Panel *panel : moving)
		detachPanel(panel);
	Node *torn = createFloating(moving, rect);
	relayout();
	return torn;
}

void Dock::applyDrop(const DropTarget &target, const std::vector<Panel *> &panels, Node *source, POINT screen)
{
	(void)source;
	(void)screen;
	if (target.kind == DropKind::None)
		return;
	for (Panel *panel : panels)
	{
		Node *from = groupOf(panel);
		if (from && from->floating)
			rememberSize(from);
	}
	for (Panel *panel : panels)
		detachPanel(panel);
	int remembered = 0;
	bool hasSize = rememberedSize(panels, target.kind, remembered);

	switch (target.kind)
	{
	case DropKind::Tab:
	{
		Node *group = target.node;
		for (Panel *panel : panels)
		{
			group->panels.push_back(panel);
			SetParent(panel->hwnd(), group->hwnd);
		}
		if (group->collapsed)
			toggleCollapsed(group);
		setActive(group, (int)group->panels.size() - 1);
		break;
	}
	case DropKind::Left:
	case DropKind::Right:
	case DropKind::Top:
	case DropKind::Bottom:
	{
		bool vertical = target.kind == DropKind::Top || target.kind == DropKind::Bottom;
		bool after = target.kind == DropKind::Right || target.kind == DropKind::Bottom;
		Node *node = target.node;
		std::unique_ptr<Node> group = makeGroup(panels);
		Node *parent = node->parent;
		int full = std::max(2, vertical ? height(node->rect) : width(node->rect));
		if (parent && parent->vertical == vertical)
		{
			int index = indexInParent(node);
			int half = hasSize ? std::max(theme::scale(40), std::min(remembered, full - theme::scale(40))) : std::max(1, full / 2);
			parent->weights[index] = std::max(1, full - half);
			group->parent = parent;
			parent->children.insert(parent->children.begin() + index + (after ? 1 : 0), std::move(group));
			parent->weights.insert(parent->weights.begin() + index + (after ? 1 : 0), half);
		}
		else
		{
			std::unique_ptr<Node> split(new Node);
			split->split = true;
			split->vertical = vertical;
			Node *container = split.get();
			std::unique_ptr<Node> old = swapNode(node, std::move(split));
			old->parent = container;
			group->parent = container;
			if (after)
			{
				container->children.push_back(std::move(old));
				container->children.push_back(std::move(group));
			}
			else
			{
				container->children.push_back(std::move(group));
				container->children.push_back(std::move(old));
			}
			int half = hasSize ? std::max(theme::scale(40), std::min(remembered, full - theme::scale(40))) : full / 2;
			container->weights = after ? std::vector<int>{ std::max(1, full - half), half } : std::vector<int>{ half, std::max(1, full - half) };
		}
		break;
	}
	case DropKind::RootLeft:
	case DropKind::RootRight:
	case DropKind::RootTop:
	case DropKind::RootBottom:
	{
		bool vertical = target.kind == DropKind::RootTop || target.kind == DropKind::RootBottom;
		bool after = target.kind == DropKind::RootRight || target.kind == DropKind::RootBottom;
		int extent = vertical ? height(target.preview) : width(target.preview);
		int total = vertical ? height(m_area) : width(m_area);
		if (hasSize)
			extent = std::max(theme::scale(40), std::min(remembered, total * 4 / 5));
		std::unique_ptr<Node> group = makeGroup(panels);
		if (!m_root)
			m_root = std::move(group);
		else if (m_root->split && m_root->vertical == vertical)
		{
			group->parent = m_root.get();
			m_root->children.insert(after ? m_root->children.end() : m_root->children.begin(), std::move(group));
			m_root->weights.insert(after ? m_root->weights.end() : m_root->weights.begin(), extent);
		}
		else
		{
			std::unique_ptr<Node> split(new Node);
			split->split = true;
			split->vertical = vertical;
			std::unique_ptr<Node> old = std::move(m_root);
			old->parent = split.get();
			group->parent = split.get();
			if (after)
			{
				split->children.push_back(std::move(old));
				split->children.push_back(std::move(group));
				split->weights = { std::max(1, total - extent), extent };
			}
			else
			{
				split->children.push_back(std::move(group));
				split->children.push_back(std::move(old));
				split->weights = { extent, std::max(1, total - extent) };
			}
			m_root = std::move(split);
		}
		break;
	}
	case DropKind::Float:
		createFloating(panels, target.preview);
		break;
	default:
		break;
	}
	relayout();
}

Dock::DropKind Dock::dockedKind(const Node *group) const
{
	if (!group)
		return DropKind::None;
	if (group->floating)
		return DropKind::Float;
	const Node *parent = group->parent;
	if (!parent)
		return DropKind::None;
	bool first = indexInParent(group) == 0;
	if (parent == m_root.get())
	{
		if (parent->vertical)
			return first ? DropKind::RootTop : DropKind::RootBottom;
		return first ? DropKind::RootLeft : DropKind::RootRight;
	}
	if (parent->vertical)
		return first ? DropKind::Top : DropKind::Bottom;
	return first ? DropKind::Left : DropKind::Right;
}

void Dock::rememberSize(const Node *group)
{
	DropKind kind = dockedKind(group);
	if (kind == DropKind::None)
		return;
	RECT rect = group->rect;
	if (group->floating)
		GetWindowRect(group->floating, &rect);
	bool vertical = kind == DropKind::Top || kind == DropKind::Bottom || kind == DropKind::RootTop || kind == DropKind::RootBottom;
	for (const Panel *panel : group->panels)
	{
		std::wstring key = panel->id() + L"|" + std::to_wstring((int)kind);
		if (kind == DropKind::Float)
		{
			m_dockSizes[key + L"w"] = width(rect);
			m_dockSizes[key + L"h"] = height(rect);
		}
		else
			m_dockSizes[key] = vertical ? height(rect) : width(rect);
	}
}

bool Dock::rememberedSize(const std::vector<Panel *> &panels, DropKind kind, int &size) const
{
	if (panels.empty())
		return false;
	auto it = m_dockSizes.find(panels[0]->id() + L"|" + std::to_wstring((int)kind));
	if (it == m_dockSizes.end())
		return false;
	size = it->second;
	return true;
}

void Dock::showPreview(const RECT *rect)
{
	if (!rect)
	{
		ShowWindow(m_preview, SW_HIDE);
		return;
	}
	SetWindowPos(m_preview, HWND_TOPMOST, rect->left, rect->top, width(*rect), height(*rect), SWP_NOACTIVATE | SWP_SHOWWINDOW);
	InvalidateRect(m_preview, nullptr, FALSE);
}

RECT Dock::tabRect(Node *group, int index, HDC hdc) const
{
	int x = theme::scale(1);
	RECT rect = {};
	for (int i = 0; i <= index && i < (int)group->panels.size(); ++i)
	{
		int w = theme::textWidth(hdc, upper(group->panels[i]->title()), theme::boldFont()) + theme::scale(18);
		rect = { x, theme::scale(3), x + w, headerHeight(group) };
		x += w;
	}
	return rect;
}

int Dock::tabAt(Node *group, POINT point) const
{
	if (point.y >= headerHeight(group))
		return -1;
	HDC hdc = GetDC(group->hwnd);
	int found = -1;
	for (int i = 0; i < (int)group->panels.size(); ++i)
	{
		RECT rect = tabRect(group, i, hdc);
		rect.top = 0;
		if (PtInRect(&rect, point))
		{
			found = i;
			break;
		}
	}
	ReleaseDC(group->hwnd, hdc);
	return found;
}

RECT Dock::menuButtonRect(Node *group) const
{
	RECT client;
	GetClientRect(group->hwnd, &client);
	return { client.right - theme::scale(20), 0, client.right - theme::scale(3), headerHeight(group) };
}

RECT Dock::closeButtonRect(Node *group) const
{
	RECT menu = menuButtonRect(group);
	return { menu.left - theme::scale(17), menu.top, menu.left, menu.bottom };
}

void Dock::paintGroup(Node *group, HDC hdc, const RECT &client)
{
	theme::fill(hdc, client, theme::PanelBody);
	int header = headerHeight(group);
	if (header == 0)
		return;

	RECT bar = { 0, 0, client.right, header };
	theme::gradient(hdc, bar, theme::shade(theme::PanelHeader, 18), theme::shade(theme::PanelHeader, -10));
	theme::line(hdc, 0, 0, client.right, 0, theme::BevelDark);
	for (int i = 0; i < (int)group->panels.size(); ++i)
	{
		RECT tab = tabRect(group, i, hdc);
		bool active = i == group->active && !group->collapsed;
		bool hot = group == m_hotGroup && i == m_hotTab;
		std::wstring title = upper(group->panels[i]->title());
		if (active)
		{
			RECT face = { tab.left, tab.top, tab.right, header };
			theme::gradient(hdc, face, theme::shade(theme::PanelBody, 28), theme::PanelBody);
			theme::line(hdc, tab.left, tab.top, tab.right, tab.top, theme::BevelLight);
			theme::text(hdc, title, tab, theme::Text, DT_SINGLELINE | DT_VCENTER | DT_CENTER, theme::boldFont());
		}
		else
		{
			if (hot)
				theme::gradient(hdc, tab, theme::shade(theme::TabHot, 20), theme::shade(theme::TabHot, -6));
			theme::text(hdc, title, tab, theme::PanelHeaderText, DT_SINGLELINE | DT_VCENTER | DT_CENTER, theme::boldFont());
			theme::line(hdc, tab.right - 1, tab.top + theme::scale(3), tab.right - 1, header - theme::scale(3), theme::MenuHot);
		}
	}

	int size = theme::scale(12);
	RECT menu = menuButtonRect(group);
	RECT icon = { menu.left + (width(menu) - size) / 2, menu.top + (height(menu) - size) / 2, 0, 0 };
	icon.right = icon.left + size;
	icon.bottom = icon.top + size;
	theme::glyph(hdc, theme::Glyph::Menu, icon, theme::PanelHeaderText);
	if (group->floating)
	{
		RECT close = closeButtonRect(group);
		RECT closeIcon = { close.left + (width(close) - size) / 2, close.top + (height(close) - size) / 2, 0, 0 };
		closeIcon.right = closeIcon.left + size;
		closeIcon.bottom = closeIcon.top + size;
		theme::glyph(hdc, theme::Glyph::Close, closeIcon, theme::PanelHeaderText);
	}
	if (!group->collapsed)
	{
		RECT body = { 0, header - 1, client.right, client.bottom };
		theme::frame(hdc, body, theme::PanelBorder);
		if (group->active >= 0 && group->active < (int)group->panels.size())
		{
			RECT tab = tabRect(group, group->active, hdc);
			theme::line(hdc, tab.left + 1, header - 1, tab.right - 1, header - 1, theme::PanelBody);
		}
	}
}

void Dock::groupMenu(Node *group, POINT screen)
{
	enum { Close = 1, CloseGroup, Collapse, Float };
	HMENU menu = CreatePopupMenu();
	AppendMenuW(menu, MF_STRING, Close, L"Close");
	AppendMenuW(menu, MF_STRING, CloseGroup, L"Close Tab Group");
	AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	bool canCollapse = group->floating || (group->parent && group->parent->vertical && !headerless(group));
	AppendMenuW(menu, MF_STRING | (canCollapse ? 0 : MF_GRAYED), Collapse, group->collapsed ? L"Expand Panel" : L"Collapse Panel");
	if (!group->floating)
		AppendMenuW(menu, MF_STRING, Float, L"Undock");
	int command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_TOPALIGN, screen.x, screen.y, 0, group->hwnd, nullptr);
	DestroyMenu(menu);

	switch (command)
	{
	case Close:
		if (group->active < (int)group->panels.size())
			hidePanel(group->panels[group->active]->id());
		break;
	case CloseGroup:
	{
		std::vector<Panel *> panels = group->panels;
		for (Panel *panel : panels)
			detachPanel(panel);
		relayout();
		break;
	}
	case Collapse:
		toggleCollapsed(group);
		break;
	case Float:
	{
		DropTarget target;
		target.kind = DropKind::Float;
		GetWindowRect(group->hwnd, &target.preview);
		OffsetRect(&target.preview, theme::scale(24), theme::scale(24));
		InflateRect(&target.preview, floatBorder(), floatBorder());
		std::vector<Panel *> panels = group->panels;
		applyDrop(target, panels, group, screen);
		break;
	}
	default:
		break;
	}
}

LRESULT Dock::groupMessage(Node *group, UINT message, WPARAM wParam, LPARAM lParam)
{
	HWND hwnd = group->hwnd;
	switch (message)
	{
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		HDC hdc = BeginPaint(hwnd, &ps);
		RECT client;
		GetClientRect(hwnd, &client);
		{
			theme::Buffer buffer(hdc, client);
			paintGroup(group, buffer.dc(), client);
		}
		EndPaint(hwnd, &ps);
		return 0;
	}
	case WM_SIZE:
		layoutGroup(group);
		return 0;
	case WM_LBUTTONDOWN:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		if (point.y >= headerHeight(group))
			return 0;
		RECT menu = menuButtonRect(group);
		if (PtInRect(&menu, point))
		{
			POINT screen = { menu.right, menu.bottom };
			ClientToScreen(hwnd, &screen);
			groupMenu(group, screen);
			return 0;
		}
		RECT close = closeButtonRect(group);
		if (group->floating && PtInRect(&close, point))
		{
			std::vector<Panel *> panels = group->panels;
			for (Panel *panel : panels)
				detachPanel(panel);
			relayout();
			return 0;
		}
		int tab = tabAt(group, point);
		if (tab >= 0 && tab != group->active)
			setActive(group, tab);
		m_dragGroup = group;
		m_dragTab = tab;
		m_dragWhole = tab < 0;
		m_dragging = false;
		m_dragStart = point;
		ClientToScreen(hwnd, &m_dragStart);
		if (group->floating)
			GetWindowRect(group->floating, &m_dragWindowStart);
		SetCapture(hwnd);
		return 0;
	}
	case WM_LBUTTONDBLCLK:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		RECT menu = menuButtonRect(group);
		if (point.y < headerHeight(group) && !PtInRect(&menu, point))
			toggleCollapsed(group);
		return 0;
	}
	case WM_RBUTTONUP:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		if (point.y < headerHeight(group))
		{
			ClientToScreen(hwnd, &point);
			groupMenu(group, point);
		}
		return 0;
	}
	case WM_MOUSEMOVE:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		if (m_dragGroup == group && GetCapture() == hwnd)
		{
			POINT screen = point;
			ClientToScreen(hwnd, &screen);
			int dx = screen.x - m_dragStart.x;
			int dy = screen.y - m_dragStart.y;
			if (!m_dragging)
			{
				int threshold = group->floating ? theme::scale(4) : theme::scale(8);
				if (std::abs(dx) <= threshold && std::abs(dy) <= threshold)
					return 0;
				m_dragging = true;
				if (group->floating && group->panels.size() == 1)
					m_dragWhole = true;
				if (!(m_dragWhole && group->floating))
				{
					Node *torn = tearOff(group, screen);
					if (!torn)
						return 0;
					m_dragGroup = torn;
					m_dragTab = -1;
					m_dragWhole = true;
					m_dragging = true;
					m_dragStart = screen;
					GetWindowRect(torn->floating, &m_dragWindowStart);
					SetCapture(torn->hwnd);
					return 0;
				}
			}
			if (m_dragWhole && group->floating)
			{
				RECT next = m_dragWindowStart;
				OffsetRect(&next, dx, dy);
				if (!(GetKeyState(VK_SHIFT) & 0x8000))
					snapFloating(group, next);
				SetWindowPos(group->floating, HWND_TOP, next.left, next.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
			}
			m_dropTarget = dropTarget(screen, group, m_dragWhole);
			bool show = m_dropTarget.kind != DropKind::None && !(m_dragWhole && group->floating && m_dropTarget.kind == DropKind::Float);
			showPreview(show ? &m_dropTarget.preview : nullptr);
			return 0;
		}
		int tab = tabAt(group, point);
		if (m_hotGroup != group || m_hotTab != tab)
		{
			if (m_hotGroup && m_hotGroup != group && m_hotGroup->hwnd)
				InvalidateRect(m_hotGroup->hwnd, nullptr, FALSE);
			m_hotGroup = group;
			m_hotTab = tab;
			InvalidateRect(hwnd, nullptr, FALSE);
			TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, hwnd, 0 };
			TrackMouseEvent(&track);
		}
		RECT menu = menuButtonRect(group);
		RECT close = closeButtonRect(group);
		std::wstring tip;
		if (PtInRect(&menu, point))
			tip = L"Panel options";
		else if (group->floating && PtInRect(&close, point))
			tip = L"Close panel";
		else if (tab >= 0 && tab < (int)group->panels.size())
			tip = group->panels[tab]->title() + L"\nDrag to dock, float or regroup";
		tooltip::hover(hwnd, tip);
		return 0;
	}
	case WM_MOUSELEAVE:
		tooltip::hide();
		if (m_hotGroup == group)
		{
			m_hotGroup = nullptr;
			m_hotTab = -1;
			InvalidateRect(hwnd, nullptr, FALSE);
		}
		return 0;
	case WM_LBUTTONUP:
	{
		if (m_dragGroup != group)
			return 0;
		bool dragging = m_dragging;
		bool whole = m_dragWhole;
		int tab = m_dragTab;
		m_dragGroup = nullptr;
		m_dragging = false;
		if (GetCapture() == hwnd)
			ReleaseCapture();
		showPreview(nullptr);
		if (!dragging)
			return 0;
		POINT screen = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		ClientToScreen(hwnd, &screen);
		m_dragTab = tab;
		DropTarget target = dropTarget(screen, group, whole);
		if (target.kind == DropKind::None)
			return 0;
		if (whole && group->floating && target.kind == DropKind::Float)
			return 0;
		std::vector<Panel *> moving;
		if (whole)
			moving = group->panels;
		else if (tab >= 0 && tab < (int)group->panels.size())
			moving.push_back(group->panels[tab]);
		if (!moving.empty())
			applyDrop(target, moving, group, screen);
		return 0;
	}
	case WM_CAPTURECHANGED:
		if (m_dragGroup == group)
		{
			m_dragGroup = nullptr;
			m_dragging = false;
			showPreview(nullptr);
		}
		return 0;
	default:
		break;
	}
	return DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT Dock::floatingMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Node *group = reinterpret_cast<Node *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	switch (message)
	{
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		HDC hdc = BeginPaint(hwnd, &ps);
		RECT client;
		GetClientRect(hwnd, &client);
		theme::fill(hdc, client, theme::PanelHeader);
		RECT grip = { client.left, client.top, client.right, client.top + floatBorder() + gripSize() };
		theme::gradient(hdc, grip, theme::shade(theme::AppBack, 30), theme::AppBack);
		int dots = theme::scale(2);
		int middle = grip.top + (height(grip) - dots) / 2 + 1;
		for (int x = width(client) / 2 - theme::scale(14); x < width(client) / 2 + theme::scale(14); x += dots * 2)
			theme::fill(hdc, { x, middle, x + dots, middle + dots }, theme::BevelDark);
		theme::frame(hdc, client, theme::AppBack);
		EndPaint(hwnd, &ps);
		return 0;
	}
	case WM_SIZE:
		if (group && group->hwnd)
			layoutFloating(group);
		return 0;
	case WM_LBUTTONDOWN:
	{
		if (!group || !group->hwnd)
			return 0;
		SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
		m_dragGroup = group;
		m_dragTab = -1;
		m_dragWhole = true;
		m_dragging = false;
		m_dragStart = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		ClientToScreen(hwnd, &m_dragStart);
		GetWindowRect(hwnd, &m_dragWindowStart);
		SetCapture(group->hwnd);
		return 0;
	}
	case WM_LBUTTONDBLCLK:
		if (group)
			toggleCollapsed(group);
		return 0;
	case WM_NCHITTEST:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		ScreenToClient(hwnd, &point);
		RECT client;
		GetClientRect(hwnd, &client);
		int border = floatBorder() + theme::scale(1);
		bool left = point.x < border;
		bool right = point.x >= client.right - border;
		bool top = point.y < border;
		bool bottom = point.y >= client.bottom - border;
		if (group && group->collapsed)
			top = bottom = false;
		if (top && left)
			return HTTOPLEFT;
		if (top && right)
			return HTTOPRIGHT;
		if (bottom && left)
			return HTBOTTOMLEFT;
		if (bottom && right)
			return HTBOTTOMRIGHT;
		if (left)
			return HTLEFT;
		if (right)
			return HTRIGHT;
		if (top)
			return HTTOP;
		if (bottom)
			return HTBOTTOM;
		return HTCLIENT;
	}
	case WM_GETMINMAXINFO:
	{
		MINMAXINFO *info = reinterpret_cast<MINMAXINFO *>(lParam);
		info->ptMinTrackSize.x = theme::scale(120);
		info->ptMinTrackSize.y = theme::scale(21) + floatBorder() * 2 + gripSize();
		return 0;
	}
	default:
		break;
	}
	return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool Dock::hostMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT &result)
{
	(void)wParam;
	switch (message)
	{
	case WM_SETCURSOR:
	{
		if (LOWORD(lParam) != HTCLIENT)
			return false;
		POINT point;
		GetCursorPos(&point);
		ScreenToClient(m_host, &point);
		for (const Splitter &splitter : m_splitters)
		{
			if (PtInRect(&splitter.rect, point))
			{
				SetCursor(LoadCursorW(nullptr, splitter.node->vertical ? IDC_SIZENS : IDC_SIZEWE));
				result = TRUE;
				return true;
			}
		}
		return false;
	}
	case WM_LBUTTONDOWN:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		for (size_t i = 0; i < m_splitters.size(); ++i)
		{
			const Splitter &splitter = m_splitters[i];
			if (!PtInRect(&splitter.rect, point))
				continue;
			Node *node = splitter.node;
			Node *a = node->children[splitter.index].get();
			Node *b = node->children[splitter.index + 1].get();
			if ((!a->split && a->collapsed && node->vertical) || (!b->split && b->collapsed && node->vertical))
				return false;
			m_activeSplitter = (int)i;
			m_splitterStart = node->vertical ? point.y : point.x;
			m_splitterSizes = { node->vertical ? height(a->rect) : width(a->rect), node->vertical ? height(b->rect) : width(b->rect) };
			SetCapture(m_host);
			result = 0;
			return true;
		}
		return false;
	}
	case WM_MOUSEMOVE:
	{
		if (m_activeSplitter < 0 || m_activeSplitter >= (int)m_splitters.size())
			return false;
		Splitter splitter = m_splitters[m_activeSplitter];
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		int delta = (splitter.node->vertical ? point.y : point.x) - m_splitterStart;
		int total = m_splitterSizes[0] + m_splitterSizes[1];
		int first = std::max(minimumSize(), std::min(total - minimumSize(), m_splitterSizes[0] + delta));
		splitter.node->weights[splitter.index] = first;
		splitter.node->weights[splitter.index + 1] = total - first;
		int active = m_activeSplitter;
		relayout();
		m_activeSplitter = active;
		UpdateWindow(m_host);
		result = 0;
		return true;
	}
	case WM_LBUTTONUP:
		if (m_activeSplitter < 0)
			return false;
		m_activeSplitter = -1;
		ReleaseCapture();
		result = 0;
		return true;
	case WM_CAPTURECHANGED:
		m_activeSplitter = -1;
		return false;
	default:
		return false;
	}
}

void Dock::writeNode(const Node *node, std::string &out) const
{
	std::ostringstream stream;
	if (node->split)
	{
		stream << "S " << (node->vertical ? 1 : 0) << ' ' << node->children.size();
		out += stream.str();
		for (size_t i = 0; i < node->children.size(); ++i)
		{
			out += ' ' + std::to_string(node->weights[i]) + ' ';
			writeNode(node->children[i].get(), out);
		}
		return;
	}
	stream << "G " << (node->collapsed ? 1 : 0) << ' ' << node->active << ' ' << node->panels.size();
	for (Panel *panel : node->panels)
		stream << ' ' << narrow(panel->id());
	out += stream.str();
}

std::string Dock::serialize() const
{
	std::string out = "R ";
	if (m_root)
		writeNode(m_root.get(), out);
	else
		out += '-';
	for (const auto &floating : m_floating)
	{
		RECT rect;
		GetWindowRect(floating->floating, &rect);
		int h = floating->collapsed ? floating->expandedHeight : height(rect);
		std::ostringstream stream;
		stream << " F " << rect.left << ' ' << rect.top << ' ' << width(rect) << ' ' << h << ' ';
		out += stream.str();
		writeNode(floating.get(), out);
	}
	return out;
}

std::unique_ptr<Dock::Node> Dock::readNode(const std::vector<std::string> &tokens, size_t &pos, std::vector<Panel *> &used)
{
	if (pos >= tokens.size())
		throw std::runtime_error("layout");
	const std::string &kind = tokens[pos++];
	if (kind == "S")
	{
		bool vertical = std::stoi(tokens.at(pos++)) != 0;
		int count = std::stoi(tokens.at(pos++));
		std::unique_ptr<Node> node(new Node);
		node->split = true;
		node->vertical = vertical;
		for (int i = 0; i < count; ++i)
		{
			int weight = std::max(1, std::stoi(tokens.at(pos++)));
			std::unique_ptr<Node> child = readNode(tokens, pos, used);
			if (!child)
				continue;
			child->parent = node.get();
			node->children.push_back(std::move(child));
			node->weights.push_back(weight);
		}
		if (node->children.empty())
			return nullptr;
		if (node->children.size() == 1)
		{
			std::unique_ptr<Node> only = std::move(node->children[0]);
			only->parent = nullptr;
			return only;
		}
		return node;
	}
	if (kind == "G")
	{
		bool collapsed = std::stoi(tokens.at(pos++)) != 0;
		int active = std::stoi(tokens.at(pos++));
		int count = std::stoi(tokens.at(pos++));
		std::vector<Panel *> panels;
		for (int i = 0; i < count; ++i)
		{
			Panel *found = panel(widen(tokens.at(pos++)));
			if (found && std::find(used.begin(), used.end(), found) == used.end())
			{
				panels.push_back(found);
				used.push_back(found);
			}
		}
		if (panels.empty())
			return nullptr;
		std::unique_ptr<Node> node = makeGroup(panels);
		node->collapsed = collapsed;
		node->active = std::max(0, std::min(active, (int)panels.size() - 1));
		return node;
	}
	throw std::runtime_error("layout");
}

bool Dock::deserialize(const std::string &text)
{
	std::vector<std::string> tokens;
	std::istringstream stream(text);
	std::string token;
	while (stream >> token)
		tokens.push_back(token);
	if (tokens.empty() || tokens[0] != "R")
		return false;

	clearLayout();
	std::vector<Panel *> used;
	size_t pos = 1;
	try
	{
		if (tokens.at(pos) == "-")
			++pos;
		else
			m_root = readNode(tokens, pos, used);
		RECT desktop = { GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0 };
		desktop.right = desktop.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
		desktop.bottom = desktop.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
		while (pos < tokens.size())
		{
			if (tokens[pos++] != "F")
				throw std::runtime_error("layout");
			RECT rect;
			rect.left = std::stoi(tokens.at(pos++));
			rect.top = std::stoi(tokens.at(pos++));
			rect.right = rect.left + std::max(theme::scale(120), std::stoi(tokens.at(pos++)));
			rect.bottom = rect.top + std::max(theme::scale(40), std::stoi(tokens.at(pos++)));
			std::unique_ptr<Node> node = readNode(tokens, pos, used);
			if (!node)
				continue;
			std::vector<Panel *> panels;
			std::vector<Node *> groups;
			collectGroups(node.get(), groups);
			for (Node *group : groups)
				panels.insert(panels.end(), group->panels.begin(), group->panels.end());
			bool collapsed = !node->split && node->collapsed;
			destroyWindows(node.get());
			RECT visible;
			if (!IntersectRect(&visible, &rect, &desktop))
				OffsetRect(&rect, desktop.left + theme::scale(80) - rect.left, desktop.top + theme::scale(80) - rect.top);
			Node *floating = createFloating(panels, rect);
			if (collapsed)
				toggleCollapsed(floating);
		}
	}
	catch (...)
	{
		clearLayout();
		return false;
	}
	relayout();
	return m_root != nullptr || !m_floating.empty();
}

LRESULT CALLBACK Dock::groupProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Node *node = reinterpret_cast<Node *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	if (!node || !g_dock)
		return DefWindowProcW(hwnd, message, wParam, lParam);
	return g_dock->groupMessage(node, message, wParam, lParam);
}

LRESULT CALLBACK Dock::floatingProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	if (!g_dock)
		return DefWindowProcW(hwnd, message, wParam, lParam);
	return g_dock->floatingMessage(hwnd, message, wParam, lParam);
}

LRESULT CALLBACK Dock::previewProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		HDC hdc = BeginPaint(hwnd, &ps);
		RECT client;
		GetClientRect(hwnd, &client);
		theme::fill(hdc, client, theme::DockPreview);
		theme::frame(hdc, client, theme::Selection);
		RECT inner = { client.left + 1, client.top + 1, client.right - 1, client.bottom - 1 };
		theme::frame(hdc, inner, theme::Selection);
		EndPaint(hwnd, &ps);
		return 0;
	}
	case WM_NCHITTEST:
		return HTTRANSPARENT;
	default:
		break;
	}
	return DefWindowProcW(hwnd, message, wParam, lParam);
}
