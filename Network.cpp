#include <winsock2.h>
#include <ws2tcpip.h>
#include <cstdarg>
#include <cstring>
#include "Network.h"
#include "common.h"

#pragma comment(lib, "WS2_32.lib")

#define DD_PORT				0x4000
#define RECV_CHUNK_SIZE		0x8000		// 32 KiB per WSARecv
#define MAX_MESSAGE_SIZE	0x100000	// 1 MiB; anything bigger is treated as a corrupt stream
#define MAX_TRANSIENT		100
#define EXIT_KEY			1			// completion key that tells a worker to stop

#define PING_INTERVAL_MS	5000		// how often each side pings the other
#define SILENCE_LIMIT_MS	15000		// a connection that sends nothing for this long is dropped
#define PROBE_LIMIT_MS		3000		// how long a probed connection (see Probe) has to answer
#define HEARTBEAT_TICK_MS	250

enum Operation { opRECV, opSEND };

struct IoContext
{
	OVERLAPPED	overlapped;		// must be reset before every WSARecv/WSASend
	Operation	op;
	SOCKET		socket;
};

struct RecvContext : IoContext
{
	char			chunk[RECV_CHUNK_SIZE];
	vector<char>	pending;	// bytes received but not yet parsed into whole messages
};

struct SendContext : IoContext
{
	vector<char>	buffer;		// fully flattened message
};

Network::Network(NetworkType nt, uint32_t IP)
{
	type = nt;
	ip = IP;
	players = 0;
	workerCount = (type == nSERVER ? 8 : 1);
	started = false;
	quit = false;
	completionPort = nullptr;
	listenSocket = INVALID_SOCKET;
	listenThread = 0;
	heartbeatThread = 0;
	heartbeatWake = CreateEventWrapper();
	for (uint8_t i = 0; i < MAX_PLAYERS; ++i)
	{
		remotes[i] = INVALID_SOCKET;
		heardAt[i] = 0;
		probeSince[i] = 0;
	}
	tableLock = CreateLockWrapper();
	messageLock = CreateLockWrapper();
	messageEvent = CreateEventWrapper();
}

Network::~Network()
{
	Shutdown();
	DestroyEventWrapper(heartbeatWake);
	DestroyEventWrapper(messageEvent);
	DestroyLockWrapper(messageLock);
	DestroyLockWrapper(tableLock);
}

void Network::Log(LogLevel level, const char* format, ...)
{
	if (level < g_logLevel)
		return;
	va_list args;
	va_start(args, format);
	if (nSERVER == type)
		vConsoleLog(level, format, args);
	else
		vFileLog(level, format, args);
	va_end(args);
}

// ---------------------------------------------------------------------------
// Lifetime
// ---------------------------------------------------------------------------

bool Network::Startup()
{
	if (started)
		return true;

	WSADATA wsadata;
	int err = WSAStartup(MAKEWORD(2, 2), &wsadata);	// ref-counted; paired with WSACleanup in Shutdown
	if (0 != err)
	{
		Log(lERROR, "Winsock failed to start: %d", err);
		return false;
	}

	completionPort = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 0);
	if (nullptr == completionPort)
	{
		Log(lERROR, "Error creating the completion port: %lu", GetLastError());
		WSACleanup();
		return false;
	}

	quit = false;
	started = true;	// set before starting threads so Shutdown can clean up a partial start

	for (uint8_t i = 0; i < workerCount; ++i)
	{
		uintptr_t t = StartThread(WorkerThreadProc, this);
		if (0 == t)
		{
			Log(lERROR, "Failed to start network worker %u.", i + 1);
			Shutdown();
			return false;
		}
		workerThreads.push_back(t);
	}

	ResetEventWrapper(heartbeatWake);
	heartbeatThread = StartThread(HeartbeatThreadProc, this);
	if (0 == heartbeatThread)
	{
		Log(lERROR, "Failed to start the heartbeat thread.");
		Shutdown();
		return false;
	}

	return true;
}

