#include "Player.h"
#include "common.h"

Player::Player()
{
	automatic = false;
	connected = false;
	inventory.money = 1500;
	slot = 0;
	rolledDoubles = 0;
	jailDoublesAttempts = 0;
	active = false;
	bankrupt = false;
	color = NO_PLAYER_COLOR;
	named = false;
	inJail = false;
	forwards = true;
	ClearSession(session);
}

Player::~Player()
{
}

void Player::Pay(Player* to, uint32_t amount)
{
	if (inventory.money >= static_cast<int32_t>(amount))
	{
		to->inventory.money += amount;
		inventory.money -= amount;
	}
	else
	{
		//this will need a rework to take into account player agency, and possible pre-payment trades.
		to->inventory.money += inventory.money;
		inventory.money -= amount;
	}
}
