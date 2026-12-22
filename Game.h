#pragma once
#include "Board.h"
#include "Settings.h"
#include "common.h"

class Game
{
public:
	Game();
	~Game();

	Board board;
	Settings settings;
	char session[8];
	uintptr_t lock;
};

