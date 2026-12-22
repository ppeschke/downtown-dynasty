#include "Client.h"
#include "common.h"
#include "ClientWindow.h"
#include "Player.h"
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iterator>

#define RECONNECT_DELAY_MS	1000
#define MESSAGE_POLL_MS		100
#define SEAT_RETRY_MS		3000	// after a ctSEATBUSY: the server's probe of the other connection takes up to 3 s

namespace
{
	int64_t NowMs()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count();
	}
}

Client::Client() : Client("127.0.0.1")
{
}

Client::Client(string ip, string sessionFile) : sessionFile(sessionFile), refused(false)
{
	FileLog(lINFO, "------------New run------------");
	ClearSession(session);
	LoadSession();
	for (uint8_t i = 0; i < MAX_PLAYERS; ++i)
		players[i] = nullptr;
	network = nullptr;
	clientThread = 0;
	WindowThreadHandle = 0;
	dirtySlots = ALL_SLOTS;
	panelDirty = true;
	myIndex = -1;
	queueLock = CreateLockWrapper();

	uint32_t address = 0;
	if (!ip.empty() && !ParseIP(ip, address))
		FileLog(lWARN, "\"%s\" isn't an IP address; asking for one.", ip.c_str());
	SetupNetwork(address);
	clientThread = StartRunning();
	WindowThreadHandle = StartThread(WindowThread, this);
}

Client::~Client()
{
	// both threads read this object, so they have to be gone before anything is freed
	if (WindowThreadHandle)
		WaitFor(WindowThreadHandle, INFINITE);
	if (clientThread)
		WaitFor(clientThread, INFINITE);
	delete network;
	for (uint8_t i = 0; i < MAX_PLAYERS; ++i)
		delete players[i];
	DestroyLockWrapper(queueLock);
}

// The file holds the game's session then ours, 8 letters or digits each, as the server gave them.
// Anything else in it is ignored, and we join as someone new.
void Client::LoadSession()
{
	char* text = ReadTextFile(sessionFile.c_str());
	if (nullptr == text)
		return;
	bool usable = strlen(text) >= 16;
	for (int i = 0; usable && i < 16; ++i)
		usable = (0 != isalnum(static_cast<unsigned char>(text[i])));
	if (usable)
	{
		memcpy(game.session, text, 8);
		memcpy(session, text + 8, 8);
		TagLog();
		FileLog(lINFO, "Read our last session from %s (game %.8s).", sessionFile.c_str(), game.session);
	}
	else
	{
		FileLog(lWARN, "Ignoring %s: it doesn't hold a session.", sessionFile.c_str());
	}
	delete[] text;
}

// Log lines carry "game/player" from here on, so each client's lines can be told apart in the shared log.
void Client::TagLog()
{
	char tag[18];
	snprintf(tag, sizeof(tag), "%.8s/%.8s", game.session, session);
	SetLogTag(tag);
}

void Client::SaveSession()
{
	char text[16];
	memcpy(text, game.session, 8);
	memcpy(text + 8, session, 8);
	if (!WriteTextFile(sessionFile.c_str(), text, 16))
		FileLog(lWARN, "Couldn't save our session to %s; a restart won't get our seat back.", sessionFile.c_str());
}

void Client::ForgetSession()
{
	if (0 == std::remove(sessionFile.c_str()))
		FileLog(lINFO, "The game is over: deleted %s.", sessionFile.c_str());
}

void Client::SetupNetwork(uint32_t ip)
{
	network = new Network(nCLIENT, ip);
	if (!network->Startup())
		FileLog(lERROR, "Client network failed to start.");
}

void Client::SetServerAddress(uint32_t ip)
{
	noAnswer = false;
	network->SetAddress(ip);
}

unsigned int ClientRunHelper(void* param)
{
	Client* c = reinterpret_cast<Client*>(param);
	c->Run();
	return 0;
}

