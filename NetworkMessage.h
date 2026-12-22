#pragma once
#include <cstdint>
#include <list>
#include <string>
#include <vector>
using namespace std;

#define CURRENT_COMREG_VERSION 1

enum ComregType
{
	ctJOINGAME,
	ctPLAYERINFO,
	ctPLAYERINVENTORYINFO,
	ctSLOTINFO,
	ctPROPERTYINFO,
	ctSETNAME,	// really just a string, but that's ok
	ctSTRING,	// at this point, these types do not have a comreg, but the link header will just store the length
	ctUINT8ARRAY,
	ctUINT32ARRAY,
	ctCARDINFO,

	// Game events, broadcast by the server as they happen. Each is the only comreg in its
	// message, except ctCARDDRAWN, which is followed by the card's message as a ctSTRING.
	// Clients play them back in order, so they must stay in the order the server sent them.
	ctTURNSTARTED,
	ctDICEROLLED,
	ctPLAYERMOVED,
	ctMONEYCHANGED,
	ctOWNERCHANGED,
	ctCARDDRAWN,
	ctJAILCHANGED,
	ctBANKRUPT,
	ctDECISION,
	ctGAMEOVER,

	ctTURNACTION,	// client -> server: the player whose turn it is rolls or ends their turn
	ctNOTICE,		// server -> one client: a string explaining why an action was refused
	ctCHAT,			// both ways: a ChatMessage followed by its text as a ctSTRING
	ctCHOOSECOLOR,	// client -> server: a person picks their color (ChooseColor)
	ctCOLORCHANGED,	// server -> everyone: a player's color is set (ColorChanged); played back like the game events
	ctCHOOSENAME,	// client -> server: a person's name, as the only link, a ctSTRING-style payload
	ctNAMECHANGED,	// server -> everyone: a NameChanged followed by the name as a ctSTRING; played back like the game events
	ctBUILD,		// client -> server: the player whose turn it is adds or sells a building (BuildRequest)
	ctHOUSESCHANGED,	// server -> everyone: a street's houseLevel changed (HousesChanged); a game event
	ctPROPERTYDECLINED,	// server -> everyone: someone passed on buying where they landed (PropertyDeclined)
	ctCONNECTIONCHANGED,	// server -> everyone: a person dropped or came back (ConnectionChanged)
	ctJOINREFUSED,		// server -> a client it won't seat: the reason, as the only link (a ctSTRING-style payload)
	// Heartbeats, handled inside Network and never queued for the game: each side pings the other every
	// few seconds and answers a ping with a pong. A connection that stays silent too long is dropped.
	ctPING,				// both ways, no payload
	ctPONG,				// both ways, no payload: the answer to a ping
	ctSEATBUSY,			// server -> a client whose seat is still connected from somewhere else: the reason, as the
						// only link. Unlike ctJOINREFUSED, the client keeps trying; the server meanwhile checks
						// whether the seat's connection is still alive and drops it if it doesn't answer.
	ctBID,				// client -> server: a bid in the running auction (Bid)
	ctAUCTION,			// server -> everyone: an auction opened, or took a new high bid (AuctionState); a game event
	ctAUCTIONENDED,		// server -> everyone: the auction is over (AuctionEnded); the owner and money changes follow
	// Trades. See TradeItem below.
	ctPROPOSETRADE,		// client -> server: a ProposeTrade followed by its ctTRADEITEMs
	ctTRADEITEM,		// one thing changing hands in a deal (TradeItem); only ever follows a ctPROPOSETRADE or ctTRADE
	ctTRADE,			// server -> everyone: the active deal (TradeState followed by its ctTRADEITEMs), when it
						// becomes active and after each acceptance; a game event
	ctTRADERESPONSE,	// client -> server: accept or reject the active deal (TradeResponse); the proposer's reject withdraws it
	ctTRADEQUEUED,		// server -> the proposer: their deal is waiting behind others (TradeQueued)
	ctTRADEENDED,		// server -> everyone: the active deal is over (TradeEnded, then the reason as a ctSTRING);
						// a completed one's owner, money and card changes follow
	ctCARDMOVED,		// server -> everyone: a held card changed hands (CardMoved); a game event
	ctSETTINGS,			// server -> a joining client: the game's settings (SettingsInfo, then each one's id and name as ctSTRINGs)
	ctFREEPARKING,		// server -> everyone: the Free Parking Money pot (FreeParkingPot); a game event, and sent on joining
	ctMORTGAGECHANGED,	// server -> everyone: a property was mortgaged or paid off (MortgageChanged); a game event
	ctLANDSHUFFLED,		// server -> everyone: the properties traded places on the board (LandShuffled); a game event
	ctANNOUNCE,			// server -> everyone: a line for the game log, as the only link (a ctSTRING-style payload); a game event.
						// For what settings do that the other events don't describe (a free property, a swap...)
	ctGAMESTATS			// server -> everyone, just before ctGAMEOVER (and to anyone rejoining after it): a GameStats, then
						// each seat's cash over the game as a ctUINT32ARRAY
};

