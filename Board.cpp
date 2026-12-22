#include "Board.h"
#include "Player.h"
#include "common.h"
#include <algorithm>

void Shuffle(queue<Card*>& shuffledQueue, vector<Card*>& pile);

Board::Board()
{
	FreeParkingMoney = 0;
}

string Board::BuildProblem(const Player* player, uint8_t slot, BuildKind kind) const
{
	if (nullptr == player || slot >= 40 || nullptr == slots[slot].property)
		return "That isn't a property.";
	const Property* prop = slots[slot].property;
	if (BuildKind::MORTGAGE == kind || BuildKind::UNMORTGAGE == kind)
		return MortgageProblem(player, prop, kind);
	if (pPROPERTY != prop->type || 0 == prop->houseCost)
		return "You can only build on streets.";
	if (prop->owner != player)
		return "You don't own " + prop->name + ".";

	// The rest of its color set. Under No Monopoly each street stands alone: the set is just this street.
	bool wholeSet = true;
	bool anyMortgaged = false;
	int lowest = HOTEL_LEVEL;
	int highest = 0;
	for (const Slot& s : slots)
	{
		const Property* q = s.property;
		if (nullptr == q || pPROPERTY != q->type || q->color != prop->color)
			continue;
		if (!needWholeSet && q != prop)
			continue;
		if (q->owner != player)
			wholeSet = false;
		if (q->mortgaged)
			anyMortgaged = true;
		lowest = min<int>(lowest, q->houseLevel);
		highest = max<int>(highest, q->houseLevel);
	}

	if (BuildKind::BUILD == kind)
	{
		if (!wholeSet && needWholeSet)
			return "You need the whole color set to build here.";
		if (anyMortgaged)
			return "Pay off the mortgages in this set before building.";
		if (prop->houseLevel >= HOTEL_LEVEL)
			return prop->name + " already has a hotel.";
		if (prop->houseLevel > lowest)
			return "Build evenly: the rest of the set needs a house first.";
		if (player->inventory.money < static_cast<int32_t>(prop->houseCost))
			return "You need $" + to_string(prop->houseCost) + " to build here.";
	}
	else
	{
		if (0 == prop->houseLevel)
			return "There's nothing to sell on " + prop->name + ".";
		if (prop->houseLevel < highest)
			return "Sell evenly: sell from the rest of the set first.";
	}
	return string();
}

string Board::MortgageProblem(const Player* player, const Property* prop, BuildKind kind) const
{
	if (!mortgages)
		return "There are no mortgages in this game (No Mortgage).";
	if (prop->owner != player)
		return "You don't own " + prop->name + ".";
	if (BuildKind::MORTGAGE == kind)
	{
		if (prop->mortgaged)
			return prop->name + " is already mortgaged.";
		if (!needWholeSet && prop->houseLevel > 0)
			return "Sell the buildings on " + prop->name + " first.";	// No Monopoly: this street alone
		for (const Slot& s : slots)
		{
			const Property* q = s.property;
			if (needWholeSet && nullptr != q && q->color == prop->color && q->owner == player && q->houseLevel > 0)
				return "Sell the buildings in this color set first.";
		}
		return string();
	}
	if (!prop->mortgaged)
		return prop->name + " isn't mortgaged.";
	const int32_t cost = UnmortgageCost(prop->mortgage);
	if (player->inventory.money < cost)
		return "You need $" + to_string(cost) + " to pay off this mortgage.";
	return string();
}

vector<uint8_t> Board::ShuffleProperties()
{
	vector<Slot*> squares;
	for (Slot& s : slots)
	{
		if (nullptr != s.property && sPROPERTY == s.type)	// not Warden's Jail
			squares.push_back(&s);
	}
	for (size_t i = squares.size(); i > 1; --i)
	{
		size_t j = static_cast<size_t>(RandomInt(0, static_cast<int>(i) - 1));
		std::swap(squares[i - 1]->property, squares[j]->property);
	}
	vector<uint8_t> from(40, 0xFF);
	for (uint8_t i = 0; i < 40; ++i)
	{
		if (nullptr != slots[i].property)
		{
			from[i] = slots[i].property->slotIndex;
			slots[i].property->slotIndex = i;
		}
	}
	return from;
}

void Board::AddToPile(SlotType deck, const vector<Card*>& cards)
{
	queue<Card*>& pile = (sCHANCE == deck) ? Chance : CommunityChest;
	vector<Card*> all;
	while (!pile.empty())
	{
		all.push_back(pile.front());
		pile.pop();
	}
	for (Card* c : cards)
	{
		c->deck = deck;
		all.push_back(c);
	}
	Shuffle(pile, all);
}

