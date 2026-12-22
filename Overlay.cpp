#include "Overlay.h"
#define GLFW_INCLUDE_NONE
#include "GLFW/glfw3.h"
#include "BoardRenderer.h"
#include "Canvas2D.h"
#include "Input.h"
#include "LineArt.h"
#include "PlayerPanel.h"
#include "Property.h"
#include "SlotArt.h"
#include "Client.h"
#include "Palette.h"
#include "Player.h"
#include "Playback.h"
#include "Sound.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>

namespace
{
	constexpr float BOARD_SIZE	= static_cast<float>(BoardRenderer::SIZE);
	constexpr float BOARD_MID	= BOARD_SIZE / 2;

	constexpr float TOKEN		= 14.0f;		// a token's diameter
	constexpr float TOKEN_GAP	= 2.0f;			// 4 tokens and 3 gaps fit across a 69-pixel square
	constexpr int TOKENS_PER_ROW = 4;
	constexpr float HOP_HEIGHT	= 8.0f;			// how high a token lifts while stepping
	constexpr double SLIDE_TIME	= 0.25;			// a token gliding to a new spot on its square (same as one step)

	constexpr float DIE			= 44.0f;
	constexpr float DIE_GAP		= 12.0f;

	constexpr float CARD_W		= 380.0f;
	constexpr float CARD_H		= 220.0f;
	constexpr float CARD_BAND	= 36.0f;
	constexpr float CARD_PAD	= 20.0f;
	constexpr float BUTTON_W	= 120.0f;
	constexpr float BUTTON_H	= 32.0f;

	const glm::mat4 IDENTITY(1.0f);
	const glm::vec4 INK			(0.10f, 0.10f, 0.12f, 1.0f);
	const glm::vec4 PAPER		(0.98f, 0.97f, 0.93f, 1.0f);
	const glm::vec4 DIM			(0.0f, 0.0f, 0.0f, 0.35f);
	const glm::vec4 GAIN		(0.10f, 0.55f, 0.25f, 1.0f);
	const glm::vec4 LOSS		(0.80f, 0.12f, 0.12f, 1.0f);
	const glm::vec4 BUTTON		(0.16f, 0.60f, 0.38f, 1.0f);
	const glm::vec4 WHITE		(1.0f, 1.0f, 1.0f, 1.0f);

	constexpr float PANEL_X		= BOARD_SIZE;	// the panel's left edge in layout space
	constexpr float LAYOUT_W	= 1600.0f;
	constexpr float LAYOUT_H	= 900.0f;

	// Turn action buttons, on the panel's dark footer.
	const glm::vec4 ACTION_FILL			(0.15f, 0.19f, 0.27f, 1.0f);
	const glm::vec4 ACTION_HOT			(0.21f, 0.27f, 0.38f, 1.0f);
	const glm::vec4 ACTION_HELD			(0.11f, 0.14f, 0.20f, 1.0f);
	const glm::vec4 ACTION_DISABLED		(0.11f, 0.13f, 0.18f, 1.0f);
	const glm::vec4 ACTION_EDGE			(0.36f, 0.43f, 0.56f, 1.0f);
	const glm::vec4 ACTION_EDGE_DISABLED(0.18f, 0.21f, 0.27f, 1.0f);
	const glm::vec4 ACTION_INK			(0.92f, 0.94f, 0.96f, 1.0f);
	const glm::vec4 ACTION_INK_DISABLED	(0.34f, 0.38f, 0.45f, 1.0f);
	const glm::vec4 ACTION_BADGE		(0.24f, 0.30f, 0.42f, 1.0f);
	const glm::vec4 ACTION_ON_EDGE		(0.30f, 0.85f, 0.55f, 1.0f);	// a mode button that's switched on

	// Build mode, on the board.
	constexpr float BUILD_BADGE			= 20.0f;
	constexpr float BUILD_BADGE_INWARD	= 69.0f + 14.0f;	// from a square's middle to just inside the board, clear of the houses
	const glm::vec4 BUILD_SHADE			(0.0f, 0.0f, 0.0f, 0.30f);
	const glm::vec4 BUILD_GO			(0.12f, 0.62f, 0.32f, 1.0f);
	const glm::vec4 SELL_GO				(0.82f, 0.20f, 0.18f, 1.0f);

	// "1st", "2nd"... for the house a click would build.
	std::string Ordinal(int n)
	{
		static const char* suffix[] = { "th", "st", "nd", "rd" };
		return std::to_string(n) + ((n >= 1 && n <= 3) ? suffix[n] : suffix[0]);
	}

	// The property card shown on hover.
	constexpr float PROPERTY_CARD_W		= 210.0f;
	const glm::vec4 CARD_RULE			(0.10f, 0.10f, 0.12f, 0.25f);
	const glm::vec4 CARD_MUTED			(0.45f, 0.45f, 0.48f, 1.0f);

	// Where a tooltip of `size` goes: its top-left corner just right of and below the pointer,
	// flipped to the other side of the pointer if it would run off the right or bottom of the window.
	glm::vec2 PlaceTooltip(glm::vec2 mouse, glm::vec2 size)
	{
		const glm::vec2 offset(14.0f, 20.0f);
		float x = mouse.x + offset.x;
		if (x + size.x > LAYOUT_W)
			x = mouse.x - offset.x - size.x;
		float top = mouse.y - offset.y;
		if (top - size.y < 0.0f)
			top = mouse.y + offset.y + size.y;
		x = std::clamp(x, 0.0f, std::max(0.0f, LAYOUT_W - size.x));
		top = std::clamp(top, std::min(size.y, LAYOUT_H), LAYOUT_H);
		return glm::vec2(x, top - size.y);	// bottom-left corner, which is what DrawRect takes
	}

	bool OnBoard(const Player* p)
	{
		return nullptr != p && !p->bankrupt;
	}

	// Where a seat's token sits within a square, relative to its middle. A lone token is centered;
	// several are lined up in rows of up to four, each row centered, the rows centered together.
	// `extraSeat` counts a token that isn't on the square yet (one stepping in or out of it).
	glm::vec2 TokenOffset(Client& client, uint8_t slot, int seat, int extraSeat = -1)
	{
		int index = 0;
		int count = 0;
		for (int s = 0; s < MAX_PLAYERS; ++s)
		{
			const Player* p = client.players[s];
			bool here = (s == extraSeat) || (OnBoard(p) && p->slot == slot);
			if (!here)
				continue;
			if (s == seat)
				index = count;
			++count;
		}
		if (count <= 1)
			return glm::vec2(0.0f);

		int rows = (count + TOKENS_PER_ROW - 1) / TOKENS_PER_ROW;
		int row = index / TOKENS_PER_ROW;
		int inRow = std::min(TOKENS_PER_ROW, count - row * TOKENS_PER_ROW);
		int col = index % TOKENS_PER_ROW;
		const float step = TOKEN + TOKEN_GAP;
		return glm::vec2((col - (inRow - 1) / 2.0f) * step, ((rows - 1) / 2.0f - row) * step);
	}

	float EaseInOut(float t)
	{
		return t * t * (3.0f - 2.0f * t);
	}

	void DrawDice(Canvas2D& draw, const Playback& playback)
	{
		if (playback.diceOwner < 0)
			return;

		// The faces tumble for a moment, the same way every time, then settle on the roll.
		double age = playback.now - playback.diceStart;
		int faces[2] = { playback.die1, playback.die2 };
		if (age < Playback::DICE_TUMBLE_TIME)
		{
			int tick = static_cast<int>(age * 14.0);
			faces[0] = (tick + 2) % 6 + 1;
			faces[1] = (tick * 5 + 4) % 6 + 1;
		}

		const Font& font = draw.largeFont;
		// In the top-right corner of the inner board, clear of the game's name in the middle.
		const float right = 739.0f;
		const float left = right - 2 * DIE - DIE_GAP;
		const float bottom = 722.0f - DIE;
		for (int i = 0; i < 2; ++i)
		{
			float x = left + i * (DIE + DIE_GAP);
			draw.DrawRect(IDENTITY, x, bottom, DIE, DIE, WHITE, 2.0f, INK);
			draw.text.DrawString(IDENTITY, font, std::to_string(faces[i]), x + DIE / 2,
				bottom + (DIE - font.Ascender()) / 2, INK, TextRenderer::CENTER);
		}
		// Centered over the dice, unless a long name would run into the squares.
		const std::string label = playback.Name(playback.diceOwner) + "'s roll";
		const float labelX = std::min((left + right) / 2, right - draw.nameFonts[0].MeasureText(label) / 2.0f);
		draw.text.DrawString(IDENTITY, draw.nameFonts[0], label, labelX, bottom + DIE + 10.0f, INK, TextRenderer::CENTER);
	}

	// The color picker: a card over the middle of the board with a row of swatches.
	constexpr float PICKER_W		= 460.0f;
	constexpr float PICKER_H		= 190.0f;
	constexpr float SWATCH			= 40.0f;
	constexpr float SWATCH_GAP		= 12.0f;
	constexpr float SWATCH_Y		= BOARD_MID - PICKER_H / 2 + 72.0f;	// the swatches' bottom edge
	const glm::vec4 TAKEN_GRAY		(0.62f, 0.63f, 0.66f, 1.0f);

	// Swatch i of the picker (x, y, w, h), in layout space.
	glm::vec4 ColorSwatchBox(int i)
	{
		const float row = COLORS_PER_SET * SWATCH + (COLORS_PER_SET - 1) * SWATCH_GAP;
		return glm::vec4(BOARD_MID - row / 2 + i * (SWATCH + SWATCH_GAP), SWATCH_Y, SWATCH, SWATCH);
	}

	// The picker's card and its words. The swatches are buttons, drawn with the others.
	void DrawColorPicker(Canvas2D& draw, const Playback& playback)
	{
		const Font& large = draw.largeFont;
		const Font& small = draw.nameFonts[0];
		const float x = BOARD_MID - PICKER_W / 2;
		const float y = BOARD_MID - PICKER_H / 2;

		draw.DrawRect(IDENTITY, 0.0f, 0.0f, BOARD_SIZE, BOARD_SIZE, DIM, 0.0f);
		draw.DrawRect(IDENTITY, x, y, PICKER_W, PICKER_H, PAPER, 2.0f, INK, 6.0f);
		draw.text.DrawString(IDENTITY, large, "Choose your color", BOARD_MID, y + PICKER_H - 22.0f - large.Ascender(),
			INK, TextRenderer::CENTER);

		// Under the swatches: why the last pick didn't work, that we're waiting to hear, or how to pick.
		const float lineY = y + 20.0f;
		if (!playback.notice.empty())
			draw.text.DrawString(IDENTITY, small, playback.notice, BOARD_MID, lineY, LOSS, TextRenderer::CENTER);
		else if (playback.ColorPending())
			draw.text.DrawString(IDENTITY, small, "Checking with the server...", BOARD_MID, lineY, CARD_MUTED, TextRenderer::CENTER);
		else
			draw.text.DrawString(IDENTITY, small, "Click a color or press its number. Grayed-out colors are taken.",
				BOARD_MID, lineY, CARD_MUTED, TextRenderer::CENTER);
	}

	// The name entry: a card over the middle of the board with a text field and an OK button.
	constexpr float NAME_CARD_W		= 420.0f;
	constexpr float NAME_CARD_H		= 200.0f;
	constexpr float NAME_FIELD_W	= 280.0f;
	constexpr float NAME_FIELD_H	= 34.0f;
	constexpr float NAME_FIELD_Y	= BOARD_MID - NAME_CARD_H / 2 + 104.0f;	// the field's bottom edge
	constexpr float NAME_SWATCH		= 26.0f;
	constexpr double CARET_BLINK	= 0.5;
	const glm::vec4 FIELD_EDGE		(0.10f, 0.10f, 0.12f, 1.0f);

	// The name entry's OK button (x, y, w, h), in layout space.
	glm::vec4 NameOkBox()
	{
		return glm::vec4(BOARD_MID - BUTTON_W / 2, BOARD_MID - NAME_CARD_H / 2 + 46.0f, BUTTON_W, BUTTON_H);
	}

	// The name entry's card, our color beside the field, what's typed with a blinking caret, and a line
	// under it. The OK button is one of the overlay's buttons, drawn with the others.
	void DrawNameEntry(Canvas2D& draw, const Playback& playback, const std::string& draft, uint8_t myColor)
	{
		const Font& large = draw.largeFont;
		const Font& small = draw.nameFonts[0];
		const float x = BOARD_MID - NAME_CARD_W / 2;
		const float y = BOARD_MID - NAME_CARD_H / 2;

		draw.DrawRect(IDENTITY, 0.0f, 0.0f, BOARD_SIZE, BOARD_SIZE, DIM, 0.0f);
		draw.DrawRect(IDENTITY, x, y, NAME_CARD_W, NAME_CARD_H, PAPER, 2.0f, INK, 6.0f);
		draw.text.DrawString(IDENTITY, large, "What's your name?", BOARD_MID, y + NAME_CARD_H - 22.0f - large.Ascender(),
			INK, TextRenderer::CENTER);

		// Our color, then the field, the pair centered.
		const float gap = 10.0f;
		const float rowLeft = BOARD_MID - (NAME_SWATCH + gap + NAME_FIELD_W) / 2;
		draw.DrawCircle(IDENTITY, rowLeft + NAME_SWATCH / 2, NAME_FIELD_Y + NAME_FIELD_H / 2, NAME_SWATCH,
			PlayerColor(myColor), 1.5f, INK);
		const float fieldX = rowLeft + NAME_SWATCH + gap;
		draw.DrawRect(IDENTITY, fieldX, NAME_FIELD_Y, NAME_FIELD_W, NAME_FIELD_H, WHITE, 1.5f, FIELD_EDGE, 4.0f);

		const float pad = 10.0f;
		const float baseline = NAME_FIELD_Y + (NAME_FIELD_H - large.Ascender()) / 2;
		float caretX = fieldX + pad;
		if (draft.empty())
		{
			draw.text.DrawString(IDENTITY, large, "Type your name", caretX + 6.0f, baseline, CARD_MUTED);
		}
		else
		{
			draw.text.DrawString(IDENTITY, large, draft, caretX, baseline, INK);
			caretX += static_cast<float>(large.MeasureText(draft)) + 1.0f;
		}
		if (!playback.NamePending() && std::fmod(playback.now, 2 * CARET_BLINK) < CARET_BLINK)
			draw.DrawRect(IDENTITY, caretX, baseline - large.Descender(), 2.0f,
				static_cast<float>(large.Ascender() + large.Descender()), INK, 0.0f);

		// Under the button: why the last name didn't work, that we're waiting to hear, or what's allowed.
		const float lineY = y + 18.0f;
		if (!playback.notice.empty())
			draw.text.DrawString(IDENTITY, small, playback.notice, BOARD_MID, lineY, LOSS, TextRenderer::CENTER);
		else if (playback.NamePending())
			draw.text.DrawString(IDENTITY, small, "Checking with the server...", BOARD_MID, lineY, CARD_MUTED, TextRenderer::CENTER);
		else
			draw.text.DrawString(IDENTITY, small, "Up to " + std::to_string(MAX_PLAYER_NAME_LENGTH) + " letters and numbers. Press Enter when you're done.",
				BOARD_MID, lineY, CARD_MUTED, TextRenderer::CENTER);
	}

	// The server's address: asked for in a box like the name entry's when we don't have one, then
	// "Connecting to..." in the same place until the server seats us.
	constexpr size_t MAX_ADDRESS_LENGTH = 15;	// 255.255.255.255

	bool NeedsAddress(const Client& client)
	{
		return client.myIndex < 0 && 0 == client.ServerAddress();
	}

	// A refusal or a busy seat has its own card (DrawJoinRefused).
	bool Connecting(const Client& client, const Playback& playback)
	{
		return client.myIndex < 0 && 0 != client.ServerAddress() && playback.joinRefusal.empty() && playback.seatBusy.empty();
	}

	glm::vec4 ChangeAddressBox()
	{
		const float w = 150.0f;
		return glm::vec4(BOARD_MID - w / 2, BOARD_MID - NAME_CARD_H / 2 + 24.0f, w, BUTTON_H);
	}

	void DrawAddressEntry(Canvas2D& draw, const Playback& playback, const std::string& draft, const std::string& problem)
	{
		const Font& large = draw.largeFont;
		const Font& small = draw.nameFonts[0];
		const float x = BOARD_MID - NAME_CARD_W / 2;
		const float y = BOARD_MID - NAME_CARD_H / 2;

		draw.DrawRect(IDENTITY, 0.0f, 0.0f, BOARD_SIZE, BOARD_SIZE, DIM, 0.0f);
		draw.DrawRect(IDENTITY, x, y, NAME_CARD_W, NAME_CARD_H, PAPER, 2.0f, INK, 6.0f);
		draw.text.DrawString(IDENTITY, large, "What's the server's IP address?", BOARD_MID,
			y + NAME_CARD_H - 22.0f - large.Ascender(), INK, TextRenderer::CENTER);

		const float fieldX = BOARD_MID - NAME_FIELD_W / 2;
		draw.DrawRect(IDENTITY, fieldX, NAME_FIELD_Y, NAME_FIELD_W, NAME_FIELD_H, WHITE, 1.5f, FIELD_EDGE, 4.0f);
		const float baseline = NAME_FIELD_Y + (NAME_FIELD_H - large.Ascender()) / 2;
		float caretX = fieldX + 10.0f;
		if (draft.empty())
		{
			draw.text.DrawString(IDENTITY, large, "Like 192.168.1.20", caretX + 6.0f, baseline, CARD_MUTED);
		}
		else
		{
			draw.text.DrawString(IDENTITY, large, draft, caretX, baseline, INK);
			caretX += static_cast<float>(large.MeasureText(draft)) + 1.0f;
		}
		if (std::fmod(playback.now, 2 * CARET_BLINK) < CARET_BLINK)
			draw.DrawRect(IDENTITY, caretX, baseline - large.Descender(), 2.0f,
				static_cast<float>(large.Ascender() + large.Descender()), INK, 0.0f);

		draw.text.DrawString(IDENTITY, small, problem.empty() ? "Ask whoever is hosting the game. Press Enter to connect." : problem,
			BOARD_MID, y + 18.0f, problem.empty() ? CARD_MUTED : LOSS, TextRenderer::CENTER);
	}

