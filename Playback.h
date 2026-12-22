#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>
#include "NetworkMessage.h"
#include "Slot.h"
#include "common.h"

class Client;
class Player;
class SoundPlayer;
struct MoneyChanged;

// Plays the server's messages back one at a time, on the window thread. Each event changes the
// client's game state when its turn comes, then holds the queue for a fixed time while it animates,
// so every client shows the game at the same, steady pace however fast the server sent it.
//
// Everything here is used only by the window thread: the overlay and the player panel read it directly.
class Playback
{
public:
	Playback(Client& client, SoundPlayer& sounds);

	SoundPlayer& sounds;		// events start their sounds as they're applied

	// Starts every queued event whose turn has come. `now` is in seconds.
	void Update(double now);
	// Whether we can send a turn action now: it's our decision, nothing is on its way, and no card is waiting.
	// With `kind`, also that it's the decision the server is waiting for (what the buttons enable on).
	bool CanAct() const;
	bool CanAct(DecisionKind kind) const;
	// Sends a turn action if CanAct(). Keys and buttons both come through here. The server checks it
	// again and explains with a notice if it doesn't fit (ending the turn before rolling, say).
	void RequestAction(TurnActionKind action, uint8_t slot = 0);
	// Someone (maybe us) landed on an unowned property, and the server is waiting for them to buy it or pass.
	bool BuyChoiceShowing() const { return decisionPlayer >= 0 && dkBUY == decisionKind && !gameOver; }
	// Tradeskys: someone (maybe us) landed on someone's property and chooses to pay the rent or swap for it.
	bool RentChoiceShowing() const { return decisionPlayer >= 0 && dkRENT == decisionKind && !gameOver; }
	// It's our roll, we're in jail and we hold a Get Out of Jail Free card: we may use it first (taUSE_JAIL_CARD).
	bool JailCardChoice() const;
	// Someone is in debt and raising money (dkDEBT).
	bool DebtShowing() const { return decisionPlayer >= 0 && dkDEBT == decisionKind && !gameOver; }
	// Either of those: the property card is up in the middle of the board.
	bool ChoiceShowing() const { return BuyChoiceShowing() || RentChoiceShowing(); }
	// We chose Swap and are picking which of our properties to give (S, or the Swap button; Esc goes back).
	bool SwapPicking() const { return swapPicking && CanAct(dkRENT); }
	void SetSwapPicking(bool on);
	// Our own drawn card is showing and waiting for OK. CloseCard() dismisses it.
	bool CardWaiting() const { return waitingForCardOk; }
	void CloseCard();

	// We have a seat but no color yet: the color picker is up.
	bool NeedsColor() const;
	// Some player already has this color (as far as playback has got).
	bool ColorTaken(uint8_t color) const;
	// Asks the server for a color, unless it's taken or we're still waiting to hear about the last pick.
	// The answer is a ctCOLORCHANGED for us (we have it) or a notice (pick again).
	void RequestColor(uint8_t color);
	bool ColorPending() const { return colorPending; }

	// We have a color but haven't named ourselves yet: the name entry is up.
	bool NeedsName() const;
	// Sends our name, unless we're still waiting to hear about the last one. The answer is a
	// ctNAMECHANGED for us (it's ours) or a notice (try another).
	void RequestName(const std::string& name);
	bool NamePending() const { return namePending; }

	// Build mode: on our turn, the board shows where we can build (left-click) or sell (right-click).
	// It's switched on and off by the Build button or B, and goes off by itself when our turn ends.
	bool BuildMode() const { return buildMode; }
	void SetBuildMode(bool on);
	// It's our turn and the board can take build clicks: the server is waiting on us, and the last
	// build has been answered.
	bool CanBuild() const { return buildMode && CanAct() && !buildPending; }
	// Asks the server to build or sell on a street, if CanBuild(). The answer is a ctHOUSESCHANGED or a notice.
	void RequestBuild(uint8_t slot, BuildAction action);

	// An auction is open: from its ctAUCTION until its ctAUCTIONENDED.
	bool AuctionShowing() const { return auction.open && !gameOver; }
	// We can bid: we're still in the game, we don't hold the high bid, and our last bid has been answered.
	bool CanBid() const;
	// The bid Enter sends with an empty field: the current one plus BID_STEP.
	int32_t NextBid() const { return auction.highBid + BID_STEP; }
	// Sends a bid if CanBid() and it's above the current bid and within our cash. False if it isn't
	// sendable (the bid field clears). The server answers with a ctAUCTION or a notice.
	bool RequestBid(int32_t amount);
	// Seconds left on the auction's timer as we see it (it restarts with every bid), and that as a share
	// of the full timer, for the bar.
	double AuctionSecondsLeft() const;
	float AuctionFractionLeft() const;

	struct AuctionView
	{
		bool open = false;
		uint8_t slot = 0;
		int8_t highBidder = -1;
		int32_t highBid = 0;
		double endsAt = 0.0;		// playback time the timer runs out, from the server's msLeft
		double length = 0.0;		// the longest msLeft seen in this auction, in seconds: a full bar
	};
	AuctionView auction;

	// Trades. The active deal, as the server last described it; everyone sees it.
	struct TradeView
	{
		bool open = false;
		uint16_t id = 0;
		uint8_t proposer = 0;
		uint8_t involved = 0;	// one bit per seat
		uint8_t accepted = 0;
		uint8_t queued = 0;		// deals waiting behind it
		std::vector<TradeItem> items;
		double endsAt = 0.0;	// playback time it ends by itself
	};
	TradeView trade;