void Network::Shutdown()
{
	if (!started)
		return;
	quit = true;

	// Closing the listen socket unblocks accept() in the listen thread.
	if (INVALID_SOCKET != listenSocket)
	{
		closesocket(listenSocket);
		listenSocket = INVALID_SOCKET;
	}
	if (listenThread)
	{
		WaitFor(listenThread, INFINITE);
		CloseHandle(reinterpret_cast<HANDLE>(listenThread));
		listenThread = 0;
	}
	if (heartbeatThread)
	{
		SetEventWrapper(heartbeatWake);
		WaitFor(heartbeatThread, INFINITE);
		CloseHandle(reinterpret_cast<HANDLE>(heartbeatThread));
		heartbeatThread = 0;
	}

	// Close every connection. Their outstanding receives complete with an error.
	vector<SOCKET> toClose;
	EnterLockWrapper(tableLock);
	for (uint8_t i = 0; i < MAX_PLAYERS; ++i)
	{
		if (INVALID_SOCKET != remotes[i])
			toClose.push_back(remotes[i]);
		remotes[i] = INVALID_SOCKET;
	}
	toClose.insert(toClose.end(), transientRemotes.begin(), transientRemotes.end());
	transientRemotes.clear();
	LeaveLockWrapper(tableLock);
	for (SOCKET s : toClose)
		closesocket(s);

	// Contexts whose aborted completions are still queued behind these exit
	// packets are leaked. That only happens at shutdown.
	for (size_t i = 0; i < workerThreads.size(); ++i)
		PostQueuedCompletionStatus(completionPort, 0, EXIT_KEY, nullptr);
	for (uintptr_t t : workerThreads)
	{
		WaitFor(t, INFINITE);
		CloseHandle(reinterpret_cast<HANDLE>(t));
	}
	workerThreads.clear();

	CloseHandle(completionPort);
	completionPort = nullptr;
	WSACleanup();
	started = false;
}

// ---------------------------------------------------------------------------
// Connection table
// ---------------------------------------------------------------------------

void Network::SetPlayers(uint8_t p)
{
	players = (p > MAX_PLAYERS ? MAX_PLAYERS : p);
}

bool Network::IsConnected(uint8_t playerIndex)
{
	return INVALID_SOCKET != GetSocket(playerIndex);
}

SOCKET Network::GetSocket(uint8_t playerIndex)
{
	if (playerIndex >= MAX_PLAYERS)
		return INVALID_SOCKET;
	EnterLockWrapper(tableLock);
	SOCKET s = remotes[playerIndex];
	LeaveLockWrapper(tableLock);
	return s;
}

bool Network::AssignPlayer(SOCKET s, uint8_t playerIndex)
{
	if (playerIndex >= MAX_PLAYERS || INVALID_SOCKET == s)
		return false;

	bool known = false;
	SOCKET old = INVALID_SOCKET;

	EnterLockWrapper(tableLock);
	for (auto i = transientRemotes.begin(); i != transientRemotes.end(); ++i)
	{
		if (*i == s)
		{
			transientRemotes.erase(i);
			known = true;
			break;
		}
	}
	for (uint8_t i = 0; i < MAX_PLAYERS; ++i)
	{
		if (remotes[i] == s)
		{
			remotes[i] = INVALID_SOCKET;
			known = true;
		}
	}
	if (known)
	{
		old = remotes[playerIndex];
		remotes[playerIndex] = s;
		heardAt[playerIndex] = GetTickCount64();
		probeSince[playerIndex] = 0;
	}
	LeaveLockWrapper(tableLock);

	// A player rejoining while their old connection is still open: drop the old one.
	// It's no longer in the table, so its recv completion won't close it a second time.
	if (INVALID_SOCKET != old && old != s)
		closesocket(old);

	return known;
}

void Network::RemoveSocket(SOCKET s)
{
	bool found = false;
	EnterLockWrapper(tableLock);
	for (uint8_t i = 0; i < MAX_PLAYERS; ++i)
	{
		if (remotes[i] == s)
		{
			remotes[i] = INVALID_SOCKET;
			found = true;
		}
	}
	for (auto i = transientRemotes.begin(); i != transientRemotes.end(); ++i)
	{
		if (*i == s)
		{
			transientRemotes.erase(i);
			found = true;
			break;
		}
	}
	LeaveLockWrapper(tableLock);

	if (found)
	{
		closesocket(s);
		Log(lINFO, "Connection closed (socket %llu).", static_cast<unsigned long long>(s));
	}
}

