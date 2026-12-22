#pragma once
#include <deque>
#include <string>
#include <glm/glm.hpp>
#include "Input.h"

class Canvas2D;
class Client;
class Playback;

// Chat: a black bar along the bottom of the window, centered across the board and the panel, where the
// player types, and the latest lines just above it. While it's open it takes every key, so typing
// can't roll the dice or end the turn. '/' opens it, Enter sends and closes it, Escape cancels.
// Closed, new lines still show above where the bar would be for a few seconds, then fade.
// Window thread only. Draws in the 1600x900 layout space.
class ChatBox
{
public:
	bool IsOpen() const { return open; }
	void Open(double now);
	void Close();				// hides the bar and keeps what was typed
	void Cancel();				// hides the bar and throws away what was typed

	// One keyboard event, while open. Uses every event (nothing gets past an open chat box).
	void HandleKey(const Input::KeyEvent& ev, Client& client);
	// Takes the lines that have arrived from the server, and adds each to the game log too. Call once a frame.
	void Receive(Client& client, Playback& playback);
	void Draw(Canvas2D& draw, double now) const;

	// The bar, while open: the mouse over it doesn't reach what's underneath.
	bool Contains(glm::vec2 p) const;

private:
	struct Line
	{
		std::string name;
		glm::vec4 color;		// the sender's player color, for their name
		std::string text;
		double time;			// when it arrived
	};

	bool open = false;
	std::string draft;
	double openedAt = 0.0;		// the caret blinks from here
	std::deque<Line> lines;		// newest last
};
