#include "Server.h"
#include "Network.h"
#include "common.h"
#include "threads.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <iterator>

#define MESSAGE_POLL_MS 100
#define GAME_SESSION_FILE "CurrentGame.txt"
#define JAIL_SLOT 10
#define PASS_GO_MONEY 200

Server::Server(uint8_t numPlayers, uint8_t numAutoPlayers, const vector<string>& settings)
{
	activePlayers = 0;
	whoseTurn = 0;
	network = nullptr;

	if (numPlayers == 0 || numPlayers > MAX_PLAYERS)
		numberOfPlayers = MAX_PLAYERS;
	else
		numberOfPlayers = numPlayers;

	if (numAutoPlayers > MAX_PLAYERS)
	{
		numAutoPlayers = MAX_PLAYERS;
	}

	//auto players fill in the last slots of the players array.
	for (int i = 0; i < MAX_PLAYERS; ++i)
	{
		if (i < numberOfPlayers)
		{
			if (i >= (numberOfPlayers - numAutoPlayers))
				players[i] = new AutoPlayer();
			else
				players[i] = new Player();

			players[i]->name = "Player ";
			players[i]->name += std::to_string(i + 1);
		}
		else
			players[i] = nullptr;
	}

	// People choose their color when they join. Each AI player draws one at random from the muted
	// colors still free, so no two share one.
	for (int i = 0; i < numberOfPlayers; ++i)
	{
		if (!players[i]->automatic)
			continue;
		uint8_t freeColors[COLORS_PER_SET];
		int freeCount = 0;
		for (uint8_t c = AI_COLOR_FIRST; c < AI_COLOR_FIRST + COLORS_PER_SET; ++c)
		{
			if (!ColorTaken(c))
				freeColors[freeCount++] = c;
		}
		if (freeCount > 0)
			players[i]->color = freeColors[RandomInt(0, freeCount - 1)];
	}

	// People type their name once they have a color. Each AI player takes a random name from this list,
	// one no other AI has taken.
	static const char* const AI_NAMES[] = {
		"Ada", "Basil", "Clara", "Dexter", "Edith", "Felix", "Greta", "Hugo",
		"Iris", "Jasper", "Kit", "Leona", "Milo", "Nora", "Otis", "Petra"
	};
	constexpr int AI_NAME_COUNT = sizeof(AI_NAMES) / sizeof(AI_NAMES[0]);
	for (int i = 0; i < numberOfPlayers; ++i)
	{
		if (!players[i]->automatic)
			continue;
		const char* freeNames[AI_NAME_COUNT];
		int freeCount = 0;
		for (const char* name : AI_NAMES)
		{
			if (!NameTaken(name, i))
				freeNames[freeCount++] = name;
		}
		if (freeCount > 0)
		{
			players[i]->name = freeNames[RandomInt(0, freeCount - 1)];
			players[i]->named = true;
		}
		// Its profile was drawn when it was created.
		const AIProfile* profile = static_cast<AutoPlayer*>(players[i])->profile;
		ConsoleLog(lINFO, "Player %d (%s) plays the %s profile: keeps $%d on hand, bids up to %d%% of the price.",
			i + 1, players[i]->name.c_str(), profile->name, profile->cashOnHand, profile->bidPercent);
	}

	game.settings.Configure(settings);
	game.board.SetupBoard();
	game.settings.Each([&](Setting& s) { s.OnBoardSetup(game.board); });

	// A game that was stopped (or crashed) before it finished keeps its session, so it can be picked up again.
	// The file is deleted when a game ends with a winner. Done before listening, so no one joins before the session exists.
	if (!GetGameSessionFromDisk())
	{
		CreateGameSessionString();
		SaveGameSessionToDisk();
		ConsoleLog(lINFO, "Created new game session %.8s", game.session);
	}
	else
	{
		ConsoleLog(lINFO, "Restored game session: %.8s", game.session);
	}

	if (numberOfPlayers > 0)
	{
		network = new Network(nSERVER, 0);
		network->SetPlayers(numberOfPlayers);
		network->Startup();
		network->Listen();
	}
}

Server::~Server()
{
	// shut the network down first so no worker thread outlives the players
	delete network;
	for (int i = 0; i < MAX_PLAYERS; ++i)
	{
		delete players[i];
	}
}

unsigned int ServerRunHelper(void* param)
{
	Server* s = reinterpret_cast<Server*>(param);
	s->Run();
	return 0;
}

uintptr_t Server::StartRunning()
{
	uintptr_t handle = StartThread(ServerRunHelper, this);
	if (0 == handle)
		ConsoleLog(lERROR, "Failed to start server run thread: %u", handle);
	return handle;
}

void Server::Run()
{
	// Everyone has joined, chosen a color and named themselves.
	auto allPlayersHere = [this]()
	{
		for (uint8_t i = 0; i < numberOfPlayers; ++i)
		{
			if (players[i] != nullptr && !players[i]->automatic
				&& (!players[i]->connected || NO_PLAYER_COLOR == players[i]->color || !players[i]->named))
				return false;
		}
		return true;
	};

	// Check before waiting: with no human seats, no message will ever arrive.
	NetworkMessage nm;
	while (!allPlayersHere())
	{
		if (WaitForQuit(0))
			return;
		if (network->WaitForMessage(MESSAGE_POLL_MS))
		{
			while (network->GetNetworkMessage(nm))
			{
				ProcessNetworkMessage(nm);
			}
		}
	}
	ConsoleLog(lINFO, "All players connected!");

	// Everyone at the table is in the game until they go bankrupt.
	activePlayers = 0;
	for (uint8_t i = 0; i < numberOfPlayers; ++i)
	{
		if (nullptr != players[i])
		{
			players[i]->active = true;
			++activePlayers;
			if (!players[i]->automatic)
				hasHumans = true;
		}
	}
	whoseTurn = 0;
	for (uint8_t i = 0; i < numberOfPlayers; ++i)
		wasConnected[i] = (nullptr != players[i] && !players[i]->automatic && network->IsConnected(i));
	gameRunning = true;
	RecordMoney();

	bool newTurn = true;
	while (!ShouldStop())
	{
		if (newTurn)
		{
			ConsoleLog(lINFO, "Player %u's turn.", whoseTurn + 1);
			BroadcastEvent(ctTURNSTARTED, TurnStarted{ whoseTurn });
			newTurn = false;
			const uint8_t seat = whoseTurn;
			game.settings.Each([&](Setting& s) { s.OnBeginTurn(*this, seat); });
		}

		TakeTurn();
		PumpMessages();
		if (stopping || StillActivePlayers() <= 1)
			break;

		Player* p = players[whoseTurn];
		// Doubles earn another turn, unless the player just went to jail or bankrupt.
		bool goesAgain = p->active && p->rolledDoubles > 0 && !p->inJail && p->inventory.money >= 0;
		if (!goesAgain)
		{
			if (p->active && !p->automatic && !WaitForAction(dkEND_TURN))
				break;
			const uint8_t seat = whoseTurn;
			game.settings.Each([&](Setting& s) { s.OnEndTurn(*this, seat); });
			RecordMoney();
			IncrementTurn();
			newTurn = true;
		}
	}
	gameRunning = false;
	CancelTrades();

	if (!stopping)
	{
		GameOver go = { -1 };
		for (uint8_t i = 0; i < numberOfPlayers; ++i)
		{
			if (players[i]->active)
			{
				go.winner = static_cast<int8_t>(i);
				ConsoleLog(lINFO, "Player %u has won the game!", i + 1);
				break;
			}
		}
		RecordMoney();	// the last turn
		finalResult = go;
		gameFinished = true;
		ConsoleLog(lINFO, "The game took %zu turns.", moneyHistory.size() - 1);
		network->Broadcast(StatsMessage());
		BroadcastEvent(ctGAMEOVER, go);

		// The game is finished, so there's nothing to come back to: the next server start makes a new session.
		if (0 == std::remove(GAME_SESSION_FILE))
			ConsoleLog(lINFO, "Game over: deleted the saved game session (%s).", GAME_SESSION_FILE);

		// Stay up so people can see the result, until they've all left. An AI-only game has no one to wait for.
		while (hasHumans && !ShouldStop())
		{
			if (network->WaitForMessage(MESSAGE_POLL_MS))
			{
				while (network->GetNetworkMessage(nm))
					ProcessNetworkMessage(nm);
			}
		}
	}

	ConsoleLog(lINFO, "Server is stopping.");
	AbortGame();
}

void Server::RecordMoney()
{
	MoneyRow row;
	for (uint8_t i = 0; i < MAX_PLAYERS; ++i)
	{
		const Player* p = players[i];
		row.cash[i] = (nullptr != p && p->active) ? p->inventory.money : NO_MONEY;
	}
	moneyHistory.push_back(row);
}

NetworkMessage Server::StatsMessage() const
{
	GameStats stats = {};
	for (uint8_t i = 0; i < 40; ++i)
		stats.landings[i] = game.board.slots[i].timesLanded;
	stats.turns = static_cast<uint32_t>(moneyHistory.size() - 1);
	stats.samples = static_cast<uint16_t>(std::clamp<size_t>(moneyHistory.size(), 2, MAX_STATS_SAMPLES));
	stats.players = numberOfPlayers;

	const char noSession[8] = {};
	NetworkMessage msg;
	SetUpNetworkMessage(&msg, game.session, noSession);
	AddComreg(&msg, ctGAMESTATS, &stats, sizeof(stats));
	for (uint8_t seat = 0; seat < numberOfPlayers; ++seat)
	{
		vector<int32_t> cash(stats.samples);
		int32_t before = 0;
		for (uint32_t i = 0; i < stats.samples; ++i)
		{
			cash[i] = moneyHistory[StatsTurn(i, stats.samples, stats.turns)].cash[seat];
			// Going bankrupt takes their line down to $0; after that they have none.
			if (NO_MONEY == cash[i] && before > 0)
				cash[i] = 0;
			before = cash[i];
		}
		AddComreg(&msg, ctUINT32ARRAY, cash.data(), cash.size() * sizeof(int32_t));
	}
	return msg;
}

bool Server::AnyHumanConnected()
{
	for (uint8_t i = 0; i < numberOfPlayers; ++i)
	{
		if (nullptr != players[i] && !players[i]->automatic && network->IsConnected(i))
			return true;
	}
	return false;
}

bool Server::ShouldStop()
{
	if (stopping)
		return true;
	CheckConnections();
	ServiceTrades();
	if (WaitForQuit(0))
	{
		stopping = true;
	}
	else if (hasHumans && !AnyHumanConnected())
	{
		ConsoleLog(lINFO, "Every player has disconnected.");
		stopping = true;
	}
	// An AI-only game has no one to wait for, so it only stops when someone wins.
	return stopping;
}