	void DrawConnecting(Canvas2D& draw, Client& client, const Playback& playback)
	{
		const Font& large = draw.largeFont;
		const Font& small = draw.nameFonts[0];
		const std::string dots(1 + static_cast<size_t>(std::fmod(playback.now * 2.0, 3.0)), '.');
		if (Connecting(client, playback))
		{
			const float y = BOARD_MID - NAME_CARD_H / 2;
			draw.DrawRect(IDENTITY, 0.0f, 0.0f, BOARD_SIZE, BOARD_SIZE, DIM, 0.0f);
			draw.DrawRect(IDENTITY, BOARD_MID - NAME_CARD_W / 2, y, NAME_CARD_W, NAME_CARD_H, PAPER, 2.0f, INK, 6.0f);
			// Placed by its width with no dots, so it doesn't shift as they come and go.
			const std::string text = "Connecting to " + IPtoString(client.ServerAddress());
			draw.text.DrawString(IDENTITY, large, text + dots, BOARD_MID - large.MeasureText(text) / 2.0f,
				y + NAME_CARD_H - 50.0f - large.Ascender(), INK);
			if (client.NoAnswer())
				draw.text.DrawString(IDENTITY, small, "No answer yet. Check the address, and that the server is running.",
					BOARD_MID, y + 88.0f, LOSS, TextRenderer::CENTER);
		}
		else if (client.myIndex >= 0 && !client.Connected() && !playback.gameOver && playback.joinRefusal.empty()
			&& playback.seatBusy.empty())
		{
			// We lost the server mid-game: a strip below the middle, so the game can still be seen.
			const std::string text = "Lost the server. Reconnecting to " + IPtoString(client.ServerAddress());
			const float w = 400.0f, h = 40.0f, y = 155.0f;
			draw.DrawRect(IDENTITY, BOARD_MID - w / 2, y, w, h, PAPER, 2.0f, LOSS, 6.0f);
			draw.text.DrawString(IDENTITY, large, text + dots, BOARD_MID - large.MeasureText(text) / 2.0f,
				y + (h - large.Ascender()) / 2, INK);
		}
	}

	// The OK button on our own drawn card, in layout space.
	glm::vec4 CardOkBox()
	{
		return glm::vec4(BOARD_MID - BUTTON_W / 2, BOARD_MID - CARD_H / 2 + CARD_PAD, BUTTON_W, BUTTON_H);
	}

	// The buy-or-pass choice: the property card in the middle of the board, its bottom edge at
	// BUY_CARD_BOTTOM, with Buy and Auction (or Pass) under it. The board's edge stays clear, so
	// build mode can still be used to raise the money.
	constexpr float BUY_CARD_BOTTOM		= 420.0f;
	constexpr float BUY_BUTTON_W		= 140.0f;
	constexpr float BUY_BUTTON_H		= 40.0f;
	constexpr float BUY_BUTTON_GAP		= 14.0f;
	const glm::vec4 PASS_BUTTON			(0.38f, 0.42f, 0.50f, 1.0f);

	glm::vec4 BuyButtonBox(int index)		// 0 Buy, 1 Auction / Pass
	{
		const float left = BOARD_MID - BUY_BUTTON_W - BUY_BUTTON_GAP / 2;
		return glm::vec4(left + index * (BUY_BUTTON_W + BUY_BUTTON_GAP), BUY_CARD_BOTTOM - 12.0f - BUY_BUTTON_H,
			BUY_BUTTON_W, BUY_BUTTON_H);
	}

	// Tradeskys: the Back button under the "click one of your properties" strip, centered.
	glm::vec4 SwapBackBox()
	{
		return glm::vec4(BOARD_MID - BUY_BUTTON_W / 2, BuyButtonBox(0).y, BUY_BUTTON_W, BUY_BUTTON_H);
	}

	// Two dice, side by side, the second a little raised.
	void DrawDiceIcon(Pen& pen)
	{
		pen.RoundBox(2, 2, 26, 26, 4);
		pen.Dot(8, 20, 2.2f);
		pen.Dot(14, 14, 2.2f);
		pen.Dot(20, 8, 2.2f);
		pen.RoundBox(32, 10, 56, 34, 4);
		pen.Dot(38, 28, 2.2f);
		pen.Dot(50, 28, 2.2f);
		pen.Dot(44, 22, 2.2f);
		pen.Dot(38, 16, 2.2f);
		pen.Dot(50, 16, 2.2f);
	}

	// "Next": a play triangle running into a bar.
	void DrawEndTurnIcon(Pen& pen)
	{
		pen.Poly({ {8, 4}, {8, 32}, {32, 18} }, true);
		pen.Line(42, 4, 42, 32);
	}

	// A house: a roof over a box, with a door.
	void DrawBuildIcon(Pen& pen)
	{
		pen.Poly({ {6, 19}, {25, 34}, {44, 19} });
		pen.Poly({ {11, 23}, {11, 2}, {39, 2}, {39, 23} });
		pen.Poly({ {21, 2}, {21, 13}, {29, 13}, {29, 2} });
	}

	// Two arrows passing each other: one going right over one going left.
	void DrawTradeIcon(Pen& pen)
	{
		pen.Line(6, 26, 42, 26);
		pen.Poly({ {34, 33}, {43, 26}, {34, 19} });
		pen.Line(44, 10, 8, 10);
		pen.Poly({ {16, 17}, {7, 10}, {16, 3} });
	}

	// A speech bubble: a rounded box with a tail at its lower left, and three dots of talk.
	void DrawSpeechBubbleIcon(Pen& pen)
	{
		pen.RoundBox(2, 8, 28, 22, 4);
		pen.Poly({ {7, 8}, {5, 2}, {13, 8} });
		pen.Dot(9, 15, 1.6f);
		pen.Dot(15, 15, 1.6f);
		pen.Dot(21, 15, 1.6f);
	}

	// A speaker, with up to two waves for the volume, or an x when it's muted (0 waves).
	void DrawSpeakerIcon(Pen& pen, int waves)
	{
		pen.Poly({ {2, 8}, {7, 8}, {14, 2}, {14, 22}, {7, 16}, {2, 16} }, true);
		if (0 == waves)
		{
			pen.Line(19, 8, 27, 16);
			pen.Line(19, 16, 27, 8);
		}
		if (waves >= 1)
			pen.Arc(14, 12, 6, 6, -45, 45);
		if (waves >= 2)
			pen.Arc(14, 12, 12, 12, -45, 45);
	}

	// The property card shown when the mouse is over a property: its color (or picture) and name,
	// the rents, the price, mortgage and house cost, and who owns it.
	// Everything comes from what the server sent with the board and players. `notes` go at the bottom, under
	// a rule, each wrapped to the card (build mode's "Click: build..." lines). Called with game.lock held.
	struct CardNote
	{
		std::string text;
		glm::vec4 color;
	};
	// `place` gets the card's size and gives back its bottom-left corner.
	void DrawPropertyCard(Canvas2D& draw, const Property& p, const std::function<glm::vec2(glm::vec2)>& place,
		const std::vector<CardNote>& notes = {})
	{
		const Font& large = draw.largeFont;
		const Font& small = draw.nameFonts[0];
		const float w = PROPERTY_CARD_W;
		const float pad = 10.0f;
		const float row = 15.0f;
		const float rule = 9.0f;				// the space a dividing line takes
		const float inner = w - 2 * pad;

		// The rows, worked out first so the card's height is known before drawing.
		struct Row { std::string label, value; };
		auto money = [](int v) { return "$" + std::to_string(v); };
		std::vector<Row> rents;
		if (pJAIL == p.type)
		{
			rents.push_back({ "Rent", "none" });
			rents.push_back({ "Each fine to get out", money(JAIL_FINE) });
		}
		else if (pRAILROAD == p.type)
		{
			for (size_t i = 0; i < p.rents.size() && p.rents[i] > 0; ++i)
				rents.push_back({ 0 == i ? "Rent" : "If " + std::to_string(i + 1) + " are owned", money(p.rents[i]) });
		}
		else if (pUTILITY == p.type)
		{
			for (size_t i = 0; i < p.rents.size() && p.rents[i] > 0; ++i)
				rents.push_back({ 0 == i ? "If one is owned" : "If " + std::to_string(i + 1) + " are owned",
					std::to_string(p.rents[i]) + " x dice" });
		}
		else
		{
			static const char* labels[] = { "Rent", "With 1 house", "With 2 houses", "With 3 houses", "With 4 houses", "With a hotel" };
			for (size_t i = 0; i < p.rents.size() && i < 6; ++i)
				rents.push_back({ labels[i], money(p.rents[i]) });
		}
		std::vector<Row> costs = { { "Price", money(p.value) }, { "Mortgage value", money(p.mortgage) } };
		if (p.houseCost > 0)
			costs.push_back({ "Houses cost", money(p.houseCost) + " each" });

		// Header: a band in the street's color with the name, or the property's picture over its name.
		glm::vec4 band;
		const bool hasBand = PropertyBandColor(p.color, band);
		const bool hasIcon = !hasBand && piNONE != p.icon;
		const float nameLines = static_cast<float>(std::max<size_t>(1, large.WrapText(p.name, static_cast<int>(inner)).size()));
		const float iconH = hasIcon ? 34.0f : 0.0f;
		const float headerH = 2 * 8.0f + nameLines * large.LineHeight() + (hasIcon ? iconH + 4.0f : 0.0f);

		std::vector<std::pair<std::string, glm::vec4>> noteLines;
		for (const CardNote& n : notes)
		{
			for (const std::string& line : small.WrapText(n.text, static_cast<int>(inner)))
				noteLines.push_back({ line, n.color });
		}

		const float h = headerH + pad
			+ rents.size() * row + rule
			+ costs.size() * row + rule
			+ row + (p.mortgaged ? row : 0.0f)
			+ (noteLines.empty() ? 0.0f : rule + noteLines.size() * row) + pad;

		glm::vec2 corner = place(glm::vec2(w, h));
		const float left = corner.x, top = corner.y + h;

		draw.DrawRect(IDENTITY, left, corner.y, w, h, PAPER, 1.5f, INK, 5.0f);
		if (hasBand)
		{
			draw.DrawRect(IDENTITY, left, top - headerH, w, headerH, band, 1.5f, INK, 5.0f);
			// Light colors (yellow, light blue) take dark text.
			float lum = 0.299f * band.r + 0.587f * band.g + 0.114f * band.b;
			draw.text.DrawStringBlock(IDENTITY, large, p.name, left + w / 2, top - 8.0f, inner, lum > 0.6f ? INK : WHITE);
		}
		else
		{
			if (hasIcon)
				DrawPropertyIcon(draw, IDENTITY, p.icon, left + pad, top - 8.0f - iconH, inner, iconH);
			draw.text.DrawStringBlock(IDENTITY, large, p.name, left + w / 2, top - 8.0f - iconH - (hasIcon ? 4.0f : 0.0f), inner, INK);
			draw.DrawRect(IDENTITY, left + pad, top - headerH, inner, 1.0f, INK, 0.0f);
		}

		// Rows: label on the left, amount on the right.
		float y = top - headerH - pad - small.Ascender();
		auto drawRows = [&](const std::vector<Row>& rows)
		{
			for (const Row& r : rows)
			{
				draw.text.DrawString(IDENTITY, small, r.label, left + pad, y, INK);
				draw.text.DrawString(IDENTITY, small, r.value, left + w - pad, y, INK, TextRenderer::RIGHT);
				y -= row;
			}
		};
		auto drawRule = [&]()
		{
			draw.DrawRect(IDENTITY, left + pad, y + row - 3.0f, inner, 1.0f, CARD_RULE, 0.0f);
			y -= rule;
		};
		drawRows(rents);
		drawRule();
		drawRows(costs);
		drawRule();

		// Who owns it.
		if (nullptr != p.owner)
		{
			draw.DrawRect(IDENTITY, left + pad, y - 1.0f, 9.0f, 9.0f, PlayerColor(p.owner->color), 0.0f);
			draw.text.DrawString(IDENTITY, small, "Owned by " + p.owner->name, left + pad + 14.0f, y, INK);
		}
		else
		{
			draw.text.DrawString(IDENTITY, small, "Unowned", left + pad, y, CARD_MUTED);
		}
		if (p.mortgaged)
		{
			y -= row;
			draw.text.DrawString(IDENTITY, small, "MORTGAGED", left + pad, y, LOSS);
		}

		if (!noteLines.empty())
		{
			y -= row;		// the next line's baseline, as after drawRows
			drawRule();
			for (const auto& line : noteLines)
			{
				draw.text.DrawString(IDENTITY, small, line.first, left + pad, y, line.second);
				y -= row;
			}
		}
	}

	void DrawCard(Canvas2D& draw, const Playback& playback)
	{
		const Playback::ShownCard& card = playback.card;
		if (!card.visible)
			return;

		const Font& large = draw.largeFont;
		const Font& small = draw.nameFonts[0];
		const float x = BOARD_MID - CARD_W / 2;
		const float y = BOARD_MID - CARD_H / 2;

		draw.DrawRect(IDENTITY, 0.0f, 0.0f, BOARD_SIZE, BOARD_SIZE, DIM, 0.0f);
		draw.DrawRect(IDENTITY, x, y, CARD_W, CARD_H, PAPER, 2.0f, INK);
		draw.DrawRect(IDENTITY, x, y + CARD_H - CARD_BAND, CARD_W, CARD_BAND, CardColor(card.deck), 2.0f, INK);

		const char* title = (sCHANCE == card.deck) ? "CHANCE" : (sCOMMUNITY_CHEST == card.deck ? "COMMUNITY CHEST" : "CARD");
		draw.text.DrawString(IDENTITY, large, title, BOARD_MID, y + CARD_H - CARD_BAND + (CARD_BAND - large.Ascender()) / 2,
			WHITE, TextRenderer::CENTER);
		draw.text.DrawStringBlock(IDENTITY, large, card.text, BOARD_MID, y + CARD_H - CARD_BAND - CARD_PAD,
			CARD_W - 2 * CARD_PAD, INK);

		// Our own card's OK button is one of the overlay's buttons (CardOkBox), drawn with the others.
		if (!card.mine)
		{
			draw.text.DrawString(IDENTITY, small, playback.Name(card.player) + " drew this card", BOARD_MID, y + CARD_PAD,
				INK, TextRenderer::CENTER);
		}
	}

	// The server won't seat us: say why, over a dimmed board. A refusal stays until the window is closed;
	// a busy seat goes away by itself once a retry gets us in.
	void DrawJoinRefused(Canvas2D& draw, const Playback& playback)
	{
		bool refused = !playback.joinRefusal.empty();
		if (!refused && playback.seatBusy.empty())
			return;
		const Font& large = draw.largeFont;
		const Font& small = draw.nameFonts[0];
		const float x = BOARD_MID - CARD_W / 2;
		const float y = BOARD_MID - CARD_H / 2;
		draw.DrawRect(IDENTITY, 0.0f, 0.0f, BOARD_SIZE, BOARD_SIZE, DIM, 0.0f);
		draw.DrawRect(IDENTITY, x, y, CARD_W, CARD_H, PAPER, 2.0f, INK);
		draw.DrawRect(IDENTITY, x, y + CARD_H - CARD_BAND, CARD_W, CARD_BAND, refused ? LOSS : INK, 2.0f, INK);
		draw.text.DrawString(IDENTITY, large, refused ? "CAN'T JOIN" : "SEAT IN USE", BOARD_MID,
			y + CARD_H - CARD_BAND + (CARD_BAND - large.Ascender()) / 2, WHITE, TextRenderer::CENTER);
		draw.text.DrawStringBlock(IDENTITY, large, refused ? playback.joinRefusal : playback.seatBusy, BOARD_MID,
			y + CARD_H - CARD_BAND - CARD_PAD, CARD_W - 2 * CARD_PAD, INK);
		draw.text.DrawString(IDENTITY, small, refused ? "Press Esc or close the window to quit."
			: "Trying again every few seconds. Esc quits.", BOARD_MID, y + CARD_PAD, CARD_MUTED, TextRenderer::CENTER);
	}