bool Board::CanRaiseMoney(const Player* player) const
{
	for (uint8_t i = 0; i < 40; ++i)
	{
		if (nullptr != slots[i].property && slots[i].property->owner == player
			&& (BuildProblem(player, i, BuildKind::SELL).empty() || BuildProblem(player, i, BuildKind::MORTGAGE).empty()))
			return true;
	}
	return false;
}

bool Board::InMonopoly(const Property* prop) const
{
	if (nullptr == prop || nullptr == prop->owner)
		return false;
	for (const Slot& s : slots)
	{
		if (nullptr != s.property && s.property->color == prop->color && s.property->owner != prop->owner)
			return false;
	}
	return true;
}

bool Board::Swappable(const Property* prop) const
{
	return nullptr != prop && nullptr != prop->owner && !InMonopoly(prop);
}

vector<uint8_t> Board::SwapChoices(const Player* player) const
{
	vector<uint8_t> choices;
	for (uint8_t i = 0; i < 40; ++i)
	{
		const Property* prop = slots[i].property;
		if (nullptr != player && nullptr != prop && prop->owner == player && Swappable(prop))
			choices.push_back(i);
	}
	return choices;
}

void Board::SetupBoard()
{
	vector<Card*> ChancePile;
	vector<Card*> CommChestPile;
	slots[0] = Slot(sGO, nullptr);

	slots[1] = Slot(sPROPERTY, new Property("Midtown", cPURPLE, 60, { 2, 10, 30, 90, 160, 250 }, 30, 50));
	slots[2] = Slot(sCOMMUNITY_CHEST, nullptr);
	slots[3] = Slot(sPROPERTY, new Property("EaDo", cPURPLE, 60, { 4, 20, 60, 180, 320, 450 }, 30, 50));
	slots[4] = Slot(sINCOME_TAX, nullptr);
	slots[5] = Slot(sPROPERTY, new Property("Red Line", cRAILROAD, 200, { 25, 50, 100, 200, 0, 0 }, 100, 0));
	slots[5].property->type = pRAILROAD;
	slots[5].property->icon = piTRAIN;
	slots[6] = Slot(sPROPERTY, new Property("Medical Center", cLIGHT_BLUE, 100, { 6, 30, 90, 270, 400, 550 }, 50, 50));
	slots[7] = Slot(sCHANCE, nullptr);
	slots[8] = Slot(sPROPERTY, new Property("Main Street", cLIGHT_BLUE, 100, { 6, 30, 90, 270, 400, 550 }, 50, 50));
	slots[9] = Slot(sPROPERTY, new Property("Buffalo Bayou", cLIGHT_BLUE, 120, { 8, 40, 100, 300, 450, 600 }, 60, 50));
	slots[10] = Slot(sJAIL, nullptr);

	slots[11] = Slot(sPROPERTY, new Property("Discovery Green", cFUSCIA, 140, { 10, 50, 150, 450, 625, 750 }, 70, 70));
	slots[12] = Slot(sPROPERTY, new Property("Electric Company", cUTILITY, 150, { 4, 10, 0, 0, 0, 0 }, 75, 0));
	slots[12].property->type = pUTILITY;
	slots[12].property->icon = piLIGHT_BULB;
	slots[13] = Slot(sPROPERTY, new Property("Greenway Plaza", cFUSCIA, 140, { 10, 50, 150, 450, 625, 750 }, 70, 100));
	slots[14] = Slot(sPROPERTY, new Property("Washington Ave.", cFUSCIA, 160, { 12, 60, 180, 500, 700, 900 }, 80, 100));
	slots[15] = Slot(sPROPERTY, new Property("Purple Line", cRAILROAD, 200, { 25, 50, 100, 200, 0, 0 }, 100, 0));
	slots[15].property->type = pRAILROAD;
	slots[15].property->icon = piTRAIN;
	slots[16] = Slot(sPROPERTY, new Property("Heights Blvd.", cORANGE, 180, { 14, 70, 200, 550, 750, 950 }, 90, 100));
	slots[17] = Slot(sCOMMUNITY_CHEST, nullptr);
	slots[18] = Slot(sPROPERTY, new Property("Montrose Blvd.", cORANGE, 180, { 14, 70, 200, 550, 750, 950 }, 90, 100));
	slots[19] = Slot(sPROPERTY, new Property("Bellaire Blvd.", cORANGE, 200, { 16, 80, 220, 600, 800, 1000 }, 100, 100));
	slots[20] = Slot(sFREE_PARKING, nullptr);

	slots[21] = Slot(sPROPERTY, new Property("Kirby Dr.", cRED, 220, { 18, 90, 250, 700, 875, 1050 }, 110, 150));
	slots[22] = Slot(sCHANCE, nullptr);
	slots[23] = Slot(sPROPERTY, new Property("Museum District", cRED, 240, { 18, 90, 250, 700, 875, 1050 }, 110, 150));
	slots[24] = Slot(sPROPERTY, new Property("Westheimer Rd.", cRED, 240, { 20, 100, 300, 750, 925, 1100 }, 120, 150));
	slots[25] = Slot(sPROPERTY, new Property("Green Line", cRAILROAD, 200, { 25, 50, 100, 200, 0, 0 }, 100, 0));
	slots[25].property->type = pRAILROAD;
	slots[25].property->icon = piTRAIN;
	slots[26] = Slot(sPROPERTY, new Property("Rice Village", cYELLOW, 260, { 22, 110, 330, 800, 975, 1150 }, 130, 150));
	slots[27] = Slot(sPROPERTY, new Property("Uptown", cYELLOW, 260, { 22, 110, 330, 800, 975, 1150 }, 130, 150));
	slots[28] = Slot(sPROPERTY, new Property("Water Works", cUTILITY, 150, { 4, 10, 0, 0, 0, 0 }, 75, 0));
	slots[28].property->type = pUTILITY;
	slots[28].property->icon = piWATER_TAP;
	slots[29] = Slot(sPROPERTY, new Property("Memorial Dr.", cYELLOW, 280, { 24, 120, 360, 850, 1025, 1200 }, 140, 150));
	slots[30] = Slot(sGO_TO_JAIL, nullptr);

	slots[31] = Slot(sPROPERTY, new Property("Allen Pkwy.", cGREEN, 300, { 26, 130, 390, 900, 1100, 1275 }, 150, 200));
	slots[32] = Slot(sPROPERTY, new Property("Energy Corridor", cGREEN, 300, { 26, 130, 390, 900, 1100, 1275 }, 150, 200));
	slots[33] = Slot(sCOMMUNITY_CHEST, nullptr);
	slots[34] = Slot(sPROPERTY, new Property("Galleria", cGREEN, 320, { 28, 150, 450, 1000, 1200, 1400 }, 160, 200));
	slots[35] = Slot(sPROPERTY, new Property("Silver Line", cRAILROAD, 200, { 25, 50, 100, 200, 0, 0 }, 100, 0));
	slots[35].property->type = pRAILROAD;
	slots[35].property->icon = piTRAIN;
	slots[36] = Slot(sCHANCE, nullptr);
	slots[37] = Slot(sPROPERTY, new Property("River Oaks", cBLUE, 350, { 35, 175, 500, 1100, 1300, 1500 }, 175, 200));
	slots[38] = Slot(sLUXURY_TAX, nullptr);
	slots[39] = Slot(sPROPERTY, new Property("Space Center", cBLUE, 400, { 50, 200, 600, 1400, 1700, 2000 }, 200, 200));

	for (uint8_t i = 0; i < 40; ++i)
	{
		if (slots[i].property != nullptr)
		{
			slots[i].property->slotIndex = i;
		}
	}

	ChancePile.push_back(new Card(cnAdvanceProperty, 0, 0, sNONE, pNONE, "Discovery Green", "Advance to {property}. If you pass GO, collect $200."));
	ChancePile.push_back(new Card(cnRepair, 25, 100, sNONE, pNONE, "", "Make general repairs on all your properties: for each house, pay $25; for each hotel $100."));
	ChancePile.push_back(new Card(cnPayBank, 15, 0, sNONE, pNONE, "", "Pay poor tax of $15."));
	ChancePile.push_back(new Card(cnAdvanceSlotType, 2, 0, sNONE, pRAILROAD, "", "Advance token to the nearest railroad, and pay owner twice the rental to which he/she is otherwise entitled. If railroad is unowned, you may buy it from the bank."));
	ChancePile.push_back(new Card(cnAdvanceSpaces, -3, 0, sNONE, pNONE, "", "Go back 3 spaces."));
	ChancePile.push_back(new Card(cnOutOfJail, 0, 0, sNONE, pNONE, "", "Get out of jail free. This card may be kept until needed, or sold."));
	ChancePile.push_back(new Card(cnAdvanceSlotType, 0, 0, sGO, pNONE, "", "Advance to GO (Collect $200)."));
	ChancePile.push_back(new Card(cnPayPlayers, 50, 0, sNONE, pNONE, "", "You have been elected chairman of the board. Pay each player $50."));
	ChancePile.push_back(new Card(cnAdvanceProperty, 0, 0, sNONE, pNONE, "Red Line", "Take a ride on the {property}. If you pass GO, collect $200."));
	ChancePile.push_back(new Card(cnAdvanceProperty, 0, 0, sNONE, pNONE, "Westheimer Rd.", "Advance to {property}."));
	ChancePile.push_back(new Card(cnCollectFromBank, 50, 0, sNONE, pNONE, "", "Bank pays you dividend of $50"));
	ChancePile.push_back(new Card(cnAdvanceSlotType, 2, 0, sNONE, pRAILROAD, "", "Advance token to the nearest railroad, and pay owner twice the rental to which he/she is otherwise entitled. If railroad is unowned, you may buy it from the bank."));
	ChancePile.push_back(new Card(cnAdvanceProperty, 0, 0, sNONE, pNONE, "Space Center", "Take a trip to {property}. Advance token to {property}."));
	ChancePile.push_back(new Card(cnGoToJail, 0, 0, sNONE, pNONE, "", "Go directly to Jail. Do not pass Go; do not collect $200."));
	ChancePile.push_back(new Card(cnAdvanceSlotType, 10, 0, sNONE, pUTILITY, "", "Advance token to the nearest utility. If unowned, you may buy it from the bank. If owned, throw dice and pay owner a total ten times the amount thrown."));
	ChancePile.push_back(new Card(cnCollectFromBank, 150, 0, sNONE, pNONE, "", "Your building and loan matures. Collect $150."));

	for (Card* c : ChancePile)
	{
		c->deck = sCHANCE;
		// Point the "advance to" cards at their property now, by name, so they still work once a setting
		// renames or moves it.
		if (cnAdvanceProperty == c->nature)
		{
			for (Slot& s : slots)
			{
				if (nullptr != s.property && s.property->name == c->advanceProperty)
					c->target = s.property;
			}
		}
	}
	Shuffle(Chance, ChancePile);

	CommChestPile.push_back(new Card(cnRepair, 40, 115, sNONE, pNONE, "", "You are assessed for street repairs. $40 per house; $115 per hotel."));
	CommChestPile.push_back(new Card(cnCollectFromPlayers, 50, 0, sNONE, pNONE, "", "Grand Opera Opening! Collect $50 from every player for opening night seats."));
	CommChestPile.push_back(new Card(cnCollectFromBank, 100, 0, sNONE, pNONE, "", "You inherit $100."));
	CommChestPile.push_back(new Card(cnCollectFromBank, 100, 0, sNONE, pNONE, "", "Xmas fund matures. Collect $100."));
	CommChestPile.push_back(new Card(cnPayBank, 150, 0, sNONE, pNONE, "", "Pay school tax of $150."));
	CommChestPile.push_back(new Card(cnCollectFromBank, 20, 0, sNONE, pNONE, "", "Income tax refund: Collect $20."));
	CommChestPile.push_back(new Card(cnPayBank, 100, 0, sNONE, pNONE, "", "Pay hospital $100."));
	CommChestPile.push_back(new Card(cnGoToJail, 0, 0, sNONE, pNONE, "", "Go to Jail. Go directly to Jail. Do not pass GO; do not collect $200."));
	CommChestPile.push_back(new Card(cnCollectFromBank, 100, 0, sNONE, pNONE, "", "Life insurance matures! Collect $100."));
	CommChestPile.push_back(new Card(cnOutOfJail, 0, 0, sNONE, pNONE, "", "Get out of Jail free. This card may be kept until needed, or sold."));
	CommChestPile.push_back(new Card(cnCollectFromBank, 45, 0, sNONE, pNONE, "", "From sale of stock, you get $45."));
	CommChestPile.push_back(new Card(cnCollectFromBank, 10, 0, sNONE, pNONE, "", "You have won second prize in a beauty contest. Collect $10."));
	CommChestPile.push_back(new Card(cnAdvanceSlotType, 0, 0, sGO, pNONE, "", "Advance to GO (Collect $200)."));
	CommChestPile.push_back(new Card(cnCollectFromBank, 25, 0, sNONE, pNONE, "", "Receive for services $25."));
	CommChestPile.push_back(new Card(cnPayBank, 50, 0, sNONE, pNONE, "", "Doctor's fee, pay $50."));
	CommChestPile.push_back(new Card(cnCollectFromBank, 200, 0, sNONE, pNONE, "", "Bank error in your favor! Collect $200."));

	for (Card* c : CommChestPile)
		c->deck = sCOMMUNITY_CHEST;
	Shuffle(CommunityChest, CommChestPile);
}

Board::~Board()
{
	for (int i = 0; i < 40; ++i)
	{
		if (slots[i].property != nullptr)
		{
			delete slots[i].property;
		}
	}

	Card* c;
	while (Chance.size() != 0)
	{
		c = Chance.front();
		Chance.pop();
		delete c;
	}

	while (CommunityChest.size() != 0)
	{
		c = CommunityChest.front();
		CommunityChest.pop();
		delete c;
	}
}

void Shuffle(queue<Card*>& shuffledQueue, vector<Card*>& pile)
{
	size_t index;
	while (pile.size() > 0)
	{
		index = static_cast<size_t>(RandomInt(0, static_cast<int>(pile.size()) - 1));
		shuffledQueue.push(pile[index]);
		pile.erase(pile.begin() + index);
	}
}