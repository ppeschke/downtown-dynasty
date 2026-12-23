#pragma once
#include <atomic>
#include <list>
#include <queue>
#include <string>
#include <vector>
#include "NetworkMessage.h"
#include "common.h"

#define DD_PORT 0x4000	// the TCP port the server listens on
using namespace std;

enum NetworkType {nSERVER, nCLIENT};

// IOCP contexts live in Network.cpp so Winsock stays out of this header.
struct IoContext;
struct RecvContext;
struct SendContext;

// Ownership rules:
//  - Every socket in `remotes`/`transientRemotes` has exactly one RecvContext with one
//    outstanding WSARecv. That context is deleted only by the worker that sees its
//    final completion (error or 0 bytes).
//  - Every Send() makes its own SendContext holding a flattened copy of the message.
//    It is deleted when its completion arrives, or straight away if WSASend fails
//    synchronously (then no completion is queued).
//  - A socket is closed only by whoever removes it from the connection table, so it
//    is never closed twice.
class Network
{
public:
	Network(NetworkType nt, uint32_t IP);
	~Network();

	bool Startup();
	void Shutdown();

	bool Listen();		// server: bind, listen and start accepting
	// Client: connects to the address as remote 0. Waits as long as Windows keeps trying (about 20 s for
	// an address that doesn't answer), but gives up at once if the address changes or the program is ending.
	bool Connect();
	// Client: the server's address, 0 for none yet. Any thread may change it; the next Connect uses it.
	void SetAddress(uint32_t address) { ip = address; }
	uint32_t Address() const { return ip; }

	bool GetNetworkMessage(NetworkMessage& nm);
	bool WaitForMessage(uint32_t milli);

	bool Send(uint8_t player, const NetworkMessage& msg);
	// To a socket that isn't in a player slot yet (one that just sent a JoinGame, say).
	bool SendToSocket(SOCKET s, const NetworkMessage& msg);
	bool Broadcast(const NetworkMessage& msg);
	// Drops a player's connection (the client gives up on a server that refused it).
	void Close(uint8_t player);

	void SetPlayers(uint8_t p);
	bool IsConnected(uint8_t playerIndex);
	SOCKET GetSocket(uint8_t playerIndex);
	// Moves a socket (usually a transient one that just sent a JoinGame) into a player slot.
	bool AssignPlayer(SOCKET s, uint8_t playerIndex);
	// Someone else wants this seat: ping its connection now, and drop it if it doesn't answer
	// within PROBE_LIMIT_MS. A live connection answers and keeps the seat.
	void Probe(uint8_t playerIndex);

private:
	static unsigned int ListenThreadProc(void*);
	static unsigned int WorkerThreadProc(void*);
	static unsigned int HeartbeatThreadProc(void*);
	void ListenLoop();
	void WorkerLoop();
	// Pings every seated connection every PING_INTERVAL_MS and drops one we haven't heard from in
	// SILENCE_LIMIT_MS (a connection that died without closing: a network drop, a sleeping laptop).
	void HeartbeatLoop();
	void NoteHeard(SOCKET s);
	bool SendControl(SOCKET s, uint8_t linkType);

	bool AddConnection(SOCKET s, int playerIndex);	// playerIndex < 0 means transient
	void RemoveSocket(SOCKET s);
	bool PostRecv(RecvContext* ctx);
	bool PostSend(SendContext* ctx);
	void OnRecvComplete(RecvContext* ctx, bool ok, uint32_t bytes);
	void OnSendComplete(SendContext* ctx, bool ok, uint32_t bytes);
	bool ParseMessages(RecvContext* ctx);
	void Log(LogLevel level, const char* format, ...);

	NetworkType type;
	atomic<uint32_t> ip;
	uint8_t players;
	uint8_t workerCount;
	bool started;
	atomic<bool> quit;

	void* completionPort;
	SOCKET listenSocket;
	uintptr_t listenThread;
	vector<uintptr_t> workerThreads;

	uintptr_t heartbeatThread;
	uintptr_t heartbeatWake;	// set by Shutdown so the heartbeat thread stops at once

	uintptr_t tableLock;		// guards remotes, heardAt, probeSince and transientRemotes
	SOCKET remotes[MAX_PLAYERS];
	uint64_t heardAt[MAX_PLAYERS];		// GetTickCount64 when this seat's connection last sent anything
	uint64_t probeSince[MAX_PLAYERS];	// when Probe pinged it (0: no probe running)
	list<SOCKET> transientRemotes;

	uintptr_t messageLock;		// guards messages
	uintptr_t messageEvent;		// set while messages is non-empty
	queue<NetworkMessage> messages;
};

// Four numbers from 0 to 255 with dots between them, and not 0.0.0.0. False (ip untouched) for anything else.
bool ParseIP(const string& text, uint32_t& ip);
string IPtoString(uint32_t ip);