bool Network::AddConnection(SOCKET s, int playerIndex)
{
	if (nullptr == CreateIoCompletionPort(reinterpret_cast<HANDLE>(s), completionPort, 0, 0))
	{
		Log(lERROR, "Could not associate socket with the completion port: %lu", GetLastError());
		closesocket(s);
		return false;
	}

	// Add it to the table before the first recv is posted, so that a completion
	// arriving right away can find the socket and clean it up.
	EnterLockWrapper(tableLock);
	if (playerIndex < 0)
		transientRemotes.push_back(s);
	else
	{
		remotes[playerIndex] = s;
		heardAt[playerIndex] = GetTickCount64();
		probeSince[playerIndex] = 0;
	}
	LeaveLockWrapper(tableLock);

	RecvContext* ctx = new RecvContext();
	ctx->socket = s;
	if (!PostRecv(ctx))
	{
		delete ctx;
		RemoveSocket(s);
		return false;
	}
	return true;
}

// ---------------------------------------------------------------------------
// Server listen / client connect
// ---------------------------------------------------------------------------

bool Network::Listen()
{
	if (!started)
		return false;

	SOCKET s = WSASocket(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED);
	if (INVALID_SOCKET == s)
	{
		Log(lERROR, "Could not create listen socket: %d", WSAGetLastError());
		return false;
	}

	int option = 1;
	sockaddr_in addr = {};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(ip);
	addr.sin_port = htons(DD_PORT);

	if (SOCKET_ERROR == setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<char*>(&option), sizeof(option))
		|| SOCKET_ERROR == bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr))
		|| SOCKET_ERROR == listen(s, SOMAXCONN))
	{
		Log(lERROR, "Could not listen on %s:%u: %d", IPtoString(ip).c_str(), DD_PORT, WSAGetLastError());
		closesocket(s);
		return false;
	}

	listenSocket = s;
	listenThread = StartThread(ListenThreadProc, this);
	if (0 == listenThread)
	{
		Log(lERROR, "Listen thread failed to start.");
		closesocket(listenSocket);
		listenSocket = INVALID_SOCKET;
		return false;
	}

	Log(lINFO, "Listening on %s:%u", IPtoString(ip).c_str(), DD_PORT);
	return true;
}

unsigned int Network::ListenThreadProc(void* param)
{
	static_cast<Network*>(param)->ListenLoop();
	return 0;
}

void Network::ListenLoop()
{
	while (!quit)
	{
		sockaddr_in remoteAddr = {};
		int addrLen = sizeof(remoteAddr);
		SOCKET s = accept(listenSocket, reinterpret_cast<sockaddr*>(&remoteAddr), &addrLen);
		if (INVALID_SOCKET == s)
		{
			if (quit)
				break;
			Log(lERROR, "accept failed: %d", WSAGetLastError());
			Sleep(100);
			continue;
		}

		string remote = IPtoString(ntohl(remoteAddr.sin_addr.s_addr));

		EnterLockWrapper(tableLock);
		size_t transientCount = transientRemotes.size();
		LeaveLockWrapper(tableLock);
		if (transientCount >= MAX_TRANSIENT)
		{
			Log(lVERBOSE, "Rejected incoming connection because server is full: %s", remote.c_str());
			closesocket(s);
			continue;
		}

		Log(lVERBOSE, "Adding transient client: %s", remote.c_str());
		AddConnection(s, -1);
	}
}

bool Network::Connect()
{
	const uint32_t target = ip;
	if (!started || 0 == target)
		return false;

	SOCKET s = WSASocket(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED);
	if (INVALID_SOCKET == s)
	{
		Log(lERROR, "Could not create socket: %d", WSAGetLastError());
		return false;
	}

	sockaddr_in serverAddr = {};
	serverAddr.sin_family = AF_INET;
	serverAddr.sin_port = htons(DD_PORT);
	serverAddr.sin_addr.s_addr = htonl(target);

	// Non-blocking while it connects, so the wait can be cut short.
	u_long nonBlocking = 1;
	ioctlsocket(s, FIONBIO, &nonBlocking);
	int error = 0;
	if (SOCKET_ERROR == connect(s, reinterpret_cast<sockaddr*>(&serverAddr), sizeof(serverAddr)))
		error = WSAGetLastError();
	while (WSAEWOULDBLOCK == error)
	{
		if (quit || ip != target || WaitForQuit(0))
		{
			closesocket(s);
			return false;
		}
		fd_set writable, failed;
		FD_ZERO(&writable);
		FD_ZERO(&failed);
		FD_SET(s, &writable);
		FD_SET(s, &failed);
		timeval slice = { 0, 100 * 1000 };
		int ready = select(0, nullptr, &writable, &failed, &slice);
		if (SOCKET_ERROR == ready)
			error = WSAGetLastError();
		else if (ready > 0 && FD_ISSET(s, &failed))
		{
			int len = sizeof(error);
			getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &len);
			if (0 == error)
				error = WSAECONNREFUSED;	// it failed, whatever the reason
		}
		else if (ready > 0)
			error = 0;
	}
	if (0 != error)
	{
		Log(lDEBUG, "Connect to %s failed: %d", IPtoString(target).c_str(), error);
		closesocket(s);
		return false;
	}
	nonBlocking = 0;
	ioctlsocket(s, FIONBIO, &nonBlocking);

	Log(lINFO, "Connected to %s", IPtoString(target).c_str());
	return AddConnection(s, 0);
}

