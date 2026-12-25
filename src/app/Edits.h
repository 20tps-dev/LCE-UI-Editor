#pragma once

#include "Document.h"

#include <functional>

class Renderer;

namespace edits
{

struct ShapeFill
{
	fui::Color color;
	std::vector<fui::Vert> verts;
};

fui::TimelineEvent *placement(Document &doc, int depth);
fui::TimelineEvent *propertyKey(Document &doc, int depth, uint8_t property);

extern bool transformWholeInstance;

bool setMatrix(Document &doc, int depth, const fui::Matrix &matrix);
bool setColorTransform(Document &doc, int depth, const fui::ColorTransform &colorTransform);
bool setInstanceName(Document &doc, int depth, const std::string &name);
bool setClipDepth(Document &doc, int depth, int clipDepth);
void transformSelection(Document &doc, const std::function<fui::Matrix(const fui::Matrix &)> &transform);

fui::Rect instanceBounds(Document &doc, Renderer &renderer, int depth);
fui::Rect selectionBounds(Document &doc, Renderer &renderer);
fui::Rect stageRect(const Document &doc);

int placeItem(Document &doc, const LibraryItem &item, float x, float y);
bool removeInstance(Document &doc, int depth);
void removeSelection(Document &doc);

void align(Document &doc, Renderer &renderer, int command, bool toStage);
void distribute(Document &doc, Renderer &renderer, bool horizontal);
void matchSize(Document &doc, Renderer &renderer, bool width, bool height);
void arrange(Document &doc, int command);

int newSymbol(Document &doc, const std::string &name);
bool renameSymbol(Document &doc, int symbolIndex, const std::string &name);
std::string importDisplayName(const Document &doc, int importIndex);
void renameImport(Document &doc, int importIndex, const std::string &libraryFile);
int addImport(Document &doc, const std::string &libraryFile);
void removeImport(Document &doc, int importIndex);

std::vector<fui::Vert> rectangleOutline(float x0, float y0, float x1, float y1);
std::vector<fui::Vert> ovalOutline(float x0, float y0, float x1, float y1);
std::vector<fui::Vert> fillVerts(const std::vector<fui::Vert> &outline);
std::vector<fui::Vert> strokeVerts(const std::vector<fui::Vert> &points, float width, bool closed);
int addShape(Document &doc, const std::vector<ShapeFill> &fills);
int addText(Document &doc, float x, float y, const fui::Color &color, const std::string &content);
bool sampleColor(Document &doc, int depth, float x, float y, fui::Color &color);
bool recolor(Document &doc, int depth, float x, float y, const fui::Color &color);
bool erase(Document &doc, float x, float y, float radius);

std::vector<fui::TimelineEvent> copySelection(Document &doc);
std::vector<int> paste(Document &doc, const std::vector<fui::TimelineEvent> &events, float dx, float dy);
int convertToSymbol(Document &doc, Renderer &renderer, const std::string &name);
std::vector<int> breakApart(Document &doc, int depth);
std::vector<std::vector<fui::TimelineEvent>> copyFrames(Document &doc, int first, int last, const std::vector<int> &depths);
void clearFrames(Document &doc, int first, int last, const std::vector<int> &depths);
bool pasteFrames(Document &doc, const std::vector<std::vector<fui::TimelineEvent>> &frames, const std::vector<int> &depths, int first, int depthOffset);

}