uintptr_t Client::StartRunning()
{
	uintptr_t runner = StartThread(&ClientRunHelper, this);
	if (0 == runner)
	{
		FileLog(lERROR, "Failed to start the client thread.");
		AbortGame();
	}
	return runner;
}

// Keeps a connection to the server and applies whatever it sends to our copy of the game.
void Client::Run()
{
	NetworkMessage nm;

	while (!WaitForQuit(0))
	{
		// Refused a seat: there's nothing to come back to, so stay off (the window says why).
		if (refused)
		{
			WaitForQuit(MESSAGE_POLL_MS);
			continue;
		}
		if (!network->IsConnected(0))
		{
			// No address yet (the window is asking for one), or our seat was busy a moment ago.
			const uint32_t address = network->Address();
			if (0 == address || NowMs() < seatRetryAt)
			{
				WaitForQuit(MESSAGE_POLL_MS);
				continue;
			}
			if (!network->Connect())
			{
				if (network->Address() == address)
				{
					noAnswer = true;
					WaitForQuit(RECONNECT_DELAY_MS);
				}
				continue;
			}
			noAnswer = false;			// A new connection, or a reconnect. If we already have a session, the
			// server uses it to give us our old seat back.
			SendJoinGame();
		}

		if (network->WaitForMessage(MESSAGE_POLL_MS))
		{
			while (network->GetNetworkMessage(nm))
				QueueMessage(nm);
		}
	}
}

void Client::QueueMessage(const NetworkMessage& nm)
{
	if (nm.comregs.empty())
		return;

	// The server won't seat us. Stop trying (Run checks this before reconnecting), drop the connection,
	// and let playback show why.
	if (ctJOINREFUSED == nm.comregs.front().header.linkType)
	{
		FileLog(lWARN, "The server refused to seat us: %s", nm.comregs.front().AsString().c_str());
		refused = true;
		network->Close(0);
	}

	// Our seat is still connected from somewhere else. Drop this connection and try again in a bit
	// (Run waits out seatRetryAt); the server is checking whether that other connection is alive.
	if (ctSEATBUSY == nm.comregs.front().header.linkType)
	{
		FileLog(lINFO, "Our seat is in use; trying again in %d ms.", SEAT_RETRY_MS);
		seatRetryAt = NowMs() + SEAT_RETRY_MS;
		network->Close(0);
	}

	// Chat: a ChatMessage and its text. Checked again here, since it's about to be drawn.
	if (ctCHAT == nm.comregs.front().header.linkType)
	{
		const ChatMessage* cm = nm.comregs.front().As<ChatMessage>();
		auto textLink = std::next(nm.comregs.begin());
		if (nullptr == cm || cm->player >= MAX_PLAYERS || textLink == nm.comregs.end() || ctSTRING != textLink->header.linkType)
			return;
		string text = CleanChatText(textLink->AsString());
		if (text.empty())
			return;
		EnterLockWrapper(queueLock);
		chatIncoming.push_back({ cm->player, text });
		LeaveLockWrapper(queueLock);
		return;
	}

	EnterLockWrapper(queueLock);
	incoming.push_back(nm);
	incoming.back().receivedMs = static_cast<uint64_t>(NowMs());
	LeaveLockWrapper(queueLock);
}

bool Client::PopChat(ChatLine& line)
{
	EnterLockWrapper(queueLock);
	bool got = !chatIncoming.empty();
	if (got)
	{
		line = std::move(chatIncoming.front());
		chatIncoming.pop_front();
	}
	LeaveLockWrapper(queueLock);
	return got;
}

bool Client::PopMessage(NetworkMessage& nm)
{
	EnterLockWrapper(queueLock);
	bool got = !incoming.empty();
	if (got)
	{
		nm = std::move(incoming.front());
		incoming.pop_front();
	}
	LeaveLockWrapper(queueLock);
	return got;
}