// ---------------------------------------------------------------------------
// I/O
// ---------------------------------------------------------------------------

bool Network::PostRecv(RecvContext* ctx)
{
	ZeroMemory(&ctx->overlapped, sizeof(OVERLAPPED));
	ctx->op = opRECV;	// must be set before the call: a worker may dequeue the completion first

	WSABUF wsabuf;	// Winsock copies the WSABUF array, so a stack array is fine
	wsabuf.buf = ctx->chunk;
	wsabuf.len = RECV_CHUNK_SIZE;
	DWORD flags = 0;

	// Even an immediate success queues a completion packet, so all the work
	// happens in OnRecvComplete. The recv is never re-issued here.
	if (SOCKET_ERROR == WSARecv(ctx->socket, &wsabuf, 1, nullptr, &flags, &ctx->overlapped, nullptr))
	{
		int err = WSAGetLastError();
		if (WSA_IO_PENDING != err)
		{
			Log(lERROR, "WSARecv failed: %d", err);
			return false;
		}
	}
	return true;
}

bool Network::PostSend(SendContext* ctx)
{
	ZeroMemory(&ctx->overlapped, sizeof(OVERLAPPED));
	ctx->op = opSEND;	// must be set before the call: a worker may dequeue the completion first

	WSABUF wsabuf;
	wsabuf.buf = ctx->buffer.data();
	wsabuf.len = static_cast<ULONG>(ctx->buffer.size());

	if (SOCKET_ERROR == WSASend(ctx->socket, &wsabuf, 1, nullptr, 0, &ctx->overlapped, nullptr))
	{
		int err = WSAGetLastError();
		if (WSA_IO_PENDING != err)
		{
			Log(lERROR, "WSASend failed: %d", err);
			return false;
		}
	}
	return true;
}

bool Network::Send(uint8_t player, const NetworkMessage& msg)
{
	return SendToSocket(GetSocket(player), msg);
}

void Network::Close(uint8_t player)
{
	SOCKET s = GetSocket(player);
	if (INVALID_SOCKET != s)
		RemoveSocket(s);
}

// ---------------------------------------------------------------------------
// Heartbeats
// ---------------------------------------------------------------------------

bool Network::SendControl(SOCKET s, uint8_t linkType)
{
	const char noSession[8] = {};
	NetworkMessage msg;
	SetUpNetworkMessage(&msg, noSession, noSession);
	AddComreg(&msg, linkType, nullptr, 0);
	return SendToSocket(s, msg);
}

void Network::NoteHeard(SOCKET s)
{
	uint64_t now = GetTickCount64();
	EnterLockWrapper(tableLock);
	for (uint8_t i = 0; i < MAX_PLAYERS; ++i)
	{
		if (remotes[i] == s)
		{
			heardAt[i] = now;
			probeSince[i] = 0;	// it answered: whatever was probing it is satisfied
		}
	}
	LeaveLockWrapper(tableLock);
}

void Network::Probe(uint8_t playerIndex)
{
	if (playerIndex >= MAX_PLAYERS)
		return;
	EnterLockWrapper(tableLock);
	SOCKET s = remotes[playerIndex];
	bool start = (INVALID_SOCKET != s && 0 == probeSince[playerIndex]);
	if (start)
		probeSince[playerIndex] = GetTickCount64();
	LeaveLockWrapper(tableLock);
	if (start)
	{
		Log(lINFO, "Checking whether player %u's connection is still alive.", playerIndex + 1);
		SendControl(s, ctPING);
	}
}

unsigned int Network::HeartbeatThreadProc(void* param)
{
	static_cast<Network*>(param)->HeartbeatLoop();
	return 0;
}

