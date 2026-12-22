#pragma once
#include <cstdint>
#include <string>
#include "Slot.h"
using namespace std;

enum CardNature {
	cnCollectFromBank,
	cnCollectFromPlayers,
	cnPayBank,
	cnPayPlayers,
	cnAdvanceSlotType,
	cnAdvanceProperty,
	cnRepair,
	cnAdvanceSpaces,
	cnOutOfJail,
	cnGoToJail,
	// Crazy Cards (Chance only):
	cnReverse,			// the drawer moves the other way from now on (until they draw it again)
	cnTradesky,			// kept: landing on someone's property, swap one of yours for it instead of paying (then it goes back)
	cnNaturalDisaster,	// the drawer's houses and hotels are gone, no money back
	cnLandShuffle,		// the properties trade places on the board (owners, houses and mortgages go with them)
	cnClumsy			// the drawer drops every card they hold: each goes back under its pile
};

class Card
{
public:
	Card();
	Card(CardNature n, int32_t amnt, int32_t amnt2, SlotType advType, PropertyType pType, string advProp, string msg);

	CardNature nature;
	int32_t amount;
	int32_t amount2;
	SlotType advanceSlotType;
	PropertyType advancePropType;
	string advanceProperty;	// cnAdvanceProperty: the property's name on the standard board, looked up once (target)
	string message;			// "{property}" stands for the target's name, as the board has it now
	SlotType deck = sNONE;	// sCHANCE or sCOMMUNITY_CHEST: the pile it came from
	Property* target = nullptr;	// cnAdvanceProperty: where it sends you, wherever that ends up on the board

	// The message as players see it.
	string Text() const;
};

// A card a player holds (a jail card or a Tradesky card), as deals and card moves name it: the pile it came from
// in the low four bits (sCHANCE or sCOMMUNITY_CHEST), what it does (CardNature) in the high four.
inline uint8_t HeldCardKey(const Card& c) { return static_cast<uint8_t>(static_cast<uint8_t>(c.deck) | (static_cast<uint8_t>(c.nature) << 4)); }
inline SlotType HeldCardDeck(uint8_t key) { return static_cast<SlotType>(key & 0x0F); }
inline CardNature HeldCardNature(uint8_t key) { return static_cast<CardNature>(key >> 4); }
// "the Chance jail card", "the Tradesky card"
inline string HeldCardName(uint8_t key)
{
	if (cnTradesky == HeldCardNature(key))
		return "the Tradesky card";
	return sCHANCE == HeldCardDeck(key) ? "the Chance jail card" : "the Community Chest jail card";
}
// A card that's kept when drawn, instead of going back under its pile.
inline bool IsKeptCard(CardNature n) { return cnOutOfJail == n || cnTradesky == n; }

