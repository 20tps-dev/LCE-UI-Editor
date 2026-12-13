#pragma once

#include "FuiFile.h"

#include <memory>
#include <string>
#include <vector>

namespace fui
{

struct ObjectRef
{
	const File *file = nullptr;
	ObjectType type = ObjectType::Stage;
	int index = -1;

	bool valid() const { return file != nullptr && index >= 0; }
	bool operator==(const ObjectRef &rhs) const { return file == rhs.file && type == rhs.type && index == rhs.index; }
};

class Resolver
{
public:
	virtual ~Resolver() {}
	virtual ObjectRef resolveReference(const File *file, int referenceIndex) const = 0;
};

struct Instance
{
	ObjectRef object;
	std::string missingName;
	std::string name;
	int depth = 0;
	int clipDepth = 0;
	uint8_t flags = 0;
	uint8_t ratio = 0;
	RGBA color = {};
	Matrix matrix = Matrix::identity();
	ColorTransform colorTransform = ColorTransform::identity();

	int frame = 0;
	bool playing = true;
	bool started = false;
	int builtFrame = -1;
	std::vector<std::unique_ptr<Instance>> children;

	bool isMissing() const { return !object.valid(); }
	bool isTimeline() const { return object.valid() && object.type == ObjectType::Timeline; }
	const Timeline *timeline() const;
	int frameCount() const;
	Instance *findChild(const std::string &childName);
};

ObjectRef resolveEventObject(const File &file, const TimelineEvent &event, const Resolver &resolver, std::string *missingName);
ObjectRef resolveSymbol(const File &file, int symbolIndex, const Resolver &resolver);

std::unique_ptr<Instance> makeInstance(const ObjectRef &object);
void buildFrame(Instance &clip, int frame, const Resolver &resolver, bool resetNested);
void advancePlayback(Instance &clip, const Resolver &resolver);
int findFrameByLabel(const Timeline &timeline, const std::string &label);

}
