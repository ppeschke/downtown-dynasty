#pragma once
#include <algorithm>
#include <initializer_list>
#include <vector>
#include <glm/glm.hpp>
#include "Canvas2D.h"

// A pen for line drawings (the board's square pictures, button icons). A drawing is written in its
// own design units (y up, origin at its bottom-left) and the pen maps it into the box it's given:
// scaled to fit, keeping its proportions, and centered.
struct Pen
{
	struct Style
	{
		float maxScale = 0.9f;		// a design unit is at most this many pixels
		float lineUnits = 2.8f;		// line width in design units
		float minLinePx = 2.0f;		// never thinner than this, so small drawings don't turn to hairlines
	};

	Canvas2D& draw;
	const glm::mat4& canvas;
	glm::vec2 origin;	// where design (0, 0) lands
	float scale;		// pixels per design unit
	glm::vec4 color;
	float width;		// line width in pixels

	Pen(Canvas2D& d, const glm::mat4& c, float x, float y, float w, float h, glm::vec2 design, const glm::vec4& col,
		const Style& style = Style())
		: draw(d), canvas(c), color(col)
	{
		scale = std::min({ w / design.x, h / design.y, style.maxScale });
		origin = glm::vec2(x + (w - design.x * scale) / 2, y + (h - design.y * scale) / 2);
		width = std::max(style.minLinePx, style.lineUnits * scale);
	}

	glm::vec2 P(float x, float y) const { return origin + glm::vec2(x, y) * scale; }

	void Line(float x0, float y0, float x1, float y1) const
	{
		draw.DrawLine(canvas, P(x0, y0), P(x1, y1), width, color);
	}

	void Poly(std::initializer_list<glm::vec2> pts, bool closed = false) const
	{
		std::vector<glm::vec2> mapped;
		for (glm::vec2 p : pts)
			mapped.push_back(P(p.x, p.y));
		draw.DrawPolyline(canvas, mapped, width, color, closed);
	}

	void Arc(float cx, float cy, float rx, float ry, float startDeg, float endDeg) const
	{
		draw.DrawArc(canvas, P(cx, cy), glm::vec2(rx, ry) * scale, startDeg, endDeg, width, color);
	}

	// An outlined circle (radius to the middle of the line).
	void Ring(float cx, float cy, float r) const
	{
		glm::vec2 c = P(cx, cy);
		draw.DrawCircle(canvas, c.x, c.y, 2 * r * scale + width, glm::vec4(0.0f), width, color);
	}

	void Dot(float cx, float cy, float r) const
	{
		glm::vec2 c = P(cx, cy);
		draw.DrawCircle(canvas, c.x, c.y, 2 * r * scale, color);
	}

	// An outlined box with rounded corners, from (x0, y0) to (x1, y1) along the middle of the line.
	void RoundBox(float x0, float y0, float x1, float y1, float radius) const
	{
		glm::vec2 a = P(x0, y0) - width / 2;
		glm::vec2 b = P(x1, y1) + width / 2;
		draw.DrawRect(canvas, a.x, a.y, b.x - a.x, b.y - a.y, glm::vec4(0.0f), width, color, radius * scale + width / 2);
	}
};
