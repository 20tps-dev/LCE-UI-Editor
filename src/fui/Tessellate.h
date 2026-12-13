#pragma once

#include "FuiTypes.h"

#include <vector>

namespace fui
{

struct WindingEdge
{
	double x0, y0, x1, y1;
	int winding;
};

void tessellateFill(const std::vector<WindingEdge> &edges, std::vector<Vert> &out);

void tessellateStroke(const std::vector<WindingEdge> &segments, double width, std::vector<Vert> &out);

void flattenQuadratic(double x0, double y0, double cx, double cy, double x1, double y1, double tolerance, std::vector<std::pair<double, double>> &out);

}
