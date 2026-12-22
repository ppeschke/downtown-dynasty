#pragma once
#include <string>
#include <vector>
#include "NetworkMessage.h"
#include "Player.h"
#include "common.h"

class Property;
class Board;
enum class BuildKind;

// An AI player's personality: how it spends. Each AI is given one at random when the server starts
// (two can share one). More traits can be added here as the AI gets more decisions to make.
struct AIProfile
{
	const char* name;
	int32_t cashOnHand;		// it won't spend below this: it buys a property only if it has this much left afterwards
	int bidPercent;			// at auction, it bids up to this percent of the property's printed price
	uint32_t bidEveryMs;	// at auction, it waits at least this long after its last bid (or the opening) to bid again
};

extern const AIProfile AI_PROFILES[];
extern const int AI_PROFILE_COUNT;

class AutoPlayer : public Player
{
public:
	AutoPlayer();
	virtual ~AutoPlayer();

	// Buy this property outright at its printed price? Otherwise it goes to auction.
	bool WantsToBuy(const Property& prop) const;
	// The most it will bid for this property at auction: its profile's share of the printed price,
	// but never so much that it would be left with less than its cash on hand. 0 if it won't bid at all.
	int32_t MaxBid(const Property& prop) const;
	// Where to build the next house: a street where Board::BuildProblem allows it and the house would
	// still leave its cash on hand. The lowest houses first (so sets fill evenly), then the biggest jump in
	// rent. -1 if nowhere. The server asks again after each house, until it says -1.
	int ChooseBuild(const Board& board) const;
	// The same choice for anyone, keeping `keep` in cash (Forced Upgrade uses it for people too, with 0).
	static int PickBuild(const Board& board, const Player* player, int32_t keep);
	// In debt: what to sell or mortgage next (a building first, then the least valuable property), or -1.
	int ChooseRaise(const Board& board, BuildKind& kind) const;
	// A mortgage worth paying off (the most valuable first) that still leaves the profile's cash on hand, or -1.
	int ChooseUnmortgage(const Board& board) const;
	// Tradeskys: the property it gives up in a swap, its least valuable one that can be swapped. -1 if none.
	int ChooseSwap(const Board& board) const;

	// Trades. An AI never proposes one. It values each item: money at face value, a jail card at the jail
	// fine, a property at its price, or if it has houses, its price plus what the houses cost plus
	// IMPROVED_RENT_WEIGHT times its rent now (so it's slow to give up a built-up street). It keeps a running
	// total with each other player across the game (what it got from them minus what it gave them) and
	// rejects a deal that would leave any of those more than MAX_TRADE_DEFICIT behind, or that would take
	// its cash below its cash on hand. `seat` is its own seat. `why` says why not, for the server log.
	bool AcceptsTrade(const std::vector<TradeItem>& items, uint8_t seat, const Board& board, std::string& why) const;
	// The deal went through: add it to the running totals.
	void RecordTrade(const std::vector<TradeItem>& items, uint8_t seat, const Board& board);

	const AIProfile* profile;	// never null: a random one is picked when the AI is created
	int32_t tradeBalance[MAX_PLAYERS] = {};	// per other seat: value received from them minus value given to them
};