// Each setup message is a single kind (join reply, board, or players),
// so dispatch on the first comreg and let the handler walk the rest.
bool Client::ApplySetupMessage(const NetworkMessage& nm)
{
	switch (nm.comregs.front().header.linkType)
	{
	case ctJOINGAME:
		ProcessJoinGame(nm);
		return true;
	case ctPLAYERINFO:
		FileLog(lINFO, "Receiving Players...");
		ProcessPlayers(nm);
		return true;
	case ctSLOTINFO:
		FileLog(lINFO, "Receiving Board...");
		ProcessWholeBoard(nm);
		return true;
	default:
		return false;
	}
}

void Client::ProcessJoinGame(const NetworkMessage& nm)
{
	const JoinGame* jg = nm.comregs.front().As<JoinGame>();
	if (nullptr == jg)
	{
		FileLog(lERROR, "Malformed JoinGame reply.");
		return;
	}

	memcpy(game.session, jg->gameSession, 8);
	memcpy(session, jg->clientSession, 8);
	myIndex = static_cast<int8_t>(jg->playerNum < MAX_PLAYERS ? jg->playerNum : -1);

	uint8_t count = (jg->playerCount > MAX_PLAYERS ? MAX_PLAYERS : jg->playerCount);
	for (uint8_t i = 0; i < count; ++i)
	{
		if (nullptr == players[i])
		{
			players[i] = new Player();
			players[i]->name = "Player";
			players[i]->slot = 0;
		}
		if (i == jg->playerNum)
		{
			players[i]->active = true;
			players[i]->automatic = false;
		}
	}
	panelDirty = true;
	TagLog();
	SaveSession();
	FileLog(lINFO, "Joined game %.8s as player %u (session %.8s).", game.session, jg->playerNum + 1, session);
}

// Expects: (SlotInfo [PropertyInfo String])* , where the bracketed part follows property slots only.
void Client::ProcessWholeBoard(const NetworkMessage& nm)
{
	auto index = nm.comregs.begin();
	auto end = nm.comregs.end();
	while (index != end)
	{
		const SlotInfo* si = index->As<SlotInfo>();
		if (nullptr == si || ctSLOTINFO != index->header.linkType || si->slotNum >= 40)
		{
			FileLog(lERROR, "Malformed board message (expected SlotInfo).");
			return;
		}
		uint8_t slotNum = si->slotNum;
		SlotType slotType = static_cast<SlotType>(si->slotType);
		game.board.slots[slotNum].type = slotType;
		MarkSlotDirty(slotNum);
		++index;

		// Not only property squares: any square can hold a property (Warden's Jail).
		if (0 == si->hasProperty)
		{
			game.board.slots[slotNum].property = nullptr;
			continue;
		}

		const PropertyInfo* pi = (index != end && ctPROPERTYINFO == index->header.linkType) ? index->As<PropertyInfo>() : nullptr;
		if (nullptr == pi)
		{
			FileLog(lERROR, "Malformed board message (expected PropertyInfo for slot %u).", slotNum);
			return;
		}
		++index;
		if (index == end || ctSTRING != index->header.linkType)
		{
			FileLog(lERROR, "Malformed board message (expected name for slot %u).", slotNum);
			return;
		}

		Property* p = game.board.slots[slotNum].property;
		if (nullptr == p)
		{
			p = new Property();
			game.board.slots[slotNum].property = p;
		}
		p->color = static_cast<Color>(pi->color);
		p->value = pi->value;
		p->rents.assign(pi->rents, pi->rents + 6);
		p->mortgage = pi->mortgage;
		p->houseCost = pi->houseCost;
		p->houseLevel = pi->houseLevel;
		p->type = static_cast<PropertyType>(pi->propertyType);
		p->owner = (pi->ownerIndex >= 0 && pi->ownerIndex < MAX_PLAYERS) ? players[pi->ownerIndex] : nullptr;
		p->slotIndex = slotNum;
		p->mortgaged = (0 != pi->mortgaged);
		p->icon = (pi->icon <= piWATER_TAP) ? static_cast<PropertyIcon>(pi->icon) : piNONE;	// unknown icons draw nothing
		p->name = index->AsString();
		++index;
	}
	panelDirty = true;	// the panel's property strips follow the board
	dirtySlots |= ALL_SLOTS;
}