// The longest player name, in characters. Names are letters, digits, spaces and - ' _ (see CleanPlayerName).
#define MAX_PLAYER_NAME_LENGTH 16

// The longest chat message, in characters. Chat is printable ASCII (32-126), which is what the font has.
#define MAX_CHAT_LENGTH 120

// Paid to get out of jail (to the bank, or to the Jail's owner under Warden).
#define JAIL_FINE 50

// forward declare instead of including
// the entirety of Winsock
typedef unsigned __int64 SOCKET;
#define INVALID_SOCKET  (SOCKET)(~0)

// a NetworkMessage is a series of comregs
// that request or reply to one set of actions
// e.g. all the comregs that describe the game state
// could be sent in a NetworkMessage, or just a
// single comreg with a request to join the game.
//
// On the wire a message is:
//   NetworkHeader | LinkHeader * linksCount | comreg bytes, concatenated in link order

// BEGIN THINGS SENT ACROSS THE NETWORK
#pragma pack(push, 8)
struct NetworkHeader
{
	uint8_t		linksCount;
	uint32_t	finalLength;	// includes this NetworkHeader, the LinkHeaders and all comreg bytes
	uint8_t		version;
	char		game[8];
	char		session[8];
};

struct LinkHeader
{
	uint16_t	length;
	uint8_t		linkType;
};

// From a client: gameSession and clientSession are empty on a first join. To get a seat back, a client
// sends both as the server gave them; a seat that someone has joined is only ever given back that way.
// From the server: the seat, the game's session and the player's own session (kept secret from the others).
struct JoinGame
{
	uint8_t playerNum;
	uint8_t gameSession[8];
	uint8_t clientSession[8];
	uint8_t secret[15];
	uint8_t playerCount;
};

struct PlayerInfo
{
	uint8_t automatic;
	uint8_t inJail;
	uint8_t slot;
	uint8_t playerIndex;
	uint8_t color;		// index into the player color palette
	uint8_t bankrupt;
	uint8_t named;		// the name is their own, not the "Player N" placeholder
	uint8_t connected;	// 0 if a person's connection has dropped (AI players are always connected)
	// name will follow as ctSTRING
	// then inventory will follow that
};

struct PlayerInventoryInfo
{
	uint32_t money;
	// properties index will follow in a ctUINT8ARRAY (possibly zero length)
	// then each held card follows as a CardInfo and a ctSTRING message
};

struct CardInfo
{
	uint8_t deck;		// SlotType: sCHANCE or sCOMMUNITY_CHEST
	uint8_t nature;		// CardNature
	// the card's message follows as a ctSTRING
};

struct SlotInfo
{
	uint8_t slotNum;
	uint8_t slotType;
	uint8_t hasProperty;	// 1 if a PropertyInfo and name follow (any square can hold a property, as Warden's Jail does)
};

struct PropertyInfo
{
	uint8_t color;
	uint16_t value;
	uint16_t rents[6];
	uint16_t mortgage;
	uint16_t houseCost;
	uint8_t houseLevel;
	uint8_t propertyType;
	int8_t ownerIndex;
	uint8_t mortgaged;
	uint8_t icon;			// PropertyIcon
	//name will be after this comreg, as a ctSTRING
};

// --- game events ---

struct TurnStarted
{
	uint8_t player;
};

struct DiceRolled
{
	uint8_t player;
	uint8_t die1;
	uint8_t die2;
	uint8_t doubles;	// 1 if the roll counts as doubles (a setting can say it never does)
};

// The settings the game is played with, sent once on joining. Each one's id, then its name, follow as ctSTRINGs.
struct SettingsInfo
{
	uint8_t count;
};