void Network::HeartbeatLoop()
{
	uint64_t lastPing = GetTickCount64();
	while (!WaitFor(heartbeatWake, HEARTBEAT_TICK_MS) && !quit)
	{
		uint64_t now = GetTickCount64();
		bool pingNow = (now - lastPing >= PING_INTERVAL_MS);
		if (pingNow)
			lastPing = now;

		vector<SOCKET> toPing;
		vector<pair<SOCKET, uint8_t>> toDrop;
		EnterLockWrapper(tableLock);
		for (uint8_t i = 0; i < MAX_PLAYERS; ++i)
		{
			if (INVALID_SOCKET == remotes[i])
				continue;
			if (now - heardAt[i] >= SILENCE_LIMIT_MS
				|| (0 != probeSince[i] && now - probeSince[i] >= PROBE_LIMIT_MS))
				toDrop.push_back({ remotes[i], i });
			else if (pingNow)
				toPing.push_back(remotes[i]);
		}
		LeaveLockWrapper(tableLock);

		for (auto& d : toDrop)
		{
			if (nSERVER == type)
				Log(lINFO, "Player %u's connection has gone quiet; dropping it.", d.second + 1);
			else
				Log(lINFO, "The server has gone quiet; dropping the connection.");
			RemoveSocket(d.first);
		}
		for (SOCKET s : toPing)
			SendControl(s, ctPING);
	}
}

bool Network::SendToSocket(SOCKET s, const NetworkMessage& msg)
{
	if (INVALID_SOCKET == s)
		return false;

	SendContext* ctx = new SendContext();
	ctx->socket = s;
	ctx->buffer = FlattenMessage(msg);
	if (!PostSend(ctx))
	{
		delete ctx;	// failed synchronously, so no completion will be queued
		RemoveSocket(s);
		return false;
	}
	return true;
}

bool Network::Broadcast(const NetworkMessage& msg)
{
	bool allSent = true;
	for (uint8_t i = 0; i < players; ++i)
	{
		if (IsConnected(i) && !Send(i, msg))
			allSent = false;
	}
	return allSent;
}

unsigned int Network::WorkerThreadProc(void* param)
{
	static_cast<Network*>(param)->WorkerLoop();
	return 0;
}

void Network::WorkerLoop()
{
	uint8_t threadIndex = GetThreadCount("NetworkProcess");
	Log(lVERBOSE, "ProcessThread %u started", threadIndex);

	while (true)
	{
		DWORD bytes = 0;
		ULONG_PTR key = 0;
		LPOVERLAPPED overlapped = nullptr;

		BOOL ok = GetQueuedCompletionStatus(completionPort, &bytes, &key, &overlapped, INFINITE);

		if (EXIT_KEY == key)
			break;

		if (nullptr == overlapped)
		{
			// No I/O was dequeued: the port itself failed or was closed.
			DWORD err = GetLastError();
			if (ERROR_ABANDONED_WAIT_0 == err || ERROR_INVALID_HANDLE == err)
				break;
			Log(lERROR, "GetQueuedCompletionStatus failed: %lu", err);
			continue;
		}

		IoContext* ctx = CONTAINING_RECORD(overlapped, IoContext, overlapped);
		switch (ctx->op)
		{
		case opRECV:
			OnRecvComplete(static_cast<RecvContext*>(ctx), ok != FALSE, bytes);
			break;
		case opSEND:
			OnSendComplete(static_cast<SendContext*>(ctx), ok != FALSE, bytes);
			break;
		default:
			Log(lERROR, "Invalid op in Network: %d", static_cast<int>(ctx->op));
			break;
		}
	}

	Log(lVERBOSE, "ProcessThread %u exiting", threadIndex);
}

void Network::OnRecvComplete(RecvContext* ctx, bool ok, uint32_t bytes)
{
	if (!ok || 0 == bytes)
	{
		// The peer closed the connection, it was reset, or we closed the socket ourselves.
		RemoveSocket(ctx->socket);
		delete ctx;
		return;
	}

	NoteHeard(ctx->socket);
	ctx->pending.insert(ctx->pending.end(), ctx->chunk, ctx->chunk + bytes);

	if (!ParseMessages(ctx) || !PostRecv(ctx))
	{
		RemoveSocket(ctx->socket);
		delete ctx;
	}
}

void Network::OnSendComplete(SendContext* ctx, bool ok, uint32_t bytes)
{
	// An overlapped TCP send completes in full unless the connection fails.
	// A short send is treated as an error. Re-sending the rest could interleave
	// with later sends that are already queued on the socket.
	if (!ok || bytes != ctx->buffer.size())
	{
		Log(lERROR, "Send failed (%u of %zu bytes sent).", bytes, ctx->buffer.size());
		RemoveSocket(ctx->socket);
	}
	delete ctx;
}