	// Someone landed on an unowned property and the server is waiting for them to buy it or pass.
	// Everyone sees the card; the buttons under it (BuyButtonBox) are ours only, drawn with the others.
	// Called with game.lock held.
	void DrawBuyChoice(Canvas2D& draw, Client& client, const Playback& playback)
	{
		if (!playback.BuyChoiceShowing())
			return;
		const Property* prop = client.game.board.slots[playback.decisionSlot].property;
		if (nullptr == prop)
			return;

		DrawPropertyCard(draw, *prop, [](glm::vec2 size) { return glm::vec2(BOARD_MID - size.x / 2, BUY_CARD_BOTTOM); });

		const Font& small = draw.nameFonts[0];
		const float lineY = BuyButtonBox(0).y - 20.0f;
		if (playback.decisionPlayer != client.myIndex)
		{
			std::string who = playback.Name(playback.decisionPlayer);
			draw.text.DrawString(IDENTITY, small, who + " is deciding whether to buy it.", BOARD_MID,
				BUY_CARD_BOTTOM - 26.0f, INK, TextRenderer::CENTER);
			return;
		}
		const Player* me = client.players[client.myIndex];
		int32_t short_ = static_cast<int32_t>(prop->value) - me->inventory.money;
		if (short_ > 0)
		{
			draw.text.DrawString(IDENTITY, small, "You need $" + std::to_string(short_) + " more. Sell houses in build mode (B) to raise it.",
				BOARD_MID, lineY, LOSS, TextRenderer::CENTER);
		}
		else if (!playback.decisionAuction)
		{
			draw.text.DrawString(IDENTITY, small, "If you pass, it stays unowned.", BOARD_MID, lineY, CARD_MUTED, TextRenderer::CENTER);
		}
	}

	// Tradeskys: someone landed on someone else's property and chooses to pay the rent or swap one of theirs
	// for it. The card is the property landed on; the buttons (Pay, Swap) are ours only. While we pick what to
	// give, the card makes way for the board, and a strip in the middle says what to do. Called with game.lock held.
	void DrawRentChoice(Canvas2D& draw, Client& client, const Playback& playback)
	{
		if (!playback.RentChoiceShowing())
			return;
		const Property* prop = client.game.board.slots[playback.decisionSlot].property;
		if (nullptr == prop)
			return;
		const Font& small = draw.nameFonts[0];
		const std::string owner = (nullptr != prop->owner) ? prop->owner->name : std::string("its owner");
		const std::string rent = "$" + std::to_string(playback.decisionAmount);

		if (playback.SwapPicking())
		{
			const float w = 2 * BUY_BUTTON_W + 3 * BUY_BUTTON_GAP + 120.0f;
			const glm::vec4 back = SwapBackBox();
			const std::string title = "Click one of your properties to give " + owner + " for " + prop->name + ".";
			const Font& large = draw.largeFont;
			const float titleH = static_cast<float>(large.WrapText(title, static_cast<int>(w - 30.0f)).size()) * large.LineHeight();
			const float hintY = back.y + back.w + 14.0f;
			const float bottom = back.y - 12.0f, top = hintY + small.LineHeight() + 10.0f + titleH + 14.0f;
			draw.DrawRect(IDENTITY, BOARD_MID - w / 2, bottom, w, top - bottom, PAPER, 1.5f, INK, 5.0f);
			draw.text.DrawStringBlock(IDENTITY, large, title, BOARD_MID, top - 14.0f, w - 30.0f, INK);
			draw.text.DrawString(IDENTITY, small, "Only properties outside a monopoly can be swapped.", BOARD_MID,
				hintY, CARD_MUTED, TextRenderer::CENTER);
			return;
		}

		DrawPropertyCard(draw, *prop, [](glm::vec2 size) { return glm::vec2(BOARD_MID - size.x / 2, BUY_CARD_BOTTOM); });
		if (playback.decisionPlayer != client.myIndex)
		{
			draw.text.DrawString(IDENTITY, small, playback.Name(playback.decisionPlayer) + " is deciding whether to pay "
				+ rent + " rent or swap for it.", BOARD_MID, BUY_CARD_BOTTOM - 26.0f, INK, TextRenderer::CENTER);
			return;
		}
		const Player* me = client.players[client.myIndex];
		const float lineY = BuyButtonBox(0).y - 20.0f;
		if (me->inventory.money < static_cast<int32_t>(playback.decisionAmount))
			draw.text.DrawString(IDENTITY, small, "You can't cover the rent. Swap, or sell houses in build mode (B) first.",
				BOARD_MID, lineY, LOSS, TextRenderer::CENTER);
		else
			draw.text.DrawString(IDENTITY, small, "Pay " + owner + " the rent, or swap one of your properties for it.",
				BOARD_MID, lineY, CARD_MUTED, TextRenderer::CENTER);
	}
	// Build mode can do kind on slot now: Board::BuildProblem has no objection, and it isn't a build while
	// we're in debt (the server refuses those).
	bool CanDo(Client& client, const Playback& playback, uint8_t slot, BuildKind kind)
	{
		if (BuildKind::BUILD == kind && playback.DebtShowing())
			return false;
		return client.game.board.BuildProblem(playback.Me(), slot, kind).empty();
	}

	// Our debt: a card in the middle of the board says what we owe and how to raise it (build mode is on, so
	// the board shows what we can sell or mortgage), with a button to give up instead.
	glm::vec4 DebtButtonBox()
	{
		const float w = BUY_BUTTON_W * 1.6f;
		return glm::vec4(BOARD_MID - w / 2, BuyButtonBox(0).y, w, BUY_BUTTON_H);
	}

	void DrawDebtCard(Canvas2D& draw, Client& client, const Playback& playback)
	{
		if (!playback.DebtShowing() || playback.decisionPlayer != client.myIndex)
			return;
		const Font& large = draw.largeFont;
		const Font& small = draw.nameFonts[0];
		const float w = 2 * BUY_BUTTON_W + 3 * BUY_BUTTON_GAP + 120.0f;
		const glm::vec4 button = DebtButtonBox();
		const std::string title = "You owe $" + std::to_string(playback.decisionAmount) + ".";
		const std::string hint = client.game.board.mortgages
			? "Right-click a - to sell a building, or Shift-click a property to mortgage it."
			: "Right-click a - to sell a building.";
		const float hintY = button.y + button.w + 14.0f;
		const float bottom = button.y - 12.0f, top = hintY + small.LineHeight() + 10.0f + large.LineHeight() + 14.0f;
		draw.DrawRect(IDENTITY, BOARD_MID - w / 2, bottom, w, top - bottom, PAPER, 1.5f, INK, 5.0f);
		draw.text.DrawStringBlock(IDENTITY, large, title, BOARD_MID, top - 14.0f, w - 30.0f, LOSS);
		draw.text.DrawString(IDENTITY, small, hint, BOARD_MID, hintY, CARD_MUTED, TextRenderer::CENTER);
	}

	// In jail with a Get Out of Jail Free card, on our roll: a card in the middle of the board offers it (U);
	// rolling (R) keeps it and tries for doubles instead.
	glm::vec4 JailCardButtonBox()
	{
		const float w = BUY_BUTTON_W * 1.6f;
		return glm::vec4(BOARD_MID - w / 2, BuyButtonBox(0).y, w, BUY_BUTTON_H);
	}

	void DrawJailCardChoice(Canvas2D& draw, const Playback& playback)
	{
		if (!playback.JailCardChoice())
			return;
		const Font& large = draw.largeFont;
		const Font& small = draw.nameFonts[0];
		const float w = 2 * BUY_BUTTON_W + 3 * BUY_BUTTON_GAP + 120.0f;
		const glm::vec4 button = JailCardButtonBox();
		const std::string title = "You're in jail.";
		const std::string hint = "Use your Get Out of Jail Free card, or roll (R) for doubles and keep it.";
		const float hintY = button.y + button.w + 14.0f;
		const float bottom = button.y - 12.0f, top = hintY + small.LineHeight() + 10.0f + large.LineHeight() + 14.0f;
		draw.DrawRect(IDENTITY, BOARD_MID - w / 2, bottom, w, top - bottom, PAPER, 1.5f, INK, 5.0f);
		draw.text.DrawStringBlock(IDENTITY, large, title, BOARD_MID, top - 14.0f, w - 30.0f, INK);
		draw.text.DrawString(IDENTITY, small, hint, BOARD_MID, hintY, CARD_MUTED, TextRenderer::CENTER);
	}
}

// After the game: a heatmap of where people landed over the board, and in the middle, everyone's cash over time.
namespace
{
	// The graph's card is dark, like the panel: the player colors are chosen to be read on that.
	const glm::vec4 STATS_FILL		(0.09f, 0.11f, 0.16f, 1.0f);
	const glm::vec4 STATS_GRID		(0.20f, 0.23f, 0.30f, 1.0f);
	const glm::vec4 STATS_INK		(0.92f, 0.94f, 0.96f, 1.0f);
	const glm::vec4 STATS_MUTED		(0.60f, 0.65f, 0.73f, 1.0f);
	constexpr float STATS_X			= 150.0f;		// the card, inside the ring of squares
	constexpr float STATS_Y			= 153.0f;
	constexpr float STATS_SIZE		= 597.0f;
	constexpr float STATS_MID		= STATS_X + STATS_SIZE / 2;
	constexpr float PLOT_LEFT		= STATS_X + 62.0f;
	constexpr float PLOT_RIGHT		= STATS_X + STATS_SIZE - 28.0f;
	constexpr float PLOT_BOTTOM		= STATS_Y + 116.0f;

	glm::vec4 StatsButtonBox()
	{
		return glm::vec4(STATS_MID - 80.0f, STATS_Y + 12.0f, 160.0f, BUTTON_H);
	}

	std::string Commas(int64_t n)
	{
		std::string digits = std::to_string(n < 0 ? -n : n);
		for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3)
			digits.insert(at, ",");
		return (n < 0 ? "-" : "") + digits;
	}

	std::string Dollars(int64_t n)
	{
		return (n < 0 ? "-$" : "$") + Commas(n < 0 ? -n : n);
	}

	// From pale yellow (never) through orange to deep red (the most landed-on square).
	glm::vec4 HeatColor(float t)
	{
		const glm::vec3 low(1.00f, 0.96f, 0.72f), mid(0.98f, 0.56f, 0.22f), high(0.72f, 0.06f, 0.09f);
		return glm::vec4(t < 0.5f ? glm::mix(low, mid, t * 2.0f) : glm::mix(mid, high, t * 2.0f - 1.0f), 1.0f);
	}

	constexpr float HEAT_OPACITY = 0.6f;
	const glm::vec4 HEAT_UNDER		(0.83f, 0.90f, 0.81f, 1.0f);	// the board's own fill, under the tint and its key

	uint32_t MostLandings(const Playback& playback)
	{
		return *std::max_element(std::begin(playback.stats.landings), std::end(playback.stats.landings));
	}

	void DrawHeatmap(Canvas2D& draw, const Playback& playback)
	{
		const Font& large = draw.largeFont;
		const float most = static_cast<float>(std::max(1u, MostLandings(playback)));
		for (uint8_t slot = 0; slot < 40; ++slot)
		{
			const uint32_t n = playback.stats.landings[slot];
			const glm::vec4 box = BoardRenderer::SlotBounds(slot);
			glm::vec4 color = HeatColor(n / most);
			color.a = HEAT_OPACITY;	// the square's name still shows through
			draw.DrawRect(IDENTITY, box.x + 2.0f, box.y + 2.0f, box.z - 4.0f, box.w - 4.0f, color, 0.0f);

			const std::string count = Commas(n);
			const glm::vec2 c = BoardRenderer::SlotCenter(slot);
			const float w = static_cast<float>(large.MeasureText(count)) + 14.0f, h = 24.0f;
			draw.DrawRect(IDENTITY, c.x - w / 2, c.y - h / 2, w, h, PAPER, 1.0f, INK, 6.0f);
			draw.text.DrawString(IDENTITY, large, count, c.x, c.y - large.Ascender() / 2.0f, INK, TextRenderer::CENTER);
		}
	}

	// A round number (1, 2 or 5 times a power of ten) that divides `range` into about `count` steps.
	int64_t NiceStep(int64_t range, int count)
	{
		int64_t power = 1;
		while (true)
		{
			for (int64_t m : { 1, 2, 5 })
			{
				if (m * power * count >= range)
					return m * power;
			}
			power *= 10;
		}
	}

	// `mouseFree`: the mouse isn't over a button or a square, so it can read the graph. Called with game.lock held.
	void DrawMoneyGraph(Canvas2D& draw, Client& client, const Playback& playback, const Input& input, bool mouseFree)
	{
		const Playback::StatsView& stats = playback.stats;
		const Font& large = draw.largeFont;
		const Font& small = draw.nameFonts[0];
		const int seats = static_cast<int>(stats.cash.size());
		auto colorOf = [&](int seat)
		{
			return PlayerColor(nullptr != client.players[seat] ? client.players[seat]->color : NO_PLAYER_COLOR);
		};

		draw.DrawRect(IDENTITY, STATS_X, STATS_Y, STATS_SIZE, STATS_SIZE, STATS_FILL, 2.0f, INK, 8.0f);
		float y = STATS_Y + STATS_SIZE - 18.0f - large.Ascender();
		draw.text.DrawString(IDENTITY, large, playback.winner >= 0 ? playback.Name(playback.winner) + " wins!" : "The game is over.",
			STATS_MID, y, STATS_INK, TextRenderer::CENTER);
		y -= 20.0f;
		draw.text.DrawString(IDENTITY, small, "Cash on hand over " + Commas(stats.turns) + (1 == stats.turns ? " turn" : " turns"),
			STATS_MID, y, STATS_MUTED, TextRenderer::CENTER);
		y -= 24.0f;

		// The legend: each player's color and name, in centered rows.
		const float keyW = 14.0f, keyGap = 5.0f, entryGap = 18.0f;
		auto entryWidth = [&](int seat) { return keyW + keyGap + static_cast<float>(small.MeasureText(playback.Name(seat))); };
		for (int first = 0; first < seats;)
		{
			float width = entryWidth(first);
			int end = first + 1;
			while (end < seats && width + entryGap + entryWidth(end) <= STATS_SIZE - 40.0f)
				width += entryGap + entryWidth(end++);
			float x = STATS_MID - width / 2;
			for (int seat = first; seat < end; ++seat)
			{
				draw.DrawRect(IDENTITY, x, y + small.Ascender() / 2.0f - 2.0f, keyW, 4.0f, colorOf(seat), 0.0f);
				draw.text.DrawString(IDENTITY, small, playback.Name(seat), x + keyW + keyGap, y, STATS_INK);
				x += entryWidth(seat) + entryGap;
			}
			first = end;
			y -= 17.0f;
		}
		const float plotTop = y - 12.0f;

		// The scales: dollars from 0 to just over the most anyone had, and turns.
		int64_t richest = 1;
		for (const std::vector<int32_t>& cash : stats.cash)
			richest = std::max<int64_t>(richest, *std::max_element(cash.begin(), cash.end()));
		const int64_t step = NiceStep(richest, 5);
		const int64_t ceiling = (richest + step - 1) / step * step;
		const uint32_t turns = std::max(1u, stats.turns);
		auto atTurn = [&](uint32_t turn) { return PLOT_LEFT + (PLOT_RIGHT - PLOT_LEFT) * turn / turns; };
		auto atCash = [&](int64_t cash)
		{
			return PLOT_BOTTOM + (plotTop - PLOT_BOTTOM) * static_cast<float>(std::max<int64_t>(0, cash)) / ceiling;
		};
		for (int64_t dollars = 0; dollars <= ceiling; dollars += step)
		{
			const float lineY = std::floor(atCash(dollars));
			draw.DrawRect(IDENTITY, PLOT_LEFT, lineY, PLOT_RIGHT - PLOT_LEFT, 1.0f, 0 == dollars ? STATS_MUTED : STATS_GRID, 0.0f);
			draw.text.DrawString(IDENTITY, small, Dollars(dollars), PLOT_LEFT - 8.0f, lineY - small.Ascender() / 2.0f,
				STATS_MUTED, TextRenderer::RIGHT);
		}
		const uint32_t turnStep = static_cast<uint32_t>(NiceStep(turns, 6));
		for (uint32_t turn = 0; turn <= turns; turn += turnStep)
			draw.text.DrawString(IDENTITY, small, 0 == turn ? "Turn 0" : Commas(turn), atTurn(turn), PLOT_BOTTOM - 17.0f,
				STATS_MUTED, TextRenderer::CENTER);

		// The heatmap's key.
		const float barW = 160.0f, barY = STATS_Y + 60.0f;
		draw.text.DrawString(IDENTITY, small, "Squares: landed on 0 times", STATS_MID - barW / 2 - 8.0f, barY, STATS_MUTED, TextRenderer::RIGHT);
		for (int i = 0; i < 32; ++i)
			draw.DrawRect(IDENTITY, STATS_MID - barW / 2 + i * barW / 32, barY - 1.0f, barW / 32, 10.0f,
				glm::mix(HEAT_UNDER, HeatColor(i / 31.0f), HEAT_OPACITY), 0.0f);
		draw.text.DrawString(IDENTITY, small, Commas(MostLandings(playback)) + " times", STATS_MID + barW / 2 + 8.0f, barY, STATS_MUTED);

		// The lines, each up to the turn they went out. The winner's is on top.
		std::vector<glm::vec2> ends(seats, glm::vec2(0.0f));
		auto drawSeat = [&](int seat)
		{
			const std::vector<int32_t>& cash = stats.cash[seat];
			std::vector<glm::vec2> points;
			for (uint32_t i = 0; i < stats.samples && NO_MONEY != cash[i]; ++i)
				points.push_back(glm::vec2(atTurn(StatsTurn(i, stats.samples, stats.turns)), atCash(cash[i])));
			if (points.empty())
				return;
			if (points.size() > 1)
				draw.DrawPolyline(IDENTITY, points, 2.0f, colorOf(seat));
			ends[seat] = points.back();
		};
		for (int seat = 0; seat < seats; ++seat)
		{
			if (seat != playback.winner)
				drawSeat(seat);
		}
		if (playback.winner >= 0 && playback.winner < seats)
			drawSeat(playback.winner);

		// A dot where each line ends. Names there would clutter the graph: they're in the legend and the hover list.
		for (int seat = 0; seat < seats; ++seat)
		{
			if (ends[seat] != glm::vec2(0.0f))
				draw.DrawCircle(IDENTITY, ends[seat].x, ends[seat].y, 9.0f, colorOf(seat), 1.5f, STATS_FILL);
		}

		// Under the mouse: the turn nearest it, and what everyone had then, the richest first.
		const glm::vec2 m = input.mouse;
		if (!mouseFree || !input.inside || m.x < PLOT_LEFT - 6.0f || m.x > PLOT_RIGHT + 6.0f || m.y < PLOT_BOTTOM || m.y > plotTop)
			return;
		const float along = std::clamp((m.x - PLOT_LEFT) / (PLOT_RIGHT - PLOT_LEFT), 0.0f, 1.0f);
		const uint32_t i = static_cast<uint32_t>(std::lround(along * (stats.samples - 1)));
		const uint32_t turn = StatsTurn(i, stats.samples, stats.turns);
		draw.DrawRect(IDENTITY, std::floor(atTurn(turn)), PLOT_BOTTOM, 1.0f, plotTop - PLOT_BOTTOM, STATS_MUTED, 0.0f);
		std::vector<int> order;
		for (int seat = 0; seat < seats; ++seat)
			order.push_back(seat);
		std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return stats.cash[a][i] > stats.cash[b][i]; });

		const float row = 16.0f, pad = 9.0f;
		const std::string title = "Turn " + Commas(turn);
		float w = static_cast<float>(small.MeasureText(title));
		auto valueOf = [&](int seat) { return NO_MONEY == stats.cash[seat][i] ? std::string("out") : Dollars(stats.cash[seat][i]); };
		for (int seat : order)
			w = std::max(w, entryWidth(seat) + 20.0f + small.MeasureText(valueOf(seat)));
		w += 2 * pad;
		const float h = 2 * pad + (seats + 1) * row;
		const glm::vec2 corner = PlaceTooltip(m, glm::vec2(w, h));
		for (int seat : order)
		{
			if (NO_MONEY != stats.cash[seat][i])
				draw.DrawCircle(IDENTITY, atTurn(turn), atCash(stats.cash[seat][i]), 9.0f, colorOf(seat), 1.5f, STATS_FILL);
		}
		draw.DrawRect(IDENTITY, corner.x, corner.y, w, h, STATS_FILL, 1.0f, STATS_MUTED, 5.0f);
		float lineY = corner.y + h - pad - small.Ascender();
		draw.text.DrawString(IDENTITY, small, title, corner.x + pad, lineY, STATS_MUTED);
		for (int seat : order)
		{
			lineY -= row;
			const glm::vec4 ink = (NO_MONEY == stats.cash[seat][i]) ? STATS_MUTED : STATS_INK;
			draw.DrawRect(IDENTITY, corner.x + pad, lineY + small.Ascender() / 2.0f - 2.0f, keyW, 4.0f, colorOf(seat), 0.0f);
			draw.text.DrawString(IDENTITY, small, playback.Name(seat), corner.x + pad + keyW + keyGap, lineY, ink);
			draw.text.DrawString(IDENTITY, small, valueOf(seat), corner.x + w - pad, lineY, ink, TextRenderer::RIGHT);
		}
	}

	// A small tooltip: a title and a line under it.
	void DrawTextTip(Canvas2D& draw, glm::vec2 mouse, const std::string& title, const std::string& line)
	{
		const Font& large = draw.largeFont;
		const Font& small = draw.nameFonts[0];
		const float pad = 8.0f;
		const float w = static_cast<float>(std::max(large.MeasureText(title), small.MeasureText(line))) + 2 * pad;
		const float h = large.LineHeight() + small.LineHeight() + 4.0f + 2 * pad;
		const glm::vec2 corner = PlaceTooltip(mouse, glm::vec2(w, h));
		draw.DrawRect(IDENTITY, corner.x, corner.y, w, h, PAPER, 1.0f, INK, 4.0f);
		draw.text.DrawString(IDENTITY, large, title, corner.x + pad, corner.y + h - pad - large.Ascender(), INK);
		draw.text.DrawString(IDENTITY, small, line, corner.x + pad, corner.y + pad + 2.0f, INK);
	}
}