enum MoveKind : uint8_t
{
	mvFORWARD,		// one square forward
	mvBACKWARD,		// one square back (Go Back 3 Spaces)
	mvJUMP			// straight there without passing anything (Go To Jail)
};

// One per square stepped onto, so passing through a square can have effects of its own.
struct PlayerMoved
{
	uint8_t player;
	uint8_t from;
	uint8_t to;
	uint8_t kind;	// MoveKind
};

enum MoneyReason : uint8_t
{
	mrPASS_GO,
	mrRENT,
	mrTAX,
	mrCARD,
	mrPURCHASE,
	mrJAIL_FINE,
	mrBUILD,			// paid for a house or hotel
	mrSELL_BUILDING,	// half the cost back for one sold
	mrAUCTION,			// paid for a property won at auction
	mrTRADE,			// money changing hands in a deal
	mrPER_DIEM,			// the Per Diem setting: the roll's total, paid by the bank
	mrFREE_PARKING,		// the Free Parking Money pot, collected by landing there
	mrMORTGAGE,			// the mortgage value, from the bank
	mrUNMORTGAGE,		// paying a mortgage off: its value plus 10%
	mrSETTING			// paid or charged by a setting, which a ctANNOUNCE explains (Lucky Break)
};

// Free Parking Money: what's in the pot now.
struct FreeParkingPot
{
	int32_t amount;
};

// Sent for each player whose money changes; a payment between players is two of these.
struct MoneyChanged
{
	int32_t delta;
	int32_t balance;	// the player's money afterwards
	uint8_t player;
	uint8_t reason;		// MoneyReason
	int8_t other;		// the other player in a payment, or -1
};

struct OwnerChanged
{
	uint8_t slot;
	int8_t owner;		// -1 when unowned
	uint8_t mortgaged;
	uint8_t quiet;		// 1 if a ctANNOUNCE (sent first) describes it, so the client shouldn't log it as bought
};

struct CardDrawn
{
	uint8_t player;
	uint8_t deck;		// SlotType: sCHANCE or sCOMMUNITY_CHEST
	uint8_t nature;		// CardNature
	// the card's message follows as a ctSTRING
};

struct JailChanged
{
	uint8_t player;
	uint8_t inJail;
};

struct BankruptInfo
{
	uint8_t player;
};

enum DecisionKind : uint8_t
{
	dkROLL,
	dkEND_TURN,
	dkBUY,			// landed on an unowned property: buy it (taBUY) or pass on it (taDECLINE)
	dkDEBT,			// below $0 with something left to sell or mortgage: raise the money (ctBUILD), or go bankrupt
					// (taBANKRUPT). DecisionRequired::player may not be whose turn it is; amount is what they owe.
	dkRENT			// Tradeskys: landed on someone's property: pay the rent (taPAY_RENT), or swap one of yours for it (taSWAP)
};

// The server is waiting for this player to act.
struct DecisionRequired
{
	uint8_t player;
	uint8_t kind;			// DecisionKind
	uint8_t slot;			// dkBUY: the property on offer; dkRENT: the property landed on
	uint8_t auction;		// dkBUY: 1 if passing on it puts it up for auction, 0 if it just stays unowned
	uint16_t amount;		// dkRENT: the rent
};

struct GameOver
{
	int8_t winner;		// -1 if nobody is left
};

// How the game went. One ctUINT32ARRAY per seat follows, in seat order, each `samples` int32_t's: that player's
// cash at evenly spaced turns (see StatsTurn), or NO_MONEY once they're out of the game.
struct GameStats
{
	uint32_t landings[40];	// how often each square was landed on (the square's, whatever property is there now)
	uint32_t turns;			// turns played
	uint16_t samples;		// at least 2, at most MAX_STATS_SAMPLES
	uint8_t players;		// seats
};
#define MAX_STATS_SAMPLES 300
#define NO_MONEY INT32_MIN
// The turn that sample i shows: 0 is the start of the game, and the last one is the end.
inline uint32_t StatsTurn(uint32_t i, uint32_t samples, uint32_t turns)
{
	return static_cast<uint32_t>(static_cast<uint64_t>(i) * turns / (samples - 1));
}

enum TurnActionKind : uint8_t
{
	taROLL,
	taEND_TURN,
	taBUY,			// dkBUY: buy it at its price
	taDECLINE,		// dkBUY: don't; it goes up for auction if auctions are on
	taPAY_RENT,		// dkRENT: pay it
	taBANKRUPT,		// dkDEBT: give up
	taSWAP,			// dkRENT: give the owner TurnAction::slot (yours, not in a monopoly) and take the property landed on
	taUSE_JAIL_CARD	// dkROLL, in jail: use a held Get Out of Jail Free card (the decision stays: they still roll)
};

