#pragma once

#include "FuiFile.h"

#include <vector>

namespace fui
{

struct EventLocation
{
	int frame = -1;
	int event = -1;

	bool valid() const { return frame >= 0 && event >= 0; }
};

enum class CellState
{
	Empty,
	Keyframe,
	BlankKeyframe,
	Span,
};

std::vector<int> layerDepths(const Timeline &timeline);
int findEventAtDepth(const Frame &frame, int depth);
EventLocation findKeyframe(const Timeline &timeline, int depth, int frame);
EventLocation findPropertyKey(const Timeline &timeline, int depth, int frame, uint8_t propertyBit);
EventLocation findPlacement(const Timeline &timeline, int depth, int frame);
bool isOccupied(const Timeline &timeline, int depth, int frame);
CellState cellState(const Timeline &timeline, int depth, int frame);
int nextFreeDepth(const Timeline &timeline);

void insertFrames(Timeline &timeline, int afterFrame, int count);
void removeFrames(Timeline &timeline, int firstFrame, int count);
bool insertKeyframe(Timeline &timeline, int depth, int frame, const Matrix &matrix, const ColorTransform &colorTransform);
bool insertBlankKeyframe(Timeline &timeline, int depth, int frame);
bool clearKeyframe(Timeline &timeline, int depth, int frame);
bool moveKeyframe(Timeline &timeline, int depth, int fromFrame, int toFrame);
void removeLayer(Timeline &timeline, int depth);
void moveLayer(Timeline &timeline, int depth, int newDepth);
void setFrameLabel(Timeline &timeline, int frame, const std::string &label);
void ensureFrameCount(Timeline &timeline, int count);

}
