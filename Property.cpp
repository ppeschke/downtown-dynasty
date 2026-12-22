#include "Property.h"

Property::Property(string n,
	Color c,
	uint16_t v,
	initializer_list<uint16_t> rent,
	uint16_t m,
	uint16_t housesCost)
{
	houseLevel = 0;
	color = c;
	name = n;
	rents = rent;
	mortgage = m;
	houseCost = housesCost;
	type = pPROPERTY;
	owner = nullptr;
	value = v;
}