DecisionRequired Server::CurrentDecision() const
{
	return DecisionRequired{ pendingSeat, static_cast<uint8_t>(pendingDecision), pendingSlot,
		static_cast<uint8_t>(game.settings.rules.auctions ? 1 : 0), pendingAmount };
}

// Tells everyone when a person's connection drops or comes back, so they can see why the game is waiting.
void Server::CheckConnections()
{
	if (!gameRunning)
		return;
	for (uint8_t i = 0; i < numberOfPlayers; ++i)
	{
		Player* p = players[i];
		if (nullptr == p || p->automatic)
			continue;
		bool now = network->IsConnected(i);
		if (now == wasConnected[i])
			continue;
		wasConnected[i] = now;
		ConsoleLog(lINFO, "Player %u has %s.", i + 1, now ? "reconnected" : "lost their connection");
		BroadcastEvent(ctCONNECTIONCHANGED, ConnectionChanged{ i, static_cast<uint8_t>(now ? 1 : 0) });
	}
}

bool Server::WaitForAction(DecisionKind kind, uint8_t slot, uint16_t amount, int seat)
{
	pendingSeat = static_cast<uint8_t>(seat < 0 ? whoseTurn : seat);
	pendingDecision = kind;
	pendingSlot = slot;
	pendingAmount = amount;
	actionReceived = false;
	awaitingAction = true;
	BroadcastEvent(ctDECISION, CurrentDecision());

	// No time limit: if someone steps away, the game waits for them.
	NetworkMessage nm;
	while (!actionReceived)
	{
		if (ShouldStop())
		{
			awaitingAction = false;
			return false;
		}
		if (network->WaitForMessage(MESSAGE_POLL_MS))
		{
			while (network->GetNetworkMessage(nm))
				ProcessNetworkMessage(nm);
		}
	}
	return true;
}

// --- auctions ---

namespace
{
	const uint32_t AUCTION_MS = 10000;			// the timer, restarted by every valid bid
	const uint32_t AUCTION_TICK_MS = 1000;		// how often the AIs get a chance to bid
	const uint32_t AI_ONLY_SPEEDUP = 5;			// an AI-only game runs the timer, ticks and AI waits this many times faster

	uint64_t NowMs()
	{
		return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
	}
}

AuctionState Server::CurrentAuction() const
{
	uint64_t now = NowMs();
	uint32_t left = auctionEndsAt > now ? static_cast<uint32_t>(auctionEndsAt - now) : 0;
	return AuctionState{ auctionSlot, highBidder, highBid, left };
}

void Server::PlaceBid(uint8_t seat, int32_t amount)
{
	highBidder = static_cast<int8_t>(seat);
	highBid = amount;
	lastBidAt[seat] = NowMs();
	auctionEndsAt = lastBidAt[seat] + auctionLengthMs;
	ConsoleLog(lINFO, "Player %u bid $%d for %s.", seat + 1, amount, game.board.slots[auctionSlot].property->name.c_str());
	BroadcastEvent(ctAUCTION, CurrentAuction());
}

bool Server::RunAuction(uint8_t sn)
{
	Property* prop = game.board.slots[sn].property;
	const uint32_t speedup = hasHumans ? 1 : AI_ONLY_SPEEDUP;
	const uint32_t tickMs = AUCTION_TICK_MS / speedup;

	auctionRunning = true;
	auctionSlot = sn;
	highBidder = -1;
	highBid = 0;
	auctionLengthMs = AUCTION_MS / speedup;
	uint64_t start = NowMs();
	auctionEndsAt = start + auctionLengthMs;
	for (uint8_t i = 0; i < MAX_PLAYERS; ++i)
		lastBidAt[i] = start;	// nobody bids the instant it opens
	ConsoleLog(lINFO, "%s is up for auction.", prop->name.c_str());
	BroadcastEvent(ctAUCTION, CurrentAuction());

	uint64_t nextTick = start + tickMs;
	NetworkMessage nm;
	while (NowMs() < auctionEndsAt)
	{
		if (ShouldStop())
		{
			auctionRunning = false;
			return false;
		}
		if (network->WaitForMessage(std::min<uint32_t>(MESSAGE_POLL_MS, tickMs)))
		{
			while (network->GetNetworkMessage(nm))
				ProcessNetworkMessage(nm);
		}

		uint64_t now = NowMs();
		if (now < nextTick || now >= auctionEndsAt)
			continue;
		nextTick = now + tickMs;

		// Each AI in turn, from a random one, so no AI always gets the first chance. Each sees the bids
		// made before it in the same tick.
		uint8_t first = static_cast<uint8_t>(RandomInt(0, numberOfPlayers - 1));
		for (uint8_t k = 0; k < numberOfPlayers; ++k)
		{
			uint8_t i = static_cast<uint8_t>((first + k) % numberOfPlayers);
			Player* p = players[i];
			if (nullptr == p || !p->automatic || !p->active || highBidder == i)
				continue;
			AutoPlayer* ai = static_cast<AutoPlayer*>(p);
			int32_t bid = highBid + BID_STEP;
			if (now - lastBidAt[i] >= ai->profile->bidEveryMs / speedup && bid <= ai->MaxBid(*prop))
				PlaceBid(i, bid);
		}
	}

	auctionRunning = false;
	BroadcastEvent(ctAUCTIONENDED, AuctionEnded{ sn, highBidder, highBid });
	if (highBidder < 0)
	{
		ConsoleLog(lINFO, "Nobody bid for %s; it stays unowned.", prop->name.c_str());
		return true;
	}
	Player* winner = players[highBidder];
	SetOwner(prop, winner);
	ChangeMoney(winner, -highBid, mrAUCTION);
	ConsoleLog(lINFO, "Player %d won %s at auction for $%d. ($%d)", highBidder + 1, prop->name.c_str(), highBid,
		winner->inventory.money);
	return true;
}

// A bid from a person. The rules are the same as for the AIs: above the current bid, within their cash,
// and not raising their own high bid. Anything else is refused with a notice.
void Server::HandleBid(SOCKET s, const LinkEntry& link)
{
	const Bid* b = link.As<Bid>();
	int seat = SeatForSocket(s);
	if (nullptr == b || seat < 0)
		return;
	auto refuse = [&](const string& why)
	{
		ConsoleLog(lINFO, "Refused a bid from player %d: %s", seat + 1, why.c_str());
		SendNotice(static_cast<uint8_t>(seat), why);
	};
	Player* p = players[seat];
	if (!auctionRunning)
		return refuse("There's no auction right now.");
	if (!p->active)
		return refuse("You're out of the game.");
	if (highBidder == seat)
		return refuse("You already have the high bid.");
	if (b->amount <= highBid)
	{
		if (highBidder >= 0)
			return refuse(players[highBidder]->name + " bid $" + to_string(highBid) + " first.");
		return refuse("Bid at least $1.");
	}
	if (b->amount > p->inventory.money)
		return refuse("You only have $" + to_string(p->inventory.money) + ".");
	PlaceBid(static_cast<uint8_t>(seat), b->amount);
}

// --- trades ---

namespace
{
	const uint32_t AI_TRADE_PAUSE_MS = 1500;	// the AIs in a deal answer this long after it becomes active

	// The card `p` holds with this HeldCardKey (pile and kind), or nullptr.
	Card* HeldCard(Player* p, uint8_t key)
	{
		for (Card* c : p->inventory.cards)
		{
			if (HeldCardKey(*c) == key)
				return c;
		}
		return nullptr;
	}

	// A Tradesky card `p` holds, or nullptr.
	Card* TradeskyCard(Player* p)
	{
		for (Card* c : p->inventory.cards)
		{
			if (cnTradesky == c->nature)
				return c;
		}
		return nullptr;
	}

	uint8_t Bit(int seat) { return static_cast<uint8_t>(1u << seat); }
}

string Server::TradeProblem(const vector<TradeItem>& items) const
{
	if (items.empty())
		return "The deal is empty.";
	if (items.size() > MAX_TRADE_ITEMS)
		return "That deal has too many items.";

	int64_t net[MAX_PLAYERS] = {};
	bool slotUsed[40] = {};
	uint8_t cardUsed[MAX_PLAYERS] = {};	// one bit per deck, per giver
	for (const TradeItem& item : items)
	{
		if (item.from >= numberOfPlayers || item.to >= numberOfPlayers || nullptr == players[item.from] || nullptr == players[item.to])
			return "That deal names someone who isn't in the game.";
		if (item.from == item.to)
			return "Nobody can give something to themselves.";
		Player* from = players[item.from];
		Player* to = players[item.to];
		if (!from->active)
			return from->name + " is out of the game.";
		if (!to->active)
			return to->name + " is out of the game.";
		switch (item.kind)
		{
		case tiPROPERTY:
		{
			const Property* prop = item.what < 40 ? game.board.slots[item.what].property : nullptr;
			if (nullptr == prop)
				return "That deal has a square that can't be owned.";
			if (slotUsed[item.what])
				return prop->name + " is in the deal twice.";
			slotUsed[item.what] = true;
			if (prop->owner != from)
				return from->name + " doesn't own " + prop->name + ".";
			break;
		}
		case tiMONEY:
			if (item.amount <= 0)
				return "Amounts of money have to be more than $0.";
			net[item.from] -= item.amount;
			net[item.to] += item.amount;
			break;
		case tiCARD:
		{
			const SlotType deck = HeldCardDeck(item.what);
			const CardNature kind = HeldCardNature(item.what);
			if ((sCHANCE != deck && sCOMMUNITY_CHEST != deck) || !IsKeptCard(kind))
				return "That deal has an unknown card in it.";
			// one bit per pile and kind, per giver
			uint8_t cardBit = static_cast<uint8_t>(((sCHANCE == deck) ? 1 : 2) << ((cnTradesky == kind) ? 2 : 0));
			if (cardUsed[item.from] & cardBit)
				return "The deal has " + HeldCardName(item.what) + " twice.";
			cardUsed[item.from] |= cardBit;
			if (nullptr == HeldCard(from, item.what))
				return from->name + " doesn't have " + HeldCardName(item.what) + ".";
			break;
		}
		default:
			return "That deal has something unknown in it.";
		}
	}
	// Everything moves at once, so only what each player ends up with counts.
	for (uint8_t i = 0; i < numberOfPlayers; ++i)
	{
		if (net[i] < 0 && players[i]->inventory.money + net[i] < 0)
			return players[i]->name + " doesn't have $" + to_string(-net[i]) + ".";
	}
	return "";
}