// Expects, per player: PlayerInfo String(name) PlayerInventoryInfo UInt8Array(property slots) (CardInfo String(message))*
void Client::ProcessPlayers(const NetworkMessage& nm)
{
	// The message describes every player, so ownership is rebuilt from scratch:
	// anything not listed below has been sold, traded or lost.
	for (Slot& s : game.board.slots)
	{
		if (nullptr != s.property)
			s.property->owner = nullptr;
	}
	panelDirty = true;
	dirtySlots |= ALL_SLOTS;	// the board shows who owns what

	auto index = nm.comregs.begin();
	auto end = nm.comregs.end();
	while (index != end)
	{
		const PlayerInfo* pi = (ctPLAYERINFO == index->header.linkType) ? index->As<PlayerInfo>() : nullptr;
		if (nullptr == pi || pi->playerIndex >= MAX_PLAYERS)
		{
			FileLog(lERROR, "Malformed players message (expected PlayerInfo).");
			return;
		}
		uint8_t playerIndex = pi->playerIndex;
		if (nullptr == players[playerIndex])
			players[playerIndex] = new Player();
		Player* p = players[playerIndex];
		p->automatic = (0 != pi->automatic);
		p->inJail = (0 != pi->inJail);
		p->slot = pi->slot;
		p->color = pi->color;
		p->bankrupt = (0 != pi->bankrupt);
		p->named = (0 != pi->named);
		p->connected = (0 != pi->connected);
		++index;

		if (index == end || ctSTRING != index->header.linkType)
		{
			FileLog(lERROR, "Malformed players message (expected name).");
			return;
		}
		p->name = index->AsString();
		++index;

		const PlayerInventoryInfo* pii = (index != end && ctPLAYERINVENTORYINFO == index->header.linkType) ? index->As<PlayerInventoryInfo>() : nullptr;
		if (nullptr == pii)
		{
			FileLog(lERROR, "Malformed players message (expected inventory).");
			return;
		}
		p->inventory.money = static_cast<int32_t>(pii->money);
		++index;

		if (index != end && ctUINT8ARRAY == index->header.linkType)
		{
			// Indexes of the board slots this player owns. Assumes the board has already been received.
			for (char c : index->bytes)
			{
				uint8_t slot = static_cast<uint8_t>(c);
				if (slot < 40 && nullptr != game.board.slots[slot].property)
				{
					game.board.slots[slot].property->owner = p;
					MarkSlotDirty(slot);	// ownership isn't drawn yet, but it will be
				}
			}
			++index;
		}

		for (Card* card : p->inventory.cards)
			delete card;
		p->inventory.cards.clear();
		while (index != end && ctCARDINFO == index->header.linkType)
		{
			const CardInfo* ci = index->As<CardInfo>();
			++index;
			if (nullptr == ci || index == end || ctSTRING != index->header.linkType)
			{
				FileLog(lERROR, "Malformed players message (expected card message).");
				return;
			}
			Card* card = new Card();
			card->deck = static_cast<SlotType>(ci->deck);
			card->nature = static_cast<CardNature>(ci->nature);
			card->message = index->AsString();
			p->inventory.cards.push_back(card);
			++index;
		}
	}
}

void Client::SendJoinGame()
{
	JoinGame jg = {};
	NetworkMessage nm;

	memcpy(jg.secret, rot13("DowntownDynasty").c_str(), 15);
	// Empty on a first join. After that (in memory, or from the session file after a restart) they ask
	// for our seat back.
	memcpy(jg.gameSession, game.session, 8);
	memcpy(jg.clientSession, session, 8);
	SetUpNetworkMessage(&nm, game.session, session);
	AddComreg(&nm, ctJOINGAME, &jg, sizeof(jg));
	if (!network->Send(0, nm))
		FileLog(lERROR, "Failed to send JoinGame.");
}

