#pragma once
#include "Card.h"
#include "Slot.h"
#include <queue>
#include <cstdint>
#include <string>
#include <vector>
using namespace std;

class Player;

// What build mode does to a property: add or sell back a building, or mortgage it or pay the mortgage off.
enum class BuildKind { BUILD, SELL, MORTGAGE, UNMORTGAGE };

// Paying off a mortgage costs its value plus 10%, rounded up.
inline int32_t UnmortgageCost(uint16_t mortgage) { return mortgage + (mortgage + 9) / 10; }

class Board
{
public:
	Board();
	~Board();

	void SetupBoard();

	// Why `player` can't add (BUILD) or sell back (SELL) one building on `slot`, or an empty string if they can.
	// The property rules and their cash only, not whose turn it is. The server and the client both use it,
	// so the build mode's badges always agree with what the server will allow. The rules:
	//   - streets only, and only your own
	//   - building needs the whole color set, with none of it mortgaged
	//   - build evenly: a street can't get ahead of the rest of its set by more than one; sell evenly the same way
	//   - the fifth building is a hotel, and there's nothing past it
	//   - building costs the street's house cost (selling pays half back, which the server handles)
	// The bank never runs out of houses or hotels. Mortgaging (MORTGAGE, UNMORTGAGE):
	//   - any property of your own, as long as no street of its color you own has buildings on it (under No
	//     Monopoly, as long as it has none itself)
	//   - paying it off costs the mortgage value plus 10% (UnmortgageCost)
	//   - not at all when `mortgages` is off
	string BuildProblem(const Player* player, uint8_t slot, BuildKind kind) const;

	// The color-set rules: building needs the whole set, builds and sales stay even across it, and nothing in it
	// can be mortgaged while any of it has buildings. No Monopoly turns them all off (on the server and, from the
	// settings list, the client): then each street stands alone.
	bool needWholeSet = true;
	// Properties can be mortgaged; No Mortgage turns this off (on the server and, from the settings list, the client).
	bool mortgages = true;

	// `player` could raise money: there's a building they could sell or a property they could mortgage.
	bool CanRaiseMoney(const Player* player) const;

	// Shuffles the properties on the property squares (not Warden's Jail) and fixes their slotIndex. Returns, for
	// each square, the square its property came from (0xFF for none).
	vector<uint8_t> ShuffleProperties();
	// Adds cards to a pile and shuffles it.
	void AddToPile(SlotType deck, const vector<Card*>& cards);

	// One player owns every property of `prop`'s color (streets, the railroads, the utilities, or Warden's Jail,
	// a group of its own).
	bool InMonopoly(const Property* prop) const;
	// Tradeskys can swap it: an owned property that isn't in a monopoly. (The Jail is always a monopoly.)
	bool Swappable(const Property* prop) const;
	// The squares of `player`'s properties they could give in a Tradeskys swap.
	vector<uint8_t> SwapChoices(const Player* player) const;

	queue<Card*> CommunityChest;
	queue<Card*> Chance;
	int32_t FreeParkingMoney;	// Free Parking Money's pot
	bool showPot = false;		// the client draws the pot on Free Parking (it's heard the setting is on)
	Slot slots[40];

private:
	string MortgageProblem(const Player* player, const Property* prop, BuildKind kind) const;
};