void Server::HandleProposeTrade(const NetworkMessage& nm)
{
	int seat = SeatForSocket(nm.hSocket);
	if (seat < 0)
		return;
	auto refuse = [&](const string& why)
	{
		ConsoleLog(lINFO, "Refused a trade from player %d: %s", seat + 1, why.c_str());
		SendNotice(static_cast<uint8_t>(seat), why);
	};

	const ProposeTrade* pt = nm.comregs.front().As<ProposeTrade>();
	if (nullptr == pt)
		return;
	vector<TradeItem> items;
	for (auto it = std::next(nm.comregs.begin()); it != nm.comregs.end(); ++it)
	{
		const TradeItem* item = (ctTRADEITEM == it->header.linkType) ? it->As<TradeItem>() : nullptr;
		if (nullptr == item)
			return refuse("That trade didn't arrive in one piece.");
		items.push_back(*item);
	}
	if (items.size() != pt->count)
		return refuse("That trade didn't arrive in one piece.");

	if (!gameRunning)
		return refuse("Trades can only be made while the game is running.");
	if (!players[seat]->active)
		return refuse("You're out of the game.");
	if (tradeActive && activeTrade.proposer == seat)
		return refuse("Your last trade is still open. Withdraw it first.");
	for (const Trade& t : tradeQueue)
	{
		if (t.proposer == seat)
			return refuse("Your last trade is still waiting its turn.");
	}

	Trade t;
	t.proposer = static_cast<uint8_t>(seat);
	t.items = items;
	for (const TradeItem& item : items)
		t.involved |= Bit(item.from) | Bit(item.to);
	if (0 == (t.involved & Bit(seat)))
		return refuse("You have to give or get something in your own trade.");
	string problem = TradeProblem(items);
	if (!problem.empty())
		return refuse(problem);

	t.id = nextTradeId++;
	ConsoleLog(lINFO, "Player %d proposed trade %u (%zu items).", seat + 1, t.id, items.size());
	tradeQueue.push_back(t);
	if (tradeActive)
		SendEvent(static_cast<uint8_t>(seat), ctTRADEQUEUED, TradeQueued{ static_cast<uint8_t>(tradeQueue.size()) });
	else
		StartNextTrade();
}

void Server::HandleTradeResponse(SOCKET s, const LinkEntry& link)
{
	const TradeResponse* tr = link.As<TradeResponse>();
	int seat = SeatForSocket(s);
	if (nullptr == tr || seat < 0)
		return;
	if (!tradeActive || tr->id != activeTrade.id)
		return SendNotice(static_cast<uint8_t>(seat), "That trade is over.");
	if (0 == (activeTrade.involved & Bit(seat)))
		return SendNotice(static_cast<uint8_t>(seat), "You aren't in that trade.");

	if (trREJECT == tr->response)
	{
		bool withdraw = (seat == activeTrade.proposer);
		ConsoleLog(lINFO, "Player %d %s trade %u.", seat + 1, withdraw ? "withdrew" : "rejected", activeTrade.id);
		EndTrade(withdraw ? toWITHDRAWN : toREJECTED, seat, "");
		return;
	}
	if (trACCEPT != tr->response || (activeTrade.accepted & Bit(seat)))
		return;
	activeTrade.accepted |= Bit(seat);
	ConsoleLog(lINFO, "Player %d accepted trade %u.", seat + 1, activeTrade.id);
	BroadcastTrade();	// ServiceTrades settles it once everyone has accepted
}

void Server::StartNextTrade()
{
	while (!tradeActive && !tradeQueue.empty())
	{
		Trade t = tradeQueue.front();
		tradeQueue.pop_front();
		string problem = TradeProblem(t.items);
		if (!problem.empty())
		{
			ConsoleLog(lINFO, "Trade %u can't go ahead: %s", t.id, problem.c_str());
			if (!players[t.proposer]->automatic)
				SendNotice(t.proposer, "Your trade can't go ahead: " + problem);
			continue;
		}
		t.accepted = Bit(t.proposer);
		t.endsAt = NowMs() + TRADE_TIME_MS;
		activeTrade = t;
		tradeActive = true;
		aiTradeAt = NowMs() + AI_TRADE_PAUSE_MS;
		ConsoleLog(lINFO, "Trade %u from player %u is open.", t.id, t.proposer + 1);
		BroadcastTrade();
		// Everyone takes any event as the end of the decision they were showing: say it again.
		if (awaitingAction)
			BroadcastEvent(ctDECISION, CurrentDecision());
	}
}

void Server::EndTrade(TradeOutcome outcome, int player, const string& reason)
{
	if (!tradeActive)
		return;
	tradeActive = false;
	BroadcastEvent(ctTRADEENDED, TradeEnded{ activeTrade.id, static_cast<uint8_t>(outcome), static_cast<int8_t>(player) }, &reason);
	if (toIMPOSSIBLE == outcome || toEXPIRED == outcome)
		ConsoleLog(lINFO, "Trade %u is off: %s", activeTrade.id, toEXPIRED == outcome ? "it ran out of time" : reason.c_str());
	StartNextTrade();
	if (awaitingAction)
		BroadcastEvent(ctDECISION, CurrentDecision());
}

void Server::SettleTrade()
{
	vector<TradeItem> items = activeTrade.items;
	uint16_t id = activeTrade.id;

	// The AIs keep a running total with each player, by what each item was worth to them when it moved.
	for (uint8_t i = 0; i < numberOfPlayers; ++i)
	{
		if (nullptr != players[i] && players[i]->automatic && (activeTrade.involved & Bit(i)))
			static_cast<AutoPlayer*>(players[i])->RecordTrade(items, i, game.board);
	}

	tradeActive = false;
	const string none;
	BroadcastEvent(ctTRADEENDED, TradeEnded{ id, static_cast<uint8_t>(toCOMPLETED), -1 }, &none);
	for (const TradeItem& item : items)
	{
		Player* from = players[item.from];
		Player* to = players[item.to];
		switch (item.kind)
		{
		case tiPROPERTY:
			SetOwner(game.board.slots[item.what].property, to);	// any houses go with it
			break;
		case tiMONEY:
			ChangeMoney(from, -item.amount, mrTRADE, to);
			ChangeMoney(to, item.amount, mrTRADE, from);
			break;
		case tiCARD:
		{
			Card* c = HeldCard(from, item.what);
			from->inventory.cards.remove(c);
			to->inventory.cards.push_back(c);
			BroadcastEvent(ctCARDMOVED, CardMoved{ item.from, item.to, item.what });
			break;
		}
		}
	}
	ConsoleLog(lINFO, "Trade %u went through.", id);
	StartNextTrade();
	PropertiesChanged();	// sends the decision again, if there is one
}

void Server::ServiceTrades()
{
	if (!tradeActive || !gameRunning)
		return;
	string problem = TradeProblem(activeTrade.items);
	if (!problem.empty())
		return EndTrade(toIMPOSSIBLE, -1, problem);
	uint64_t now = NowMs();
	if (now >= activeTrade.endsAt)
		return EndTrade(toEXPIRED, -1, "");

	// The AIs in it answer once, a moment after it opens.
	if (now >= aiTradeAt)
	{
		aiTradeAt = UINT64_MAX;
		bool changed = false;
		for (uint8_t i = 0; i < numberOfPlayers; ++i)
		{
			Player* p = players[i];
			if (nullptr == p || !p->automatic || 0 == (activeTrade.involved & Bit(i)) || (activeTrade.accepted & Bit(i)))
				continue;
			string why;
			if (!static_cast<AutoPlayer*>(p)->AcceptsTrade(activeTrade.items, i, game.board, why))
			{
				ConsoleLog(lINFO, "Player %u rejected trade %u: %s", i + 1, activeTrade.id, why.c_str());
				return EndTrade(toREJECTED, i, "");
			}
			ConsoleLog(lINFO, "Player %u accepted trade %u.", i + 1, activeTrade.id);
			activeTrade.accepted |= Bit(i);
			changed = true;
		}
		if (changed && activeTrade.accepted != activeTrade.involved)
		{
			BroadcastTrade();
			if (awaitingAction)
				BroadcastEvent(ctDECISION, CurrentDecision());
		}
	}

	// Everyone's in: it goes through, unless an auction is running (it waits for that to finish, so a
	// trade can't take away money that's been bid).
	if (activeTrade.accepted == activeTrade.involved && !auctionRunning)
		SettleTrade();
}

void Server::CancelTrades()
{
	tradeQueue.clear();
	if (tradeActive)
		EndTrade(toCANCELED, -1, "");
}

void Server::AddTrade(NetworkMessage& msg) const
{
	TradeState ts = {};
	ts.id = activeTrade.id;
	ts.proposer = activeTrade.proposer;
	ts.involved = activeTrade.involved;
	ts.accepted = activeTrade.accepted;
	ts.queued = static_cast<uint8_t>(std::min<size_t>(tradeQueue.size(), UINT8_MAX));
	uint64_t now = NowMs();
	ts.msLeft = activeTrade.endsAt > now ? static_cast<uint32_t>(activeTrade.endsAt - now) : 0;
	ts.count = static_cast<uint8_t>(activeTrade.items.size());
	AddComreg(&msg, ctTRADE, &ts, sizeof(ts));
	for (const TradeItem& item : activeTrade.items)
		AddComreg(&msg, ctTRADEITEM, &item, sizeof(item));
}

void Server::BroadcastTrade()
{
	const char noSession[8] = {};
	NetworkMessage msg;
	SetUpNetworkMessage(&msg, game.session, noSession);
	AddTrade(msg);
	network->Broadcast(msg);
}

void Server::SendTrade(uint8_t seat)
{
	NetworkMessage msg;
	SetUpNetworkMessage(&msg, game.session, players[seat]->session);
	AddTrade(msg);
	network->Send(seat, msg);
}

void Server::PumpMessages()
{
	NetworkMessage nm;
	while (network->GetNetworkMessage(nm))
		ProcessNetworkMessage(nm);
}

uint8_t Server::StillActivePlayers()
{
	// Knock out anyone who has just gone bankrupt (once), then count who's left.
	uint8_t count = 0;
	for (uint8_t i = 0; i < numberOfPlayers; ++i)
	{
		Player* p = players[i];
		if (nullptr == p || !p->active)
			continue;
		if (p->inventory.money < 0 && !RaiseMoney(p))
			return count;	// stopping
		if (p->inventory.money < 0)
		{
			p->active = false;
			p->bankrupt = true;
			ConsoleLog(lINFO, "Player %u has lost the game.", i + 1);
			BroadcastEvent(ctBANKRUPT, BankruptInfo{ i });
			SettleEstate(p);
		}
		else
		{
			++count;
		}
	}
	activePlayers = count;
	return count;
}

