#pragma once
#include "AutoPlayer.h"
#include "Game.h"
#include "Network.h"
#include "common.h"
#include <cstdint>
#include <deque>
#include <string>
#include <vector>
using namespace std;

class Server
{
public:
	// `settings`: the ids of the game settings to play with (see Settings.h).
	Server(uint8_t numPlayers, uint8_t numAutoPlayers, const vector<string>& settings = {});
	~Server();
	uintptr_t StartRunning();
	void Run();

	void TakeTurn();
	uint8_t StillActivePlayers();
	void IncrementTurn();
	pair<uint8_t, uint8_t> RollDice();
	void AdvanceCurrentPlayer();
	void PassSlot(uint8_t);
	void LandOnSlot(uint8_t);
	void DoCard(Card*);
	void SendToJail(Player*);
	void ProcessNetworkMessage(const NetworkMessage& nm);
	int8_t GetPlayerIndex(Player*);

	Player* players[MAX_PLAYERS];
	uint8_t numberOfPlayers;
	uint8_t activePlayers;
	uint8_t whoseTurn;
	Game game;
	Network* network;

	// Every change to the game goes through one of these, so every client hears about it, in order.
	// Settings change the game through these too.
	void ChangeMoney(Player* p, int32_t delta, MoneyReason reason, Player* other = nullptr);
	// Moves money between players. Someone who can't cover it hands over what they have and goes into debt for the rest.
	void Transfer(Player* from, Player* to, int32_t amount, MoneyReason reason);
	// quiet: an Announce (made first) describes it, so clients don't log it as bought.
	void SetOwner(Property* prop, Player* p, bool quiet = false);
	void MovePlayer(Player* p, uint8_t to, MoveKind kind);
	void SetInJail(Player* p, bool inJail);
	// A line in everyone's game log (and the server's), for what the other events don't describe.
	void Announce(const string& text);
	// Free Parking Money's pot: sets it and tells everyone.
	void SetFreeParkingPot(int32_t amount);
	// Adds or sells one building on a street, already checked against Board::BuildProblem: the houses
	// change, then the money change.
	void Build(Player* p, uint8_t slot, BuildKind kind);
private:
	void HandleJoinGame(SOCKET s, const LinkEntry& link);
	void HandleTurnAction(SOCKET s, const LinkEntry& link);
	void HandleChat(const NetworkMessage& nm);
	void HandleChooseColor(SOCKET s, const LinkEntry& link);
	bool ColorTaken(uint8_t color);	// some seated player already has it
	void HandleChooseName(SOCKET s, const LinkEntry& link);
	void HandleBuild(SOCKET s, const LinkEntry& link);
	void HandleBid(SOCKET s, const LinkEntry& link);
	bool NameTaken(const string& name, int except);	// another player (not seat `except`) has it, ignoring case
	bool GetGameSessionFromDisk();
	void CreateGameSessionString();
	void ReplyJoinGame(uint8_t playerIndex);
	void SendPlayers(uint8_t playerIndex);
	void SaveGameSessionToDisk();
	void CreatePlayerSessionString(uint8_t playerNum);
	void SendWholeBoard(uint8_t playerIndex);
	void SendSettings(uint8_t playerIndex);

	void AutoBuild(AutoPlayer* ai);
	// Who owns what has changed: tells the settings (Forced Upgrade builds), then, if a person was in the middle
	// of a decision, sends it again (clients take any event as the end of the one they were showing).
	void PropertiesChanged();
	// The current player landed on an unowned property: buy it, pass (auction), or what the settings say.
	// Returns false if the server is stopping.
	bool OfferProperty(uint8_t slot);
	// Tradeskys or a Tradesky card (`why` names which, for the log): p takes landed from its owner and gives them given.
	void Swap(Player* p, Property* landed, Property* given, const char* why);
	// A held card goes back under its pile (a Tradesky card once it's used).
	void ReturnCard(Player* p, Card* c);
	// A Get Out of Jail Free card p holds, or nullptr; and using one: out of jail, the card back under its pile.
	Card* JailCard(Player* p) const;
	void UseJailCard(Player* p, Card* card);
	// Crazy Cards' Land Shuffle: the properties trade places on the board, mid-game. Deals that name them move
	// along, and everyone is sent the new order (ctLANDSHUFFLED).
	void ShuffleLand();
	// A player has just gone bankrupt: their properties and held cards go to the heir Rules::heir names
	// (Inheritance), or back to the bank (houses taken down, cards back under their piles).
	void SettleEstate(Player* p);
	// A player below $0 tries to get back to $0 by selling buildings and mortgaging: an AI by itself, a person
	// while the server waits on them (dkDEBT). False if the server is stopping.
	bool RaiseMoney(Player* p);
	// What landing on prop costs: a street by its houses, a railroad by how many its owner has, a utility by
	// the roll times 4 (one owned) or 10 (both). A "nearest railroad/utility" card (rentCard) doubles the
	// railroad, or rolls again for the utility and charges ten times that.
	uint16_t RentFor(const Property* prop);

