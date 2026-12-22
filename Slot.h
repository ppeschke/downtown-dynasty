#pragma once
#include "Property.h"

#include <cstdint>
using namespace std;

enum SlotType
{
	sNONE,
	sGO,
	sPROPERTY,
	sCOMMUNITY_CHEST,
	sINCOME_TAX,
	sCHANCE,
	sJAIL,
	sFREE_PARKING,
	sGO_TO_JAIL,
	sLUXURY_TAX,
	sVACANT_LOT		// nothing happens here (what No Chance and No Community Chest leave behind)
};

class Slot
{
public:
	Slot();
	Slot(SlotType t, Property*);

	string GetString();

	SlotType type;
	Property* property;
	uint32_t timesLanded;	// on the server: for the end-of-game heatmap (GameStats)
};