// --- changes to the game, each announced to every client ---

void Server::ChangeMoney(Player* p, int32_t delta, MoneyReason reason, Player* other)
{
	const int32_t before = p->inventory.money;
	p->inventory.money += delta;
	if (delta < 0 && p->inventory.money < 0)
		p->creditor = other;	// who they owe, if this sinks them

	MoneyChanged mc = {};
	mc.delta = delta;
	mc.balance = p->inventory.money;
	mc.player = static_cast<uint8_t>(GetPlayerIndex(p));
	mc.reason = reason;
	mc.other = GetPlayerIndex(other);
	BroadcastEvent(ctMONEYCHANGED, mc);

	// Paid to the bank as a penalty (not a purchase): the settings hear what was actually covered.
	if (delta < 0 && nullptr == other && (mrTAX == reason || mrCARD == reason || mrJAIL_FINE == reason))
	{
		const int32_t paid = std::min(-delta, std::max(before, 0));
		const uint8_t seat = static_cast<uint8_t>(mc.player);
		if (paid > 0)
			game.settings.Each([&](Setting& s) { s.OnPayBank(*this, seat, paid, static_cast<uint8_t>(reason)); });
	}
}

uint16_t Server::RentFor(const Property* prop)
{
	if (pPROPERTY == prop->type || nullptr == prop->owner)
		return prop->rents[prop->houseLevel];

	// How many of this kind its owner has (mortgaged ones count).
	size_t owned = 0;
	for (const Property* q : prop->owner->inventory.properties)
		owned += (q->type == prop->type) ? 1 : 0;
	owned = std::clamp<size_t>(owned, 1, prop->rents.size());
	const bool byCard = nullptr != rentCard && rentCard->advancePropType == prop->type;

	if (pRAILROAD == prop->type)
		return static_cast<uint16_t>(prop->rents[owned - 1] * (byCard ? rentCard->amount : 1));
	if (pUTILITY == prop->type)
	{
		if (byCard)
		{
			// The card: throw the dice and pay ten times what comes up. Not a turn's roll, so no doubles.
			pair<uint8_t, uint8_t> roll = RollDice();
			ConsoleLog(lINFO, "Player %u rolled for the utility: %u %u", whoseTurn + 1, roll.first, roll.second);
			BroadcastEvent(ctDICEROLLED, DiceRolled{ whoseTurn, roll.first, roll.second, 0 });
			return static_cast<uint16_t>((roll.first + roll.second) * rentCard->amount);
		}
		return static_cast<uint16_t>(prop->rents[owned - 1] * lastRoll);
	}
	return prop->rents[0];
}

bool Server::RaiseMoney(Player* p)
{
	if (!game.board.CanRaiseMoney(p))
		return true;
	const uint8_t seat = static_cast<uint8_t>(GetPlayerIndex(p));
	Announce(p->name + " owes $" + to_string(-p->inventory.money) + " and has to sell or mortgage to pay it.");
	if (p->automatic)
	{
		AutoPlayer* ai = static_cast<AutoPlayer*>(p);
		BuildKind kind;
		int slot;
		while (p->inventory.money < 0 && (slot = ai->ChooseRaise(game.board, kind)) >= 0)
			Build(p, static_cast<uint8_t>(slot), kind);
		return true;
	}
	// HandleBuild ends the wait once they're out of debt, or have nothing left to raise money with.
	while (p->inventory.money < 0 && game.board.CanRaiseMoney(p))
	{
		ConsoleLog(lINFO, "Waiting for player %u to raise $%d.", seat + 1, -p->inventory.money);
		if (!WaitForAction(dkDEBT, 0, static_cast<uint16_t>(min<int32_t>(-p->inventory.money, 0xFFFF)), seat))
			return false;
		if (taBANKRUPT == chosenAction)
			break;
	}
	return true;
}

void Server::SetFreeParkingPot(int32_t amount)
{
	game.board.FreeParkingMoney = amount;
	BroadcastEvent(ctFREEPARKING, FreeParkingPot{ amount });
}

void Server::SettleEstate(Player* p)
{
	Player* heir = game.settings.rules.heir(p);
	if (nullptr != heir && (heir == p || !heir->active || heir->bankrupt))
		heir = nullptr;
	const list<Property*> props = p->inventory.properties;
	const list<Card*> cards = p->inventory.cards;
	if (props.empty() && cards.empty())
		return;
	const uint8_t seat = static_cast<uint8_t>(GetPlayerIndex(p));
	if (nullptr != heir)
		Announce(heir->name + " inherits everything " + p->name + " had (Inheritance).");
	else
		Announce(p->name + "'s properties go back to the bank.");

	for (Property* prop : props)
	{
		if (nullptr == heir && prop->houseLevel > 0)
		{
			prop->houseLevel = 0;
			BroadcastEvent(ctHOUSESCHANGED, HousesChanged{ prop->slotIndex, 0, NO_SEAT });
		}
		if (nullptr == heir && prop->mortgaged)
			prop->mortgaged = false;	// SetOwner's event carries it
		SetOwner(prop, heir, true);
	}
	for (Card* c : cards)
	{
		p->inventory.cards.remove(c);
		if (nullptr != heir)
		{
			heir->inventory.cards.push_back(c);
			BroadcastEvent(ctCARDMOVED, CardMoved{ seat, static_cast<uint8_t>(GetPlayerIndex(heir)), HeldCardKey(*c) });
		}
		else
		{
			(sCHANCE == c->deck ? game.board.Chance : game.board.CommunityChest).push(c);
			BroadcastEvent(ctCARDMOVED, CardMoved{ seat, CARD_TO_PILE, HeldCardKey(*c) });
		}
	}
	PropertiesChanged();
}

void Server::Transfer(Player* from, Player* to, int32_t amount, MoneyReason reason)
{
	//this will need a rework to take into account player agency, and possible pre-payment trades.
	int32_t received = std::min(amount, std::max(from->inventory.money, 0));
	ChangeMoney(from, -amount, reason, to);
	if (received > 0)
		ChangeMoney(to, received, reason, from);
}

void Server::SetOwner(Property* prop, Player* p, bool quiet)
{
	if (nullptr != prop->owner)
		prop->owner->inventory.properties.remove(prop);
	prop->owner = p;
	if (nullptr != p)
		p->inventory.properties.push_back(prop);

	OwnerChanged oc = {};
	oc.slot = prop->slotIndex;
	oc.owner = GetPlayerIndex(p);
	oc.mortgaged = (prop->mortgaged ? 1 : 0);
	oc.quiet = (quiet ? 1 : 0);
	BroadcastEvent(ctOWNERCHANGED, oc);
}

void Server::Announce(const string& text)
{
	ConsoleLog(lINFO, "%s", text.c_str());
	if (nullptr == network)
		return;
	const char noSession[8] = {};
	NetworkMessage msg;
	SetUpNetworkMessage(&msg, game.session, noSession);
	AddComreg(&msg, ctANNOUNCE, text.data(), text.size());
	network->Broadcast(msg);
}

void Server::PropertiesChanged()
{
	game.settings.Each([&](Setting& s) { s.OnPropertiesChanged(*this); });
	if (awaitingAction)
		BroadcastEvent(ctDECISION, CurrentDecision());
}

void Server::MovePlayer(Player* p, uint8_t to, MoveKind kind)
{
	PlayerMoved pm = {};
	pm.player = static_cast<uint8_t>(GetPlayerIndex(p));
	pm.from = p->slot;
	pm.to = to;
	pm.kind = kind;
	p->slot = to;
	BroadcastEvent(ctPLAYERMOVED, pm);
}

void Server::SetInJail(Player* p, bool inJail)
{
	p->inJail = inJail;
	BroadcastEvent(ctJAILCHANGED, JailChanged{ static_cast<uint8_t>(GetPlayerIndex(p)), static_cast<uint8_t>(inJail ? 1 : 0) });
}

// --- the turn ---

void Server::AdvanceCurrentPlayer()
{
	Player* p = players[whoseTurn];
	// slot is unsigned, so wrap explicitly instead of letting 0 - 1 become 255
	uint8_t to = p->forwards ? (p->slot + 1) % 40 : (p->slot == 0 ? 39 : p->slot - 1);
	MovePlayer(p, to, p->forwards ? mvFORWARD : mvBACKWARD);
	PassSlot(to);
}

// Called for every square a player steps onto, including the last one.
void Server::PassSlot(uint8_t s)
{
	if (game.board.slots[s].type == sGO)
	{
		ChangeMoney(players[whoseTurn], PASS_GO_MONEY, mrPASS_GO);
		ConsoleLog(lINFO, "Player %u gets $%d for passing Go. ($%d)", whoseTurn + 1, PASS_GO_MONEY, players[whoseTurn]->inventory.money);
	}
}

