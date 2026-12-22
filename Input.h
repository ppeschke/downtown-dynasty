#pragma once
#include <vector>
#include <glm/glm.hpp>

// The keyboard and mouse, as the window thread sees them this frame. GLFW's callbacks fill it in
// during glfwPollEvents; the frame reads it; EndFrame clears the one-frame state.
// Positions are in the fixed 1600x900 layout space (origin bottom-left), the same space
// the board, the panel and the overlay are laid out in.
struct Input
{
	// One keyboard event, in the order it happened. A keystroke that types something arrives as a
	// KEY (the physical key, the same with or without Shift) followed by a CHAR (what it typed, after
	// Shift, Caps Lock and the keyboard layout). Commands read KEYs; text fields read CHARs.
	struct KeyEvent
	{
		enum Kind { KEY, CHAR };
		Kind kind;
		int key;				// KEY: GLFW_KEY_*
		bool repeat;			// KEY: the key is being held down, not freshly pressed
		unsigned int codepoint;	// CHAR: the Unicode character typed
		bool ctrl = false;		// KEY: Ctrl was held when it was pressed
	};

	glm::vec2 mouse = glm::vec2(-1.0f);	// where the pointer is; only meaningful while `inside`
	bool inside = false;				// the pointer is over the window
	bool down = false;					// the left button is held
	bool pressed = false;				// the left button went down this frame
	bool released = false;				// the left button came up this frame
	bool rightDown = false;				// the same, for the right button
	bool rightPressed = false;
	bool rightReleased = false;
	float scroll = 0.0f;				// how far the wheel turned this frame, in notches (up is positive)
	bool shift = false;					// a Shift key is held (read each frame)
	std::vector<KeyEvent> keys;			// this frame's keyboard events, oldest first

	void EndFrame()
	{
		pressed = false;
		released = false;
		rightPressed = false;
		rightReleased = false;
		scroll = 0.0f;
		keys.clear();
	}
};
