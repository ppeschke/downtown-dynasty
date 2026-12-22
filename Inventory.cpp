#include "Inventory.h"

Inventory::~Inventory()
{
    for (list<Card*>::iterator index = cards.begin(); index != cards.end(); ++index)
    {
        delete (*index);
    }
}

bool Inventory::OwnsProperty(Property* p)
{
    for (list<Property*>::iterator index = properties.begin(); index != properties.end(); ++index)
    {
        if ((*index) == p)
            return true;
    }
    return false;
}

uint32_t Inventory::totalValue()
{
    uint32_t monies = money;
    for (list<Property*>::iterator index = properties.begin(); index != properties.end(); ++index)
    {
        monies += (*index)->mortgage;
        monies += (*index)->houseLevel * (*index)->houseCost;
    }
    return monies;
}