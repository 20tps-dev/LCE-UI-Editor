#include "Tessellate.h"

#include <algorithm>
#include <cmath>

namespace fui
{

namespace
{

struct Span
{
	double x0, y0, x1, y1;
	int winding;

	double xAt(double y) const
	{
		if (y1 == y0)
			return x0;
		return x0 + (x1 - x0) * (y - y0) / (y1 - y0);
	}
};

void addTriangle(std::vector<Vert> &out, double ax, double ay, double bx, double by, double cx, double cy)
{
	double area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
	if (std::fabs(area) < 1e-9)
		return;
	out.push_back({ (float)ax, (float)ay });
	out.push_back({ (float)bx, (float)by });
	out.push_back({ (float)cx, (float)cy });
}

void addTrapezoid(std::vector<Vert> &out, double top, double bottom, double tl, double tr, double bl, double br)
{
	addTriangle(out, tl, top, tr, top, br, bottom);
	addTriangle(out, tl, top, br, bottom, bl, bottom);
}

void fillBand(const std::vector<const Span *> &active, double top, double bottom, std::vector<Vert> &out)
{
	if (bottom - top < 1e-9)
		return;
	double mid = (top + bottom) * 0.5;
	std::vector<std::pair<double, const Span *>> order;
	order.reserve(active.size());
	for (const Span *span : active)
		order.push_back({ span->xAt(mid), span });
	std::sort(order.begin(), order.end(), [](const std::pair<double, const Span *> &a, const std::pair<double, const Span *> &b) { return a.first < b.first; });

	int winding = 0;
	for (size_t i = 0; i + 1 < order.size(); ++i)
	{
		winding += order[i].second->winding;
		if (winding == 0)
			continue;
		const Span *left = order[i].second;
		const Span *right = order[i + 1].second;
		addTrapezoid(out, top, bottom, left->xAt(top), right->xAt(top), left->xAt(bottom), right->xAt(bottom));
	}
}

}

void tessellateFill(const std::vector<WindingEdge> &edges, std::vector<Vert> &out)
{
	std::vector<Span> spans;
	spans.reserve(edges.size());
	std::vector<double> ys;
	ys.reserve(edges.size() * 2);
	for (const WindingEdge &edge : edges)
	{
		if (edge.winding == 0 || edge.y0 == edge.y1)
			continue;
		if (!std::isfinite(edge.x0) || !std::isfinite(edge.y0) || !std::isfinite(edge.x1) || !std::isfinite(edge.y1))
			continue;
		Span span;
		if (edge.y0 < edge.y1)
			span = { edge.x0, edge.y0, edge.x1, edge.y1, edge.winding };
		else
			span = { edge.x1, edge.y1, edge.x0, edge.y0, -edge.winding };
		spans.push_back(span);
		ys.push_back(span.y0);
		ys.push_back(span.y1);
	}
	if (spans.size() < 2)
		return;
	std::sort(ys.begin(), ys.end());
	ys.erase(std::unique(ys.begin(), ys.end()), ys.end());

	std::sort(spans.begin(), spans.end(), [](const Span &a, const Span &b) { return a.y0 < b.y0; });
	std::vector<const Span *> active;
	size_t next = 0;
	for (size_t band = 0; band + 1 < ys.size(); ++band)
	{
		double top = ys[band];
		double bottom = ys[band + 1];
		active.erase(std::remove_if(active.begin(), active.end(), [top](const Span *s) { return s->y1 <= top; }), active.end());
		while (next < spans.size() && spans[next].y0 <= top)
		{
			if (spans[next].y1 > top)
				active.push_back(&spans[next]);
			++next;
		}
		if (active.size() < 2)
			continue;

		std::vector<const Span *> order(active);
		std::sort(order.begin(), order.end(), [top, bottom](const Span *a, const Span *b) {
			double ax = a->xAt(top), bx = b->xAt(top);
			if (ax != bx)
				return ax < bx;
			return a->xAt(bottom) < b->xAt(bottom);
		});
		std::vector<double> cuts;
		bool swapped = true;
		for (size_t pass = 0; swapped && pass < order.size(); ++pass)
		{
			swapped = false;
			for (size_t i = 0; i + 1 < order.size(); ++i)
			{
				const Span *a = order[i];
				const Span *b = order[i + 1];
				double da = a->xAt(bottom) - b->xAt(bottom);
				if (da <= 1e-9)
					continue;
				double ta = a->xAt(top) - b->xAt(top);
				double t = ta / (ta - da);
				double y = top + (bottom - top) * t;
				if (y > top + 1e-9 && y < bottom - 1e-9)
					cuts.push_back(y);
				std::swap(order[i], order[i + 1]);
				swapped = true;
			}
		}
		if (cuts.empty())
		{
			fillBand(active, top, bottom, out);
			continue;
		}
		std::sort(cuts.begin(), cuts.end());
		cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double a, double b) { return std::fabs(a - b) < 1e-7; }), cuts.end());
		double previous = top;
		for (double cut : cuts)
		{
			fillBand(active, previous, cut, out);
			previous = cut;
		}
		fillBand(active, previous, bottom, out);
	}
}

void tessellateStroke(const std::vector<WindingEdge> &segments, double width, std::vector<Vert> &out)
{
	double half = std::max(width, 1.0) * 0.5;
	for (const WindingEdge &segment : segments)
	{
		double dx = segment.x1 - segment.x0;
		double dy = segment.y1 - segment.y0;
		double length = std::sqrt(dx * dx + dy * dy);
		if (length < 1e-9)
			continue;
		double ux = dx / length * half;
		double uy = dy / length * half;
		double nx = -uy;
		double ny = ux;
		double ax = segment.x0 - ux, ay = segment.y0 - uy;
		double bx = segment.x1 + ux, by = segment.y1 + uy;
		addTriangle(out, ax + nx, ay + ny, bx + nx, by + ny, bx - nx, by - ny);
		addTriangle(out, ax + nx, ay + ny, bx - nx, by - ny, ax - nx, ay - ny);
	}
}

void flattenQuadratic(double x0, double y0, double cx, double cy, double x1, double y1, double tolerance, std::vector<std::pair<double, double>> &out)
{
	double ddx = x0 - 2.0 * cx + x1;
	double ddy = y0 - 2.0 * cy + y1;
	double deviation = std::sqrt(ddx * ddx + ddy * ddy) * 0.25;
	int steps = (int)std::ceil(std::sqrt(deviation / std::max(tolerance, 1e-4)));
	steps = std::max(1, std::min(steps, 64));
	for (int i = 1; i <= steps; ++i)
	{
		double t = (double)i / steps;
		double u = 1.0 - t;
		out.push_back({ u * u * x0 + 2.0 * u * t * cx + t * t * x1, u * u * y0 + 2.0 * u * t * cy + t * t * y1 });
	}
}

}
