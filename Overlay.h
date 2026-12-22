#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include "common.h"
#include "ChatBox.h"
#include "NetworkMessage.h"

class Canvas2D;
class Client;
class Playback;
class PlayerPanel;

// Draws what moves or reacts to the mouse, every frame, on top of the cached board and panel:
// player tokens, the dice, money floating up from a token, the card that was just drawn,
// the turn action buttons, and the tooltip for whatever the mouse is over.
// Draws in the window's 1600x900 layout space; the board occupies the left 900x900, the panel the rest.
// Use on the window thread, with the window's framebuffer bound and its viewport set.
class Overlay
{
public:
	// What the mouse is over this frame.
	struct Hover
	{
		enum Kind { NONE, BUTTON, BOARD_SLOT, PANEL_PROPERTY, PANEL_CARD };
		Kind kind = NONE;
		int index = -1;		// the button for BUTTON; the board square for BOARD_SLOT and PANEL_PROPERTY; the seat for PANEL_CARD
		int card = -1;		// PANEL_CARD: which of that player's held cards, in the order the panel shows them
	};

	// Hands this frame's keys to whatever is on top, works out what the mouse is over and acts on clicks.
	// Call once a frame, before Draw.
	//
	// Each key goes to the top layer as it stands when that key comes up, so a key typed just after
	// Enter closes the chat goes to the game, not the chat box. From the top:
	//   1. the chat box, while open: takes every key
	//   The server address box, when we weren't given one: takes every key (digits, dots, Ctrl+V, Backspace,
	//      Enter connects, Escape clears, then quits). While connecting, Escape goes back to it.
	//   2. the name entry, once we have a color and until we're named: takes every key (type, Backspace,
	//      Enter sends, Escape clears); chat is still there through its button
	//   M mutes and unmutes the sound from anywhere below here.
	//   3. the color picker, until we have a color: 1-8 pick one, Escape quits; everything else stops here except '/'
	//   4. our drawn card, while it waits: O closes it; everything else stops here except '/'
	//   During an auction (if we can bid), digits, Backspace and Enter go to the bid field before the game
	//   gets them. Escape only clears the field: it never quits while an auction is up.
	//   5. the game: R roll, E end turn, B build mode on/off, P buy / A pass on (or auction) the property we
	//      landed on, '/' open chat, Escape leaves build mode or
	//      else quits. Held-down keys don't repeat these.
	// In build mode, a left-click on a street builds and a right-click sells (press and release on the same square).
	void HandleInput(Client& client, Playback& playback, const Input& input, const PlayerPanel& panel);
	void Draw(Canvas2D& draw, Client& client, const Playback& playback, const Input& input);

	const Hover& Hovered() const { return hover; }
	// The mouse is over something it can click (the window shows a hand).
	bool OverClickable() const { return Hover::BUTTON == hover.kind || overBuildable || overTradeTarget; }
	// Escape reached the game: close the window.
	bool QuitRequested() const { return quitRequested; }

private:
	// A clickable box. Rebuilt every frame from the game's state, so it's never stale.
	enum ButtonId { bROLL, bEND_TURN, bBUILD, bCARD_OK, bCHAT, bCOLOR, bNAME_OK, bBUY, bDECLINE, bBID,
		bTRADE, bTRADE_ACCEPT, bTRADE_REJECT, bTRADE_HIDE, bTRADE_PROPOSE, bTRADE_CANCEL, bTRADE_REMOVE,
		bPAY_RENT, bSWAP, bSWAP_BACK, bBANKRUPT, bUSE_JAIL_CARD, bSTATS, bSOUND, bCONNECT, bCHANGE_ADDRESS };
	enum class Icon { NONE, DICE, END_TURN, BUILD, TRADE, CHAT, SOUND };
	struct Button
	{
		ButtonId id;
		float x, y, w, h;	// layout space
		std::string label;
		char key;			// the key that does the same thing, shown in a badge (0 for none)
		Icon icon;
		bool enabled;
		uint8_t color = 0;	// bCOLOR: the player color it picks
		bool taken = false;	// bCOLOR: someone has it (drawn grayed out and crossed through)
		bool lit = false;	// drawn as if the mouse were over it: a mode it switches on is on
		int index = -1;		// bTRADE_REMOVE: the line in the draft it removes; bSOUND: how many waves to draw, 0 for muted

		bool Contains(glm::vec2 p) const { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
	};

	// A token gliding to its spot on a square when the tokens sharing it change.
	struct Slide
	{
		bool placed = false;	// false until the token is first seen on the board
		glm::vec2 from = glm::vec2(0.0f);
		glm::vec2 to = glm::vec2(0.0f);
		double start = 0.0;
	};

	void Activate(const Button& b, Client& client, Playback& playback);
	void HandleKey(const Input::KeyEvent& ev, Client& client, Playback& playback);
	// Enter or the Bid button during an auction: sends what's typed, or with nothing typed, the next step
	// up. The field clears either way; an amount that can't be sent gets a notice saying why.
	void SubmitBid(Playback& playback);
	// The server address box: connects to what's typed, or says why it can't; and back to it from connecting.
	void SubmitAddress(Client& client);
	void ChangeAddress(Client& client);

