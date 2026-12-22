#include "Card.h"

Card::Card()
{
}

Card::Card(CardNature n, int32_t amnt, int32_t amnt2, SlotType advType, PropertyType pType, string advProp, string msg)
{
	nature = n;
	amount = amnt;
	amount2 = amnt2;
	advanceSlotType = advType;
	advancePropType = pType;
	advanceProperty = advProp;
	message = msg;
}

string Card::Text() const
{
	static const string PLACEHOLDER = "{property}";
	string text = message;
	const string name = (nullptr != target) ? target->name : advanceProperty;
	for (size_t at = text.find(PLACEHOLDER); at != string::npos; at = text.find(PLACEHOLDER, at + name.size()))
		text.replace(at, PLACEHOLDER.size(), name);
	return text;
}
