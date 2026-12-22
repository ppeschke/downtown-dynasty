#include "glad/glad.h"
#include "PlayerPanel.h"
#include "Client.h"
#include "Player.h"
#include "Palette.h"
#include "Playback.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace
{
	constexpr float W				= static_cast<float>(PlayerPanel::WIDTH);
	constexpr float H				= static_cast<float>(PlayerPanel::HEIGHT);
	constexpr float ROW_H			= 92.0f;				// MAX_PLAYERS rows fill the top 736 pixels
	constexpr float FOOTER_H		= H - MAX_PLAYERS * ROW_H;	// 164: turn actions and game log
	constexpr float ACTIONS_W		= 340.0f;				// the turn action buttons
	constexpr float MARGIN			= 16.0f;
	constexpr float ACTION_BUTTON_W	= 70.0f;				// side by side, MARGIN in from each edge
	constexpr float ACTION_BUTTON_H	= 64.0f;
	constexpr int ACTION_BUTTONS	= 4;					// Roll, End Turn, Build, Trade
	constexpr float ACTION_BUTTON_GAP = (ACTIONS_W - 2 * MARGIN - ACTION_BUTTONS * ACTION_BUTTON_W) / (ACTION_BUTTONS - 1);
	constexpr float ACTION_BUTTON_Y	= 62.0f;				// bottom edge; the top sits under the title
	constexpr float CHAT_BUTTON_W	= 52.0f;				// at the right end of the game log's title row
	constexpr float CHAT_BUTTON_H	= 24.0f;

	// One player row, left to right
	constexpr float SWATCH_X		= 18.0f;
	constexpr float SWATCH_SIZE		= 12.0f;
	constexpr float NAME_X			= 40.0f;
	constexpr float LINE1			= 36.0f;				// first baseline, down from the top of the row
	constexpr float LINE2			= 62.0f;				// second baseline
	constexpr float CARD_W			= 14.0f;
	constexpr float CARD_H			= 16.0f;
	constexpr float CARD_GAP		= 4.0f;
	constexpr float MONEY_RIGHT		= 272.0f;				// money and property count are right-aligned here
	constexpr float STRIP_X			= 292.0f;				// the ownership strip runs from here to W - MARGIN
	constexpr float BOX_MAX			= 10.0f;				// largest box in the strip; smaller if there are many squares
	constexpr float BOX_GAP			= 2.0f;

	constexpr float LOG_LINE_H		= 15.0f;
	constexpr int LOG_LINES_SHOWN	= 7;
	constexpr float ACCENT_W		= 4.0f;				// the bar marking whose turn it is

	const glm::vec4 BACKGROUND		(0.07f, 0.09f, 0.13f, 1.0f);
	const glm::vec4 TURN_FILL		(0.11f, 0.14f, 0.21f, 1.0f);
	const glm::vec4 FOOTER_FILL		(0.09f, 0.11f, 0.16f, 1.0f);
	const glm::vec4 LINE			(0.18f, 0.21f, 0.27f, 1.0f);
	const glm::vec4 EMPTY_BOX		(0.30f, 0.34f, 0.42f, 1.0f);
	const glm::vec4 TEXT			(0.92f, 0.94f, 0.96f, 1.0f);
	const glm::vec4 TEXT_MUTED		(0.52f, 0.57f, 0.64f, 1.0f);
	const glm::vec4 MONEY			(0.30f, 0.85f, 0.55f, 1.0f);
	const glm::vec4 DEBT			(0.95f, 0.36f, 0.36f, 1.0f);
	const glm::vec4 BANKRUPT_TAG	(0.95f, 0.36f, 0.36f, 0.20f);
	const glm::vec4 BANKRUPT_DIM	(0.07f, 0.09f, 0.13f, 0.65f);	// BACKGROUND, laid over a row to fade it

	const glm::mat4 IDENTITY(1.0f);

	std::string FormatMoney(int32_t amount)
	{
		if (amount < 0)
			return "-$" + std::to_string(-static_cast<int64_t>(amount));
		return "$" + std::to_string(amount);
	}

	// The size of each box in an ownership strip of n boxes.
	float StripBoxSize(size_t count)
	{
		if (0 == count)
			return 0.0f;
		const float stripWidth = W - MARGIN - STRIP_X;
		const float n = static_cast<float>(count);
		return std::min(BOX_MAX, std::floor((stripWidth - (n - 1) * BOX_GAP) / n));
	}

	// Cuts text down to fit maxWidth, ending in "..." if anything was cut.
	std::string FitText(const Font& font, const std::string& text, float maxWidth)
	{
		if (font.MeasureText(text) <= maxWidth)
			return text;
		std::string cut = text;
		while (!cut.empty() && font.MeasureText(cut + "...") > maxWidth)
			cut.pop_back();
		return cut + "...";
	}
}

