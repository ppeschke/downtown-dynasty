#pragma once
#include "Inventory.h"
#include <string>
using namespace std;

// Player colors (Player::color). People choose from the bright ones when they join; each AI player
// takes a random free one from the muted ones. No two players share a color.
constexpr uint8_t HUMAN_COLOR_FIRST	= 0;
constexpr uint8_t AI_COLOR_FIRST	= 8;
constexpr uint8_t COLORS_PER_SET	= 8;
constexpr uint8_t NO_PLAYER_COLOR	= 0xFF;	// a person who hasn't chosen yet

class Player
{
public:
	Player();
	virtual ~Player();

	void Pay(Player* to, uint32_t amount);

	Inventory inventory;
	string name;
	bool automatic;
	// On the server: someone has joined this seat, so it's theirs (it stays true after they drop; whether
	// they're connected now is Network::IsConnected). On a client: they're connected right now.
	bool connected;
	bool active;
	bool bankrupt;		// out of the game (unlike !active, which is also true before the game starts)
	uint8_t color;		// index into the player color palette (PlayerColor), or NO_PLAYER_COLOR until chosen
	bool named;			// the name is the player's own (chosen, or an AI's), not the "Player N" placeholder
	bool inJail;
	bool forwards;
	uint8_t slot;
	uint8_t rolledDoubles;
	uint8_t jailDoublesAttempts;
	// On the server: who the last payment that left them in debt was owed to (nullptr: the bank). If they go
	// bankrupt, Inheritance gives them everything.
	Player* creditor = nullptr;
	char session[8];
};

