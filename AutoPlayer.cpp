#include "AutoPlayer.h"
#include "Board.h"
#include "Property.h"
#include "common.h"
#include <algorithm>

const AIProfile AI_PROFILES[] = {
	//	name				cash on hand	max bid (% of price)	bids at most every (ms)
	{ "Tycoon",				50,				150,					2000 },	// buys nearly everything, overpays at auction
	{ "Speculator",			100,			120,					3000 },	// aggressive, but keeps a little back
	{ "Balanced",			200,			100,					4000 },	// pays face value, no more
	{ "Cautious",			350,			80,						6000 },	// buys only when comfortable, wants a discount
	{ "Bargain Hunter",		400,			90,						5000 },	// rarely pays full price; picks things up at auction instead
	{ "Miser",				500,			60,						8000 },	// hoards cash, bids only for steals
};
const int AI_PROFILE_COUNT = sizeof(AI_PROFILES) / sizeof(AI_PROFILES[0]);

AutoPlayer::AutoPlayer() : Player()
{
	automatic = true;
	connected = true;
	active = true;
	profile = &AI_PROFILES[RandomInt(0, AI_PROFILE_COUNT - 1)];
}

AutoPlayer::~AutoPlayer()
{
}

bool AutoPlayer::WantsToBuy(const Property& prop) const
{
	return inventory.money - static_cast<int32_t>(prop.value) >= profile->cashOnHand;
}

int32_t AutoPlayer::MaxBid(const Property& prop) const
{
	int32_t byProfile = static_cast<int32_t>(prop.value) * profile->bidPercent / 100;
	int32_t spare = inventory.money - profile->cashOnHand;
	return std::max(0, std::min(byProfile, spare));
}

namespace
{
	const int32_t MAX_TRADE_DEFICIT = 50;	// how far behind any one player an AI will let itself get in trades
	const int32_t IMPROVED_RENT_WEIGHT = 5;
	const int32_t JAIL_CARD_VALUE = 50;		// the fine it saves

	int32_t TradeValue(const TradeItem& item, const Board& board)
	{
		switch (item.kind)
		{
		case tiMONEY:
			return item.amount;
		case tiCARD:
			return JAIL_CARD_VALUE;
		case tiPROPERTY:
		{
			const Property* prop = item.what < 40 ? board.slots[item.what].property : nullptr;
			if (nullptr == prop)
				return 0;
			int32_t value = prop->value;
			if (prop->mortgaged)
				value -= UnmortgageCost(prop->mortgage);	// what it would cost to pay off
			if (prop->houseLevel > 0)
				value += prop->houseLevel * prop->houseCost + IMPROVED_RENT_WEIGHT * prop->rents[prop->houseLevel];
			return value;
		}
		}
		return 0;
	}

	// What the deal does to the AI's standing with each other seat, by its own valuation.
	void TradeDeltas(const std::vector<TradeItem>& items, uint8_t seat, const Board& board, int32_t delta[MAX_PLAYERS])
	{
		for (int i = 0; i < MAX_PLAYERS; ++i)
			delta[i] = 0;
		for (const TradeItem& item : items)
		{
			if (item.to == seat && item.from < MAX_PLAYERS)
				delta[item.from] += TradeValue(item, board);
			else if (item.from == seat && item.to < MAX_PLAYERS)
				delta[item.to] -= TradeValue(item, board);
		}
	}
}

bool AutoPlayer::AcceptsTrade(const std::vector<TradeItem>& items, uint8_t seat, const Board& board, std::string& why) const
{
	int32_t delta[MAX_PLAYERS];
	TradeDeltas(items, seat, board, delta);
	for (int i = 0; i < MAX_PLAYERS; ++i)
	{
		if (tradeBalance[i] + delta[i] < -MAX_TRADE_DEFICIT)
		{
			why = "it would be $" + std::to_string(-(tradeBalance[i] + delta[i])) + " behind player " + std::to_string(i + 1);
			return false;
		}
	}

	int32_t paid = 0, received = 0;
	for (const TradeItem& item : items)
	{
		if (tiMONEY != item.kind)
			continue;
		if (item.from == seat)
			paid += item.amount;
		else if (item.to == seat)
			received += item.amount;
	}
	if (paid > received && inventory.money - paid + received < profile->cashOnHand)
	{
		why = "it would leave less than $" + std::to_string(profile->cashOnHand) + " on hand";
		return false;
	}
	return true;
}

int AutoPlayer::ChooseSwap(const Board& board) const
{
	int best = -1;
	for (uint8_t slot : board.SwapChoices(this))
	{
		if (best < 0 || board.slots[slot].property->value < board.slots[best].property->value)
			best = slot;
	}
	return best;
}

void AutoPlayer::RecordTrade(const std::vector<TradeItem>& items, uint8_t seat, const Board& board)
{
	int32_t delta[MAX_PLAYERS];
	TradeDeltas(items, seat, board, delta);
	for (int i = 0; i < MAX_PLAYERS; ++i)
		tradeBalance[i] += delta[i];
}

int AutoPlayer::ChooseRaise(const Board& board, BuildKind& kind) const
{
	int best = -1;
	for (uint8_t i = 0; i < 40; ++i)
	{
		const Property* prop = board.slots[i].property;
		if (nullptr != prop && prop->owner == this && board.BuildProblem(this, i, BuildKind::SELL).empty())
		{
			kind = BuildKind::SELL;
			return i;
		}
	}
	for (uint8_t i = 0; i < 40; ++i)
	{
		const Property* prop = board.slots[i].property;
		if (nullptr == prop || prop->owner != this || !board.BuildProblem(this, i, BuildKind::MORTGAGE).empty())
			continue;
		if (best < 0 || prop->value < board.slots[best].property->value)
			best = i;
	}
	kind = BuildKind::MORTGAGE;
	return best;
}

int AutoPlayer::ChooseUnmortgage(const Board& board) const
{
	int best = -1;
	for (uint8_t i = 0; i < 40; ++i)
	{
		const Property* prop = board.slots[i].property;
		if (nullptr == prop || prop->owner != this || !board.BuildProblem(this, i, BuildKind::UNMORTGAGE).empty())
			continue;
		if (inventory.money - UnmortgageCost(prop->mortgage) < profile->cashOnHand)
			continue;
		if (best < 0 || prop->value > board.slots[best].property->value)
			best = i;
	}
	return best;
}

int AutoPlayer::ChooseBuild(const Board& board) const
{
	return PickBuild(board, this, profile->cashOnHand);
}

int AutoPlayer::PickBuild(const Board& board, const Player* player, int32_t keep)
{
	int best = -1;
	int bestLevel = 0;
	int bestGain = 0;
	for (int i = 0; i < 40; ++i)
	{
		const Property* prop = board.slots[i].property;
		if (nullptr == prop || prop->owner != player)
			continue;
		if (player->inventory.money - static_cast<int32_t>(prop->houseCost) < keep)
			continue;
		if (!board.BuildProblem(player, static_cast<uint8_t>(i), BuildKind::BUILD).empty())
			continue;
		int level = prop->houseLevel;
		int gain = prop->rents[level + 1] - prop->rents[level];
		if (best < 0 || level < bestLevel || (level == bestLevel && gain > bestGain))
		{
			best = i;
			bestLevel = level;
			bestGain = gain;
		}
	}
	return best;
}