bool Overlay::StatsShowing(const Playback& playback) const
{
	return playback.gameOver && playback.stats.ready && !statsHidden;
}

namespace
{
	// The auction: the property card in the middle of the board (as for buying), and under it a panel with
	// the high bid, the timer, and for bidders a field and a Bid button.
	constexpr float AUCTION_PANEL_W		= 420.0f;
	constexpr float AUCTION_PANEL_H		= 150.0f;
	constexpr float AUCTION_PANEL_Y		= BUY_CARD_BOTTOM - 10.0f - AUCTION_PANEL_H;	// its bottom edge
	constexpr float AUCTION_BAR_W		= 300.0f;
	constexpr float AUCTION_BAR_H		= 8.0f;
	constexpr float BID_FIELD_W			= 160.0f;
	constexpr float BID_FIELD_H			= 36.0f;
	constexpr float BID_ROW_GAP			= 12.0f;
	constexpr size_t MAX_BID_DIGITS		= 6;
	const glm::vec4 BAR_TRACK			(0.82f, 0.82f, 0.80f, 1.0f);
	const glm::vec4 BAR_FILL			(0.16f, 0.55f, 0.30f, 1.0f);

	// The bid field and the Bid button beside it, the pair centered: (x, y, w, h) in layout space.
	glm::vec4 BidRowBox(int index)		// 0 the field, 1 the button
	{
		const float rowW = BID_FIELD_W + BID_ROW_GAP + BUY_BUTTON_W;
		const float left = BOARD_MID - rowW / 2;
		const float y = AUCTION_PANEL_Y + 34.0f;
		if (0 == index)
			return glm::vec4(left, y + (BUY_BUTTON_H - BID_FIELD_H) / 2, BID_FIELD_W, BID_FIELD_H);
		return glm::vec4(left + BID_FIELD_W + BID_ROW_GAP, y, BUY_BUTTON_W, BUY_BUTTON_H);
	}

	// What a click on Bid or Enter would send: the typed amount, or with nothing typed, the next step up.
	int32_t BidFromDraft(const std::string& draft, const Playback& playback)
	{
		return draft.empty() ? playback.NextBid() : std::atoi(draft.c_str());
	}

	// Called with game.lock held.
	void DrawAuction(Canvas2D& draw, Client& client, const Playback& playback, const std::string& draft)
	{
		if (!playback.AuctionShowing())
			return;
		const Property* prop = client.game.board.slots[playback.auction.slot].property;
		if (nullptr == prop)
			return;
		const Font& large = draw.largeFont;
		const Font& small = draw.nameFonts[0];

		DrawPropertyCard(draw, *prop, [](glm::vec2 size) { return glm::vec2(BOARD_MID - size.x / 2, BUY_CARD_BOTTOM); });

		const float x = BOARD_MID - AUCTION_PANEL_W / 2;
		const float top = AUCTION_PANEL_Y + AUCTION_PANEL_H;
		draw.DrawRect(IDENTITY, x, AUCTION_PANEL_Y, AUCTION_PANEL_W, AUCTION_PANEL_H, PAPER, 2.0f, INK, 6.0f);

		// The high bid.
		std::string high = playback.auction.highBidder < 0
			? "AUCTION: no bids yet"
			: "High bid: $" + std::to_string(playback.auction.highBid) + " by " + playback.Name(playback.auction.highBidder);
		draw.text.DrawString(IDENTITY, large, high, BOARD_MID, top - 14.0f - large.Ascender(), INK, TextRenderer::CENTER);

		// The timer: a bar that empties, and the seconds left after it.
		const double left = playback.AuctionSecondsLeft();
		const float barX = BOARD_MID - AUCTION_BAR_W / 2 - 16.0f;
		const float barY = top - 62.0f;
		draw.DrawRect(IDENTITY, barX, barY, AUCTION_BAR_W, AUCTION_BAR_H, BAR_TRACK, 0.0f);
		draw.DrawRect(IDENTITY, barX, barY, AUCTION_BAR_W * playback.AuctionFractionLeft(), AUCTION_BAR_H,
			left < 3.0 ? LOSS : BAR_FILL, 0.0f);
		draw.text.DrawString(IDENTITY, small, std::to_string(static_cast<int>(std::ceil(left))) + " s",
			barX + AUCTION_BAR_W + 10.0f, barY - 3.0f, INK);

		// The field (the Bid button beside it is one of the overlay's buttons, drawn with the others),
		// and a line under them: a refusal, or what Enter would do.
		const Player* me = client.myIndex >= 0 ? client.players[client.myIndex] : nullptr;
		const bool bidder = nullptr != me && me->active && !me->bankrupt;
		const float lineY = AUCTION_PANEL_Y + 12.0f;
		if (!bidder)
		{
			draw.text.DrawString(IDENTITY, small, "Everyone still in the game can bid.", BOARD_MID, lineY + 30.0f,
				CARD_MUTED, TextRenderer::CENTER);
			return;
		}
		glm::vec4 field = BidRowBox(0);
		draw.DrawRect(IDENTITY, field.x, field.y, field.z, field.w, WHITE, 1.5f, FIELD_EDGE, 4.0f);
		const float pad = 10.0f;
		const float baseline = field.y + (field.w - large.Ascender()) / 2;
		draw.text.DrawString(IDENTITY, large, "$", field.x + pad, baseline, CARD_MUTED);
		float caretX = field.x + pad + static_cast<float>(large.MeasureText("$")) + 4.0f;
		if (draft.empty())
		{
			draw.text.DrawString(IDENTITY, large, std::to_string(playback.NextBid()), caretX + 2.0f, baseline, CARD_MUTED);
		}
		else
		{
			draw.text.DrawString(IDENTITY, large, draft, caretX, baseline, INK);
			caretX += static_cast<float>(large.MeasureText(draft)) + 1.0f;
		}
		if (playback.CanBid() && std::fmod(playback.now, 2 * CARET_BLINK) < CARET_BLINK)
			draw.DrawRect(IDENTITY, caretX, baseline - large.Descender(), 2.0f,
				static_cast<float>(large.Ascender() + large.Descender()), INK, 0.0f);

		std::string line;
		glm::vec4 ink = CARD_MUTED;
		if (!playback.notice.empty())
		{
			line = playback.notice;
			ink = LOSS;
		}
		else if (playback.auction.highBidder == client.myIndex)
			line = "You have the high bid.";
		else if (!playback.CanBid())
			line = "Sending your bid...";
		else
			line = "Type an amount, or press Enter to bid $" + std::to_string(playback.NextBid()) + ". You have $"
				+ std::to_string(me->inventory.money) + ".";
		draw.text.DrawString(IDENTITY, small, line, BOARD_MID, lineY, ink, TextRenderer::CENTER);
	}
}

namespace
{
	// Trade cards: the active deal (for those in it), or the deal we're putting together, over the
	// middle of the board. The lines of the deal, then small notes, then a row of buttons.
	constexpr float TRADE_CARD_W		= 500.0f;
	constexpr float TRADE_PAD			= 16.0f;
	constexpr float TRADE_LINE_H		= 22.0f;
	constexpr float TRADE_NOTE_H		= 17.0f;
	constexpr float TRADE_BUTTON_W		= 112.0f;
	constexpr float TRADE_BUTTON_H		= 36.0f;
	constexpr float TRADE_BUTTON_GAP	= 10.0f;
	constexpr float TRADE_REMOVE		= 18.0f;
	constexpr size_t MAX_MONEY_DIGITS	= 6;
	const glm::vec4 TRADE_PICK			(1.00f, 0.80f, 0.20f, 1.0f);	// what's picked, in the panel
	const glm::vec4 TRADE_IN_DEAL		(1.00f, 1.00f, 1.00f, 0.85f);	// what's already in the deal
	const glm::vec4 TRADE_TARGET		(1.00f, 0.80f, 0.20f, 0.10f);	// a row a click would give it to

	struct Frame { float x, y, w, h; };		// bottom-left corner and size

	std::string Upper(std::string s)
	{
		for (char& c : s)
			c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
		return s;
	}

	Frame TradeFrame(size_t lines, size_t notes)
	{
		const float h = CARD_BAND + TRADE_PAD + lines * TRADE_LINE_H + 8.0f + notes * TRADE_NOTE_H
			+ TRADE_PAD + TRADE_BUTTON_H + TRADE_PAD;
		return { BOARD_MID - TRADE_CARD_W / 2, BOARD_MID - h / 2, TRADE_CARD_W, h };
	}

	// The baseline of line i (from the top).
	float TradeLineY(const Frame& f, size_t i)
	{
		return f.y + f.h - CARD_BAND - TRADE_PAD - (i + 1) * TRADE_LINE_H + 5.0f;
	}

	float TradeNoteY(const Frame& f, size_t lines, size_t i)
	{
		return f.y + f.h - CARD_BAND - TRADE_PAD - lines * TRADE_LINE_H - 8.0f - (i + 1) * TRADE_NOTE_H + 4.0f;
	}

	// Button `index` of `count`, centered along the bottom.
	glm::vec4 TradeButtonBox(const Frame& f, int index, int count)
	{
		const float rowW = count * TRADE_BUTTON_W + (count - 1) * TRADE_BUTTON_GAP;
		const float left = BOARD_MID - rowW / 2;
		return glm::vec4(left + index * (TRADE_BUTTON_W + TRADE_BUTTON_GAP), f.y + TRADE_PAD, TRADE_BUTTON_W, TRADE_BUTTON_H);
	}

	glm::vec4 TradeRemoveBox(const Frame& f, size_t line)
	{
		const float y = TradeLineY(f, line);
		return glm::vec4(f.x + f.w - TRADE_PAD - TRADE_REMOVE, y - 4.0f, TRADE_REMOVE, TRADE_REMOVE);
	}

	void DrawTradeFrame(Canvas2D& draw, const Frame& f, const std::string& title)
	{
		const Font& large = draw.largeFont;
		draw.DrawRect(IDENTITY, f.x, f.y, f.w, f.h, PAPER, 2.0f, INK, 6.0f);
		draw.DrawRect(IDENTITY, f.x, f.y + f.h - CARD_BAND, f.w, CARD_BAND, INK, 0.0f);
		draw.text.DrawString(IDENTITY, large, title, BOARD_MID, f.y + f.h - CARD_BAND + (CARD_BAND - large.Ascender()) / 2,
			WHITE, TextRenderer::CENTER);
	}

	struct TradeNote
	{
		std::string text;
		glm::vec4 color;
	};

	// The notes under the active deal: where everyone stands, and the time left.
	std::vector<TradeNote> DealNotes(Client& client, const Playback& playback)
	{
		std::vector<TradeNote> notes;
		const Playback::TradeView& t = playback.trade;
		for (int i = 0; i < MAX_PLAYERS; ++i)
		{
			if (i == t.proposer || 0 == (t.involved & (1u << i)))
				continue;
			bool accepted = 0 != (t.accepted & (1u << i));
			std::string who = (i == client.myIndex) ? "You" : playback.Name(i);
			notes.push_back({ who + (accepted ? ": accepted" : ": deciding"), accepted ? GAIN : CARD_MUTED });
		}
		int left = static_cast<int>(std::ceil(playback.TradeSecondsLeft()));
		char clock[16];
		std::snprintf(clock, sizeof(clock), "%d:%02d", left / 60, left % 60);
		std::string line = std::string("Ends by itself in ") + clock + ".";
		if (t.queued > 0)
			line += " " + std::to_string(t.queued) + (1 == t.queued ? " more trade is" : " more trades are") + " waiting.";
		notes.push_back({ line, CARD_MUTED });
		if (!playback.notice.empty())
			notes.push_back({ playback.notice, LOSS });
		return notes;
	}

	// The notes under the deal we're putting together: what to do next, or why the last try failed.
	std::vector<TradeNote> DraftNotes(const Playback& playback, bool picking, const TradeItem& pick, bool proposing)
	{
		std::vector<TradeNote> notes;
		if (!playback.notice.empty())
			notes.push_back({ playback.notice, LOSS });
		if (proposing)
			notes.push_back({ "Sending it to the server...", CARD_MUTED });
		else if (!picking)
		{
			notes.push_back({ "In the panel, click a property, a held card or someone's money,", CARD_MUTED });
			notes.push_back({ "then the row of the player who gets it. Esc or T to close.", CARD_MUTED });
		}
		else if (tiMONEY == pick.kind)
		{
			notes.push_back({ "Type how much " + playback.Name(pick.from) + " gives,", CARD_MUTED });
			notes.push_back({ "then click the row of the player who gets it. Esc to drop it.", CARD_MUTED });
		}
		else
		{
			notes.push_back({ "Now click the row of the player who gets it.", CARD_MUTED });
			notes.push_back({ "Click it again, or press Esc, to drop it.", CARD_MUTED });
		}
		return notes;
	}
}

