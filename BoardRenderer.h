#pragma once
#include <cstdint>
#include "Canvas2D.h"

class Client;

// Draws the board into its own framebuffer, redrawing only the slots the client
// has marked dirty, then copies the result to the window every frame.
// Every method must be called on the thread that owns the GL context.
class BoardRenderer
{
public:
	static constexpr int SIZE = 900;	// the board area is SIZE x SIZE pixels

	// `canvas` must outlive this renderer.
	bool Init(Canvas2D& canvas);
	void Shutdown();

	// Redraws dirty slots into the board framebuffer. Leaves the default framebuffer bound,
	// but changes the viewport, so set it again before drawing to the window.
	void Update(Client& client);
	// Copies the board into the window's framebuffer at the given rectangle (window pixels, origin bottom-left).
	void Present(int x0, int y0, int x1, int y1);

	// The middle of a square, in board-area pixels (origin bottom-left).
	static glm::vec2 SlotCenter(uint8_t slot);
	// The square at a point in board-area pixels, or -1 if the point isn't on one (the middle of the board, say).
	static int SlotAt(glm::vec2 point);
	// A square's rectangle (x, y, width, height) in board-area pixels.
	static glm::vec4 SlotBounds(uint8_t slot);
	// The way from a square toward the middle of the board: (0,-1) for the top row, (-1,0) the right column,
	// (0,1) the bottom row, (1,0) the left column.
	static glm::vec2 SlotInward(uint8_t slot);

private:
	void DrawSlot(Client& client, uint8_t slot);

	Canvas2D* draw = nullptr;
	RenderTarget target;
	bool backgroundDrawn = false;
};