	// Sends DecisionRequired for the current player and handles messages until they act; the action
	// they chose is left in chosenAction. `slot` is the property on offer for dkBUY.
	// Returns false if the server is stopping instead. No time limit: if the player has dropped,
	// it waits for them to come back (or for every person to leave).
	// Waits on seat (whoseTurn when it's -1) for kind.
	bool WaitForAction(DecisionKind kind, uint8_t slot = 0, uint16_t amount = 0, int seat = -1);
	// The decision the server is waiting on, as it's sent to clients.
	DecisionRequired CurrentDecision() const;
	// True once the server should stop: the program is quitting, or every human has disconnected.
	// Also tells everyone about connections that have dropped or come back (CheckConnections).
	bool ShouldStop();
	void CheckConnections();
	bool AnyHumanConnected();
	int SeatForSocket(SOCKET s);

	template <class T> void BroadcastEvent(ComregType type, const T& ev, const string* text = nullptr);
	template <class T> void SendEvent(uint8_t playerIndex, ComregType type, const T& ev);
	void SendNotice(uint8_t playerIndex, const string& text);

	// End-of-game statistics (GameStats). The server keeps them all (landings are in Slot::timesLanded), so a
	// client that restarts can be sent them again.
	void RecordMoney();				// adds everyone's cash now: at the start of the game, then after each turn
	NetworkMessage StatsMessage() const;
	struct MoneyRow { int32_t cash[MAX_PLAYERS]; };
	vector<MoneyRow> moneyHistory;
	bool gameFinished = false;		// it ended by itself, and finalResult says how
	GameOver finalResult = { -1 };

	bool hasHumans = false;			// any seat is a person (so the game ends when they all leave)
	bool gameRunning = false;
	bool stopping = false;
	bool awaitingAction = false;	// waiting for players[whoseTurn] to send pendingDecision
	DecisionKind pendingDecision = dkROLL;
	int lastRoll = 0;				// the current player's last roll (both dice), for utility rent
	const Card* rentCard = nullptr;	// the advance card that brought them to this square, while LandOnSlot runs
	uint8_t pendingSeat = 0;		// who it's waiting on: whoseTurn, except for a debt
	uint8_t pendingSlot = 0;		// dkBUY: the property on offer; dkRENT: the one landed on
	uint16_t pendingAmount = 0;		// dkRENT: the rent
	uint8_t chosenSlot = 0;			// taSWAP: the property they give
	bool actionReceived = false;
	TurnActionKind chosenAction = taROLL;
	bool wasConnected[MAX_PLAYERS] = {};	// what everyone was last told about each seat's connection


	// Auctions every player still in the game for a property: handles messages (bids come in through
	// HandleBid) and gives each AI a chance to bid every tick, until no one has bid for the auction's
	// length. The high bidder then pays and gets it; with no bids it stays unowned. Returns false if the
	// server is stopping instead. An AI-only game runs it faster (shorter timer, ticks and AI waits).
	bool RunAuction(uint8_t slot);
	void PlaceBid(uint8_t seat, int32_t amount);
	AuctionState CurrentAuction() const;
	bool auctionRunning = false;
	uint8_t auctionSlot = 0;
	int8_t highBidder = -1;
	int32_t highBid = 0;
	uint32_t auctionLengthMs = 0;	// each valid bid restarts the timer at this
	uint64_t auctionEndsAt = 0;		// NowMs() when it closes
	uint64_t lastBidAt[MAX_PLAYERS] = {};	// each AI's last bid, or the opening, for its profile's bid frequency

	// Trades (see TradeItem in NetworkMessage.h). One is active at a time; the rest wait in tradeQueue,
	// one per proposer. ServiceTrades (run from ShouldStop, so in every loop that waits) ends the active one
	// when it can't be carried out any more or its time is up, lets the AIs in it answer, and settles it
	// once everyone has accepted, but never during an auction.
	struct Trade
	{
		uint16_t id = 0;
		uint8_t proposer = 0;
		vector<TradeItem> items;
		uint8_t involved = 0;	// one bit per seat
		uint8_t accepted = 0;
		uint64_t endsAt = 0;
	};
	void HandleProposeTrade(const NetworkMessage& nm);
	void HandleTradeResponse(SOCKET s, const LinkEntry& link);
	// Why these items can't change hands right now, or "" if they can.
	string TradeProblem(const vector<TradeItem>& items) const;
	void StartNextTrade();
	void EndTrade(TradeOutcome outcome, int player, const string& reason);
	void SettleTrade();
	void ServiceTrades();
	void CancelTrades();	// the game is over
	void AddTrade(NetworkMessage& msg) const;	// the active deal: its TradeState and items
	void BroadcastTrade();
	void SendTrade(uint8_t seat);
	// Handles whatever messages have arrived, without waiting. Between turns, so a run of AI turns
	// doesn't leave people's trade answers waiting.
	void PumpMessages();
	bool tradeActive = false;
	Trade activeTrade;
	deque<Trade> tradeQueue;
	uint16_t nextTradeId = 1;
	uint64_t aiTradeAt = 0;		// when the AIs in the active deal answer
};