bool Overlay::CanTrade(Client& client, const Playback& playback) const
{
	const Player* me = playback.Me();
	return nullptr != me && me->active && !me->bankrupt && playback.currentTurn >= 0 && !playback.gameOver;
}

void Overlay::ToggleTrade(Client& client, Playback& playback)
{
	if (tradeMode)
	{
		tradeMode = false;
		tradePicking = false;
		tradeMoneyDraft.clear();
	}
	else if (tradeCardOpen)
		tradeCardOpen = false;
	else if (playback.TradeInvolvesMe())
		tradeCardOpen = true;
	else if (CanTrade(client, playback))
		tradeMode = true;
}

Overlay::PanelTarget Overlay::PanelTargetAt(glm::vec2 point, Client& client, const PlayerPanel& panel) const
{
	PanelTarget t;
	const glm::vec2 p = point - glm::vec2(PANEL_X, 0.0f);
	int seat = panel.RowAt(p);
	const Player* player = (seat >= 0) ? client.players[seat] : nullptr;
	if (nullptr == player || player->bankrupt)	// (the client only keeps `active` for its own seat)
		return t;
	t.seat = seat;
	t.kind = PanelTarget::ROW;

	int slot = panel.PropertyAt(p);
	if (slot >= 0 && nullptr != client.game.board.slots[slot].property && client.game.board.slots[slot].property->owner == player)
	{
		t.kind = PanelTarget::PROPERTY;
		t.what = slot;
		return t;
	}
	PlayerPanel::Box m = PlayerPanel::MoneyBox(seat);
	if (p.x >= m.x && p.x < m.x + m.w && p.y >= m.y && p.y < m.y + m.h)
	{
		t.kind = PanelTarget::MONEY;
		return t;
	}
	int i = 0;
	for (const Card* card : player->inventory.cards)
	{
		PlayerPanel::Box c = PlayerPanel::CardBox(seat, i++);
		const float slack = 2.0f;
		if (p.x >= c.x - slack && p.x < c.x + c.w + slack && p.y >= c.y - slack && p.y < c.y + c.h + slack)
		{
			t.kind = PanelTarget::CARD;
			t.what = HeldCardKey(*card);
			return t;
		}
	}
	return t;
}

void Overlay::AddToDraft(TradeItem item)
{
	if (tiMONEY == item.kind)
	{
		for (auto it = tradeDraft.begin(); it != tradeDraft.end(); ++it)
		{
			if (tiMONEY != it->kind)
				continue;
			if (it->from == item.from && it->to == item.to)
			{
				it->amount += item.amount;
				return;
			}
			if (it->from == item.to && it->to == item.from)
			{
				// Money both ways between the same two players: keep the difference.
				it->amount -= item.amount;
				if (0 == it->amount)
					tradeDraft.erase(it);
				else if (it->amount < 0)
				{
					std::swap(it->from, it->to);
					it->amount = -it->amount;
				}
				return;
			}
		}
	}
	if (tradeDraft.size() < MAX_TRADE_ITEMS)
		tradeDraft.push_back(item);
}

void Overlay::PruneDraft(Client& client)
{
	auto gone = [&](const TradeItem& item)
	{
		const Player* from = item.from < MAX_PLAYERS ? client.players[item.from] : nullptr;
		const Player* to = item.to < MAX_PLAYERS ? client.players[item.to] : nullptr;
		if (nullptr == from || nullptr == to || from->bankrupt || to->bankrupt)
			return true;
		if (tiPROPERTY == item.kind)
		{
			const Property* prop = item.what < 40 ? client.game.board.slots[item.what].property : nullptr;
			return nullptr == prop || prop->owner != from;
		}
		if (tiCARD == item.kind)
		{
			for (const Card* c : from->inventory.cards)
			{
				if (HeldCardKey(*c) == item.what)
					return false;
			}
			return true;
		}
		return false;
	};
	tradeDraft.erase(std::remove_if(tradeDraft.begin(), tradeDraft.end(), gone), tradeDraft.end());
	if (tradePicking)
	{
		TradeItem probe = tradePick;
		probe.to = probe.from == 0 ? 1 : 0;	// only the giver's side matters here
		if (nullptr == client.players[probe.to] || gone(probe))
		{
			tradePicking = false;
			tradeMoneyDraft.clear();
		}
	}
}

void Overlay::ActOnPanelTarget(const PanelTarget& target, Client& client, Playback& playback)
{
	if (PanelTarget::NONE == target.kind)
		return;

	if (tradePicking)
	{
		const bool sameSource = target.seat == tradePick.from
			&& ((PanelTarget::MONEY == target.kind && tiMONEY == tradePick.kind)
				|| (PanelTarget::PROPERTY == target.kind && tiPROPERTY == tradePick.kind && target.what == tradePick.what)
				|| (PanelTarget::CARD == target.kind && tiCARD == tradePick.kind && target.what == tradePick.what));
		if (sameSource)
		{
			tradePicking = false;
			tradeMoneyDraft.clear();
			return;
		}
		if (target.seat != tradePick.from)
		{
			// Anywhere in someone else's row: they get it.
			TradeItem item = tradePick;
			item.to = static_cast<uint8_t>(target.seat);
			if (tiMONEY == item.kind)
			{
				item.amount = tradeMoneyDraft.empty() ? 0 : std::atoi(tradeMoneyDraft.c_str());
				if (item.amount <= 0)
				{
					playback.LocalNotice("Type an amount first.");
					return;
				}
			}
			AddToDraft(item);
			tradePicking = false;
			tradeMoneyDraft.clear();
			return;
		}
		// Something else in the giver's own row: pick that instead.
		tradePicking = false;
		tradeMoneyDraft.clear();
	}

	TradeItem item = {};
	item.from = static_cast<uint8_t>(target.seat);
	switch (target.kind)
	{
	case PanelTarget::PROPERTY:
		item.kind = tiPROPERTY;
		item.what = static_cast<uint8_t>(target.what);
		break;
	case PanelTarget::CARD:
		item.kind = tiCARD;
		item.what = static_cast<uint8_t>(target.what);
		break;
	case PanelTarget::MONEY:
		item.kind = tiMONEY;
		break;
	default:
		return;
	}
	// Picking something that's already in the deal takes it out, to give it to someone else.
	if (tiMONEY != item.kind)
	{
		tradeDraft.erase(std::remove_if(tradeDraft.begin(), tradeDraft.end(), [&](const TradeItem& d)
			{ return d.kind == item.kind && d.what == item.what && (tiPROPERTY == item.kind || d.from == item.from); }),
			tradeDraft.end());
	}
	tradePick = item;
	tradePicking = true;
	tradeMoneyDraft.clear();
}

// Called with game.lock held.
void Overlay::DrawTradeCard(Canvas2D& draw, Client& client, const Playback& playback)
{
	if (!tradeCardOpen || !playback.trade.open)
		return;
	const Font& large = draw.largeFont;
	const Font& small = draw.nameFonts[0];
	const Playback::TradeView& t = playback.trade;
	std::vector<TradeNote> notes = DealNotes(client, playback);
	Frame f = TradeFrame(t.items.size(), notes.size());
	DrawTradeFrame(draw, f, t.proposer == client.myIndex ? "YOUR TRADE" : "TRADE FROM " + Upper(playback.Name(t.proposer)));
	for (size_t i = 0; i < t.items.size(); ++i)
		draw.text.DrawString(IDENTITY, large, playback.DescribeTradeItem(t.items[i]), f.x + TRADE_PAD, TradeLineY(f, i), INK);
	for (size_t i = 0; i < notes.size(); ++i)
		draw.text.DrawString(IDENTITY, small, notes[i].text, f.x + TRADE_PAD, TradeNoteY(f, t.items.size(), i), notes[i].color);
}

// Called with game.lock held.
void Overlay::DrawTradeDraft(Canvas2D& draw, Client& client, const Playback& playback)
{
	if (!tradeMode)
		return;
	const Font& large = draw.largeFont;
	const Font& small = draw.nameFonts[0];
	std::vector<TradeNote> notes = DraftNotes(playback, tradePicking, tradePick, playback.TradeProposalPending());
	const size_t lines = std::max<size_t>(1, tradeDraft.size() + (tradePicking ? 1 : 0));
	Frame f = TradeFrame(lines, notes.size());
	DrawTradeFrame(draw, f, "NEW TRADE");

	size_t line = 0;
	for (const TradeItem& item : tradeDraft)
		draw.text.DrawString(IDENTITY, large, playback.DescribeTradeItem(item), f.x + TRADE_PAD, TradeLineY(f, line++), INK);
	if (tradePicking)
	{
		// The line being made: what's picked, and who it'll go to once they're clicked.
		std::string what;
		if (tiMONEY == tradePick.kind)
			what = "$" + (tradeMoneyDraft.empty() ? std::string("___") : tradeMoneyDraft)
				+ ((std::fmod(playback.now, 2 * CARET_BLINK) < CARET_BLINK) ? "|" : " ");
		else
			what = playback.TradeThing(tradePick);
		draw.text.DrawString(IDENTITY, large, playback.Name(tradePick.from) + " gives " + what + " to ...",
			f.x + TRADE_PAD, TradeLineY(f, line++), TRADE_PICK * glm::vec4(0.7f, 0.55f, 0.1f, 1.0f));
	}
	if (tradeDraft.empty() && !tradePicking)
		draw.text.DrawString(IDENTITY, large, "Nothing in it yet.", f.x + TRADE_PAD, TradeLineY(f, 0), CARD_MUTED);
	for (size_t i = 0; i < notes.size(); ++i)
		draw.text.DrawString(IDENTITY, small, notes[i].text, f.x + TRADE_PAD, TradeNoteY(f, lines, i), notes[i].color);
}

// Over the panel, in trade mode: what's in the deal, what's picked, and the row a click would give it to.
// Called with game.lock held.
void Overlay::DrawTradeMarks(Canvas2D& draw, Client& client, const Playback& playback, const PlayerPanel& panel)
{
	if (!tradeMode)
		return;
	auto outline = [&](const PlayerPanel::Box& b, const glm::vec4& color, float width, float grow)
	{
		if (b.w <= 0.0f)
			return;
		draw.DrawRect(IDENTITY, PANEL_X + b.x - grow, b.y - grow, b.w + 2 * grow, b.h + 2 * grow, glm::vec4(0.0f), width, color, 2.0f);
	};
	auto cardBox = [&](int seat, uint8_t key)
	{
		const Player* p = client.players[seat];
		int i = 0;
		for (const Card* c : p->inventory.cards)
		{
			if (HeldCardKey(*c) == key)
				return PlayerPanel::CardBox(seat, i);
			++i;
		}
		return PlayerPanel::Box{ 0.0f, 0.0f, 0.0f, 0.0f };
	};
	auto itemBox = [&](const TradeItem& item)
	{
		switch (item.kind)
		{
		case tiPROPERTY:	return panel.StripBox(item.from, item.what);
		case tiCARD:		return cardBox(item.from, item.what);
		default:			return PlayerPanel::MoneyBox(item.from);
		}
	};

	if (tradePicking && PanelTarget::NONE != hoverTarget.kind && hoverTarget.seat != tradePick.from)
	{
		PlayerPanel::Box row = PlayerPanel::RowBox(hoverTarget.seat);
		draw.DrawRect(IDENTITY, PANEL_X + row.x, row.y + 1.0f, row.w, row.h - 1.0f, TRADE_TARGET, 2.0f, TRADE_PICK);
	}
	for (const TradeItem& item : tradeDraft)
		outline(itemBox(item), TRADE_IN_DEAL, 1.5f, 2.0f);
	if (tradePicking)
		outline(itemBox(tradePick), TRADE_PICK, 2.5f, 3.0f);
	else if (overTradeTarget && PanelTarget::ROW != hoverTarget.kind)
	{
		TradeItem probe = {};
		probe.from = static_cast<uint8_t>(hoverTarget.seat);
		probe.kind = PanelTarget::PROPERTY == hoverTarget.kind ? tiPROPERTY : (PanelTarget::CARD == hoverTarget.kind ? tiCARD : tiMONEY);
		probe.what = static_cast<uint8_t>(std::max(0, hoverTarget.what));
		outline(itemBox(probe), TRADE_PICK, 1.5f, 2.0f);
	}
}

void Overlay::SubmitBid(Playback& playback)
{
	if (!playback.CanBid())
		return;
	int32_t amount = BidFromDraft(bidDraft, playback);
	bidDraft.clear();	// sent or not, the field starts over
	if (playback.RequestBid(amount))
		return;
	const Player* me = playback.Me();
	if (amount <= playback.auction.highBid)
		playback.LocalNotice("Bid more than $" + std::to_string(playback.auction.highBid) + ".");
	else if (nullptr != me && amount > me->inventory.money)
		playback.LocalNotice("You only have $" + std::to_string(me->inventory.money) + ".");
}