void Server::TakeTurn()
{
	pair<uint8_t, uint8_t> dice;
	Player* p = players[whoseTurn];
	if (!players[whoseTurn]->active)
	{
		ConsoleLog(lINFO, "Skipping player %u's turn, as they are no longer playing.", whoseTurn + 1);
		return;
	}
	// An AI in jail uses a Get Out of Jail Free card if it holds one, before rolling or paying. A person
	// decides while the server waits for their roll (taUSE_JAIL_CARD), so the fine comes after that wait.
	if (p->inJail && p->automatic)
	{
		if (Card* card = JailCard(p))
			UseJailCard(p, card);
	}
	if (!p->automatic && !WaitForAction(dkROLL))
		return;
	if (p->inJail && p->jailDoublesAttempts >= game.settings.rules.jailRolls)
	{
		// The bank's, or the Jail's owner's under Warden.
		Player* warden = game.settings.rules.jailFineTo();
		if (nullptr != warden && warden != p && warden->active)
			Transfer(p, warden, JAIL_FINE, mrJAIL_FINE);
		else
			ChangeMoney(p, -JAIL_FINE, mrJAIL_FINE);
		SetInJail(p, false);
		p->jailDoublesAttempts = 0;
		//TODO: rework this to give the player a chance to resolve payment
		if (p->inventory.money < 0)
		{
			return;
		}
		ConsoleLog(lINFO, "Player %u has gotten out of jail by paying the fine ($%d).", whoseTurn + 1, p->inventory.money);
	}

	if (p->automatic)
		AutoBuild(static_cast<AutoPlayer*>(p));

	dice = RollDice();
	lastRoll = dice.first + dice.second;
	ConsoleLog(lINFO, "Player %u rolled: %u %u", whoseTurn + 1, dice.first, dice.second);
	const bool doubles = game.settings.rules.isDoubles(dice.first, dice.second);
	BroadcastEvent(ctDICEROLLED, DiceRolled{ whoseTurn, dice.first, dice.second, static_cast<uint8_t>(doubles ? 1 : 0) });
	{
		const uint8_t seat = whoseTurn;
		game.settings.Each([&](Setting& s) { s.OnDiceRoll(*this, seat, dice.first, dice.second); });
	}
	if (doubles)
	{
		if (p->inJail)
		{
			SetInJail(p, false);
			p->rolledDoubles = 0;
			p->jailDoublesAttempts = 0;
			ConsoleLog(lINFO, "Player %u has gotten out of jail by rolling doubles.", whoseTurn + 1);
		}
		++p->rolledDoubles;
	}
	else
	{
		p->rolledDoubles = 0;
		if (p->inJail)
		{
			// Still locked up: no move this turn. After the third miss, the fine is paid at the start of the next turn.
			++p->jailDoublesAttempts;
			ConsoleLog(lINFO, "Player %u has failed to get out of jail through rolling doubles (attempt %u).", whoseTurn + 1, p->jailDoublesAttempts);
			return;
		}
	}

	if (p->rolledDoubles == 3)
	{
		SendToJail(p);
		ConsoleLog(lINFO, "Player %u has landed in jail for rolling doubles three times.", whoseTurn + 1);
		return;
	}
	for (int i = dice.first + dice.second; i > 0; --i)
	{
		AdvanceCurrentPlayer();
	}
	LandOnSlot(p->slot);
}

void Server::LandOnSlot(uint8_t sn)
{
	Slot* s = &game.board.slots[sn];
	Player* p = players[whoseTurn];
	Card* c = nullptr;

	++s->timesLanded;
	ConsoleLog(lINFO, "Player %u has landed on %s.", whoseTurn + 1, s->GetString().c_str());
	{
		const uint8_t seat = whoseTurn;
		game.settings.Each([&](Setting& st) { st.OnLandOnSlot(*this, seat, sn); });
	}
	switch (s->type)
	{
	case sPROPERTY:
	{
		Property* prop = s->property;
		if (prop->owner == nullptr)
		{
			if (!OfferProperty(sn))
				return;
		}
		else if (prop->owner != p)
		{
			//someone else owns this. Better pay rent
			if (prop->mortgaged)
			{
				Announce(prop->name + " is mortgaged, so " + p->name + " pays no rent.");
				break;
			}
			if (!game.settings.rules.collectsRent(prop->owner))
			{
				Announce(prop->owner->name + " is in jail, so " + p->name + " pays no rent on " + prop->name + " (No Collection in Jail).");
				break;
			}
			const uint16_t rent = RentFor(prop);
			// Tradeskys, or a Tradesky card (Crazy Cards): or swap one of yours for it. An AI swaps only when it can't pay.
			const bool byCard = !game.settings.rules.rentSwap && nullptr != TradeskyCard(p);
			if ((game.settings.rules.rentSwap || byCard) && game.board.Swappable(prop) && !game.board.SwapChoices(p).empty())
			{
				int give = -1;
				if (p->automatic)
				{
					if (p->inventory.money < static_cast<int32_t>(rent))
						give = static_cast<AutoPlayer*>(p)->ChooseSwap(game.board);
				}
				else
				{
					ConsoleLog(lINFO, "Waiting for player %u to pay $%u rent or swap for %s.", whoseTurn + 1, rent, prop->name.c_str());
					if (!WaitForAction(dkRENT, sn, rent))
						return;
					if (taSWAP == chosenAction)
						give = chosenSlot;
				}
				Card* card = byCard ? TradeskyCard(p) : nullptr;
				if (give >= 0 && byCard && nullptr == card)
					give = -1;	// they traded the card away while deciding: rent it is
				if (give >= 0)
				{
					Swap(p, prop, game.board.slots[give].property, byCard ? "the Tradesky card" : "Tradeskys");
					if (nullptr != card)
						ReturnCard(p, card);
					break;
				}
				if (prop->owner == p || nullptr == prop->owner)
					break;	// a trade while they decided made it theirs
			}
			Transfer(p, prop->owner, rent, mrRENT);
			ConsoleLog(lINFO, "Player %u has paid $%u in rent. ($%d)", whoseTurn + 1, rent, p->inventory.money);
		}
		break;
	}
	case sJAIL:
		// Warden makes the Jail a property you can buy; it never charges rent.
		if (nullptr != s->property && nullptr == s->property->owner && !OfferProperty(sn))
			return;
		break;
	case sGO:
		// *passing* go gets you $200, not landing on it
	case sFREE_PARKING:
	case sVACANT_LOT:
		break;
	case sCOMMUNITY_CHEST:
	case sCHANCE:
	{
		queue<Card*>& deck = (s->type == sCHANCE ? game.board.Chance : game.board.CommunityChest);
		c = deck.front();
		deck.pop();

		CardDrawn cd = {};
		cd.player = whoseTurn;
		cd.deck = static_cast<uint8_t>(c->deck);
		cd.nature = static_cast<uint8_t>(c->nature);
		const string text = c->Text();
		ConsoleLog(lINFO, "Player %u drew %s: %s", whoseTurn + 1, sCHANCE == c->deck ? "Chance" : "Community Chest", text.c_str());
		BroadcastEvent(ctCARDDRAWN, cd, &text);

		DoCard(c);
		if (!IsKeptCard(c->nature))
		{
			deck.push(c);
		}
		// A card that moves you means you land on the new square: rent, buying, tax or another card.
		// Go To Jail is left out, because sitting in jail is all that happens there.
		if (c->nature == cnAdvanceSlotType || c->nature == cnAdvanceProperty || c->nature == cnAdvanceSpaces)
		{
			rentCard = (cnAdvanceSlotType == c->nature) ? c : nullptr;
			LandOnSlot(p->slot);
			rentCard = nullptr;
		}
		break;
	}
	case sINCOME_TAX:
	{
		int32_t tax = static_cast<int32_t>(minimum(static_cast<uint32_t>(p->inventory.totalValue() * .10), 200));
		ChangeMoney(p, -tax, mrTAX);
		ConsoleLog(lINFO, "Player %u has paid $%d in Income Tax. ($%d)", whoseTurn + 1, tax, p->inventory.money);
		break;
	}
	case sLUXURY_TAX:
		ChangeMoney(p, -75, mrTAX);
		ConsoleLog(lINFO, "Player %u has paid the luxury tax. ($%d)", whoseTurn + 1, p->inventory.money);
		break;
	case sGO_TO_JAIL:
		SendToJail(p);
		break;
	}
}

bool Server::OfferProperty(uint8_t sn)
{
	Player* p = players[whoseTurn];
	Property* prop = game.board.slots[sn].property;
	const int32_t price = static_cast<int32_t>(prop->value);

	if (Rules::FREE == game.settings.rules.unownedLanding)
	{
		Announce(p->name + " claimed " + prop->name + " for free (Pioneer).");
		SetOwner(prop, p, true);
		PropertiesChanged();
		return true;
	}

	// A person chooses (HandleTurnAction only takes taBUY if they can afford it); an AI buys if its
	// profile says it can spare the money. Under Compelled Purchase, nobody chooses.
	bool buys;
	if (Rules::MUST_BUY == game.settings.rules.unownedLanding)
	{
		buys = (p->inventory.money >= price);
		if (!buys)
			Announce(p->name + " can't afford " + prop->name + " (Compelled Purchase).");
	}
	else if (p->automatic)
	{
		buys = static_cast<AutoPlayer*>(p)->WantsToBuy(*prop);
	}
	else
	{
		if (!WaitForAction(dkBUY, sn))
			return false;
		buys = (taBUY == chosenAction);
	}
	if (buys)
	{
		SetOwner(prop, p);
		ChangeMoney(p, -price, mrPURCHASE);
		ConsoleLog(lINFO, "Player %u has bought %s ($%d).", whoseTurn + 1, prop->name.c_str(), p->inventory.money);
		PropertiesChanged();
		return true;
	}
	BroadcastEvent(ctPROPERTYDECLINED, PropertyDeclined{ whoseTurn, sn, static_cast<uint8_t>(game.settings.rules.auctions ? 1 : 0) });
	ConsoleLog(lINFO, "Player %u declined to buy %s ($%u, has $%d)%s.", whoseTurn + 1, prop->name.c_str(),
		prop->value, p->inventory.money, game.settings.rules.auctions ? "; it goes to auction" : "");
	if (game.settings.rules.auctions)
	{
		if (!RunAuction(sn))
			return false;
		if (nullptr != prop->owner)
			PropertiesChanged();
	}
	return true;
}

Card* Server::JailCard(Player* p) const
{
	for (Card* held : p->inventory.cards)
	{
		if (cnOutOfJail == held->nature)
			return held;
	}
	return nullptr;
}

void Server::UseJailCard(Player* p, Card* card)
{
	Announce(p->name + " uses " + HeldCardName(HeldCardKey(*card)) + " to get out of jail.");
	ReturnCard(p, card);
	SetInJail(p, false);
	p->jailDoublesAttempts = 0;
}

void Server::ReturnCard(Player* p, Card* c)
{
	p->inventory.cards.remove(c);
	(sCHANCE == c->deck ? game.board.Chance : game.board.CommunityChest).push(c);
	BroadcastEvent(ctCARDMOVED, CardMoved{ static_cast<uint8_t>(GetPlayerIndex(p)), CARD_TO_PILE, HeldCardKey(*c) });
}

void Server::ShuffleLand()
{
	const vector<uint8_t> from = game.board.ShuffleProperties();
	// Deals name properties by square: move theirs along.
	uint8_t to[40];
	for (uint8_t i = 0; i < 40; ++i)
		to[i] = i;
	for (uint8_t i = 0; i < 40; ++i)
	{
		if (from[i] < 40)
			to[from[i]] = i;
	}
	auto remap = [&](Trade& t)
	{
		for (TradeItem& item : t.items)
		{
			if (tiPROPERTY == item.kind && item.what < 40)
				item.what = to[item.what];
		}
	};
	remap(activeTrade);
	for (Trade& t : tradeQueue)
		remap(t);

	LandShuffled ls = {};
	std::copy(from.begin(), from.end(), ls.from);
	BroadcastEvent(ctLANDSHUFFLED, ls);
	ConsoleLog(lINFO, "The properties have been shuffled (Crazy Cards).");
}

