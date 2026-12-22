#pragma once
#include <atomic>
#include <deque>
#include "Network.h"
#include "Game.h"
#include "common.h"

class Player;

// Where a client keeps the game and player sessions it was given, so it can get its seat back after a
// restart. Relative to the working directory; --session-file picks another (two clients on one PC).
#define DEFAULT_SESSION_FILE "ClientSession.txt"

class Client
{
public:
	Client();
	// ip: the server's address. If it's empty or isn't one, the window asks for it.
	Client(string ip, string sessionFile = DEFAULT_SESSION_FILE);
	~Client();

	// The session file: read at startup, written when the server seats us, deleted when the
	// window closes on a finished game.
	void LoadSession();
	void SaveSession();
	void TagLog();
	void ForgetSession();

	void SetupNetwork(uint32_t ip);
	uintptr_t StartRunning();

	// The server's address, 0 until we have one (the network thread waits for it). The window asks for it.
	uint32_t ServerAddress() const { return network->Address(); }
	void SetServerAddress(uint32_t ip);
	bool Connected() { return network->IsConnected(0); }
	// The last try to reach this address failed (it keeps trying).
	bool NoAnswer() const { return noAnswer; }
	void Run();	//blocking thread

	// Messages from the server wait here until the window thread plays them back (see Playback),
	// so the game state only changes as fast as it's animated.
	void QueueMessage(const NetworkMessage& nm);
	bool PopMessage(NetworkMessage& nm);

	// The setup messages (join reply, whole board, players). Call with game.lock held.
	// Returns false if nm isn't one of them.
	bool ApplySetupMessage(const NetworkMessage& nm);
	void ProcessJoinGame(const NetworkMessage& nm);
	void ProcessWholeBoard(const NetworkMessage& nm);
	void ProcessPlayers(const NetworkMessage& nm);

	void SendJoinGame();
	void SendTurnAction(TurnActionKind action, uint8_t slot = 0);	// slot: taSWAP's property
	void SendChooseColor(uint8_t color);
	void SendChooseName(const string& name);
	void SendBuild(uint8_t slot, BuildAction action);
	void SendBid(int32_t amount);
	void SendProposeTrade(const vector<TradeItem>& items);
	void SendTradeResponse(uint16_t id, TradeResponseKind response);
	void SendChat(const string& text);

	// Chat doesn't wait behind the game's animations: QueueMessage puts it here instead, and the
	// window thread takes it straight away.
	struct ChatLine
	{
		uint8_t player;
		string text;
	};
	bool PopChat(ChatLine& line);

	int8_t myIndex;		// our seat, or -1 before the server has given us one

	// One bit per board slot that needs redrawing. Set by the network thread (while it
	// holds game.lock) whenever a slot changes; taken by the window thread with exchange(0).
	static constexpr uint64_t ALL_SLOTS = (1ull << 40) - 1;
	void MarkSlotDirty(uint8_t slot) { if (slot < 40) dirtySlots.fetch_or(1ull << slot); }
	std::atomic<uint64_t> dirtySlots;
	// Set whenever anything the player panel shows changes; taken by the window thread with exchange(false).
	std::atomic<bool> panelDirty;

	Network* network;
	Game game;
	uintptr_t clientThread;
	char session[8];
	Player* players[MAX_PLAYERS];
	uintptr_t WindowThreadHandle;

private:
	string sessionFile;
	// The server won't seat us (ctJOINREFUSED): the network thread has closed the connection and stops trying.
	std::atomic<bool> refused;
	std::atomic<int64_t> seatRetryAt{ 0 };	// after a ctSEATBUSY: don't reconnect before this (steady clock, ms)
	std::atomic<bool> noAnswer{ false };
	uintptr_t queueLock;
	std::deque<NetworkMessage> incoming;
	std::deque<ChatLine> chatIncoming;	// also guarded by queueLock
};