void Overlay::HandleInput(Client& client, Playback& playback, const Input& input, const PlayerPanel& panel)
{
	chat.Receive(client, playback);

	// The keyboard, one event at a time, each to whatever is on top when it comes up.
	for (const Input::KeyEvent& ev : input.keys)
		HandleKey(ev, client, playback);

	// The buttons as they stand this frame.
	buttons.clear();
	auto actionButton = [](int index)
	{
		PlayerPanel::Box b = PlayerPanel::ActionButton(index);
		return glm::vec4(PANEL_X + b.x, b.y, b.w, b.h);
	};
	glm::vec4 roll = actionButton(0), end = actionButton(1), build = actionButton(2);
	buttons.push_back({ bROLL, roll.x, roll.y, roll.z, roll.w, "Roll", 'R', Icon::DICE, playback.CanAct(dkROLL) });
	buttons.push_back({ bEND_TURN, end.x, end.y, end.z, end.w, "End Turn", 'E', Icon::END_TURN, playback.CanAct(dkEND_TURN) });
	// No building while an auction is running (the server isn't waiting on us then).
	const bool ourTurn = client.myIndex >= 0 && playback.currentTurn == client.myIndex && !playback.gameOver
		&& !playback.AuctionShowing();
	const bool myDebt = playback.DebtShowing() && playback.decisionPlayer == client.myIndex;
	buttons.push_back({ bBUILD, build.x, build.y, build.z, build.w, "Build", 'B', Icon::BUILD, ourTurn || myDebt, 0, false,
		playback.BuildMode() });
	PlayerPanel::Box c = PlayerPanel::ChatButton();
	buttons.push_back({ bCHAT, PANEL_X + c.x, c.y, c.w, c.h, "", '/', Icon::CHAT, client.myIndex >= 0 });
	PlayerPanel::Box speaker = PlayerPanel::SoundButton();
	Button sound = { bSOUND, PANEL_X + speaker.x, speaker.y, speaker.w, speaker.h, "", 'M', Icon::SOUND, true };
	sound.index = (playback.sounds.Muted() || 0 == playback.sounds.Volume()) ? 0 : (playback.sounds.Volume() > 50 ? 2 : 1);
	buttons.push_back(sound);

	// Trades. Our proposal taken: the draft is done with, and we watch it on the deal's card.
	if (playback.TakeTradeProposalAccepted())
	{
		tradeDraft.clear();
		tradePicking = false;
		tradeMoneyDraft.clear();
		tradeMode = false;
		tradeCardOpen = playback.TradeInvolvesMe();
	}
	if (!playback.TradeInvolvesMe())
		tradeCardOpen = false;
	if (tradeMode && !CanTrade(client, playback))
	{
		tradeMode = false;
		tradePicking = false;
	}
	// Crazy Cards' Land Shuffle moved the properties: the draft names them by square, so it moves along.
	if (seenShuffles != playback.shuffles)
	{
		seenShuffles = playback.shuffles;
		for (TradeItem& item : tradeDraft)
		{
			if (tiPROPERTY == item.kind && item.what < 40)
				item.what = playback.lastShuffle[item.what];
		}
		if (tradePicking && tiPROPERTY == tradePick.kind && tradePick.what < 40)
			tradePick.what = playback.lastShuffle[tradePick.what];
	}
	PruneDraft(client);
	// A drawn card, the buy choice or an auction sits where the trade cards go: they wait under it.
	const bool tradeCovered = playback.card.visible || playback.ChoiceShowing() || playback.AuctionShowing();
	glm::vec4 trade = actionButton(3);
	buttons.push_back({ bTRADE, trade.x, trade.y, trade.z, trade.w, "Trade", 'T', Icon::TRADE,
		playback.TradeInvolvesMe() || CanTrade(client, playback), 0, false,
		tradeMode || tradeCardOpen || playback.TradeWaitingOnMe() });
	if (tradeCardOpen && !tradeCovered)
	{
		const Playback::TradeView& t = playback.trade;
		Frame f = TradeFrame(t.items.size(), DealNotes(client, playback).size());
		const bool mine = (t.proposer == client.myIndex);
		const int count = mine ? 2 : 3;
		int i = 0;
		if (!mine)
		{
			glm::vec4 b = TradeButtonBox(f, i++, count);
			buttons.push_back({ bTRADE_ACCEPT, b.x, b.y, b.z, b.w, "Accept", 0, Icon::NONE, playback.TradeWaitingOnMe() });
		}
		glm::vec4 r = TradeButtonBox(f, i++, count);
		buttons.push_back({ bTRADE_REJECT, r.x, r.y, r.z, r.w, mine ? "Withdraw" : "Reject", 0, Icon::NONE,
			!playback.TradeAnswerPending() });
		glm::vec4 h = TradeButtonBox(f, i++, count);
		buttons.push_back({ bTRADE_HIDE, h.x, h.y, h.z, h.w, "Minimize", 0, Icon::NONE, true });
	}
	if (tradeMode && !tradeCovered)
	{
		std::vector<TradeNote> notes = DraftNotes(playback, tradePicking, tradePick, playback.TradeProposalPending());
		const size_t lines = std::max<size_t>(1, tradeDraft.size() + (tradePicking ? 1 : 0));
		Frame f = TradeFrame(lines, notes.size());
		bool involvesMe = false;
		for (const TradeItem& item : tradeDraft)
			involvesMe = involvesMe || item.from == client.myIndex || item.to == client.myIndex;
		glm::vec4 p = TradeButtonBox(f, 0, 2), x = TradeButtonBox(f, 1, 2);
		buttons.push_back({ bTRADE_PROPOSE, p.x, p.y, p.z, p.w, "Propose", 0, Icon::NONE,
			involvesMe && !playback.TradeProposalPending() });
		buttons.push_back({ bTRADE_CANCEL, x.x, x.y, x.z, x.w, "Clear", 0, Icon::NONE,
			!tradeDraft.empty() && !playback.TradeProposalPending() });
		for (size_t line = 0; line < tradeDraft.size(); ++line)
		{
			glm::vec4 b = TradeRemoveBox(f, line);
			Button remove = { bTRADE_REMOVE, b.x, b.y, b.z, b.w, "", 0, Icon::NONE, !playback.TradeProposalPending() };
			remove.index = static_cast<int>(line);
			buttons.push_back(remove);
		}
	}
	if (playback.CardWaiting())
	{
		glm::vec4 ok = CardOkBox();
		buttons.push_back({ bCARD_OK, ok.x, ok.y, ok.z, ok.w, "OK", 'O', Icon::NONE, true });
	}
	if (playback.BuyChoiceShowing() && playback.decisionPlayer == client.myIndex)
	{
		// Only the window thread changes the board and players, so they can be read here without the lock.
		const Property* prop = client.game.board.slots[playback.decisionSlot].property;
		const bool deciding = playback.CanAct(dkBUY) && nullptr != prop;
		const bool affordable = deciding && client.players[client.myIndex]->inventory.money >= static_cast<int32_t>(prop->value);
		glm::vec4 buy = BuyButtonBox(0), pass = BuyButtonBox(1);
		buttons.push_back({ bBUY, buy.x, buy.y, buy.z, buy.w, "Buy $" + std::to_string(nullptr != prop ? prop->value : 0),
			'P', Icon::NONE, affordable });
		buttons.push_back({ bDECLINE, pass.x, pass.y, pass.z, pass.w, playback.decisionAuction ? "Auction" : "Pass",
			'A', Icon::NONE, deciding });
	}
	if (playback.RentChoiceShowing() && playback.decisionPlayer == client.myIndex)
	{
		const bool deciding = playback.CanAct(dkRENT);
		if (playback.SwapPicking())
		{
			glm::vec4 back = SwapBackBox();
			buttons.push_back({ bSWAP_BACK, back.x, back.y, back.z, back.w, "Back", 0, Icon::NONE, true });
		}
		else
		{
			glm::vec4 pay = BuyButtonBox(0), swap = BuyButtonBox(1);
			buttons.push_back({ bPAY_RENT, pay.x, pay.y, pay.z, pay.w, "Pay $" + std::to_string(playback.decisionAmount),
				'P', Icon::NONE, deciding });
			buttons.push_back({ bSWAP, swap.x, swap.y, swap.z, swap.w, "Swap", 'S', Icon::NONE,
				deciding && !client.game.board.SwapChoices(playback.Me()).empty() });
		}
	}
	if (playback.gameOver && playback.stats.ready)
	{
		glm::vec4 b = StatsButtonBox();
		buttons.push_back({ bSTATS, b.x, b.y, b.z, b.w, statsHidden ? "Show stats" : "Show board", 'H', Icon::NONE, true });
	}
	if (playback.JailCardChoice())
	{
		glm::vec4 b = JailCardButtonBox();
		buttons.push_back({ bUSE_JAIL_CARD, b.x, b.y, b.z, b.w, "Use card", 'U', Icon::NONE, true });
	}
	if (myDebt)
	{
		glm::vec4 b = DebtButtonBox();
		buttons.push_back({ bBANKRUPT, b.x, b.y, b.z, b.w, "Declare bankruptcy", 0, Icon::NONE, playback.CanAct(dkDEBT) });
	}
	if (!playback.AuctionShowing())
		bidDraft.clear();
	else if (nullptr != playback.Me() && playback.Me()->active && !playback.Me()->bankrupt)
	{
		glm::vec4 bid = BidRowBox(1);
		buttons.push_back({ bBID, bid.x, bid.y, bid.z, bid.w, "Bid $" + std::to_string(BidFromDraft(bidDraft, playback)),
			0, Icon::NONE, playback.CanBid() });
	}
	const bool naming = playback.NeedsName();
	if (naming)
	{
		glm::vec4 ok = NameOkBox();
		buttons.push_back({ bNAME_OK, ok.x, ok.y, ok.z, ok.w, "OK", 0, Icon::NONE,
			!playback.NamePending() && !CleanPlayerName(nameDraft).empty() });
	}
	const bool addressing = NeedsAddress(client);
	const bool connecting = Connecting(client, playback);
	if (addressing)
	{
		glm::vec4 b = NameOkBox();
		buttons.push_back({ bCONNECT, b.x, b.y, b.z, b.w, "Connect", 0, Icon::NONE, !addressDraft.empty() });
	}
	else if (connecting)
	{
		glm::vec4 b = ChangeAddressBox();
		buttons.push_back({ bCHANGE_ADDRESS, b.x, b.y, b.z, b.w, "Change address", 0, Icon::NONE, true });
	}
	const bool picking = playback.NeedsColor();
	if (picking)
	{
		for (int i = 0; i < COLORS_PER_SET; ++i)
		{
			uint8_t color = static_cast<uint8_t>(HUMAN_COLOR_FIRST + i);
			bool taken = playback.ColorTaken(color);
			glm::vec4 box = ColorSwatchBox(i);
			buttons.push_back({ bCOLOR, box.x, box.y, box.z, box.w, "", static_cast<char>('1' + i), Icon::NONE,
				!taken && !playback.ColorPending(), color, taken });
		}
	}

	// What the mouse is over: an enabled button first, then a square on the board or in a strip.
	// A card or the color picker covers the board, so the board's squares don't count while one is up.
	hover = Hover();
	if (input.inside && !chat.Contains(input.mouse))	// the open chat bar covers what's under it
	{
		for (size_t i = 0; i < buttons.size(); ++i)
		{
			if (buttons[i].enabled && buttons[i].Contains(input.mouse))
				hover = { Hover::BUTTON, static_cast<int>(i) };
		}
		if (Hover::NONE == hover.kind && input.mouse.x < BOARD_SIZE)
		{
			const bool covered = playback.card.visible || picking || naming || addressing || connecting
				|| ((tradeCardOpen || tradeMode) && !tradeCovered);
			int slot = covered ? -1 : BoardRenderer::SlotAt(input.mouse);
			if (slot >= 0)
				hover = { Hover::BOARD_SLOT, slot };
		}
		else if (Hover::NONE == hover.kind)
		{
			const glm::vec2 p = input.mouse - glm::vec2(PANEL_X, 0.0f);
			int slot = panel.PropertyAt(p);
			if (slot >= 0)
				hover = { Hover::PANEL_PROPERTY, slot };
			// A held card's tile.
			int seat = panel.RowAt(p);
			const Player* holder = (seat >= 0 && slot < 0) ? client.players[seat] : nullptr;
			for (int i = 0; nullptr != holder && i < static_cast<int>(holder->inventory.cards.size()); ++i)
			{
				PlayerPanel::Box c = PlayerPanel::CardBox(seat, i);
				if (p.x >= c.x && p.x < c.x + c.w && p.y >= c.y && p.y < c.y + c.h)
					hover = { Hover::PANEL_CARD, seat, i };
			}
		}
	}

	// Build mode: a left-click on a street builds there, a right-click sells. Like the buttons, it's a press
	// and a release on the same square. The board only changes on this thread, so no lock is needed to read it.
	// Shift-click mortgages a property, or pays its mortgage off.
	overBuildable = false;
	shiftHeld = input.shift;
	if (Hover::BOARD_SLOT == hover.kind && playback.CanBuild())
	{
		uint8_t slot = static_cast<uint8_t>(hover.index);
		const bool canBuild = CanDo(client, playback, slot, BuildKind::BUILD);
		const bool canSell = CanDo(client, playback, slot, BuildKind::SELL);
		const bool canMortgage = CanDo(client, playback, slot, BuildKind::MORTGAGE);
		const bool canPayOff = CanDo(client, playback, slot, BuildKind::UNMORTGAGE);
		overBuildable = input.shift ? (canMortgage || canPayOff) : (canBuild || canSell);
		if (input.pressed && input.shift && (canMortgage || canPayOff))
		{
			pressedSlot = hover.index;
			pressedSlotRight = false;
			pressedBuild = canMortgage ? bdMORTGAGE : bdUNMORTGAGE;
		}
		else if (input.pressed && !input.shift && canBuild)
		{
			pressedSlot = hover.index;
			pressedSlotRight = false;
			pressedBuild = bdBUILD;
		}
		else if (input.rightPressed && canSell)
		{
			pressedSlot = hover.index;
			pressedSlotRight = true;
			pressedBuild = bdSELL;
		}
	}
	if (pressedSlot >= 0 && (pressedSlotRight ? input.rightReleased : input.released))
	{
		if (Hover::BOARD_SLOT == hover.kind && hover.index == pressedSlot)
			playback.RequestBuild(static_cast<uint8_t>(pressedSlot), static_cast<BuildAction>(pressedBuild));
		pressedSlot = -1;
	}
	else if (pressedSlot >= 0 && !(pressedSlotRight ? input.rightDown : input.down))
	{
		pressedSlot = -1;
	}

	// Tradeskys, picking what to give: a click (press and release) on one of our swappable properties, on the
	// board or in our strip, gives it.
	if (playback.SwapPicking())
	{
		int over = (Hover::BOARD_SLOT == hover.kind || Hover::PANEL_PROPERTY == hover.kind) ? hover.index : -1;
		const std::vector<uint8_t> choices = client.game.board.SwapChoices(playback.Me());
		if (over >= 0 && std::find(choices.begin(), choices.end(), static_cast<uint8_t>(over)) == choices.end())
			over = -1;
		if (input.pressed)
			pressedSwap = over;
		if (input.released)
		{
			if (pressedSwap >= 0 && pressedSwap == over)
				playback.RequestAction(taSWAP, static_cast<uint8_t>(over));
			pressedSwap = -1;
		}
	}
	else
	{
		pressedSwap = -1;
	}

	// Trade mode: clicks in the panel pick what's given, then who gets it. Like a button, a press and a
	// release on the same thing (or, for who gets it, anywhere in the same row).
	lastPanel = &panel;
	hoverTarget = PanelTarget();
	overTradeTarget = false;
	const bool tradeClicks = tradeMode && !tradeCovered && !playback.TradeProposalPending();
	if (tradeClicks && input.inside && Hover::BUTTON != hover.kind && input.mouse.x >= PANEL_X && !chat.Contains(input.mouse))
	{
		hoverTarget = PanelTargetAt(input.mouse, client, panel);
		if (tradePicking)
			overTradeTarget = PanelTarget::NONE != hoverTarget.kind;
		else
			overTradeTarget = PanelTarget::NONE != hoverTarget.kind && PanelTarget::ROW != hoverTarget.kind;
	}
	if (input.pressed)
		pressedTarget = overTradeTarget ? hoverTarget : PanelTarget();
	if (input.released)
	{
		const bool sameRowGive = tradePicking && hoverTarget.seat == pressedTarget.seat && hoverTarget.seat != tradePick.from;
		if (overTradeTarget && PanelTarget::NONE != pressedTarget.kind && (pressedTarget == hoverTarget || sameRowGive))
			ActOnPanelTarget(sameRowGive ? PanelTarget{ PanelTarget::ROW, hoverTarget.seat, -1 } : hoverTarget, client, playback);
		pressedTarget = PanelTarget();
	}

	// The wheel over the speaker changes the volume, with a tap to hear it by.
	if (Hover::BUTTON == hover.kind && bSOUND == buttons[hover.index].id && 0.0f != input.scroll)
	{
		playback.sounds.ChangeVolume(input.scroll > 0.0f ? 5 : -5);
		playback.sounds.Play(SoundId::STEP);
	}

	// A click is a press and a release on the same button; sliding off before letting go cancels it.
	int over = (Hover::BUTTON == hover.kind) ? hover.index : -1;
	if (input.pressed)
		pressedButton = over;
	if (input.released)
	{
		if (pressedButton >= 0 && pressedButton == over)
			Activate(buttons[pressedButton], client, playback);
		pressedButton = -1;
	}
	else if (!input.down)
	{
		pressedButton = -1;
	}
}

void Overlay::Activate(const Button& b, Client& client, Playback& playback)
{
	switch (b.id)
	{
	case bTRADE:		ToggleTrade(client, playback); break;
	case bTRADE_ACCEPT:	playback.RespondToTrade(true); break;
	case bTRADE_REJECT:	playback.RespondToTrade(false); break;
	case bTRADE_HIDE:	tradeCardOpen = false; break;
	case bTRADE_PROPOSE:
		tradePicking = false;
		tradeMoneyDraft.clear();
		playback.ProposeTradeItems(tradeDraft);
		break;
	case bTRADE_CANCEL:
		tradeDraft.clear();
		tradePicking = false;
		tradeMoneyDraft.clear();
		break;
	case bTRADE_REMOVE:
		if (b.index >= 0 && b.index < static_cast<int>(tradeDraft.size()))
			tradeDraft.erase(tradeDraft.begin() + b.index);
		break;
	case bCOLOR:	playback.RequestColor(b.color); break;
	case bNAME_OK:	playback.RequestName(nameDraft); break;
	case bCONNECT:	SubmitAddress(client); break;
	case bCHANGE_ADDRESS: ChangeAddress(client); break;
	case bROLL:		playback.RequestAction(taROLL); break;
	case bEND_TURN:	playback.RequestAction(taEND_TURN); break;
	case bBUILD:	playback.SetBuildMode(!playback.BuildMode()); break;
	case bBUY:		playback.RequestAction(taBUY); break;
	case bDECLINE:	playback.RequestAction(taDECLINE); break;
	case bPAY_RENT:	playback.RequestAction(taPAY_RENT); break;
	case bSWAP:
		playback.SetBuildMode(false);
		playback.SetSwapPicking(true);
		break;
	case bSWAP_BACK: playback.SetSwapPicking(false); break;
	case bBANKRUPT: playback.RequestAction(taBANKRUPT); break;
	case bUSE_JAIL_CARD: playback.RequestAction(taUSE_JAIL_CARD); break;
	case bSTATS:	statsHidden = !statsHidden; break;
	case bSOUND:	playback.sounds.ToggleMute(); break;
	case bBID:		SubmitBid(playback); break;
	case bCARD_OK:	playback.CloseCard(); break;
	case bCHAT:
		if (chat.IsOpen())
			chat.Close();	// keeps what was typed, for next time
		else
			chat.Open(playback.now);
		break;
	}
}

void Overlay::SubmitAddress(Client& client)
{
	uint32_t ip = 0;
	if (ParseIP(addressDraft, ip))
		client.SetServerAddress(ip);
	else
		addressProblem = "An IP address is four numbers from 0 to 255, with dots between them.";
}

void Overlay::ChangeAddress(Client& client)
{
	if (0 != client.ServerAddress())
		addressDraft = IPtoString(client.ServerAddress());
	addressProblem.clear();
	client.SetServerAddress(0);
}