void Server::Swap(Player* p, Property* landed, Property* given, const char* why)
{
	Player* owner = landed->owner;
	Announce(p->name + " swapped " + given->name + " for " + owner->name + "'s " + landed->name + " (" + why + ").");
	SetOwner(landed, p, true);
	SetOwner(given, owner, true);
	PropertiesChanged();
}

void Server::DoCard(Card* c)
{
	Player* p = players[whoseTurn];
	uint8_t advanceAmount = (c->amount < 0 ? -c->amount : c->amount);
	switch (c->nature)
	{
	case cnOutOfJail:
	case cnTradesky:
		p->inventory.cards.push_back(c);
		break;
	case cnReverse:
		p->forwards = !p->forwards;
		Announce(p->name + (p->forwards ? " moves forward again." : " now moves backward around the board."));
		break;
	case cnNaturalDisaster:
	{
		bool any = false;
		for (Property* prop : p->inventory.properties)
			any = any || prop->houseLevel > 0;
		Announce(any ? "A storm blows away every house and hotel " + p->name + " owns." : "A storm passes over " + p->name + "'s land, but there's nothing to blow away.");
		for (Property* prop : p->inventory.properties)
		{
			if (prop->houseLevel > 0)
			{
				prop->houseLevel = 0;
				BroadcastEvent(ctHOUSESCHANGED, HousesChanged{ prop->slotIndex, 0, NO_SEAT });
			}
		}
		break;
	}
	case cnLandShuffle:
		ShuffleLand();
		break;
	case cnClumsy:
	{
		const vector<Card*> held(p->inventory.cards.begin(), p->inventory.cards.end());
		if (held.empty())
		{
			Announce(p->name + " is clumsy, but had no cards to drop.");
			break;
		}
		string names;
		for (size_t i = 0; i < held.size(); ++i)
			names += (i == 0 ? "" : (i + 1 == held.size() ? " and " : ", ")) + HeldCardName(HeldCardKey(*held[i]));
		Announce(p->name + " is clumsy and drops " + names + ". Back under the piles they go.");
		for (Card* held1 : held)
			ReturnCard(p, held1);
		break;
	}
	case cnCollectFromBank:
		ChangeMoney(p, c->amount, mrCARD);
		break;
	case cnCollectFromPlayers:
		for (uint8_t i = 0; i < numberOfPlayers; ++i)
		{
			if (players[i] != p && players[i]->active)
				Transfer(players[i], p, c->amount, mrCARD);
		}
		break;
	case cnPayBank:
		ChangeMoney(p, -c->amount, mrCARD);
		break;
	case cnPayPlayers:
		for (uint8_t i = 0; i < numberOfPlayers; ++i)
		{
			if (players[i] != p && players[i]->active)
				Transfer(p, players[i], c->amount, mrCARD);
		}
		break;
	case cnAdvanceSlotType:
	{
		// "Nearest railroad/utility" cards name a property type, everything else a slot type.
		auto matches = [&](const Slot& s)
		{
			if (c->advanceSlotType == sNONE)
				return nullptr != s.property && s.property->type == c->advancePropType;
			return s.type == c->advanceSlotType;
		};
		// at most one lap, so a card with no matching slot can't hang the server
		uint8_t steps = 0;
		do
		{
			AdvanceCurrentPlayer();
		} while (!matches(game.board.slots[p->slot]) && ++steps < 40);
		if (steps == 40)
			ConsoleLog(lERROR, "No slot matches card \"%s\".", c->message.c_str());
		break;
	}
	case cnAdvanceProperty:
	{
		uint8_t steps = 0;
		do
		{
			AdvanceCurrentPlayer();
		} while (!(nullptr != c->target && game.board.slots[p->slot].property == c->target) && ++steps < 40);
		if (steps == 40)
			ConsoleLog(lERROR, "No property named \"%s\" for card \"%s\".", c->advanceProperty.c_str(), c->message.c_str());
		break;
	}
	case cnRepair:
	{
		int32_t total = 0;
		for (Property* prop : p->inventory.properties)
		{
			if (prop->type != pPROPERTY)
				continue;
			if (prop->houseLevel > 0 && prop->houseLevel < 5)
				total += c->amount;
			else if (prop->houseLevel == 5)
				total += c->amount2;
		}
		if (total > 0)
			ChangeMoney(p, -total, mrCARD);
		break;
	}
	case cnAdvanceSpaces:
		if (c->amount < 0)
		{
			p->forwards = !p->forwards;
		}
		for (int8_t i = 0; i != advanceAmount; ++i)
		{
			AdvanceCurrentPlayer();
		}
		if (c->amount < 0)
		{
			p->forwards = !p->forwards;
		}
		break;
	case cnGoToJail:
		SendToJail(p);
		break;
	default:
		ConsoleLog(lERROR, "Card type %d not implemented.", c->nature);
	}
}

// Moves straight to jail: no passing Go, no extra turn, and a fresh set of escape attempts.
void Server::SendToJail(Player* p)
{
	++game.board.slots[JAIL_SLOT].timesLanded;	// being sent there counts as landing on it
	if (game.settings.rules.justVisiting(p))
	{
		// Warden: the Jail's owner is taken there, but there was a misunderstanding. Still no extra turn.
		MovePlayer(p, JAIL_SLOT, mvJUMP);
		p->rolledDoubles = 0;
		Announce(p->name + " was taken to jail, but there was a misunderstanding: they own it. Just visiting.");
		return;
	}
	MovePlayer(p, JAIL_SLOT, mvJUMP);
	SetInJail(p, true);
	p->rolledDoubles = 0;
	p->jailDoublesAttempts = 0;
}

// --- messages from clients ---

void Server::ProcessNetworkMessage(const NetworkMessage& nm)
{
	// Chat is two links (the ChatMessage, then its text), so it's handled as a whole message.
	if (!nm.comregs.empty() && ctCHAT == nm.comregs.front().header.linkType)
	{
		HandleChat(nm);
		return;
	}
	// So is a proposed trade: a ProposeTrade, then its items.
	if (!nm.comregs.empty() && ctPROPOSETRADE == nm.comregs.front().header.linkType)
	{
		HandleProposeTrade(nm);
		return;
	}

	for (const LinkEntry& link : nm.comregs)
	{
		ConsoleLog(lVERBOSE, "Got network message of type: %s", ComregTypeName(link.header.linkType));

		switch (link.header.linkType)
		{
		case ctJOINGAME:
			HandleJoinGame(nm.hSocket, link);
			break;
		case ctTURNACTION:
			HandleTurnAction(nm.hSocket, link);
			break;
		case ctCHOOSECOLOR:
			HandleChooseColor(nm.hSocket, link);
			break;
		case ctCHOOSENAME:
			HandleChooseName(nm.hSocket, link);
			break;
		case ctBUILD:
			HandleBuild(nm.hSocket, link);
			break;
		case ctBID:
			HandleBid(nm.hSocket, link);
			break;
		case ctTRADERESPONSE:
			HandleTradeResponse(nm.hSocket, link);
			break;
		default:
			ConsoleLog(lERROR, "Network message of type %s not implemented yet.", ComregTypeName(link.header.linkType));
			break;
		}
	}
}

int Server::SeatForSocket(SOCKET s)
{
	for (uint8_t i = 0; i < numberOfPlayers; ++i)
	{
		if (network->GetSocket(i) == s)
			return i;
	}
	return -1;
}

void Server::HandleTurnAction(SOCKET s, const LinkEntry& link)
{
	const TurnAction* ta = link.As<TurnAction>();
	int seat = SeatForSocket(s);
	if (nullptr == ta || seat < 0)
		return;

	auto refuse = [&](const char* why)
	{
		ConsoleLog(lINFO, "Refused an action from player %d: %s", seat + 1, why);
		SendNotice(static_cast<uint8_t>(seat), why);
	};

	if (!gameRunning)
		return refuse("The game isn't running.");
	if (seat != (awaitingAction ? pendingSeat : whoseTurn))
		return refuse("It isn't your turn.");
	if (!awaitingAction)
		return refuse("Wait a moment, your turn is still being played.");

	const bool inDebt = (dkDEBT == pendingDecision);
	if (inDebt != (taBANKRUPT == ta->action))
		return refuse(inDebt ? "Sell buildings or mortgage properties to pay what you owe, or declare bankruptcy." : "You aren't in debt.");

	const bool buying = (dkBUY == pendingDecision);
	const Property* onOffer = buying ? game.board.slots[pendingSlot].property : nullptr;
	if (buying && nullptr == onOffer)
		return;
	if (buying && taBUY != ta->action && taDECLINE != ta->action)
	{
		string why = "Decide whether to buy " + onOffer->name + " first.";
		return refuse(why.c_str());
	}

	const bool renting = (dkRENT == pendingDecision);
	if (renting && taPAY_RENT != ta->action && taSWAP != ta->action)
		return refuse("Pay the rent or swap first.");
	if (!renting && (taPAY_RENT == ta->action || taSWAP == ta->action))
		return refuse("There's no rent to pay right now.");

	if (taUSE_JAIL_CARD == ta->action)
	{
		Player* p = players[seat];
		if (dkROLL != pendingDecision || !p->inJail)
			return refuse("You can only use a jail card in jail, before you roll.");
		Card* card = JailCard(p);
		if (nullptr == card)
			return refuse("You don't have a Get Out of Jail Free card.");
		UseJailCard(p, card);
		// Out of jail, and it's still their roll: say so again, since clients take any event as the end of the
		// decision they were showing.
		BroadcastEvent(ctDECISION, CurrentDecision());
		return;
	}
	if (taSWAP == ta->action)
	{
		const Property* landed = game.board.slots[pendingSlot].property;
		const Property* given = (ta->slot < 40) ? game.board.slots[ta->slot].property : nullptr;
		if (nullptr == given || given->owner != players[seat])
			return refuse("You can only swap a property of your own.");
		if (!game.board.Swappable(given))
			return refuse("You can't swap a property that's part of a monopoly.");
		if (!game.board.Swappable(landed))
			return refuse("That property can't be swapped any more. Pay the rent.");
		chosenSlot = ta->slot;
	}
	else if (taPAY_RENT == ta->action || taBANKRUPT == ta->action)
	{
	}
	else if (taROLL == ta->action)
	{
		if (dkROLL != pendingDecision)
			return refuse("You've already rolled. Press E to end your turn.");
	}
	else if (taEND_TURN == ta->action)
	{
		if (dkEND_TURN != pendingDecision)
		{
			if (players[seat]->rolledDoubles > 0)
				return refuse("You rolled doubles, so you have to roll again before ending your turn.");
			return refuse("You have to roll before you can end your turn.");
		}
	}
	else if (taBUY == ta->action || taDECLINE == ta->action)
	{
		if (!buying)
			return refuse("There's nothing to buy right now.");
		int32_t price = static_cast<int32_t>(onOffer->value);
		if (taBUY == ta->action && players[seat]->inventory.money < price)
		{
			string why = "You need $" + to_string(price - players[seat]->inventory.money) + " more to buy " + onOffer->name + ".";
			return refuse(why.c_str());
		}
	}
	else
	{
		return;
	}

	chosenAction = static_cast<TurnActionKind>(ta->action);
	awaitingAction = false;
	actionReceived = true;
}