bool PlayerPanel::Init(Canvas2D& canvas)
{
	draw = &canvas;
	drawnOnce = false;
	return target.Create(WIDTH, HEIGHT);
}

void PlayerPanel::Shutdown()
{
	target.Destroy();
	draw = nullptr;
}

void PlayerPanel::Update(Client& client, const Playback& playback)
{
	if (!client.panelDirty.exchange(false) && drawnOnce)
		return;
	drawnOnce = true;

	target.Bind();
	draw->SetArea(W, H);
	draw->DrawRect(IDENTITY, 0.0f, 0.0f, W, H, BACKGROUND, 0.0f);

	EnterLockWrapper(client.game.lock);

	// Every square that can be owned, in board order. Nothing here assumes the standard board,
	// so a mod that shuffles it, or makes another square ownable, just changes the strip.
	std::vector<uint8_t> ownable;
	for (uint8_t slot = 0; slot < 40; ++slot)
	{
		if (nullptr != client.game.board.slots[slot].property)
			ownable.push_back(slot);
	}

	stripSlots = ownable;
	stripRows = 0;
	stripBox = StripBoxSize(ownable.size());
	for (uint8_t seat = 0; seat < MAX_PLAYERS; ++seat)
	{
		DrawRow(client, playback, ownable, seat, H - seat * ROW_H);
		if (nullptr != client.players[seat] && !ownable.empty())
			stripRows |= static_cast<uint8_t>(1u << seat);
	}

	DrawFooter(client, playback);
	LeaveLockWrapper(client.game.lock);

	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void PlayerPanel::Present(int x0, int y0, int x1, int y1)
{
	target.BlitTo(x0, y0, x1, y1);
}

PlayerPanel::Box PlayerPanel::ActionButton(int index)
{
	return { MARGIN + index * (ACTION_BUTTON_W + ACTION_BUTTON_GAP), ACTION_BUTTON_Y, ACTION_BUTTON_W, ACTION_BUTTON_H };
}

PlayerPanel::Box PlayerPanel::ChatButton()
{
	return { W - MARGIN - CHAT_BUTTON_W, FOOTER_H - 30.0f, CHAT_BUTTON_W, CHAT_BUTTON_H };
}

PlayerPanel::Box PlayerPanel::SoundButton()
{
	Box b = ChatButton();
	b.x -= b.w + 6.0f;
	return b;
}

PlayerPanel::Box PlayerPanel::ActionStatusArea()
{
	return { MARGIN, 0.0f, ACTIONS_W - 2 * MARGIN, ACTION_BUTTON_Y - 8.0f };
}

PlayerPanel::Box PlayerPanel::RowBox(int seat)
{
	return { 0.0f, H - (seat + 1) * ROW_H, W, ROW_H };
}

PlayerPanel::Box PlayerPanel::MoneyBox(int seat)
{
	const float line1 = H - seat * ROW_H - LINE1;
	return { MONEY_RIGHT - 100.0f, line1 - 6.0f, 106.0f, 26.0f };
}

PlayerPanel::Box PlayerPanel::CardBox(int seat, int index)
{
	const float line2 = H - seat * ROW_H - LINE2;
	return { NAME_X + index * (CARD_W + CARD_GAP), line2 - 4.0f, CARD_W, CARD_H };
}

PlayerPanel::Box PlayerPanel::StripBox(int seat, uint8_t slot) const
{
	for (size_t i = 0; i < stripSlots.size(); ++i)
	{
		if (stripSlots[i] == slot)
		{
			const float bottom = H - (seat + 1) * ROW_H;
			return { STRIP_X + i * (stripBox + BOX_GAP), std::floor(bottom + (ROW_H - stripBox) / 2), stripBox, stripBox };
		}
	}
	return { 0.0f, 0.0f, 0.0f, 0.0f };
}

int PlayerPanel::RowAt(glm::vec2 point) const
{
	if (point.x < 0.0f || point.x >= W || point.y > H || point.y < FOOTER_H)
		return -1;
	int seat = static_cast<int>((H - point.y) / ROW_H);
	return (seat >= 0 && seat < MAX_PLAYERS) ? seat : -1;
}

int PlayerPanel::PropertyAt(glm::vec2 point) const
{
	if (stripSlots.empty() || stripBox <= 0.0f)
		return -1;
	int seat = static_cast<int>((H - point.y) / ROW_H);
	if (point.y > H || seat < 0 || seat >= MAX_PLAYERS || 0 == (stripRows & (1u << seat)))
		return -1;

	// A little slack around the boxes (and across the gaps between them): they're small targets.
	const float slack = 2.0f;
	const float bottom = H - (seat + 1) * ROW_H;
	const float y = std::floor(bottom + (ROW_H - stripBox) / 2);
	if (point.y < y - slack || point.y >= y + stripBox + slack)
		return -1;
	float along = point.x - STRIP_X + BOX_GAP / 2;
	if (along < 0.0f)
		return -1;
	size_t i = static_cast<size_t>(along / (stripBox + BOX_GAP));
	return i < stripSlots.size() ? stripSlots[i] : -1;
}

// Called with game.lock held. `top` is the y of the row's top edge.
void PlayerPanel::DrawRow(Client& client, const Playback& playback, const std::vector<uint8_t>& ownable, uint8_t seat, float top)
{
	TextRenderer& text = draw->text;
	const Font& large = draw->largeFont;
	const Font& small = draw->nameFonts[0];
	const float bottom = top - ROW_H;

	Player* p = client.players[seat];

	// Whose turn it is: a lighter row with a bar in their color
	if (nullptr != p && seat == playback.currentTurn && !playback.gameOver)
	{
		draw->DrawRect(IDENTITY, 0.0f, bottom, W, ROW_H, TURN_FILL, 0.0f);
		draw->DrawRect(IDENTITY, 0.0f, bottom, ACCENT_W, ROW_H, PlayerColor(p->color), 0.0f);
	}
	draw->DrawRect(IDENTITY, 0.0f, bottom, W, 1.0f, LINE, 0.0f);	// separator under the row

	if (nullptr == p)
		return;	// an empty seat

	// Color and name
	const float line1 = top - LINE1;
	const float line2 = top - LINE2;
	draw->DrawRect(IDENTITY, SWATCH_X, line1, SWATCH_SIZE, SWATCH_SIZE, PlayerColor(p->color), 0.0f);
	text.DrawString(IDENTITY, large, p->name, NAME_X, line1, TEXT);
	float nameEnd = NAME_X + large.MeasureText(p->name);
	if (seat == client.myIndex)
	{
		text.DrawString(IDENTITY, small, "(you)", nameEnd + 6.0f, line1, TEXT_MUTED);
		nameEnd += 6.0f + small.MeasureText("(you)");
	}

	// Held cards, one tile each, colored by the pile they came from
	if (p->inventory.cards.empty())
	{
		text.DrawString(IDENTITY, small, "No cards", NAME_X, line2, TEXT_MUTED);
	}
	else
	{
		float x = NAME_X;
		for (const Card* card : p->inventory.cards)
		{
			draw->DrawRect(IDENTITY, x, line2 - 4.0f, CARD_W, CARD_H, CardColor(card->deck), 0.0f);
			// "?" Chance or "C" Community Chest for a jail card; "T" for a Tradesky card (Crazy Cards)
			const char* mark = (cnTradesky == card->nature) ? "T" : (sCHANCE == card->deck ? "?" : "C");
			text.DrawString(IDENTITY, small, mark, x + CARD_W / 2, line2, TEXT, TextRenderer::CENTER);
			x += CARD_W + CARD_GAP;
		}
	}

	// Money and how many squares they own
	int32_t money = p->inventory.money;
	text.DrawString(IDENTITY, large, FormatMoney(money), MONEY_RIGHT, line1, money < 0 ? DEBT : MONEY, TextRenderer::RIGHT);

	int owned = 0;
	for (uint8_t slot : ownable)
	{
		if (client.game.board.slots[slot].property->owner == p)
			++owned;
	}
	text.DrawString(IDENTITY, small, std::to_string(owned) + (1 == owned ? " prop" : " props"),
		MONEY_RIGHT, line2, TEXT_MUTED, TextRenderer::RIGHT);

	// Ownership strip: one box per ownable square, filled in the property's color if this player owns it.
	if (!ownable.empty())
	{
		const float box = StripBoxSize(ownable.size());
		const float y = std::floor(bottom + (ROW_H - box) / 2);
		float x = STRIP_X;
		for (uint8_t slot : ownable)
		{
			const Property* prop = client.game.board.slots[slot].property;
			if (prop->owner == p)
			{
				glm::vec4 c = PropertyColor(prop->color);
				draw->DrawRect(IDENTITY, x, y, box, box, prop->mortgaged ? Muted(c) : c, 0.0f);
			}
			else
			{
				draw->DrawRect(IDENTITY, x, y, box, box, BACKGROUND, 1.0f, EMPTY_BOX);
			}
			x += box + BOX_GAP;
		}
	}

	// Out of the game: fade the row, then tag it
	if (p->bankrupt)
	{
		draw->DrawRect(IDENTITY, 0.0f, bottom + 1.0f, W, ROW_H - 1.0f, BANKRUPT_DIM, 0.0f);
		const std::string tag = "BANKRUPT";
		float tagX = nameEnd + 10.0f;
		float tagW = small.MeasureText(tag) + 10.0f;
		draw->DrawRect(IDENTITY, tagX, line1 - 4.0f, tagW, 16.0f, BANKRUPT_TAG, 0.0f);
		text.DrawString(IDENTITY, small, tag, tagX + tagW / 2, line1, DEBT, TextRenderer::CENTER);
	}
}

// Called with game.lock held.
void PlayerPanel::DrawFooter(Client& client, const Playback& playback)
{
	TextRenderer& text = draw->text;
	const Font& small = draw->nameFonts[0];
	const Font& large = draw->largeFont;
	const float titleY = FOOTER_H - 24.0f;
	const float actionsWidth = ACTIONS_W - 2 * MARGIN;
	const float actionsMid = ACTIONS_W / 2;

	draw->DrawRect(IDENTITY, 0.0f, 0.0f, W, FOOTER_H, FOOTER_FILL, 0.0f);
	draw->DrawRect(IDENTITY, ACTIONS_W, 0.0f, 1.0f, FOOTER_H, LINE, 0.0f);	// divider

	// Turn actions: the buttons are drawn live by the overlay (they react to the mouse every frame);
	// under them, one line of status: a refusal from the server, the winner, or who we're waiting for.
	text.DrawString(IDENTITY, small, "TURN ACTIONS", MARGIN, titleY, TEXT);
	const Box status = ActionStatusArea();
	const float statusTop = status.y + status.h;
	if (!playback.notice.empty())
	{
		text.DrawStringBlock(IDENTITY, small, playback.notice, actionsMid, statusTop, actionsWidth, DEBT);
	}
	else if (playback.gameOver)
	{
		std::string result = playback.winner >= 0 ? playback.Name(playback.winner) + " wins!" : "The game is over.";
		text.DrawStringBlock(IDENTITY, large, result, actionsMid, statusTop, actionsWidth, MONEY);
	}
	else if (playback.SwapPicking())
	{
		text.DrawStringBlock(IDENTITY, small, "Swap: click one of your properties (shown on the board) to give for it. Esc to go back.",
			actionsMid, statusTop, actionsWidth, MONEY);
	}
	else if (playback.BuildMode())
	{
		std::string line = "Build mode: click a + to build, right-click a - to sell"
			+ std::string(client.game.board.mortgages ? ", Shift-click to mortgage." : ".") + " B or Esc to finish.";
		if (playback.DebtShowing() && playback.decisionPlayer == client.myIndex)
			line = "You owe $" + std::to_string(playback.decisionAmount) + ". Sell buildings"
				+ std::string(client.game.board.mortgages ? " or mortgage properties (Shift-click)" : "") + " to pay it.";
		text.DrawStringBlock(IDENTITY, small, line, actionsMid, statusTop, actionsWidth, MONEY);
	}
	else if (playback.AuctionShowing())
	{
		const Property* prop = client.game.board.slots[playback.auction.slot].property;
		std::string line = "Auction for " + (nullptr != prop ? prop->name : std::string("a property"))
			+ ". Type a bid, or press Enter to bid $" + std::to_string(playback.NextBid()) + ".";
		if (!playback.CanBid())
			line = "Auction for " + (nullptr != prop ? prop->name : std::string("a property")) + ".";
		text.DrawStringBlock(IDENTITY, small, line, actionsMid, statusTop, actionsWidth, MONEY);
	}
	else if (playback.TradeWaitingOnMe())
	{
		text.DrawStringBlock(IDENTITY, small, playback.Name(playback.trade.proposer) + " proposed a trade with you. Press T to see it.",
			actionsMid, statusTop, actionsWidth, MONEY);
	}
	else if (playback.decisionPlayer >= 0 && playback.decisionPlayer != client.myIndex)
	{
		const std::string who = playback.Name(playback.decisionPlayer);
		const Player* deciding = client.players[playback.decisionPlayer];
		std::string waiting;
		if (nullptr != deciding && !deciding->connected)
			waiting = who + " lost their connection. Waiting for them to come back.";
		else if (dkROLL == playback.decisionKind)
			waiting = "Waiting for " + who + " to roll";
		else if (dkEND_TURN == playback.decisionKind)
			waiting = "Waiting for " + who + " to end their turn";
		else if (dkRENT == playback.decisionKind)
			waiting = "Waiting for " + who + " to pay rent or swap";
		else if (dkDEBT == playback.decisionKind)
			waiting = who + " owes $" + std::to_string(playback.decisionAmount) + ". Waiting for them to raise it";
		else
		{
			const Property* prop = client.game.board.slots[playback.decisionSlot].property;
			waiting = "Waiting for " + who + " to decide on " + (nullptr != prop ? prop->name : std::string("a property"));
		}
		text.DrawStringBlock(IDENTITY, small, waiting, actionsMid, statusTop, actionsWidth, TEXT_MUTED);
	}

	// Game log: the latest lines, newest at the bottom
	const float logX = ACTIONS_W + MARGIN;
	const float logWidth = W - logX - MARGIN;
	text.DrawString(IDENTITY, small, "GAME LOG", logX, titleY, TEXT);
	if (playback.log.empty())
	{
		text.DrawString(IDENTITY, small, "No events yet.", logX, titleY - 24.0f, TEXT_MUTED);
		return;
	}
	size_t shown = std::min(playback.log.size(), static_cast<size_t>(LOG_LINES_SHOWN));
	float y = 14.0f + (shown - 1) * LOG_LINE_H;
	for (size_t i = playback.log.size() - shown; i < playback.log.size(); ++i)
	{
		bool newest = (i + 1 == playback.log.size());
		text.DrawString(IDENTITY, small, FitText(small, playback.log[i], logWidth), logX, y, newest ? TEXT : TEXT_MUTED);
		y -= LOG_LINE_H;
	}
}