void Overlay::HandleKey(const Input::KeyEvent& ev, Client& client, Playback& playback)
{
	// 1. The chat box, while open, takes everything.
	if (chat.IsOpen())
	{
		chat.HandleKey(ev, client);
		return;
	}

	// The server address box takes everything too.
	if (NeedsAddress(client))
	{
		auto type = [&](unsigned int c)
		{
			if (((c >= '0' && c <= '9') || '.' == c) && addressDraft.size() < MAX_ADDRESS_LENGTH)
				addressDraft.push_back(static_cast<char>(c));
			addressProblem.clear();
		};
		if (Input::KeyEvent::CHAR == ev.kind)
		{
			type(ev.codepoint);
			return;
		}
		if ((GLFW_KEY_ENTER == ev.key || GLFW_KEY_KP_ENTER == ev.key) && !ev.repeat && !addressDraft.empty())
			SubmitAddress(client);
		else if (GLFW_KEY_BACKSPACE == ev.key)
		{
			if (!addressDraft.empty())
				addressDraft.pop_back();
			addressProblem.clear();
		}
		else if (GLFW_KEY_V == ev.key && ev.ctrl && !ev.repeat)
		{
			// Pasting replaces what's there. Anything but digits and dots (spaces, a line break) is dropped.
			const char* text = glfwGetClipboardString(glfwGetCurrentContext());
			addressDraft.clear();
			for (; nullptr != text && '\0' != *text; ++text)
				type(static_cast<unsigned char>(*text));
		}
		else if (GLFW_KEY_ESCAPE == ev.key && !ev.repeat)
		{
			if (addressDraft.empty())
				quitRequested = true;
			addressDraft.clear();
			addressProblem.clear();
		}
		return;
	}
	if (Connecting(client, playback) && Input::KeyEvent::KEY == ev.kind && GLFW_KEY_ESCAPE == ev.key)
	{
		if (!ev.repeat)
			ChangeAddress(client);
		return;
	}

	// 2. The name entry, while we need a name, takes everything too: it's a text field.
	//    While our name is on its way to the server, it can't be changed.
	if (playback.NeedsName())
	{
		if (playback.NamePending())
			return;
		if (Input::KeyEvent::CHAR == ev.kind)
		{
			bool leadingSpace = (' ' == ev.codepoint && nameDraft.empty());
			if (IsNameChar(ev.codepoint) && !leadingSpace && nameDraft.size() < MAX_PLAYER_NAME_LENGTH)
				nameDraft.push_back(static_cast<char>(ev.codepoint));
			return;
		}
		switch (ev.key)
		{
		case GLFW_KEY_ENTER:
		case GLFW_KEY_KP_ENTER:
			if (!ev.repeat)
				playback.RequestName(nameDraft);
			break;
		case GLFW_KEY_BACKSPACE:
			if (!nameDraft.empty())
				nameDraft.pop_back();
			break;
		case GLFW_KEY_ESCAPE:
			if (!ev.repeat)
				nameDraft.clear();
			break;
		default:
			break;
		}
		return;
	}

	// '/' opens chat from anywhere below it. It's read as the character typed, not the key, so it
	// works on any keyboard layout, and opening on it uses it up: the '/' doesn't land in the box.
	// During an auction, digits go to the bid field.
	const bool bidding = playback.AuctionShowing() && nullptr != playback.Me() && playback.Me()->active
		&& !playback.Me()->bankrupt && !playback.NeedsColor() && !playback.CardWaiting();
	// In trade mode, with someone's money picked, digits make the amount.
	const bool typingMoney = !bidding && tradeMode && tradePicking && tiMONEY == tradePick.kind;
	if (Input::KeyEvent::CHAR == ev.kind)
	{
		const bool digit = ev.codepoint >= '0' && ev.codepoint <= '9';
		if ('/' == ev.codepoint && client.myIndex >= 0)
			chat.Open(playback.now);
		else if (bidding && digit && bidDraft.size() < MAX_BID_DIGITS && !(bidDraft.empty() && '0' == ev.codepoint))
			bidDraft.push_back(static_cast<char>(ev.codepoint));
		else if (typingMoney && digit && tradeMoneyDraft.size() < MAX_MONEY_DIGITS && !(tradeMoneyDraft.empty() && '0' == ev.codepoint))
			tradeMoneyDraft.push_back(static_cast<char>(ev.codepoint));
		return;
	}
	if (bidding && GLFW_KEY_BACKSPACE == ev.key)
	{
		if (!bidDraft.empty())
			bidDraft.pop_back();
		return;
	}
	if (typingMoney && GLFW_KEY_BACKSPACE == ev.key)
	{
		if (!tradeMoneyDraft.empty())
			tradeMoneyDraft.pop_back();
		return;
	}
	if (bidding && !ev.repeat && (GLFW_KEY_ENTER == ev.key || GLFW_KEY_KP_ENTER == ev.key))
	{
		SubmitBid(playback);
		return;
	}
	// Escape never quits during an auction (a second press meant to clear the field would): it only
	// clears what's typed.
	if (playback.AuctionShowing() && !playback.NeedsColor() && !playback.CardWaiting() && GLFW_KEY_ESCAPE == ev.key)
	{
		if (!ev.repeat)
			bidDraft.clear();
		return;
	}

	// Commands happen once per press, not again while the key is held.
	if (ev.repeat)
		return;

	// M mutes from here on down, whatever else is up: nothing below takes letters as text.
	if (GLFW_KEY_M == ev.key)
	{
		playback.sounds.ToggleMute();
		return;
	}

	// 3. The color picker, until we have a color: 1-8 on the top row or the number pad.
	if (playback.NeedsColor())
	{
		int pick = -1;
		if (ev.key >= GLFW_KEY_1 && ev.key <= GLFW_KEY_8)
			pick = ev.key - GLFW_KEY_1;
		else if (ev.key >= GLFW_KEY_KP_1 && ev.key <= GLFW_KEY_KP_8)
			pick = ev.key - GLFW_KEY_KP_1;
		if (pick >= 0)
			playback.RequestColor(static_cast<uint8_t>(HUMAN_COLOR_FIRST + pick));
		else if (GLFW_KEY_ESCAPE == ev.key)
			quitRequested = true;
		return;
	}

	// 4. Our drawn card waits for O, and nothing under it gets a key until then.
	if (playback.CardWaiting())
	{
		if (GLFW_KEY_O == ev.key)
			playback.CloseCard();
		return;
	}

	// 5. The game.
	switch (ev.key)
	{
	case GLFW_KEY_R:		playback.RequestAction(taROLL); break;
	case GLFW_KEY_E:		playback.RequestAction(taEND_TURN); break;
	case GLFW_KEY_B:		playback.SetBuildMode(!playback.BuildMode()); break;
	case GLFW_KEY_T:		ToggleTrade(client, playback); break;
	// Buying: P takes it (the server explains if it's too dear), A passes on it.
	case GLFW_KEY_P:
		if (playback.CanAct(dkBUY))
			playback.RequestAction(taBUY);
		else if (playback.CanAct(dkRENT) && !playback.SwapPicking())
			playback.RequestAction(taPAY_RENT);
		break;
	// Tradeskys: S picks one of ours to swap for the property we landed on.
	case GLFW_KEY_S:
		if (playback.CanAct(dkRENT) && !client.game.board.SwapChoices(playback.Me()).empty())
		{
			playback.SetBuildMode(false);
			playback.SetSwapPicking(true);
		}
		break;
	case GLFW_KEY_A:
		if (playback.CanAct(dkBUY))
			playback.RequestAction(taDECLINE);
		break;
	// In jail with a Get Out of Jail Free card: U uses it (then R rolls as usual).
	case GLFW_KEY_U:
		if (playback.JailCardChoice())
			playback.RequestAction(taUSE_JAIL_CARD);
		break;
	// After the game: the stats, or the final board.
	case GLFW_KEY_H:
		if (playback.gameOver && playback.stats.ready)
			statsHidden = !statsHidden;
		break;
	case GLFW_KEY_ESCAPE:
		// Backs out of one thing at a time: a half-made trade line, trade mode (the draft is kept), the
		// deal's card, build mode, and only then the game. Picking a property to swap comes first.
		if (playback.SwapPicking())
			playback.SetSwapPicking(false);
		else if (tradeMode && tradePicking)
		{
			tradePicking = false;
			tradeMoneyDraft.clear();
		}
		else if (tradeMode)
			tradeMode = false;
		else if (tradeCardOpen)
			tradeCardOpen = false;
		else if (playback.BuildMode())
			playback.SetBuildMode(false);
		else
			quitRequested = true;
		break;
	default:				break;
	}
}

void Overlay::Draw(Canvas2D& draw, Client& client, const Playback& playback, const Input& input)
{
	draw.SetArea(1600.0f, 900.0f);

	EnterLockWrapper(client.game.lock);
	PlaceTokens(client, playback);
	if (StatsShowing(playback))
	{
		// The game is over: the tokens and dice make way for how it went.
		DrawHeatmap(draw, playback);
		DrawMoneyGraph(draw, client, playback, input, Hover::NONE == hover.kind);
	}
	else
	{
		DrawBuildShade(draw, client, playback);
		DrawSwapShade(draw, client, playback);
		DrawDice(draw, playback);
		DrawTokens(draw, client);
		DrawBuildBadges(draw, client, playback);
		DrawMoneyFloats(draw, client, playback);
	}
	LeaveLockWrapper(client.game.lock);

	DrawCard(draw, playback);
	EnterLockWrapper(client.game.lock);
	DrawBuyChoice(draw, client, playback);
	DrawRentChoice(draw, client, playback);
	DrawDebtCard(draw, client, playback);
	DrawJailCardChoice(draw, playback);
	DrawAuction(draw, client, playback, bidDraft);
	if (!playback.card.visible && !playback.ChoiceShowing() && !playback.AuctionShowing())
	{
		DrawTradeCard(draw, client, playback);
		DrawTradeDraft(draw, client, playback);
	}
	if (nullptr != lastPanel && !playback.card.visible && !playback.ChoiceShowing() && !playback.AuctionShowing())
		DrawTradeMarks(draw, client, playback, *lastPanel);
	LeaveLockWrapper(client.game.lock);
	if (playback.NeedsColor())
		DrawColorPicker(draw, playback);
	else if (playback.NeedsName())
		DrawNameEntry(draw, playback, nameDraft, client.players[client.myIndex]->color);
	if (NeedsAddress(client))
		DrawAddressEntry(draw, playback, addressDraft, addressProblem);
	else
		DrawConnecting(draw, client, playback);
	DrawJoinRefused(draw, playback);
	DrawButtons(draw, input);
	chat.Draw(draw, playback.now);

	EnterLockWrapper(client.game.lock);
	DrawTooltip(draw, client, playback, input);
	LeaveLockWrapper(client.game.lock);
}

void Overlay::DrawButtons(Canvas2D& draw, const Input& input)
{
	const Font& small = draw.nameFonts[0];
	const Font& large = draw.largeFont;
	const float badge = 14.0f;
	const float badgeGap = 5.0f;

	// A button's label with its key in a small badge after it, the pair centered on centerX.
	auto drawLabel = [&](const Button& b, const Font& font, float centerX, float baseline,
		const glm::vec4& ink, const glm::vec4& badgeFill, const glm::vec4& badgeInk)
	{
		float labelW = static_cast<float>(font.MeasureText(b.label));
		float total = labelW + (0 != b.key ? badgeGap + badge : 0.0f);
		float x = centerX - total / 2;
		draw.text.DrawString(IDENTITY, font, b.label, x, baseline, ink);
		if (0 == b.key)
			return;
		float bx = x + labelW + badgeGap;
		float by = baseline + (font.Ascender() - badge) / 2;
		draw.DrawRect(IDENTITY, bx, by, badge, badge, badgeFill, 1.0f, badgeInk, 3.0f);
		draw.text.DrawString(IDENTITY, small, std::string(1, b.key), bx + badge / 2, by + (badge - small.Ascender()) / 2,
			badgeInk, TextRenderer::CENTER);
	};

	for (size_t i = 0; i < buttons.size(); ++i)
	{
		const Button& b = buttons[i];
		bool hot = (Hover::BUTTON == hover.kind && hover.index == static_cast<int>(i));
		bool held = hot && input.down && pressedButton == static_cast<int>(i);

		if (bTRADE_REMOVE == b.id)
		{
			// A small x at the end of a line in the deal being put together.
			const glm::vec2 c(b.x + b.w / 2, b.y + b.h / 2);
			draw.DrawCircle(IDENTITY, c.x, c.y, b.w, hot ? LOSS : TAKEN_GRAY, 0.0f, INK);
			const float r = b.w * 0.2f;
			draw.DrawLine(IDENTITY, c + glm::vec2(-r, -r), c + glm::vec2(r, r), 2.0f, WHITE);
			draw.DrawLine(IDENTITY, c + glm::vec2(-r, r), c + glm::vec2(r, -r), 2.0f, WHITE);
		}
		else if (bCARD_OK == b.id || bNAME_OK == b.id || bBUY == b.id || bDECLINE == b.id || bBID == b.id
			|| bPAY_RENT == b.id || bSWAP == b.id || bSWAP_BACK == b.id || bBANKRUPT == b.id || bUSE_JAIL_CARD == b.id || bSTATS == b.id
			|| bTRADE_ACCEPT == b.id || bTRADE_REJECT == b.id || bTRADE_HIDE == b.id
			|| bTRADE_PROPOSE == b.id || bTRADE_CANCEL == b.id)
		{
			// On a paper card: a solid green button (slate for passing or putting off, red for rejecting),
			// gray while it can't be pressed.
			const bool slate = (bDECLINE == b.id || bTRADE_HIDE == b.id || bTRADE_CANCEL == b.id || bSWAP_BACK == b.id || bSTATS == b.id);
			const glm::vec4 base = slate ? PASS_BUTTON : (bTRADE_REJECT == b.id || bBANKRUPT == b.id ? LOSS : BUTTON);
			glm::vec4 fill = !b.enabled ? TAKEN_GRAY
				: (held ? base * 0.8f : (hot ? glm::min(base * 1.18f, glm::vec4(1.0f)) : base));
			fill.a = 1.0f;
			draw.DrawRect(IDENTITY, b.x, b.y, b.w, b.h, fill, 0.0f, INK, 4.0f);
			drawLabel(b, large, b.x + b.w / 2, b.y + (b.h - large.Ascender()) / 2, WHITE, WHITE, INK);
		}
		else if (bCOLOR == b.id)
		{
			// A round swatch, ringed under the mouse; grayed out and crossed through once someone has it.
			const glm::vec2 c(b.x + b.w / 2, b.y + b.h / 2);
			const float d = held ? b.w - 4.0f : b.w;
			if (b.taken)
			{
				glm::vec4 gray(glm::mix(glm::vec3(PlayerColor(b.color)), glm::vec3(TAKEN_GRAY), 0.8f), 1.0f);
				draw.DrawCircle(IDENTITY, c.x, c.y, d, gray, 1.5f, CARD_MUTED);
				const float r = d * 0.28f;
				draw.DrawLine(IDENTITY, c + glm::vec2(-r, -r), c + glm::vec2(r, r), 2.5f, CARD_MUTED);
				draw.DrawLine(IDENTITY, c + glm::vec2(-r, r), c + glm::vec2(r, -r), 2.5f, CARD_MUTED);
			}
			else
			{
				if (hot)
					draw.DrawCircle(IDENTITY, c.x, c.y, d + 10.0f, glm::vec4(0.0f), 2.5f, INK);
				draw.DrawCircle(IDENTITY, c.x, c.y, d, PlayerColor(b.color), 1.5f, INK);
			}

			// Its number, underneath.
			const float by = b.y - 8.0f - badge;
			const float bx = c.x - badge / 2;
			const glm::vec4 badgeInk = b.taken ? CARD_MUTED : INK;
			draw.DrawRect(IDENTITY, bx, by, badge, badge, PAPER, 1.0f, badgeInk, 3.0f);
			draw.text.DrawString(IDENTITY, small, std::string(1, b.key), c.x, by + (badge - small.Ascender()) / 2,
				badgeInk, TextRenderer::CENTER);
		}
		else if (bCHAT == b.id || bSOUND == b.id)
		{
			// A small tile: the speech bubble or speaker, then its key. Chat's stays lit while chat is open.
			bool lit = hot || (bCHAT == b.id && chat.IsOpen());
			glm::vec4 fill = !b.enabled ? ACTION_DISABLED : (held ? ACTION_HELD : (lit ? ACTION_HOT : ACTION_FILL));
			glm::vec4 ink = b.enabled ? ACTION_INK : ACTION_INK_DISABLED;
			draw.DrawRect(IDENTITY, b.x, b.y, b.w, b.h, fill, 1.0f, b.enabled ? ACTION_EDGE : ACTION_EDGE_DISABLED, 5.0f);

			Pen::Style style;
			style.maxScale = 1.0f;
			style.lineUnits = 2.4f;
			style.minLinePx = 1.5f;
			Pen pen(draw, IDENTITY, b.x + 6.0f, b.y + 4.0f, 24.0f, b.h - 8.0f, glm::vec2(30, 24), ink, style);
			if (bSOUND == b.id)
				DrawSpeakerIcon(pen, b.index);
			else
				DrawSpeechBubbleIcon(pen);

			float bx = b.x + b.w - 6.0f - badge;
			float by = b.y + (b.h - badge) / 2;
			draw.DrawRect(IDENTITY, bx, by, badge, badge, b.enabled ? ACTION_BADGE : ACTION_DISABLED, 1.0f, ink, 3.0f);
			draw.text.DrawString(IDENTITY, small, std::string(1, b.key), bx + badge / 2, by + (badge - small.Ascender()) / 2,
				ink, TextRenderer::CENTER);
		}
		else
		{
			// In the panel: an icon over the label, on a dark tile that lightens under the mouse.
			glm::vec4 fill = !b.enabled ? ACTION_DISABLED : (held ? ACTION_HELD : ((hot || b.lit) ? ACTION_HOT : ACTION_FILL));
			glm::vec4 ink = b.enabled ? ACTION_INK : ACTION_INK_DISABLED;
			glm::vec4 edge = !b.enabled ? ACTION_EDGE_DISABLED : (b.lit ? ACTION_ON_EDGE : ACTION_EDGE);
			draw.DrawRect(IDENTITY, b.x, b.y, b.w, b.h, fill, b.lit ? 2.0f : 1.0f, edge, 6.0f);

			const float labelY = b.y + 9.0f;
			drawLabel(b, small, b.x + b.w / 2, labelY, ink, b.enabled ? ACTION_BADGE : ACTION_DISABLED, ink);

			Pen::Style style;
			style.maxScale = 1.0f;
			style.lineUnits = 2.0f;
			style.minLinePx = 1.5f;
			const float iconBottom = labelY + small.LineHeight() + 2.0f;
			const float iconTop = b.y + b.h - 7.0f;
			Pen pen(draw, IDENTITY, b.x + 10.0f, iconBottom, b.w - 20.0f, iconTop - iconBottom,
				Icon::DICE == b.icon ? glm::vec2(58, 36) : glm::vec2(50, 36), ink, style);
			if (Icon::DICE == b.icon)
				DrawDiceIcon(pen);
			else if (Icon::END_TURN == b.icon)
				DrawEndTurnIcon(pen);
			else if (Icon::BUILD == b.icon)
				DrawBuildIcon(pen);
			else if (Icon::TRADE == b.icon)
				DrawTradeIcon(pen);
		}
	}
}