// The player whose turn it is builds or sells one building, while the server is waiting on them
// (before they roll, or before they end their turn). As many times as they like.
void Server::HandleBuild(SOCKET s, const LinkEntry& link)
{
	const BuildRequest* br = link.As<BuildRequest>();
	int seat = SeatForSocket(s);
	if (nullptr == br || seat < 0)
		return;
	auto refuse = [&](const string& why)
	{
		ConsoleLog(lINFO, "Refused a build from player %d: %s", seat + 1, why.c_str());
		SendNotice(static_cast<uint8_t>(seat), why);
	};
	if (!gameRunning)
		return refuse("The game isn't running.");
	if (seat != (awaitingAction ? pendingSeat : whoseTurn))
		return refuse("You can only build on your turn.");
	if (!awaitingAction)
		return refuse("Wait a moment, your turn is still being played.");
	if (br->action > bdUNMORTGAGE)
		return;

	Player* p = players[seat];
	const BuildKind kind = static_cast<BuildKind>(br->action);	// the same order
	if (dkDEBT == pendingDecision && BuildKind::BUILD == kind)
		return refuse("You can't build while you're in debt.");
	string problem = game.board.BuildProblem(p, br->slot, kind);
	if (!problem.empty())
		return refuse(problem);

	Build(p, br->slot, kind);

	// In debt: done once they're out of it (or have nothing left to sell or mortgage); else it's what they owe now.
	if (dkDEBT == pendingDecision)
	{
		if (p->inventory.money >= 0 || !game.board.CanRaiseMoney(p))
		{
			chosenAction = taEND_TURN;
			awaitingAction = false;
			actionReceived = true;
			return;
		}
		pendingAmount = static_cast<uint16_t>(min<int32_t>(-p->inventory.money, 0xFFFF));
	}

	// Still their move: say so again, since clients take any event as the end of the decision they were showing.
	BroadcastEvent(ctDECISION, CurrentDecision());
}

void Server::Build(Player* p, uint8_t slot, BuildKind kind)
{
	Property* prop = game.board.slots[slot].property;
	uint8_t who = static_cast<uint8_t>(GetPlayerIndex(p));
	if (BuildKind::MORTGAGE == kind || BuildKind::UNMORTGAGE == kind)
	{
		const bool on = (BuildKind::MORTGAGE == kind);
		prop->mortgaged = on;
		BroadcastEvent(ctMORTGAGECHANGED, MortgageChanged{ slot, static_cast<uint8_t>(on ? 1 : 0), who });
		if (on)
			ChangeMoney(p, prop->mortgage, mrMORTGAGE);
		else
			ChangeMoney(p, -UnmortgageCost(prop->mortgage), mrUNMORTGAGE);
		ConsoleLog(lINFO, "Player %d %s %s. ($%d)", who + 1, on ? "mortgaged" : "paid off the mortgage on",
			prop->name.c_str(), p->inventory.money);
		return;
	}
	int32_t cost = prop->houseCost;
	if (BuildKind::BUILD == kind)
		++prop->houseLevel;
	else
		--prop->houseLevel;
	uint8_t seat = static_cast<uint8_t>(GetPlayerIndex(p));
	BroadcastEvent(ctHOUSESCHANGED, HousesChanged{ slot, prop->houseLevel, seat });
	if (BuildKind::BUILD == kind)
		ChangeMoney(p, -cost, mrBUILD);
	else
		ChangeMoney(p, cost / 2, mrSELL_BUILDING);
	ConsoleLog(lINFO, "Player %d %s on %s; it's at level %u. ($%d)", seat + 1,
		BuildKind::BUILD == kind ? "built" : "sold a building", prop->name.c_str(), prop->houseLevel, p->inventory.money);
}

// Before it rolls, an AI builds one house at a time, as long as BuildProblem allows it and it would
// still have its profile's cash on hand afterwards (AutoPlayer::ChooseBuild picks where).
void Server::AutoBuild(AutoPlayer* ai)
{
	int slot;
	while ((slot = ai->ChooseUnmortgage(game.board)) >= 0)
		Build(ai, static_cast<uint8_t>(slot), BuildKind::UNMORTGAGE);
	while ((slot = ai->ChooseBuild(game.board)) >= 0)
		Build(ai, static_cast<uint8_t>(slot), BuildKind::BUILD);
}

bool Server::ColorTaken(uint8_t color)
{
	for (uint8_t i = 0; i < numberOfPlayers; ++i)
	{
		if (nullptr != players[i] && players[i]->color == color)
			return true;
	}
	return false;
}

// A person picks their color. Messages are handled one at a time, so when two people pick the same
// color at once, whichever pick arrives first gets it, and the other is told to pick again (by then
// their picker shows the color as taken). A pick is final.
void Server::HandleChooseColor(SOCKET s, const LinkEntry& link)
{
	const ChooseColor* cc = link.As<ChooseColor>();
	int seat = SeatForSocket(s);
	if (nullptr == cc || seat < 0)
		return;
	Player* p = players[seat];
	if (p->automatic)
		return;
	if (NO_PLAYER_COLOR != p->color)
	{
		SendNotice(static_cast<uint8_t>(seat), "You've already chosen your color.");
		return;
	}
	if (cc->color < HUMAN_COLOR_FIRST || cc->color >= HUMAN_COLOR_FIRST + COLORS_PER_SET)
		return;
	if (ColorTaken(cc->color))
	{
		ConsoleLog(lINFO, "Player %d picked color %u, but it was already taken.", seat + 1, cc->color);
		SendNotice(static_cast<uint8_t>(seat), "Someone just took that color. Pick another.");
		return;
	}

	p->color = cc->color;
	ConsoleLog(lINFO, "Player %d chose color %u.", seat + 1, cc->color);
	BroadcastEvent(ctCOLORCHANGED, ColorChanged{ static_cast<uint8_t>(seat), cc->color });
}

bool Server::NameTaken(const string& name, int except)
{
	auto lower = [](string s)
	{
		for (char& c : s)
			c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
		return s;
	};
	const string wanted = lower(name);
	for (int i = 0; i < numberOfPlayers; ++i)
	{
		if (i != except && nullptr != players[i] && lower(players[i]->name) == wanted)
			return true;
	}
	return false;
}

// A person names themselves, once they have a color. Like colors, the first to ask for a name gets it,
// and anyone else asking for it (in any capitalization) is told to try another. A name is final.
void Server::HandleChooseName(SOCKET s, const LinkEntry& link)
{
	int seat = SeatForSocket(s);
	if (seat < 0)
		return;
	Player* p = players[seat];
	if (p->automatic)
		return;
	auto refuse = [&](const char* why)
	{
		ConsoleLog(lINFO, "Refused a name from player %d: %s", seat + 1, why);
		SendNotice(static_cast<uint8_t>(seat), why);
	};
	if (p->named)
		return refuse("You've already chosen your name.");
	if (NO_PLAYER_COLOR == p->color)
		return refuse("Choose your color first.");

	string name = CleanPlayerName(link.AsString());
	if (name.empty())
		return refuse("Type a name using letters or numbers.");
	if (NameTaken(name, seat))
		return refuse("Someone already has that name. Try another.");

	p->name = name;
	p->named = true;
	ConsoleLog(lINFO, "Player %d is now called %s.", seat + 1, name.c_str());
	BroadcastEvent(ctNAMECHANGED, NameChanged{ static_cast<uint8_t>(seat) }, &name);
}

// Anyone seated can chat at any time, in the lobby, during the game, and after it. The text is
// checked again here (a client can send anything) and goes out to everyone, the sender included,
// so every screen shows the same lines in the same order.
void Server::HandleChat(const NetworkMessage& nm)
{
	int seat = SeatForSocket(nm.hSocket);
	if (seat < 0 || nm.comregs.size() < 2)
		return;
	const LinkEntry& textLink = *std::next(nm.comregs.begin());
	if (ctSTRING != textLink.header.linkType)
		return;
	string text = CleanChatText(textLink.AsString());
	if (text.empty())
		return;

	ConsoleLog(lINFO, "Chat from player %d: %s", seat + 1, text.c_str());
	BroadcastEvent(ctCHAT, ChatMessage{ static_cast<uint8_t>(seat) }, &text);
}

