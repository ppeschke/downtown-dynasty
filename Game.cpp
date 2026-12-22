#include "Game.h"

Game::Game()
{
	ClearSession(session);
	lock = CreateLockWrapper();
}

Game::~Game()
{
	DestroyLockWrapper(lock);
}