	// Trades. The Trade tile or T: closes trade mode or the deal card if either is up; otherwise opens the
	// active deal if we're in it, or else trade mode (putting a deal together in the panel).
	void ToggleTrade(Client& client, Playback& playback);
	bool CanTrade(Client& client, const Playback& playback) const;
	// Something in the panel a click can pick for a trade: a property box, held card or money in a seat's
	// row, or just the row (as the one who gets what's picked).
	struct PanelTarget
	{
		enum Kind { NONE, ROW, MONEY, CARD, PROPERTY };
		Kind kind = NONE;
		int seat = -1;
		int what = -1;		// CARD: the deck; PROPERTY: the square
		bool operator==(const PanelTarget& o) const { return kind == o.kind && seat == o.seat && what == o.what; }
	};
	PanelTarget PanelTargetAt(glm::vec2 point, Client& client, const PlayerPanel& panel) const;
	// A click in trade mode: picks what's given, or with something picked, who gets it.
	void ActOnPanelTarget(const PanelTarget& target, Client& client, Playback& playback);
	void AddToDraft(TradeItem item);
	// Drops lines the game has overtaken (a property that changed hands, a card that's gone).
	void PruneDraft(Client& client);
	void DrawTradeCard(Canvas2D& draw, Client& client, const Playback& playback);
	void DrawTradeDraft(Canvas2D& draw, Client& client, const Playback& playback);
	void DrawTradeMarks(Canvas2D& draw, Client& client, const Playback& playback, const PlayerPanel& panel);

	// Works out where every token is this frame. Called with game.lock held.
	void PlaceTokens(Client& client, const Playback& playback);
	void DrawTokens(Canvas2D& draw, Client& client);
	void DrawMoneyFloats(Canvas2D& draw, Client& client, const Playback& playback);
	void DrawButtons(Canvas2D& draw, const Input& input);
	// Called with game.lock held.
	void DrawTooltip(Canvas2D& draw, Client& client, const Playback& playback, const Input& input);
	// Build mode: a shade over squares we can't do anything with (under the tokens), and + / - badges
	// on the ones we can (over them). Called with game.lock held.
	void DrawBuildShade(Canvas2D& draw, Client& client, const Playback& playback);
	void DrawHeldCardTip(Canvas2D& draw, Client& client, const Input& input);
	// Tradeskys, while we pick a property to give: shades every square we can't give.
	void DrawSwapShade(Canvas2D& draw, Client& client, const Playback& playback);
	void DrawBuildBadges(Canvas2D& draw, Client& client, const Playback& playback);

	std::vector<Button> buttons;
	int pressedButton = -1;		// index of the button the mouse went down on, until it comes up
	Hover hover;
	ChatBox chat;
	bool quitRequested = false;
	bool statsHidden = false;	// after the game: showing the final board instead of the heatmap and graph (H)
	bool StatsShowing(const Playback& playback) const;
	std::string nameDraft;		// what's typed in the name entry; kept after a refusal, to fix
	std::string addressDraft;	// what's typed in the server address box
	std::string addressProblem;	// why it couldn't be used, until something's typed
	std::string bidDraft;		// digits typed in the auction's bid field

	bool tradeCardOpen = false;	// the active deal's card is showing
	bool tradeMode = false;		// putting a deal together
	std::vector<TradeItem> tradeDraft;
	bool tradePicking = false;	// something's picked, waiting for a click on who gets it
	TradeItem tradePick = {};	// ...what, and from whom (`to` isn't set yet)
	int seenShuffles = 0;		// Playback::shuffles when the draft was last moved along with a Land Shuffle
	std::string tradeMoneyDraft;	// digits typed for a picked amount of money
	PanelTarget pressedTarget;	// in trade mode, the panel target the mouse went down on, until it comes up
	PanelTarget hoverTarget;
	bool overTradeTarget = false;	// in trade mode, the mouse is over something a click would use
	const PlayerPanel* lastPanel = nullptr;	// from HandleInput, for drawing the trade marks over the panel
	bool overBuildable = false;	// in build mode, the mouse is over a street it can build or sell on
	int pressedSlot = -1;		// in build mode, the street a mouse button went down on, until it comes up
	int pressedBuild = 0;		// ...the BuildAction it asks for (Shift-click: mortgage or pay off)
	bool shiftHeld = false;		// Shift is down this frame: build mode shows mortgaging
	bool pressedSlotRight = false;	// ...and whether it was the right button (sell)
	int pressedSwap = -1;		// picking a property to swap: the one the mouse went down on (a board square or a strip box)

	Slide slides[MAX_PLAYERS];
	glm::vec2 positions[MAX_PLAYERS] = {};	// each token's center this frame

	// Where each money float appeared. It stays there while the token moves on.
	struct FloatAnchor
	{
		uint8_t player;
		double start;		// identifies the float, with player
		glm::vec2 at;
	};
	std::vector<FloatAnchor> anchors;
};
