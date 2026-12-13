#pragma once

#include "../ui/Panel.h"

#include <memory>

std::unique_ptr<Panel> createToolsPanel();
std::unique_ptr<Panel> createTimelinePanel();
std::unique_ptr<Panel> createPropertiesPanel();
std::unique_ptr<Panel> createLibraryPanel();
std::unique_ptr<Panel> createProjectPanel();
std::unique_ptr<Panel> createActionsPanel();
std::unique_ptr<Panel> createAlignPanel();
std::unique_ptr<Panel> createInfoPanel();
std::unique_ptr<Panel> createTransformPanel();
std::unique_ptr<Panel> createColorPanel();
std::unique_ptr<Panel> createSwatchesPanel();
std::unique_ptr<Panel> createOutputPanel();
