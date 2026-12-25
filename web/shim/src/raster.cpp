// Scan conversion, stroking and rectangle regions.
#include "shim.h"

#include <algorithm>

RECT intersection(const RECT &a, const RECT &b)
{
	return { std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom) };
}

RECT bounding(const RECT &a, const RECT &b)
{
	if (emptyRect(a))
		return b;
	if (emptyRect(b))
		return a;
	return { std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom) };
}

void regionIntersect(Region &region, const RECT &rect)
{
	Region out;
	for (const RECT &r : region)
	{
		RECT common = intersection(r, rect);
		if (!emptyRect(common))
			out.push_back(common);
	}
	region.swap(out);
}

void regionSubtract(Region &region, const RECT &rect)
{
	Region out;
	for (const RECT &r : region)
	{
		RECT hole = intersection(r, rect);
		if (emptyRect(hole))
		{
			out.push_back(r);
			continue;
		}
		const RECT parts[4] = {
			{ r.left, r.top, r.right, hole.top },
			{ r.left, hole.bottom, r.right, r.bottom },
			{ r.left, hole.top, hole.left, hole.bottom },
			{ hole.right, hole.top, r.right, hole.bottom },
		};
		for (const RECT &part : parts)
		{
			if (!emptyRect(part))
				out.push_back(part);
		}
	}
	region.swap(out);
}

void regionAdd(Region &region, const RECT &rect)
{
	if (emptyRect(rect))
		return;
	regionSubtract(region, rect);
	region.push_back(rect);
	if (region.size() > 24)
	{
		RECT all = region[0];
		for (const RECT &r : region)
			all = bounding(all, r);
		region.assign(1, all);
	}
}

namespace
{

struct Edge { float x0, y0, x1, y1; int direction; };

}

void scanPolygons(const std::vector<std::vector<FPoint>> &contours, bool winding, bool smooth, const RECT &clip, const SpanSink &sink)
{
	if (emptyRect(clip))
		return;
	std::vector<Edge> edges;
	float top = 1e9f, bottom = -1e9f, left = 1e9f, right = -1e9f;
	for (const std::vector<FPoint> &contour : contours)
	{
		size_t count = contour.size();
		if (count < 2)
			continue;
		for (size_t i = 0; i < count; ++i)
		{
			const FPoint &a = contour[i];
			const FPoint &b = contour[(i + 1) % count];
			if (!(std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(b.x) && std::isfinite(b.y)))
				return;
			left = std::min(left, a.x);
			right = std::max(right, a.x);
			top = std::min(top, a.y);
			bottom = std::max(bottom, a.y);
			if (a.y == b.y)
				continue;
			if (a.y < b.y)
				edges.push_back({ a.x, a.y, b.x, b.y, 1 });
			else
				edges.push_back({ b.x, b.y, a.x, a.y, -1 });
		}
	}
	if (edges.empty())
		return;
	int y0 = (int)std::max((float)clip.top, floorf(top));
	int y1 = (int)std::min((float)clip.bottom, ceilf(bottom));
	int x0 = (int)std::max((float)clip.left, floorf(left));
	int x1 = (int)std::min((float)clip.right, ceilf(right) + 1.0f);
	if (y0 >= y1 || x0 >= x1)
		return;
	std::sort(edges.begin(), edges.end(), [](const Edge &a, const Edge &b) { return a.y0 < b.y0; });

	const int lines = smooth ? 16 : 1;
	int width = x1 - x0;
	std::vector<BYTE> coverage(width);
	std::vector<float> area(smooth ? width + 2 : 0);
	std::vector<std::pair<float, int>> hits;
	std::vector<size_t> active;
	size_t next = 0;
	for (int y = y0; y < y1; ++y)
	{
		while (next < edges.size() && edges[next].y0 < y + 1.0f)
			active.push_back(next++);
		active.erase(std::remove_if(active.begin(), active.end(), [&](size_t i) { return edges[i].y1 <= y; }), active.end());
		if (active.empty())
			continue;
		int first = width, last = 0;
		if (smooth)
			std::fill(area.begin(), area.end(), 0.0f);
		else
			std::fill(coverage.begin(), coverage.end(), 0);
		for (int line = 0; line < lines; ++line)
		{
			float sample = y + (line + 0.5f) / lines;
			hits.clear();
			for (size_t i : active)
			{
				const Edge &e = edges[i];
				if (sample >= e.y0 && sample < e.y1)
					hits.push_back({ e.x0 + (e.x1 - e.x0) * ((sample - e.y0) / (e.y1 - e.y0)), e.direction });
			}
			std::sort(hits.begin(), hits.end());
			int wound = 0;
			for (size_t h = 0; h + 1 < hits.size(); ++h)
			{
				wound += winding ? hits[h].second : 1;
				if (!(winding ? wound != 0 : (wound & 1)))
					continue;
				float a = std::max(hits[h].first - x0, 0.0f);
				float b = std::min(hits[h + 1].first - x0, (float)width);
				if (b <= a)
					continue;
				if (!smooth)
				{
					int from = std::max(0, (int)ceilf(a - 0.5f));
					int to = std::min(width, (int)ceilf(b - 0.5f));
					if (from >= to)
						continue;
					memset(coverage.data() + from, 255, to - from);
					first = std::min(first, from);
					last = std::max(last, to);
					continue;
				}
				// area[] holds differences, so long spans cost the same as short ones.
				int ia = (int)a, ib = (int)b;
				if (ia == ib)
				{
					area[ia] += b - a;
					area[ia + 1] -= b - a;
				}
				else
				{
					float head = ia + 1 - a, tail = b - ib;
					area[ia] += head;
					area[ia + 1] += 1.0f - head;
					area[ib] += tail - 1.0f;
					area[ib + 1] -= tail;
				}
				first = std::min(first, ia);
				last = std::max(last, std::min(width, ib + 1));
			}
		}
		if (first >= last)
			continue;
		if (smooth)
		{
			float sum = 0.0f;
			for (int x = first; x < last; ++x)
			{
				sum += area[x];
				coverage[x] = (BYTE)std::min(255.0f, std::max(0.0f, sum * (255.0f / lines) + 0.5f));
			}
		}
		sink(y, x0 + first, x0 + last, coverage.data() + first);
	}
}

