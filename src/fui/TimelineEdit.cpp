#include "TimelineEdit.h"

#include <algorithm>
#include <set>

namespace fui
{

std::vector<int> layerDepths(const Timeline &timeline)
{
	std::set<int> depths;
	for (const Frame &frame : timeline.frames)
	{
		for (const TimelineEvent &event : frame.events)
			depths.insert(event.depth);
	}
	return std::vector<int>(depths.rbegin(), depths.rend());
}

int findEventAtDepth(const Frame &frame, int depth)
{
	for (int i = (int)frame.events.size() - 1; i >= 0; --i)
	{
		if (frame.events[i].depth == depth)
			return i;
	}
	return -1;
}

EventLocation findKeyframe(const Timeline &timeline, int depth, int frame)
{
	EventLocation out;
	frame = std::min(frame, (int)timeline.frames.size() - 1);
	for (int f = frame; f >= 0; --f)
	{
		int e = findEventAtDepth(timeline.frames[f], depth);
		if (e >= 0)
		{
			out.frame = f;
			out.event = e;
			break;
		}
	}
	return out;
}

EventLocation findPropertyKey(const Timeline &timeline, int depth, int frame, uint8_t propertyBit)
{
	EventLocation out;
	frame = std::min(frame, (int)timeline.frames.size() - 1);
	for (int f = frame; f >= 0; --f)
	{
		const Frame &current = timeline.frames[f];
		for (int e = (int)current.events.size() - 1; e >= 0; --e)
		{
			const TimelineEvent &event = current.events[e];
			if (event.depth != depth)
				continue;
			if (event.eventType & Event_Remove)
				return out;
			if ((event.eventType & propertyBit) || (event.eventType & Event_Place))
			{
				out.frame = f;
				out.event = e;
				return out;
			}
		}
	}
	return out;
}

EventLocation findPlacement(const Timeline &timeline, int depth, int frame)
{
	EventLocation out;
	frame = std::min(frame, (int)timeline.frames.size() - 1);
	for (int f = frame; f >= 0; --f)
	{
		const Frame &current = timeline.frames[f];
		for (int e = (int)current.events.size() - 1; e >= 0; --e)
		{
			const TimelineEvent &event = current.events[e];
			if (event.depth != depth)
				continue;
			if (event.eventType & Event_Remove)
				return out;
			if (event.eventType & Event_Place)
			{
				out.frame = f;
				out.event = e;
				return out;
			}
		}
	}
	return out;
}

bool isOccupied(const Timeline &timeline, int depth, int frame)
{
	return findPlacement(timeline, depth, frame).valid();
}

CellState cellState(const Timeline &timeline, int depth, int frame)
{
	if (frame < 0 || frame >= (int)timeline.frames.size())
		return CellState::Empty;
	int e = findEventAtDepth(timeline.frames[frame], depth);
	bool occupied = isOccupied(timeline, depth, frame);
	if (e >= 0)
		return occupied ? CellState::Keyframe : CellState::BlankKeyframe;
	return occupied ? CellState::Span : CellState::Empty;
}

int nextFreeDepth(const Timeline &timeline)
{
	int highest = 0;
	for (const Frame &frame : timeline.frames)
	{
		for (const TimelineEvent &event : frame.events)
			highest = std::max(highest, (int)event.depth);
	}
	return highest + 1;
}

void insertFrames(Timeline &timeline, int afterFrame, int count)
{
	if (count <= 0)
		return;
	afterFrame = std::max(-1, std::min(afterFrame, (int)timeline.frames.size() - 1));
	Frame blank{};
	timeline.frames.insert(timeline.frames.begin() + afterFrame + 1, count, blank);
	for (TimelineAction &action : timeline.actions)
	{
		if (action.frameIndex > afterFrame)
			action.frameIndex = (int16_t)(action.frameIndex + count);
	}
}

void removeFrames(Timeline &timeline, int firstFrame, int count)
{
	int total = (int)timeline.frames.size();
	if (firstFrame < 0 || firstFrame >= total || count <= 0)
		return;
	count = std::min(count, total - firstFrame);
	if (count >= total)
		count = total - 1;
	if (count <= 0)
		return;

	int carryTarget = firstFrame + count < total ? firstFrame + count : -1;
	std::vector<TimelineEvent> carried;
	std::string carriedLabel;
	for (int f = firstFrame; f < firstFrame + count; ++f)
	{
		const Frame &frame = timeline.frames[f];
		carried.insert(carried.end(), frame.events.begin(), frame.events.end());
		if (carriedLabel.empty())
			carriedLabel = frame.label();
	}
	if (carryTarget >= 0)
	{
		Frame &target = timeline.frames[carryTarget];
		std::vector<TimelineEvent> merged;
		for (const TimelineEvent &event : carried)
		{
			if (findEventAtDepth(target, event.depth) < 0 || (event.eventType & Event_Place))
				merged.push_back(event);
		}
		target.events.insert(target.events.begin(), merged.begin(), merged.end());
		if (target.label().empty() && !carriedLabel.empty())
			setFixedString(target.record.frameName, carriedLabel);
	}
	timeline.frames.erase(timeline.frames.begin() + firstFrame, timeline.frames.begin() + firstFrame + count);

	int lastFrame = (int)timeline.frames.size() - 1;
	for (TimelineAction &action : timeline.actions)
	{
		if (action.frameIndex >= firstFrame + count)
			action.frameIndex = (int16_t)(action.frameIndex - count);
		else if (action.frameIndex >= firstFrame)
			action.frameIndex = (int16_t)std::min(firstFrame, lastFrame);
	}
}

void ensureFrameCount(Timeline &timeline, int count)
{
	if ((int)timeline.frames.size() < count)
		insertFrames(timeline, (int)timeline.frames.size() - 1, count - (int)timeline.frames.size());
}

bool insertKeyframe(Timeline &timeline, int depth, int frame, const Matrix &matrix, const ColorTransform &colorTransform)
{
	ensureFrameCount(timeline, frame + 1);
	if (findEventAtDepth(timeline.frames[frame], depth) >= 0)
		return false;
	if (!isOccupied(timeline, depth, frame))
		return false;
	TimelineEvent event{};
	event.eventType = Event_Matrix | Event_ColorTransform;
	event.depth = (uint16_t)depth;
	event.nameIndex = -1;
	event.matrix = matrix;
	event.colorTransform = colorTransform;
	timeline.frames[frame].events.push_back(event);
	return true;
}

bool insertBlankKeyframe(Timeline &timeline, int depth, int frame)
{
	ensureFrameCount(timeline, frame + 1);
	if (findEventAtDepth(timeline.frames[frame], depth) >= 0)
		return false;
	if (!isOccupied(timeline, depth, frame))
		return false;
	TimelineEvent event{};
	event.eventType = Event_Remove;
	event.depth = (uint16_t)depth;
	event.nameIndex = -1;
	event.matrix = Matrix::identity();
	event.colorTransform = ColorTransform::identity();
	timeline.frames[frame].events.push_back(event);
	return true;
}

bool clearKeyframe(Timeline &timeline, int depth, int frame)
{
	if (frame < 0 || frame >= (int)timeline.frames.size())
		return false;
	std::vector<TimelineEvent> &events = timeline.frames[frame].events;
	size_t before = events.size();
	events.erase(std::remove_if(events.begin(), events.end(), [depth](const TimelineEvent &e) { return e.depth == depth; }), events.end());
	return events.size() != before;
}

bool moveKeyframe(Timeline &timeline, int depth, int fromFrame, int toFrame)
{
	if (fromFrame == toFrame || fromFrame < 0 || fromFrame >= (int)timeline.frames.size() || toFrame < 0)
		return false;
	ensureFrameCount(timeline, toFrame + 1);
	if (findEventAtDepth(timeline.frames[toFrame], depth) >= 0)
		return false;
	std::vector<TimelineEvent> &source = timeline.frames[fromFrame].events;
	std::vector<TimelineEvent> moving;
	for (auto it = source.begin(); it != source.end();)
	{
		if (it->depth == depth)
		{
			moving.push_back(*it);
			it = source.erase(it);
		}
		else
		{
			++it;
		}
	}
	if (moving.empty())
		return false;
	std::vector<TimelineEvent> &target = timeline.frames[toFrame].events;
	target.insert(target.end(), moving.begin(), moving.end());
	return true;
}

void removeLayer(Timeline &timeline, int depth)
{
	for (Frame &frame : timeline.frames)
	{
		frame.events.erase(std::remove_if(frame.events.begin(), frame.events.end(),
			[depth](const TimelineEvent &e) { return e.depth == depth; }), frame.events.end());
	}
}

void moveLayer(Timeline &timeline, int depth, int newDepth)
{
	if (depth == newDepth)
		return;
	for (Frame &frame : timeline.frames)
	{
		for (TimelineEvent &event : frame.events)
		{
			if (event.depth == depth)
				event.depth = (uint16_t)newDepth;
			else if (event.depth == newDepth)
				event.depth = (uint16_t)depth;
			if (event.clipDepth == depth)
				event.clipDepth = (uint16_t)newDepth;
			else if (event.clipDepth == newDepth)
				event.clipDepth = (uint16_t)depth;
		}
	}
}

void setFrameLabel(Timeline &timeline, int frame, const std::string &label)
{
	if (frame >= 0 && frame < (int)timeline.frames.size())
		setFixedString(timeline.frames[frame].record.frameName, label);
}

}
