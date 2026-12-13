#include "Scene.h"

#include <algorithm>
#include <cstdlib>

namespace fui
{

const Timeline *Instance::timeline() const
{
	if (!isTimeline() || object.index >= (int)object.file->timelines.size())
		return nullptr;
	return &object.file->timelines[object.index];
}

int Instance::frameCount() const
{
	const Timeline *t = timeline();
	return t ? (int)t->frames.size() : 0;
}

Instance *Instance::findChild(const std::string &childName)
{
	for (auto &child : children)
	{
		if (child->name == childName)
			return child.get();
	}
	return nullptr;
}

ObjectRef resolveSymbol(const File &file, int symbolIndex, const Resolver &resolver)
{
	if (symbolIndex < 0 || symbolIndex >= (int)file.symbols.size())
		return ObjectRef();
	const Symbol &symbol = file.symbols[symbolIndex];
	if (symbol.objectType == (int32_t)ObjectType::Reference)
		return resolver.resolveReference(&file, symbol.index);
	ObjectRef out;
	out.file = &file;
	out.type = (ObjectType)symbol.objectType;
	out.index = symbol.index;
	return out;
}

ObjectRef resolveEventObject(const File &file, const TimelineEvent &event, const Resolver &resolver, std::string *missingName)
{
	ObjectType type = (ObjectType)event.objectType;
	size_t limit = 0;
	switch (type)
	{
	case ObjectType::Shape: limit = file.shapes.size(); break;
	case ObjectType::Timeline: limit = file.timelines.size(); break;
	case ObjectType::Bitmap: limit = file.bitmaps.size(); break;
	case ObjectType::EditText: limit = file.edittexts.size(); break;
	case ObjectType::Reference:
		if (event.index < file.references.size())
		{
			ObjectRef out = resolver.resolveReference(&file, event.index);
			if (!out.valid() && missingName)
				*missingName = fixedString(file.references[event.index].name);
			return out;
		}
		return ObjectRef();
	default:
		return ObjectRef();
	}
	if (event.index >= limit)
		return ObjectRef();
	ObjectRef out;
	out.file = &file;
	out.type = type;
	out.index = event.index;
	return out;
}

std::unique_ptr<Instance> makeInstance(const ObjectRef &object)
{
	std::unique_ptr<Instance> instance(new Instance());
	instance->object = object;
	return instance;
}

int findFrameByLabel(const Timeline &timeline, const std::string &label)
{
	for (int i = 0; i < (int)timeline.frames.size(); ++i)
	{
		if (timeline.frames[i].label() == label)
			return i;
	}
	char *end = nullptr;
	long number = strtol(label.c_str(), &end, 10);
	if (end != label.c_str() && *end == '\0' && number >= 1 && number <= (long)timeline.frames.size())
		return (int)number - 1;
	return -1;
}

namespace
{

bool sameIdentity(const Instance &instance, int depth, const ObjectRef &object, const std::string &missingName, const std::string &name)
{
	return instance.depth == depth && instance.object == object && instance.missingName == missingName && instance.name == name;
}

typedef std::vector<std::unique_ptr<Instance>> Children;

size_t lowerDepth(const Children &children, int depth)
{
	size_t lo = 0, hi = children.size();
	while (lo < hi)
	{
		size_t mid = (lo + hi) / 2;
		if (children[mid] && children[mid]->depth < depth)
			lo = mid + 1;
		else if (!children[mid])
		{
			size_t probe = mid;
			while (probe < hi && !children[probe])
				++probe;
			if (probe < hi && children[probe]->depth < depth)
				lo = probe + 1;
			else
				hi = mid;
		}
		else
			hi = mid;
	}
	return lo;
}

std::unique_ptr<Instance> takePrevious(Children &previous, int depth, const ObjectRef &object, const std::string &missingName, const std::string &name)
{
	for (size_t p = lowerDepth(previous, depth); p < previous.size(); ++p)
	{
		if (!previous[p])
			continue;
		if (previous[p]->depth != depth)
			break;
		if (sameIdentity(*previous[p], depth, object, missingName, name))
			return std::move(previous[p]);
	}
	return nullptr;
}

void applyFrame(Instance &clip, const Frame &frame, const Resolver &resolver, Children &previous)
{
	const File &file = *clip.object.file;
	Children &children = clip.children;
	for (const TimelineEvent &event : frame.events)
	{
		size_t pos = lowerDepth(children, event.depth);
		bool exists = pos < children.size() && children[pos]->depth == event.depth;
		if (!(event.eventType & Event_Place))
		{
			if (!exists)
				continue;
		}
		else
		{
			if ((unsigned)(event.objectType - 1) > 4)
				continue;
			std::string missingName;
			ObjectRef object = resolveEventObject(file, event, resolver, &missingName);
			std::string name = file.eventName(event.nameIndex);
			if (!exists || !sameIdentity(*children[pos], event.depth, object, missingName, name))
			{
				std::unique_ptr<Instance> node = takePrevious(previous, event.depth, object, missingName, name);
				if (!node)
				{
					node = makeInstance(object);
					node->missingName = missingName;
					node->name = name;
				}
				node->depth = event.depth;
				node->clipDepth = event.clipDepth;
				node->flags = event.flags;
				node->ratio = event.ratio;
				node->color = event.color;
				node->matrix = Matrix::identity();
				node->colorTransform = ColorTransform::identity();
				if (exists)
					children[pos] = std::move(node);
				else
					children.insert(children.begin() + pos, std::move(node));
			}
		}

		if (event.eventType & Event_Remove)
		{
			children.erase(children.begin() + pos);
			continue;
		}
		Instance &target = *children[pos];
		if (event.eventType & Event_Matrix)
			target.matrix = event.matrix;
		if (event.eventType & Event_ColorTransform)
			target.colorTransform = event.colorTransform;
	}
}

}

void buildFrame(Instance &clip, int frame, const Resolver &resolver, bool resetNested)
{
	const Timeline *timeline = clip.timeline();
	if (!timeline || timeline->frames.empty())
	{
		clip.children.clear();
		clip.frame = 0;
		clip.builtFrame = 0;
		return;
	}
	frame = std::max(0, std::min(frame, (int)timeline->frames.size() - 1));

	if (!resetNested && clip.builtFrame >= 0 && frame == clip.builtFrame + 1)
	{
		Children none;
		applyFrame(clip, timeline->frames[frame], resolver, none);
	}
	else
	{
		Children previous = std::move(clip.children);
		clip.children.clear();
		for (int f = 0; f <= frame; ++f)
			applyFrame(clip, timeline->frames[f], resolver, previous);
	}
	clip.frame = frame;
	clip.builtFrame = frame;

	for (auto &child : clip.children)
	{
		if (!child->isTimeline())
			continue;
		if (resetNested)
		{
			child->frame = 0;
			child->playing = true;
			child->started = false;
			buildFrame(*child, 0, resolver, true);
		}
		else if (child->builtFrame < 0)
		{
			buildFrame(*child, child->frame, resolver, false);
		}
	}
}

namespace
{

void runFrameActions(Instance &clip, const Timeline &timeline, const Resolver &resolver)
{
	int frame = clip.frame;
	for (const TimelineAction &action : timeline.actions)
	{
		if (action.frameIndex != frame)
			continue;
		if (action.actionType == Action_Stop)
		{
			clip.playing = false;
		}
		else if (action.actionType == Action_GotoAndStop || action.actionType == Action_GotoAndPlay)
		{
			clip.playing = action.actionType == Action_GotoAndPlay;
			int target = findFrameByLabel(timeline, fixedString(action.strArg1));
			if (target >= 0 && target != clip.frame)
				buildFrame(clip, target, resolver, false);
		}
	}
}

}

void advancePlayback(Instance &clip, const Resolver &resolver)
{
	const Timeline *timeline = clip.timeline();
	if (timeline && !timeline->frames.empty())
	{
		if (!clip.started)
		{
			clip.started = true;
			runFrameActions(clip, *timeline, resolver);
		}
		else if (clip.playing && timeline->frames.size() > 1)
		{
			buildFrame(clip, (clip.frame + 1) % (int)timeline->frames.size(), resolver, false);
			runFrameActions(clip, *timeline, resolver);
		}
	}
	for (auto &child : clip.children)
		advancePlayback(*child, resolver);
}

}