// Someone passed on buying the property they landed on.
struct PropertyDeclined
{
	uint8_t player;
	uint8_t slot;
	uint8_t auction;	// 1 if it goes up for auction
};

// A person's connection to the server dropped, or they came back. Only sent while the game is running;
// the players message carries it for anyone joining. The game waits for someone whose turn it is.
struct ConnectionChanged
{
	uint8_t player;
	uint8_t connected;
};

struct TurnAction
{
	uint8_t action;		// TurnActionKind
	uint8_t slot;		// taSWAP: the property given
};

// A line of chat. From a client, `player` is ignored (the server knows who sent it); the server
// checks the text and broadcasts it to everyone, the sender included, with `player` filled in.
struct ChatMessage
{
	uint8_t player;
	// the text follows as a ctSTRING
};

// A person's pick from the bright colors (HUMAN_COLOR_FIRST..+COLORS_PER_SET-1). The server takes it if
// they haven't chosen yet and no one else has it; otherwise it explains with a notice and they pick again.
struct ChooseColor
{
	uint8_t color;
};

struct ColorChanged
{
	uint8_t player;
	uint8_t color;
};

enum BuildAction : uint8_t
{
	bdBUILD,		// add a house (or the hotel)
	bdSELL,			// sell one back for half its cost
	bdMORTGAGE,		// mortgage the property: its mortgage value from the bank
	bdUNMORTGAGE	// pay the mortgage off: its value plus 10%
};

// On their turn, while the server is waiting on them, a player builds or sells on one street.
// The server checks Board::BuildProblem and answers with a ctHOUSESCHANGED, or a notice saying why not.
struct BuildRequest
{
	uint8_t slot;
	uint8_t action;		// BuildAction
};

struct HousesChanged
{
	uint8_t slot;
	uint8_t level;		// the new Property::houseLevel
	uint8_t player;		// who built or sold, or NO_SEAT when the bank took them back (a ctANNOUNCE says so)
};

// Crazy Cards' Land Shuffle: square i now holds the property that was on square from[i] (0xFF: no property).
// Tokens stay on their squares.
struct LandShuffled
{
	uint8_t from[40];
};

struct MortgageChanged
{
	uint8_t slot;
	uint8_t mortgaged;
	uint8_t player;		// who did it, or NO_SEAT when the bank cleared it (a bankrupt player's property going back)
};

// A person names themselves once their color is set. The server takes it if it's usable once cleaned and
// no one else has it (ignoring case); otherwise it explains with a notice and they try again. Final.
struct NameChanged
{
	uint8_t player;
	// the name follows as a ctSTRING
};

// Auctions. When someone passes on a property (and auctions are on), every player still in the game may bid.
// Each valid bid restarts the timer; when it runs out the high bidder pays and gets the property, and with
// no bids it stays unowned. A bid must be above the current one and no more than the bidder's cash, and the
// high bidder can't raise their own bid. The server answers a bad one with a ctNOTICE.
struct Bid
{
	int32_t amount;
};

// Sent when the auction opens, after every valid bid, and to anyone who joins while one is running.
struct AuctionState
{
	uint8_t slot;
	int8_t highBidder;		// -1 until someone bids
	int32_t highBid;		// 0 until someone bids
	uint32_t msLeft;		// until the auction closes, as the server sees it
};

struct AuctionEnded
{
	uint8_t slot;
	int8_t winner;			// -1 if nobody bid: it stays unowned
	int32_t price;
};

// Trades. A deal is a list of items, each one thing going from one player to another: a property (with any
// houses on it), an amount of money, or a held Get Out of Jail Free card. Any number of players can be in
// one. Everyone in it but the proposer has to accept; one rejection ends it, and the proposer can withdraw
// it. The server runs one deal at a time and queues the rest (one per proposer). The active one ends by
// itself after TRADE_TIME_MS, and as soon as it can't be carried out any more (someone no longer owns what
// they'd give, would end up below $0, or is out of the game). When everyone has accepted it settles all at once.
enum TradeItemKind : uint8_t
{
	tiPROPERTY,
	tiMONEY,
	tiCARD
};

