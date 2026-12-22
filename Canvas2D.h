#pragma once
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include "Font.h"
#include "TextRenderer.h"

class Shader;

// An offscreen color buffer that a part of the UI is drawn into and cached in,
// then copied to the window each frame.
class RenderTarget
{
public:
	bool Create(int width, int height);
	void Destroy();
	// Binds the target for drawing and sets the viewport to cover it.
	void Bind() const;
	// Copies the target into the window's framebuffer, stretched to the given rectangle (in window pixels, origin bottom-left).
	void BlitTo(int x0, int y0, int x1, int y1) const;

	int Width() const { return width; }
	int Height() const { return height; }

private:
	unsigned int fbo = 0;
	unsigned int texture = 0;
	int width = 0;
	int height = 0;
};

// The drawing tools shared by every part of the UI: bordered rectangles, text, and the fonts.
// Coordinates are pixels with the origin at the bottom-left, transformed by a `canvas` matrix,
// so a caller can turn and move a whole area (see BoardRenderer's slot canvases).
// Every method must be called on the thread that owns the GL context.
class Canvas2D
{
public:
	static constexpr int NAME_FONT_COUNT = 3;

	// False if a shader didn't load; problem says why. Shutdown() still has to be called.
	bool Init();
	void Shutdown();
	std::string problem;

	// Sets the drawing area to width x height pixels. Call after binding a RenderTarget.
	void SetArea(float width, float height);

	// A box at (x, y, w, h) with a border drawn inside its edges. A borderWidth of 0 draws no border.
	// cornerRadius rounds the corners (antialiased). Translucent colors are blended over what's already there.
	void DrawRect(const glm::mat4& canvas, float x, float y, float w, float h, const glm::vec4& fill,
		float borderWidth = 2.0f, const glm::vec4& borderColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f),
		float cornerRadius = 0.0f);

	// A circle centered on (cx, cy).
	void DrawCircle(const glm::mat4& canvas, float cx, float cy, float diameter, const glm::vec4& fill,
		float borderWidth = 0.0f, const glm::vec4& borderColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));

	// A straight line from a to b with round ends (so lines sharing an end join cleanly), antialiased.
	void DrawLine(const glm::mat4& canvas, glm::vec2 a, glm::vec2 b, float width, const glm::vec4& color);
	// Lines through each point in turn; `closed` joins the last point back to the first.
	void DrawPolyline(const glm::mat4& canvas, const std::vector<glm::vec2>& points, float width,
		const glm::vec4& color, bool closed = false);
	// Part of an ellipse centered on `center`, from startDeg to endDeg (counterclockwise if endDeg > startDeg;
	// 0 degrees points along +x). Use the same radius twice for a circular arc.
	void DrawArc(const glm::mat4& canvas, glm::vec2 center, glm::vec2 radius, float startDeg, float endDeg,
		float width, const glm::vec4& color);

	// The largest name font in which every word of text fits within maxWidth
	// (so wrapping can always make it fit), or the smallest one if none does.
	const Font& FitNameFont(const std::string& text, float maxWidth) const;

	TextRenderer text;
	Font nameFonts[NAME_FONT_COUNT];	// 11, 10 and 9 px: names, prices, labels; the smaller ones are fallbacks
	Font largeFont;						// 16 px: corner labels, player names and money
	Font titleFont;						// 64 px, bold: the game's name on the board

private:
	Shader* shader = nullptr;
	Shader* lineShader = nullptr;	// same quad, line.fs
	unsigned int vao = 0;
	unsigned int vbo = 0;
};