void Overlay::DrawBuildShade(Canvas2D& draw, Client& client, const Playback& playback)
{
	if (!playback.BuildMode() || !playback.CanAct())
		return;
	for (uint8_t slot = 0; slot < 40; ++slot)
	{
		const bool mortgage = CanDo(client, playback, slot, BuildKind::MORTGAGE) || CanDo(client, playback, slot, BuildKind::UNMORTGAGE);
		const bool build = CanDo(client, playback, slot, BuildKind::BUILD) || CanDo(client, playback, slot, BuildKind::SELL);
		if (shiftHeld ? mortgage : (build || mortgage))
			continue;
		glm::vec4 r = BoardRenderer::SlotBounds(slot);
		draw.DrawRect(IDENTITY, r.x, r.y, r.z, r.w, BUILD_SHADE, 0.0f);
	}
}

void Overlay::DrawSwapShade(Canvas2D& draw, Client& client, const Playback& playback)
{
	if (!playback.SwapPicking())
		return;
	const std::vector<uint8_t> choices = client.game.board.SwapChoices(playback.Me());
	for (uint8_t slot = 0; slot < 40; ++slot)
	{
		if (std::find(choices.begin(), choices.end(), slot) != choices.end())
			continue;
		glm::vec4 r = BoardRenderer::SlotBounds(slot);
		draw.DrawRect(IDENTITY, r.x, r.y, r.z, r.w, BUILD_SHADE, 0.0f);
	}
}

void Overlay::DrawBuildBadges(Canvas2D& draw, Client& client, const Playback& playback)
{
	if (!playback.BuildMode() || !playback.CanAct())
		return;
	const float arm = BUILD_BADGE * 0.27f;
	const Font& font = draw.nameFonts[0];
	for (uint8_t slot = 0; slot < 40; ++slot)
	{
		if (shiftHeld)
		{
			// Mortgaging: a red $ to mortgage, a green $ to pay it off.
			const bool mortgage = CanDo(client, playback, slot, BuildKind::MORTGAGE);
			if (!mortgage && !CanDo(client, playback, slot, BuildKind::UNMORTGAGE))
				continue;
			glm::vec2 c = BoardRenderer::SlotCenter(slot) + BoardRenderer::SlotInward(slot) * BUILD_BADGE_INWARD;
			draw.DrawCircle(IDENTITY, c.x, c.y, BUILD_BADGE, mortgage ? SELL_GO : BUILD_GO, 1.5f, INK);
			if (font.IsLoaded())
				draw.text.DrawString(IDENTITY, font, "$", c.x, c.y - font.Ascender() / 2, WHITE, TextRenderer::CENTER);
			continue;
		}
		bool canBuild = CanDo(client, playback, slot, BuildKind::BUILD);
		bool canSell = CanDo(client, playback, slot, BuildKind::SELL);
		if (!canBuild && !canSell)
			continue;

		// Toward the board's middle from the square's middle; side by side along the row if it has both.
		glm::vec2 inward = BoardRenderer::SlotInward(slot);
		glm::vec2 along(std::abs(inward.y), std::abs(inward.x));
		glm::vec2 at = BoardRenderer::SlotCenter(slot) + inward * BUILD_BADGE_INWARD;
		float spread = (canBuild && canSell) ? BUILD_BADGE / 2 + 2.0f : 0.0f;
		if (canBuild)
		{
			glm::vec2 c = at - along * spread;
			draw.DrawCircle(IDENTITY, c.x, c.y, BUILD_BADGE, BUILD_GO, 1.5f, INK);
			draw.DrawLine(IDENTITY, c - glm::vec2(arm, 0.0f), c + glm::vec2(arm, 0.0f), 2.5f, WHITE);
			draw.DrawLine(IDENTITY, c - glm::vec2(0.0f, arm), c + glm::vec2(0.0f, arm), 2.5f, WHITE);
		}
		if (canSell)
		{
			glm::vec2 c = at + along * spread;
			draw.DrawCircle(IDENTITY, c.x, c.y, BUILD_BADGE, SELL_GO, 1.5f, INK);
			draw.DrawLine(IDENTITY, c - glm::vec2(arm, 0.0f), c + glm::vec2(arm, 0.0f), 2.5f, WHITE);
		}
	}
}

// A held card (a Get Out of Jail Free), hovered in the panel: a small card in its pile's color with its
// text and who holds it.
void Overlay::DrawHeldCardTip(Canvas2D& draw, Client& client, const Input& input)
{
	const Player* holder = (hover.index >= 0 && hover.index < MAX_PLAYERS) ? client.players[hover.index] : nullptr;
	if (nullptr == holder || hover.card < 0 || hover.card >= static_cast<int>(holder->inventory.cards.size()))
		return;
	const Card* card = *std::next(holder->inventory.cards.begin(), hover.card);

	const Font& large = draw.largeFont;
	const Font& small = draw.nameFonts[0];
	const float w = PROPERTY_CARD_W;
	const float pad = 10.0f;
	const float inner = w - 2 * pad;
	const float band = large.LineHeight() + 12.0f;
	const std::string title = (sCHANCE == card->deck) ? "CHANCE" : (sCOMMUNITY_CHEST == card->deck ? "COMMUNITY CHEST" : "CARD");
	const std::vector<std::string> lines = small.WrapText(card->message, static_cast<int>(inner));
	const float row = 15.0f;
	const float h = band + pad + lines.size() * row + 9.0f + row + pad;

	glm::vec2 corner = PlaceTooltip(input.mouse, glm::vec2(w, h));
	const float left = corner.x, top = corner.y + h;
	draw.DrawRect(IDENTITY, left, corner.y, w, h, PAPER, 1.5f, INK, 5.0f);
	draw.DrawRect(IDENTITY, left, top - band, w, band, CardColor(card->deck), 1.5f, INK, 5.0f);
	draw.text.DrawString(IDENTITY, large, title, left + w / 2, top - band + (band - large.Ascender()) / 2, WHITE,
		TextRenderer::CENTER);

	float y = top - band - pad - small.Ascender();
	for (const std::string& line : lines)
	{
		draw.text.DrawString(IDENTITY, small, line, left + pad, y, INK);
		y -= row;
	}
	draw.DrawRect(IDENTITY, left + pad, y + row - 3.0f, inner, 1.0f, CARD_RULE, 0.0f);
	y -= 9.0f;
	draw.DrawRect(IDENTITY, left + pad, y - 1.0f, 9.0f, 9.0f, PlayerColor(holder->color), 0.0f);
	draw.text.DrawString(IDENTITY, small, "Held by " + holder->name, left + pad + 14.0f, y, INK);
}

void Overlay::DrawTooltip(Canvas2D& draw, Client& client, const Playback& playback, const Input& input)
{
	if (Hover::PANEL_CARD == hover.kind)
	{
		DrawHeldCardTip(draw, client, input);
		return;
	}
	if (Hover::BUTTON == hover.kind && hover.index < static_cast<int>(buttons.size()) && bSOUND == buttons[hover.index].id)
	{
		const SoundPlayer& sounds = playback.sounds;
		DrawTextTip(draw, input.mouse, sounds.Muted() ? std::string("Sound off") : "Volume " + std::to_string(sounds.Volume()) + "%",
			sounds.Muted() ? "Click to turn it on" : "Click to mute, scroll to change");
		return;
	}
	if (Hover::BOARD_SLOT != hover.kind && Hover::PANEL_PROPERTY != hover.kind)
		return;
	if (hover.index < 0 || hover.index >= 40)
		return;

	Slot& s = client.game.board.slots[hover.index];
	if (sNONE == s.type)
		return;
	if (Hover::BOARD_SLOT == hover.kind && StatsShowing(playback))
	{
		uint64_t all = 0;
		for (uint32_t n : playback.stats.landings)
			all += n;
		const uint32_t n = playback.stats.landings[hover.index];
		char share[32];
		snprintf(share, sizeof(share), "%.1f%%", all > 0 ? 100.0 * n / all : 0.0);
		DrawTextTip(draw, input.mouse, nullptr != s.property ? s.property->name : s.GetString(),
			"Landed on " + Commas(n) + (1 == n ? " time" : " times") + ", " + share + " of all landings");
		return;
	}
	if (nullptr != s.property)	// a property square, or Warden's Jail
	{
		// In build mode: what a click would do here, or why nothing can be done.
		std::vector<CardNote> notes;
		if (playback.SwapPicking())
		{
			const Property* landed = client.game.board.slots[playback.decisionSlot].property;
			if (s.property->owner == playback.Me() && client.game.board.Swappable(s.property) && nullptr != landed)
				notes.push_back({ "Click: give this for " + landed->name, BUILD_GO });
			else if (s.property->owner == playback.Me())
				notes.push_back({ "Part of a monopoly, so it can't be swapped.", CARD_MUTED });
		}
		else if (playback.BuildMode() && playback.CanAct())
		{
			const Property& p = *s.property;
			const Player* me = client.players[client.myIndex];
			uint8_t slot = static_cast<uint8_t>(hover.index);
			std::string whyNot = client.game.board.BuildProblem(me, slot, BuildKind::BUILD);
			bool canSell = client.game.board.BuildProblem(me, slot, BuildKind::SELL).empty();
			if (whyNot.empty())
			{
				std::string what = (HOTEL_LEVEL - 1 == p.houseLevel) ? "a hotel" : "the " + Ordinal(p.houseLevel + 1) + " house";
				notes.push_back({ "Click: build " + what + " for $" + std::to_string(p.houseCost), BUILD_GO });
			}
			if (canSell)
			{
				std::string what = (HOTEL_LEVEL == p.houseLevel) ? "the hotel" : "a house";
				notes.push_back({ "Right-click: sell " + what + " for $" + std::to_string(p.houseCost / 2), SELL_GO });
			}
			const bool inDebt = playback.DebtShowing();
			if (inDebt)
				notes.clear();	// no building while in debt; selling is below
			if (inDebt && canSell)
			{
				std::string what = (HOTEL_LEVEL == p.houseLevel) ? "the hotel" : "a house";
				notes.push_back({ "Right-click: sell " + what + " for $" + std::to_string(p.houseCost / 2), SELL_GO });
			}
			const std::string noMortgage = client.game.board.BuildProblem(me, slot, BuildKind::MORTGAGE);
			const std::string noPayOff = client.game.board.BuildProblem(me, slot, BuildKind::UNMORTGAGE);
			if (noMortgage.empty())
				notes.push_back({ "Shift-click: mortgage for $" + std::to_string(p.mortgage), SELL_GO });
			else if (noPayOff.empty() && !inDebt)
				notes.push_back({ "Shift-click: pay off the mortgage for $" + std::to_string(UnmortgageCost(p.mortgage)), BUILD_GO });
			if (notes.empty() && p.owner == me && client.game.board.mortgages)
				notes.push_back({ p.mortgaged ? noPayOff : noMortgage, CARD_MUTED });
			else if (notes.empty())
				notes.push_back({ inDebt ? "You can't build while you're in debt." : whyNot, CARD_MUTED });
		}
		DrawPropertyCard(draw, *s.property, [&](glm::vec2 size) { return PlaceTooltip(input.mouse, size); }, notes);
		return;
	}

	// Any other square: just its name.
	const Font& large = draw.largeFont;
	const float pad = 8.0f;
	std::string title = s.GetString();
	float w = static_cast<float>(large.MeasureText(title)) + 2 * pad;
	float h = large.LineHeight() + 2 * pad;
	glm::vec2 corner = PlaceTooltip(input.mouse, glm::vec2(w, h));
	draw.DrawRect(IDENTITY, corner.x, corner.y, w, h, PAPER, 1.0f, INK, 4.0f);
	draw.text.DrawString(IDENTITY, large, title, corner.x + pad, corner.y + h - pad - large.Ascender(), INK);
}

void Overlay::PlaceTokens(Client& client, const Playback& playback)
{
	const double now = playback.now;
	auto glide = [now](const Slide& s)
	{
		float t = static_cast<float>(std::clamp((now - s.start) / SLIDE_TIME, 0.0, 1.0));
		return s.from + (s.to - s.from) * EaseInOut(t);
	};

	for (int seat = 0; seat < MAX_PLAYERS; ++seat)
	{
		const Player* p = client.players[seat];
		Slide& slide = slides[seat];
		if (!OnBoard(p))
		{
			slide.placed = false;
			continue;
		}

		const Playback::Move& m = playback.moves[seat];
		if (m.active && m.duration > 0.0 && now < m.start + m.duration)
		{
			// Stepping: hop from its place among the tokens it's leaving to its place among the ones it's joining.
			float t = static_cast<float>(std::max(0.0, (now - m.start) / m.duration));
			glm::vec2 from = BoardRenderer::SlotCenter(m.from) + TokenOffset(client, m.from, seat, seat);
			glm::vec2 to = BoardRenderer::SlotCenter(m.to) + TokenOffset(client, m.to, seat);
			glm::vec2 pos = from + (to - from) * EaseInOut(t);
			pos.y += HOP_HEIGHT * std::sin(3.14159265f * t);
			positions[seat] = pos;

			// It comes to rest where the hop ends.
			slide = { true, to, to, 0.0 };
			continue;
		}

		// Resting: if its spot on the square has changed (someone arrived or left), glide there from wherever it is now.
		glm::vec2 target = BoardRenderer::SlotCenter(p->slot) + TokenOffset(client, p->slot, seat);
		if (!slide.placed)
			slide = { true, target, target, 0.0 };
		else if (target != slide.to)
			slide = { true, glide(slide), target, now };
		positions[seat] = glide(slide);
	}
}

void Overlay::DrawTokens(Canvas2D& draw, Client& client)
{
	for (int seat = 0; seat < MAX_PLAYERS; ++seat)
	{
		const Player* p = client.players[seat];
		if (OnBoard(p))
			draw.DrawCircle(IDENTITY, positions[seat].x, positions[seat].y, TOKEN, PlayerColor(p->color), 1.5f, INK);
	}
}

void Overlay::DrawMoneyFloats(Canvas2D& draw, Client& client, const Playback& playback)
{
	// Forget floats that have finished.
	const double now = playback.now;
	anchors.erase(std::remove_if(anchors.begin(), anchors.end(),
		[now](const FloatAnchor& a) { return now - a.start >= Playback::FLOAT_TIME; }), anchors.end());

	const Font& font = draw.largeFont;
	for (const Playback::MoneyFloat& f : playback.floats)
	{
		float age = static_cast<float>((playback.now - f.start) / Playback::FLOAT_TIME);
		if (age < 0.0f || age >= 1.0f)
			continue;
		float alpha = (age < 0.5f) ? 1.0f : 1.0f - (age - 0.5f) * 2.0f;

		// Pinned to where it appeared: above the token if it was on that square, otherwise above the square.
		// The token is free to move on without taking the float with it.
		auto anchor = std::find_if(anchors.begin(), anchors.end(),
			[&f](const FloatAnchor& a) { return a.player == f.player && a.start == f.start; });
		if (anchor == anchors.end())
		{
			const Player* p = client.players[f.player];
			glm::vec2 at = (OnBoard(p) && p->slot == f.slot) ? positions[f.player] : BoardRenderer::SlotCenter(f.slot);
			anchors.push_back({ f.player, f.start, at });
			anchor = anchors.end() - 1;
		}
		glm::vec2 c = anchor->at;

		std::string label = (f.delta < 0 ? "-$" : "+$") + std::to_string(f.delta < 0 ? -static_cast<int64_t>(f.delta) : f.delta);
		glm::vec4 color = f.delta < 0 ? LOSS : GAIN;
		color.a = alpha;
		draw.text.DrawString(IDENTITY, font, label, c.x, c.y + TOKEN + 24.0f * age, color, TextRenderer::CENTER);
	}
}