	// Crazy Cards' Land Shuffle: how many there have been, and for the last one, where each square's property
	// went (lastShuffle[old square] = new square). The overlay moves the deal it's putting together along.
	int shuffles = 0;
	uint8_t lastShuffle[40] = {};

	// The names of the settings the game is played with, as the server sent them on joining.
	std::vector<std::string> settingNames;
	bool TradeInvolvesMe() const;
	// The active deal is waiting on our answer.
	bool TradeWaitingOnMe() const;
	double TradeSecondsLeft() const { return std::max(0.0, trade.endsAt - now); }
	// Accept or reject (withdraw, for the proposer) the active deal.
	void RespondToTrade(bool accept);
	bool TradeAnswerPending() const { return tradeAnswerPending; }
	// Sends a deal we put together. The server answers with the deal going active (a ctTRADE from us),
	// a ctTRADEQUEUED, or a notice saying why not.
	void ProposeTradeItems(const std::vector<TradeItem>& items);
	bool TradeProposalPending() const { return tradeProposalPending; }
	// True once, after the server has taken our proposal (so the draft can be cleared).
	bool TakeTradeProposalAccepted();
	// "Alice gives Tennessee Avenue to Bob." for one item. Called with game.lock held, or on the window thread.
	std::string DescribeTradeItem(const TradeItem& item) const;
	// Just the thing: "Tennessee Avenue (with 2 houses)", "$200", "the Chance jail card".
	std::string TradeThing(const TradeItem& item) const;

	// A token's move from one square to the next.
	struct Move
	{
		bool active = false;
		uint8_t from = 0;
		uint8_t to = 0;
		double start = 0.0;
		double duration = 0.0;
	};
	// "+$200" floating up from where a player was standing when their money changed.
	struct MoneyFloat
	{
		uint8_t player;
		uint8_t slot;
		int32_t delta;
		double start;
	};
	struct ShownCard
	{
		bool visible = false;
		bool mine = false;			// ours: it stays until we press O
		uint8_t player = 0;
		SlotType deck = sNONE;
		std::string text;
		double until = 0.0;			// someone else's card closes by itself
	};

	double now = 0.0;
	int8_t currentTurn = -1;		// whose turn it is, as far as playback has got
	int8_t decisionPlayer = -1;		// who the server is waiting for, or -1
	DecisionKind decisionKind = dkROLL;
	uint8_t decisionSlot = 0;		// dkBUY: the property on offer; dkRENT: the one landed on
	uint16_t decisionAmount = 0;	// dkRENT: the rent
	bool decisionAuction = false;	// dkBUY: passing on it puts it up for auction (or else it just stays unowned)
	bool actionPending = false;		// we've sent our action and are waiting for the server
	bool gameOver = false;
	int8_t winner = -1;
	// How the game went (GameStats), which the server sends as it ends.
	struct StatsView
	{
		bool ready = false;
		uint32_t landings[40] = {};
		uint32_t turns = 0;
		uint32_t samples = 0;
		std::vector<std::vector<int32_t>> cash;		// by seat, then sample (NO_MONEY once they're out)
	};
	StatsView stats;
	std::string notice;				// why the server refused our last action
	std::string joinRefusal;		// why the server won't seat us at all (it stays up until we quit)
	std::string seatBusy;			// our seat is connected from somewhere else; we keep trying until we're seated
	double noticeUntil = 0.0;

	uint8_t die1 = 0, die2 = 0;
	int8_t diceOwner = -1;			// who rolled the dice on show, or -1 for none yet
	double diceStart = 0.0;

	Move moves[MAX_PLAYERS];
	std::vector<MoneyFloat> floats;
	ShownCard card;
	std::deque<std::string> log;	// newest last

	static constexpr double FLOAT_TIME = 1.2;
	static constexpr double DICE_TUMBLE_TIME = 0.7;

	// Our own player, or null before we're seated.
	const Player* Me() const;
	// Shows a refusal we worked out ourselves (a bid we won't send), the way a server notice is shown.
	void LocalNotice(const std::string& text);
	// The player's name, or "Player N" if we don't know them yet.
	std::string Name(int index) const;
	// Adds a line to the game log (the panel shows the latest).
	void AddLog(const std::string& line);

private:
	// Applies one message and returns how long to hold the queue for it.
	double Apply(const NetworkMessage& nm, double start);
	double ApplyEvent(const NetworkMessage& nm, double start);
	Player* GetPlayer(int index) const;

	// The sound for money changing hands: ours in full, other people's softer, and one for each payment.
	void PlayMoney(const MoneyChanged& ev, double at);
	// Ticks through the last seconds of an auction.
	void TickAuction();
	float SoundLevel(int player) const;		// how loud something that player does is

	Client& client;
	double ticksDoneTo = 0.0;		// the auction's last tick was for this many seconds left (0: none yet)
	double bankruptAt = -10.0;		// when someone last went bankrupt, so the winner's fanfare can wait for its sound
	double busyUntil = 0.0;
	bool waitingForCardOk = false;
	bool colorPending = false;		// we've asked for a color and haven't heard back
	bool namePending = false;		// we've sent our name and haven't heard back
	bool buildMode = false;
	bool swapPicking = false;
	bool buildPending = false;		// we've asked to build or sell and haven't heard back
	bool bidPending = false;		// we've bid and haven't heard back
	int auctionWonSlot = -1;		// the next owner change for this square is the auction's, already logged
	bool tradeAnswerPending = false;	// we've answered the active deal and haven't heard back
	bool tradeProposalPending = false;	// we've proposed a deal and haven't heard back
	bool tradeProposalAccepted = false;
	std::vector<TradeItem> tradeSettling;	// a completed deal's property moves, already described in the log
};