struct TradeItem
{
	uint8_t kind;		// TradeItemKind
	uint8_t from;		// seats
	uint8_t to;
	uint8_t what;		// tiPROPERTY: the square; tiCARD: HeldCardKey (its pile and kind)
	int32_t amount;		// tiMONEY: dollars, more than 0
};

struct ProposeTrade
{
	uint8_t count;		// how many ctTRADEITEMs follow
};

struct TradeState
{
	uint16_t id;
	uint8_t proposer;
	uint8_t involved;	// one bit per seat that gives or gets something
	uint8_t accepted;	// one bit per seat that has accepted (the proposer's is always set)
	uint8_t queued;		// how many deals are waiting behind it
	uint32_t msLeft;	// until it ends by itself
	uint8_t count;		// how many ctTRADEITEMs follow
};

enum TradeResponseKind : uint8_t
{
	trACCEPT,
	trREJECT		// from the proposer: withdraw it
};

struct TradeResponse
{
	uint16_t id;
	uint8_t response;	// TradeResponseKind
};

struct TradeQueued
{
	uint8_t ahead;		// deals before it, the active one included
};

enum TradeOutcome : uint8_t
{
	toCOMPLETED,
	toREJECTED,		// by `player`
	toWITHDRAWN,	// by `player`, the proposer
	toEXPIRED,
	toIMPOSSIBLE,	// the reason says why
	toCANCELED		// the game ended
};

struct TradeEnded
{
	uint16_t id;
	uint8_t outcome;	// TradeOutcome
	int8_t player;		// who rejected or withdrew it, or -1
	// the reason follows as a ctSTRING (may be empty)
};

struct CardMoved
{
	uint8_t from;
	uint8_t to;			// CARD_TO_PILE: back under its pile (a bankrupt player's card, or a Tradesky card used)
	uint8_t card;		// which: HeldCardKey (its pile and kind)
};

#pragma pack(pop)
// END THINGS SENT ACROSS THE NETWORK

// CardMoved::to for a card going back to its pile, and HousesChanged::player when no player did it.
#define CARD_TO_PILE 0xFF
#define NO_SEAT 0xFF

// Bids go up in steps of this much, unless someone types a bigger amount of their own.
#define BID_STEP 5

#define TRADE_TIME_MS	180000	// the active deal ends by itself after this long
#define MAX_TRADE_ITEMS	32

// Each LinkEntry owns a copy of its comreg bytes, so a NetworkMessage
// can be copied, queued and dropped without any manual memory management.
struct LinkEntry
{
	LinkHeader		header = {};
	vector<char>	bytes;

	// Returns nullptr if the payload is too small to hold a T,
	// so a malformed message can't make us read past the buffer.
	template <typename T> const T* As() const
	{
		return bytes.size() >= sizeof(T) ? reinterpret_cast<const T*>(bytes.data()) : nullptr;
	}
	string AsString() const { return string(bytes.begin(), bytes.end()); }
};

struct NetworkMessage
{
	SOCKET			hSocket = INVALID_SOCKET;	// the socket this arrived on (receive side only)
	uint64_t		receivedMs = 0;				// on the client: when it arrived (NowMs), for timers that playback
												// applies later (the auction's time left)
	NetworkHeader	header = {};
	list<LinkEntry>	comregs;
};

void SetUpNetworkMessage(NetworkMessage* nm, const char* gameSession, const char* playerSession);
// Copies `size` bytes from `comreg`; the caller keeps ownership of its own memory.
void AddComreg(NetworkMessage* nm, uint8_t linkType, const void* comreg, size_t size);
void AddString(NetworkMessage* nm, const string& s);

// Serializes a message into its wire format (fills in linksCount and finalLength).
vector<char> FlattenMessage(const NetworkMessage& nm);

const char* ComregTypeName(uint8_t linkType);

// Chat text as it may be sent and shown: printable ASCII only, at most MAX_CHAT_LENGTH characters,
// without leading or trailing spaces. Empty if nothing is left.
string CleanChatText(const string& text);

// A player name as it may be used: letters, digits, spaces, hyphens, apostrophes and underscores only,
// runs of spaces made single, no leading or trailing spaces, at most MAX_PLAYER_NAME_LENGTH characters.
// Empty if nothing usable is left.
string CleanPlayerName(const string& name);
// Whether a character may be typed into a name.
bool IsNameChar(unsigned int c);