void strokePolyline(const std::vector<FPoint> &source, bool closed, float width, bool roundCaps, bool roundJoins, std::vector<std::vector<FPoint>> &out)
{
	std::vector<FPoint> points;
	for (const FPoint &p : source)
	{
		if (points.empty() || fabsf(points.back().x - p.x) > 1e-4f || fabsf(points.back().y - p.y) > 1e-4f)
			points.push_back(p);
	}
	if (closed && points.size() > 1 && fabsf(points.back().x - points[0].x) < 1e-4f && fabsf(points.back().y - points[0].y) < 1e-4f)
		points.pop_back();
	float half = width * 0.5f;
	auto disc = [&](const FPoint &c) {
		int steps = std::max(8, (int)(half * 4.0f));
		std::vector<FPoint> ring;
		for (int i = 0; i < steps; ++i)
		{
			float angle = 6.2831853f * i / steps;
			ring.push_back({ c.x + cosf(angle) * half, c.y + sinf(angle) * half });
		}
		out.push_back(ring);
	};
	if (points.size() < 2)
	{
		if (points.size() == 1 && roundCaps)
			disc(points[0]);
		return;
	}
	size_t count = points.size();
	size_t segments = closed && count > 2 ? count : count - 1;
	// Every piece is emitted clockwise, so filling them with the winding rule gives their union.
	auto add = [&](std::vector<FPoint> piece) {
		float area = 0;
		for (size_t i = 0; i < piece.size(); ++i)
		{
			const FPoint &a = piece[i], &b = piece[(i + 1) % piece.size()];
			area += a.x * b.y - b.x * a.y;
		}
		if (area < 0)
			std::reverse(piece.begin(), piece.end());
		out.push_back(std::move(piece));
	};
	auto normal = [&](size_t i) {
		const FPoint &a = points[i % count], &b = points[(i + 1) % count];
		float dx = b.x - a.x, dy = b.y - a.y, length = sqrtf(dx * dx + dy * dy);
		return FPoint{ -dy / length * half, dx / length * half };
	};
	for (size_t i = 0; i < segments; ++i)
	{
		const FPoint &a = points[i], &b = points[(i + 1) % count];
		FPoint n = normal(i);
		add({ { a.x + n.x, a.y + n.y }, { b.x + n.x, b.y + n.y }, { b.x - n.x, b.y - n.y }, { a.x - n.x, a.y - n.y } });
	}
	bool ring = closed && count > 2;
	for (size_t i = ring ? 0 : 1; i < (ring ? count : count - 1); ++i)
	{
		const FPoint &p = points[i];
		if (roundJoins)
		{
			disc(p);
			continue;
		}
		FPoint m = normal((i + count - 1) % count), n = normal(i);
		float cross = m.x * n.y - m.y * n.x;
		if (fabsf(cross) < 1e-5f)
			continue;
		float side = cross > 0 ? -1.0f : 1.0f;
		FPoint a = { p.x + m.x * side, p.y + m.y * side }, b = { p.x + n.x * side, p.y + n.y * side };
		float dot = (m.x * n.x + m.y * n.y) / (half * half);
		if (dot > -0.98f)
		{
			float k = side / (1.0f + dot);
			add({ p, a, { p.x + (m.x + n.x) * k, p.y + (m.y + n.y) * k }, b });
		}
		else
		{
			add({ p, a, b });
		}
	}
	if (!ring && roundCaps)
	{
		disc(points.front());
		disc(points.back());
	}
}