bool Network::ParseMessages(RecvContext* ctx)
{
	vector<char>& buf = ctx->pending;
	size_t consumed = 0;

	while (buf.size() - consumed >= sizeof(NetworkHeader))
	{
		const char* start = buf.data() + consumed;
		NetworkHeader header;
		memcpy(&header, start, sizeof(header));

		size_t linkHeadersSize = sizeof(LinkHeader) * header.linksCount;
		if (CURRENT_COMREG_VERSION != header.version
			|| header.finalLength < sizeof(NetworkHeader) + linkHeadersSize
			|| header.finalLength > MAX_MESSAGE_SIZE)
		{
			Log(lERROR, "Malformed message header (version %u, links %u, length %u); dropping connection.",
				header.version, header.linksCount, header.finalLength);
			return false;
		}

		if (buf.size() - consumed < header.finalLength)
			break;	// wait for the rest of this message

		const char* linkHeaders = start + sizeof(NetworkHeader);
		const char* data = linkHeaders + linkHeadersSize;
		size_t dataLength = header.finalLength - sizeof(NetworkHeader) - linkHeadersSize;

		NetworkMessage msg;
		msg.hSocket = ctx->socket;
		msg.header = header;
		size_t offset = 0;
		for (uint8_t i = 0; i < header.linksCount; ++i)
		{
			LinkEntry entry;
			memcpy(&entry.header, linkHeaders + i * sizeof(LinkHeader), sizeof(LinkHeader));
			if (offset + entry.header.length > dataLength)
			{
				Log(lERROR, "Link %u overruns its message; dropping connection.", i);
				return false;
			}
			entry.bytes.assign(data + offset, data + offset + entry.header.length);
			offset += entry.header.length;
			msg.comregs.push_back(std::move(entry));
		}
		if (offset != dataLength)
		{
			Log(lERROR, "Message length doesn't match its links; dropping connection.");
			return false;
		}

		consumed += header.finalLength;

		// Heartbeats stay in here: answer a ping, and a pong has already done its job (NoteHeard).
		if (!msg.comregs.empty())
		{
			uint8_t first = msg.comregs.front().header.linkType;
			if (ctPING == first)
			{
				SendControl(ctx->socket, ctPONG);
				continue;
			}
			if (ctPONG == first)
				continue;
		}

		EnterLockWrapper(messageLock);
		messages.push(std::move(msg));
		SetEventWrapper(messageEvent);
		LeaveLockWrapper(messageLock);
	}

	buf.erase(buf.begin(), buf.begin() + consumed);
	return true;
}

// ---------------------------------------------------------------------------
// Message queue
// ---------------------------------------------------------------------------

bool Network::WaitForMessage(uint32_t milli)
{
	return WaitFor(messageEvent, milli);
}

bool Network::GetNetworkMessage(NetworkMessage& nm)
{
	bool got = false;
	EnterLockWrapper(messageLock);
	if (!messages.empty())
	{
		nm = std::move(messages.front());
		messages.pop();
		got = true;
	}
	if (messages.empty())
		ResetEventWrapper(messageEvent);
	LeaveLockWrapper(messageLock);
	if (got)
		Log(lVERBOSE, "Got message");
	return got;
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

string IPtoString(uint32_t ip)
{
	return std::to_string((ip >> 24) & 0xFF) + "." +
		std::to_string((ip >> 16) & 0xFF) + "." +
		std::to_string((ip >> 8) & 0xFF) + "." +
		std::to_string(ip & 0xFF);
}

bool ParseIP(const string& text, uint32_t& ip)
{
	uint32_t parsed = 0;
	size_t at = 0;
	for (int i = 0; i < 4; ++i)
	{
		if (i > 0 && (at >= text.size() || '.' != text[at++]))
			return false;
		uint32_t octet = 0;
		size_t digits = 0;
		for (; at < text.size() && text[at] >= '0' && text[at] <= '9'; ++at, ++digits)
		{
			octet = octet * 10 + static_cast<uint32_t>(text[at] - '0');
			if (octet > 255)
				return false;
		}
		if (0 == digits)
			return false;
		parsed = (parsed << 8) | octet;
	}
	if (at != text.size() || 0 == parsed)
		return false;
	ip = parsed;
	return true;
}