void Server::HandleJoinGame(SOCKET s, const LinkEntry& link)
{
	const JoinGame* jg = link.As<JoinGame>();
	if (nullptr == jg)
	{
		ConsoleLog(lVERBOSE, "Received a malformed JoinGame.");
		return;
	}
	if (0 != memcmp(jg->secret, rot13("DowntownDynasty").c_str(), 15))
	{
		ConsoleLog(lVERBOSE, "A player has failed to send the correct secret.");
		return;
	}

	int playerIndex = -1;
	bool rejoin = false;

	// A seat belongs to whoever first joined it. A client that sends this game's session and a seat's
	// own session gets that seat back (after a dropped connection, or a restart: the client keeps both
	// on disk). A session from some other game just counts as a first join.
	if (jg->clientSession[0] != '\0' && 0 == memcmp(jg->gameSession, game.session, 8))
	{
		for (uint8_t i = 0; i < numberOfPlayers; ++i)
		{
			if (nullptr != players[i] && !players[i]->automatic && players[i]->connected
				&& 0 == memcmp(players[i]->session, jg->clientSession, 8))
			{
				playerIndex = i;
				rejoin = true;
				break;
			}
		}
	}

	// Otherwise only a seat nobody has joined yet. Once the game starts, every person's seat is taken,
	// so no one new can get in, and a dropped player's seat waits for them.
	if (playerIndex < 0)
	{
		for (uint8_t i = 0; i < numberOfPlayers; ++i)
		{
			if (nullptr != players[i] && !players[i]->automatic && !players[i]->connected)
			{
				playerIndex = i;
				break;
			}
		}
	}

	if (playerIndex < 0)
	{
		string why = gameRunning ? "This game is already under way, and every seat belongs to someone."
			: "This game is full: every seat belongs to someone.";
		ConsoleLog(lINFO, "Refused a join: %s", why.c_str());
		const char noSession[8] = {};
		NetworkMessage msg;
		SetUpNetworkMessage(&msg, game.session, noSession);
		AddComreg(&msg, ctJOINREFUSED, why.data(), why.size());
		network->SendToSocket(s, msg);	// the client closes the connection once it has read this
		return;
	}

	// The seat is still connected from somewhere else. The first connection keeps it: this one is told
	// to wait and try again, and we check the old one is really there. If it doesn't answer within a
	// few seconds it's dropped, and the next try gets in.
	if (rejoin)
	{
		SOCKET current = network->GetSocket(static_cast<uint8_t>(playerIndex));
		if (INVALID_SOCKET != current && current != s)
		{
			string why = "Your seat is being played from another window. Waiting for it to be free...";
			ConsoleLog(lINFO, "Player %d's seat was asked for from a second connection; it's still in use.", playerIndex + 1);
			const char noSession[8] = {};
			NetworkMessage msg;
			SetUpNetworkMessage(&msg, game.session, noSession);
			AddComreg(&msg, ctSEATBUSY, why.data(), why.size());
			network->SendToSocket(s, msg);	// the client closes the connection and tries again later
			network->Probe(static_cast<uint8_t>(playerIndex));
			return;
		}
	}

	if (!network->AssignPlayer(s, static_cast<uint8_t>(playerIndex)))
	{
		ConsoleLog(lWARN, "Join from a socket that is no longer connected; ignoring.");
		return;
	}

	if (!rejoin)
		CreatePlayerSessionString(static_cast<uint8_t>(playerIndex));
	players[playerIndex]->connected = true;
	ConsoleLog(lINFO, "Player %d has %s the game. (Session: %.8s)", playerIndex + 1,
		rejoin ? "rejoined" : "joined", players[playerIndex]->session);

	// The board goes before the players, because the players message refers to properties by slot.
	uint8_t seat = static_cast<uint8_t>(playerIndex);
	ReplyJoinGame(seat);
	SendWholeBoard(seat);
	SendPlayers(seat);
	SendSettings(seat);

	// Someone rejoining mid-game needs to know whose turn it is, and what we're waiting for.
	if (gameRunning)
	{
		SendEvent(seat, ctTURNSTARTED, TurnStarted{ whoseTurn });
		if (awaitingAction)
			SendEvent(seat, ctDECISION, CurrentDecision());
		if (auctionRunning)
			SendEvent(seat, ctAUCTION, CurrentAuction());
		if (tradeActive)
			SendTrade(seat);
	}
	// Or after it's over: how it went, and who won.
	else if (gameFinished)
	{
		network->Send(seat, StatsMessage());
		SendEvent(seat, ctGAMEOVER, finalResult);
	}
}

int8_t Server::GetPlayerIndex(Player* p)
{
	if (nullptr == p)
		return -1;
	for (uint8_t index = 0; index < MAX_PLAYERS; ++index)
	{
		if (players[index] == p)
			return index;
	}
	return -1;
}

bool Server::GetGameSessionFromDisk()
{
	char* lastSession = ReadTextFile(GAME_SESSION_FILE);
	if (nullptr == lastSession)
	{
		return false;
	}
	memcpy(this->game.session, lastSession, 8);
	delete[] lastSession;
	return true;
}

void Server::CreateGameSessionString()
{
	randomString(this->game.session, 8);
}

// --- messages to clients ---

template <class T>
void Server::BroadcastEvent(ComregType type, const T& ev, const string* text)
{
	if (nullptr == network)
		return;
	const char noSession[8] = {};
	NetworkMessage msg;
	SetUpNetworkMessage(&msg, game.session, noSession);
	AddComreg(&msg, type, &ev, sizeof(ev));
	if (nullptr != text)
		AddString(&msg, *text);
	network->Broadcast(msg);
}

template <class T>
void Server::SendEvent(uint8_t playerIndex, ComregType type, const T& ev)
{
	NetworkMessage msg;
	SetUpNetworkMessage(&msg, game.session, players[playerIndex]->session);
	AddComreg(&msg, type, &ev, sizeof(ev));
	network->Send(playerIndex, msg);
}

void Server::SendNotice(uint8_t playerIndex, const string& text)
{
	NetworkMessage msg;
	SetUpNetworkMessage(&msg, game.session, players[playerIndex]->session);
	AddComreg(&msg, ctNOTICE, text.data(), text.size());
	network->Send(playerIndex, msg);
}

void Server::ReplyJoinGame(uint8_t playerIndex)
{
	NetworkMessage msg;
	SetUpNetworkMessage(&msg, game.session, players[playerIndex]->session);
	JoinGame jg = {};
	jg.playerNum = playerIndex;
	memcpy(jg.gameSession, game.session, 8);
	memcpy(jg.clientSession, players[playerIndex]->session, 8);
	memcpy(jg.secret, rot13("DowntownDynasty").c_str(), 15);
	jg.playerCount = this->numberOfPlayers;
	AddComreg(&msg, ctJOINGAME, &jg, sizeof(jg));
	network->Send(playerIndex, msg);
}

void Server::SendPlayers(uint8_t playerIndex)
{
	ConsoleLog(lINFO, "Sending Players...");
	NetworkMessage msg;
	SetUpNetworkMessage(&msg, game.session, players[playerIndex]->session);
	for (uint8_t i = 0; i < numberOfPlayers; ++i)
	{
		Player* p = players[i];
		if (nullptr == p)
			continue;

		PlayerInfo pi = {};
		pi.automatic = (p->automatic ? 1 : 0);
		pi.inJail = (p->inJail ? 1 : 0);
		pi.slot = p->slot;
		pi.playerIndex = i;
		pi.color = p->color;
		pi.bankrupt = (p->bankrupt ? 1 : 0);
		pi.named = (p->named ? 1 : 0);
		pi.connected = (p->automatic || network->IsConnected(i)) ? 1 : 0;
		AddComreg(&msg, ctPLAYERINFO, &pi, sizeof(pi));

		AddString(&msg, p->name);

		PlayerInventoryInfo pii = {};
		pii.money = p->inventory.money;
		AddComreg(&msg, ctPLAYERINVENTORYINFO, &pii, sizeof(pii));

		// Always sent, even when empty, so the receiver can rely on the ordering.
		vector<uint8_t> properties;
		for (Property* prop : p->inventory.properties)
			properties.push_back(prop->slotIndex);
		AddComreg(&msg, ctUINT8ARRAY, properties.data(), properties.size());

		for (Card* card : p->inventory.cards)
		{
			CardInfo ci = {};
			ci.deck = static_cast<uint8_t>(card->deck);
			ci.nature = static_cast<uint8_t>(card->nature);
			AddComreg(&msg, ctCARDINFO, &ci, sizeof(ci));
			AddString(&msg, card->Text());
		}
	}
	if (!network->Send(playerIndex, msg))
		ConsoleLog(lERROR, "Network Send error!");
}

void Server::SaveGameSessionToDisk()
{
	if (!WriteTextFile(GAME_SESSION_FILE, this->game.session, 8))
	{
		ConsoleLog(lWARN, "Failed to write current game session to file.");
	}
	else
	{
		ConsoleLog(lINFO, "Saved game session (%8s) to disk.", this->game.session);
	}
}

void Server::CreatePlayerSessionString(uint8_t playerNum)
{
	randomString(this->players[playerNum]->session, 8);
}

void Server::SendSettings(uint8_t playerIndex)
{
	const vector<Setting*>& on = game.settings.Active();
	NetworkMessage msg;
	SetUpNetworkMessage(&msg, game.session, players[playerIndex]->session);
	SettingsInfo info = { static_cast<uint8_t>(on.size()) };
	AddComreg(&msg, ctSETTINGS, &info, sizeof(info));
	for (const Setting* s : on)
	{
		AddString(&msg, s->Id());
		AddString(&msg, s->Name());
	}
	if (!network->Send(playerIndex, msg))
		ConsoleLog(lERROR, "Network Send error!");
	if (game.settings.IsOn("free-parking-money"))
		SendEvent(playerIndex, ctFREEPARKING, FreeParkingPot{ game.board.FreeParkingMoney });
}

void Server::SendWholeBoard(uint8_t playerIndex)
{
	ConsoleLog(lINFO, "Sending Board...");
	NetworkMessage msg;
	SetUpNetworkMessage(&msg, game.session, players[playerIndex]->session);
	for (uint8_t i = 0; i < 40; ++i)
	{
		const Slot& slot = game.board.slots[i];
		Property* prop = slot.property;	// any square can hold one (Warden's Jail)

		SlotInfo si = {};
		si.hasProperty = (nullptr != prop ? 1 : 0);
		si.slotNum = i;
		// A property slot is always followed by PropertyInfo + name, so only call it
		// a property if we actually have one to send.
		si.slotType = static_cast<uint8_t>(slot.type == sPROPERTY && nullptr == prop ? sNONE : slot.type);
		AddComreg(&msg, ctSLOTINFO, &si, sizeof(si));

		if (nullptr != prop)
		{
			PropertyInfo info = {};
			info.color = prop->color;
			info.value = prop->value;
			for (size_t r = 0; r < 6 && r < prop->rents.size(); ++r)
				info.rents[r] = prop->rents[r];
			info.mortgage = prop->mortgage;
			info.houseCost = prop->houseCost;
			info.houseLevel = prop->houseLevel;
			info.propertyType = prop->type;
			info.ownerIndex = GetPlayerIndex(prop->owner);	// -1 when unowned
			info.mortgaged = (prop->mortgaged ? 1 : 0);
			info.icon = prop->icon;
			AddComreg(&msg, ctPROPERTYINFO, &info, sizeof(info));
			AddString(&msg, prop->name);
		}
	}
	if (!network->Send(playerIndex, msg))
		ConsoleLog(lERROR, "Network Send error!");
}

void Server::IncrementTurn()
{
	// The standard rule is the next seat still in the game; a setting can change it.
	whoseTurn = game.settings.rules.nextTurn(*this, whoseTurn);
}

pair<uint8_t, uint8_t> Server::RollDice()
{
	uint8_t dieone;
	uint8_t dietwo;

	dieone = static_cast<uint8_t>(RandomInt(1, 6));
	dietwo = static_cast<uint8_t>(RandomInt(1, 6));

	return pair<uint8_t, uint8_t>(dieone, dietwo);
}
