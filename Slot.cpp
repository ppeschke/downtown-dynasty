#include "Slot.h"

Slot::Slot()
{
	type = sNONE;
	property = nullptr;
	timesLanded = 0;
}

Slot::Slot(SlotType t, Property* prop)
{
	type = t;
	property = prop;
	timesLanded = 0;
}

string Slot::GetString()
{
	if (type == sPROPERTY)
	{
		if (nullptr == property)
			return "error: nullptr";
		return property->name;
	}
	else if (type == sGO)
		return "Go";
	else if (type == sCOMMUNITY_CHEST)
		return "Community Chest";
	else if (type == sCHANCE)
		return "Chance";
	else if (type == sINCOME_TAX)
		return "Income Tax";
	else if (type == sLUXURY_TAX)
		return "Luxury Tax";
	else if (type == sGO_TO_JAIL)
		return "Go To Jail";
	else if (type == sJAIL)
		return "Jail";
	else if (type == sFREE_PARKING)
		return "Free Parking";
	else if (type == sVACANT_LOT)
		return "Vacant Lot";
	else
		return "error: undefined";
	return string();
}
