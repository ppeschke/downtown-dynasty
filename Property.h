#pragma once
#include <string>
#include <cstdint>
#include <initializer_list>
#include <vector>
using namespace std;

enum Color
{
	cPURPLE,
	cLIGHT_BLUE,
	cFUSCIA,
	cORANGE,
	cRED,
	cYELLOW,
	cGREEN,
	cBLUE,
	cRAILROAD,
	cUTILITY,
	cJAIL		// Warden's Jail: a group of one
};

enum PropertyType
{
	pNONE,
	pPROPERTY,
	pUTILITY,
	pRAILROAD,
	pJAIL		// Warden's Jail: no rent, but it collects the jail fines
};

// The picture drawn on a property's square. The server picks it (Board::SetupBoard) and sends it with the board,
// so it stays with the property wherever a mod puts it.
enum PropertyIcon : uint8_t
{
	piNONE,
	piTRAIN,
	piLIGHT_BULB,
	piWATER_TAP
};

class Player;

// Property::houseLevel: 0 is a bare street, 1-4 houses, HOTEL_LEVEL a hotel (it replaces the four houses).
constexpr uint8_t HOTEL_LEVEL = 5;

class Property
{
public:
	Property(string n,
		Color c,
		uint16_t value,
		initializer_list<uint16_t> rent,
		uint16_t mortgage,
		uint16_t houseCost);
	Property() {};

	string name;
	Color color;
	uint16_t value;
	vector<uint16_t> rents;
	uint16_t mortgage;
	uint16_t houseCost;
	uint8_t houseLevel;
	PropertyType type;
	Player* owner;
	uint8_t slotIndex;
	bool mortgaged = false;	// nothing mortgages yet; the client already draws it
	PropertyIcon icon = piNONE;
};

