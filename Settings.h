#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class Board;
class Player;
class Server;

// Game settings (house rules, mods). Each is a Setting, and the server is started with the ones it plays
// with (--settings). A setting changes the game in two ways:
//
//   Rules: a decision with one answer (does this roll count as doubles? whose turn is next?). Each is a slot
//   in Rules holding the standard rule. A setting claims the slots it replaces, and only one setting can hold
//   a slot: two that both claim one conflict, without either having to name the other.
//
//   Events: something that happened (a turn began, the dice were rolled). Every active setting is told, in
//   order, and can act on the game through the server's change helpers (ChangeMoney and the rest), so
//   every client hears about it.
//
// Settings are switched on in the order of the registry (AllSettings in Settings.cpp), which is the order
// the game's author chose. One that conflicts with a setting already on, claims a rule slot already
// taken, or needs a setting that isn't on is left off, and the server log says why: the first one wins.

enum RuleSlot
{
	rsDOUBLES,		// Rules::isDoubles
	rsNEXT_TURN,	// Rules::nextTurn
	rsJAIL_ROLLS,	// Rules::jailRolls
	// Parts of the board a setting rewrites in OnBoardSetup (no Rules member: claiming one is what keeps
	// two settings from rewriting the same squares).
	rsCHANCE_SQUARES,
	rsCHEST_SQUARES,
	rsPROPERTY_ORDER,
	rsPROPERTY_NAMES,
	rsUNOWNED_LANDING,	// Rules::unownedLanding
	rsRENT,				// Rules::rentSwap
	rsAUCTION,			// Rules::auctions
	rsJAIL_FINE,		// Rules::jailFineTo
	rsSENT_TO_JAIL,		// Rules::justVisiting
	rsESTATE,			// Rules::heir
	rsRENT_COLLECTION,	// Rules::collectsRent
	RULE_SLOT_COUNT
};

const char* RuleSlotName(RuleSlot slot);

struct Rules
{
	// Whether a roll counts as doubles: another turn, jail on the third in a row, and out of jail.
	std::function<bool(uint8_t die1, uint8_t die2)> isDoubles;
	// The seat that plays after `current`. Must be a seat still in the game (if any is).
	std::function<uint8_t(const Server& server, uint8_t current)> nextTurn;
	// How many turns a jailed player tries to roll doubles before paying the fine at the start of their
	// next turn (then rolling and moving as usual). 0: they pay on their first turn in jail.
	uint8_t jailRolls = 3;

	// Landing on an unowned property: choose to buy or pass (passing puts it up for auction), get it free,
	// or buy it if you have the money (and if not, it goes up for auction).
	enum UnownedLanding { CHOOSE, FREE, MUST_BUY };
	UnownedLanding unownedLanding = CHOOSE;
	// Landing on someone's property that isn't in a monopoly, a player who has one like it can swap it for the
	// rent (see Board::Swappable).
	bool rentSwap = false;
	// Passing on a property you land on puts it up for auction; without auctions it just stays unowned.
	bool auctions = true;
	// Who the jail fine is paid to; nullptr is the bank.
	std::function<Player*()> jailFineTo;
	// Whether this player, sent to jail, is only moved there, just visiting.
	std::function<bool(const Player* player)> justVisiting;
	// Who gets a bankrupt player's properties (with their houses) and held cards; nullptr is the bank, which
	// takes the houses down and puts the properties up for sale again and the cards back under their piles.
	std::function<Player*(const Player* bankrupt)> heir;
	// Whether this owner collects rent right now.
	std::function<bool(const Player* owner)> collectsRent;
};

class Setting
{
public:
	virtual ~Setting() = default;

	// For --settings: lower case, words joined by '-'.
	virtual const char* Id() const = 0;
	// Shown to players.
	virtual const char* Name() const = 0;
	// What it does, in a line, for --help.
	virtual const char* Summary() const = 0;
	// Settings (by id) this one can't be played with. Either side naming the other is enough.
	virtual std::vector<std::string> Conflicts() const { return {}; }
	// Settings (by id) that have to be on for this one to work. They must come earlier in the registry.
	virtual std::vector<std::string> Requires() const { return {}; }
	// The rule slots this one replaces, and putting its rules into them.
	virtual std::vector<RuleSlot> Claims() const { return {}; }
	virtual void Install(Rules& rules) const {}

	// The board has just been set up (Board::SetupBoard, on the server, before anyone joins): change it
	// here. Called in registry order, so a later setting sees what earlier ones did.
	virtual void OnBoardSetup(Board& board) {}

	// Events. `seat` is the player it's about.
	virtual void OnBeginTurn(Server& server, uint8_t seat) {}
	virtual void OnEndTurn(Server& server, uint8_t seat) {}
	virtual void OnDiceRoll(Server& server, uint8_t seat, uint8_t die1, uint8_t die2) {}
	// Who owns what has changed: a purchase, an auction, a trade, a swap, a free property.
	virtual void OnPropertiesChanged(Server& server) {}
	// Someone paid the bank `amount` (what they actually had to pay with) for a tax, a card or the jail fine.
	// `reason` is a MoneyReason.
	virtual void OnPayBank(Server& server, uint8_t seat, int32_t amount, uint8_t reason) {}
	// Someone has landed on slot (before anything there happens).
	virtual void OnLandOnSlot(Server& server, uint8_t seat, uint8_t slot) {}
};

class Settings
{
public:
	Settings();	// the standard rules, nothing on

	// Every setting there is, in registry order.
	static std::vector<std::string> KnownIds();
	static bool Known(const std::string& id);
	// Every setting's id and summary, in registry order.
	static std::vector<std::pair<std::string, std::string>> Summaries();

	// Switches on the settings asked for (by id), in registry order, leaving off any that conflict with one
	// already on (see above). Logs what's on and what was left off. Call once, before the game starts.
	void Configure(const std::vector<std::string>& ids);

	const std::vector<Setting*>& Active() const { return active; }
	bool IsOn(const std::string& id) const;

	// Tells every active setting, in order. For example: settings.Each([&](Setting& s) { s.OnBeginTurn(*this, seat); });
	template <class F> void Each(F f) const
	{
		for (Setting* s : active)
			f(*s);
	}

	Rules rules;

private:
	std::vector<std::unique_ptr<Setting>> registry;
	std::vector<Setting*> active;
	const Setting* claimedBy[RULE_SLOT_COUNT] = {};
};