// Called from the window thread when the player presses a key.
void Client::SendTurnAction(TurnActionKind action, uint8_t slot)
{
	TurnAction ta = {};
	ta.action = action;
	ta.slot = slot;
	NetworkMessage nm;
	SetUpNetworkMessage(&nm, game.session, session);
	AddComreg(&nm, ctTURNACTION, &ta, sizeof(ta));
	if (!network->Send(0, nm))
		FileLog(lERROR, "Failed to send a turn action.");
}

// Called from the window thread when the player picks a color.
void Client::SendChooseColor(uint8_t color)
{
	ChooseColor cc = { color };
	NetworkMessage nm;
	SetUpNetworkMessage(&nm, game.session, session);
	AddComreg(&nm, ctCHOOSECOLOR, &cc, sizeof(cc));
	if (!network->Send(0, nm))
		FileLog(lERROR, "Failed to send a color choice.");
}

// Called from the window thread when the player clicks a street in build mode.
void Client::SendBuild(uint8_t slot, BuildAction action)
{
	BuildRequest br = { slot, static_cast<uint8_t>(action) };
	NetworkMessage nm;
	SetUpNetworkMessage(&nm, game.session, session);
	AddComreg(&nm, ctBUILD, &br, sizeof(br));
	if (!network->Send(0, nm))
		FileLog(lERROR, "Failed to send a build request.");
}

void Client::SendBid(int32_t amount)
{
	Bid b = { amount };
	NetworkMessage nm;
	SetUpNetworkMessage(&nm, game.session, session);
	AddComreg(&nm, ctBID, &b, sizeof(b));
	if (!network->Send(0, nm))
		FileLog(lERROR, "Failed to send a bid.");
}

void Client::SendProposeTrade(const vector<TradeItem>& items)
{
	ProposeTrade pt = { static_cast<uint8_t>(items.size()) };
	NetworkMessage nm;
	SetUpNetworkMessage(&nm, game.session, session);
	AddComreg(&nm, ctPROPOSETRADE, &pt, sizeof(pt));
	for (const TradeItem& item : items)
		AddComreg(&nm, ctTRADEITEM, &item, sizeof(item));
	if (!network->Send(0, nm))
		FileLog(lERROR, "Failed to send a trade.");
}

void Client::SendTradeResponse(uint16_t id, TradeResponseKind response)
{
	TradeResponse tr = { id, static_cast<uint8_t>(response) };
	NetworkMessage nm;
	SetUpNetworkMessage(&nm, game.session, session);
	AddComreg(&nm, ctTRADERESPONSE, &tr, sizeof(tr));
	if (!network->Send(0, nm))
		FileLog(lERROR, "Failed to send a trade answer.");
}

// Called from the window thread when the player enters their name.
void Client::SendChooseName(const string& name)
{
	string clean = CleanPlayerName(name);
	if (clean.empty())
		return;
	NetworkMessage nm;
	SetUpNetworkMessage(&nm, game.session, session);
	AddComreg(&nm, ctCHOOSENAME, clean.data(), clean.size());
	if (!network->Send(0, nm))
		FileLog(lERROR, "Failed to send a name.");
}

// Called from the window thread when the player sends a chat line. It shows up when the server echoes it back.
void Client::SendChat(const string& text)
{
	string clean = CleanChatText(text);
	if (clean.empty())
		return;
	ChatMessage cm = {};
	NetworkMessage nm;
	SetUpNetworkMessage(&nm, game.session, session);
	AddComreg(&nm, ctCHAT, &cm, sizeof(cm));
	AddString(&nm, clean);
	if (!network->Send(0, nm))
		FileLog(lERROR, "Failed to send a chat message.");
}
