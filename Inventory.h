#pragma once
#include "Property.h"
#include "Card.h"
#include <cstdint>
#include <list>
using namespace std;

class Inventory
{
public:
	~Inventory();
	bool OwnsProperty(Property*);
	uint32_t totalValue();

	int32_t money;
	list<Property*> properties;
	list<Card*> cards;
};

