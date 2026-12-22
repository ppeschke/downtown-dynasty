#pragma once
#include <cstdint>
#include <vector>
#include "Canvas2D.h"

class Client;
class Player;
class Playback;

// The panel beside the board: one row per seat (name, color, money, held cards and a strip of every
// ownable square showing which ones the player owns), then the turn actions and the game log.
// Drawn into its own framebuffer whenever the client marks it dirty, and copied to the window every frame.
// Every method must be called on the thread that owns the GL context.
class PlayerPanel
{
public:
	static constexpr int WIDTH = 700;
	static constexpr int HEIGHT = 900;

	// `canvas` must outlive this panel.
	bool Init(Canvas2D& canvas);
	void Shutdown();

	// Redraws the panel if the client marked it dirty. Leaves the default framebuffer bound,
	// but changes the viewport, so set it again before drawing to the window.
	void Update(Client& client, const Playback& playback);
	// Copies the panel into the window's framebuffer at the given rectangle (window pixels, origin bottom-left).
	void Present(int x0, int y0, int x1, int y1);

	// Where things are in the panel (panel pixels, origin bottom-left), for the overlay to draw and hit-test against.
	struct Box { float x, y, w, h; };
	static Box ActionButton(int index);	// the turn action buttons, left to right
	static Box ActionStatusArea();		// under the buttons: who we're waiting for, notices, the winner
	static Box SoundButton();			// mutes, or changes the volume with the wheel; left of the chat button
	static Box ChatButton();			// opens chat; on the game log's title row, at the right
	// The board square whose box in an ownership strip is at `point`, or -1. Uses the strip as last drawn.
	int PropertyAt(glm::vec2 point) const;
	// For building a trade: a seat's whole row, its money, its held cards (in the order the player's card
	// list has them) and a square's box in its strip (as last drawn; zero size if the square has none).
	static Box RowBox(int seat);
	static Box MoneyBox(int seat);
	static Box CardBox(int seat, int index);
	Box StripBox(int seat, uint8_t slot) const;
	// The seat whose row is at `point`, or -1.
	int RowAt(glm::vec2 point) const;

private:
	void DrawRow(Client& client, const Playback& playback, const std::vector<uint8_t>& ownable, uint8_t seat, float top);
	void DrawFooter(Client& client, const Playback& playback);

	Canvas2D* draw = nullptr;
	RenderTarget target;
	bool drawnOnce = false;

	// The ownership strips as last drawn, for PropertyAt.
	std::vector<uint8_t> stripSlots;	// the square behind each box, left to right
	uint8_t stripRows = 0;				// one bit per seat whose row has a strip
	float stripBox = 0.0f;				// box size
};
