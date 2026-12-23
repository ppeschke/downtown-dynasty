#include "Settings.h"
#include "Server.h"
#include "common.h"

#include <algorithm>

const char* RuleSlotName(RuleSlot slot)
{
	switch (slot)
	{
	case rsDOUBLES:		return "doubles";
	case rsNEXT_TURN:	return "turn order";
	case rsJAIL_ROLLS:	return "rolling out of jail";
	case rsCHANCE_SQUARES:	return "Chance squares";
	case rsCHEST_SQUARES:	return "Community Chest squares";
	case rsPROPERTY_ORDER:	return "property order";
	case rsPROPERTY_NAMES:	return "property names";
	case rsUNOWNED_LANDING:	return "landing on an unowned property";
	case rsRENT:			return "paying rent";
	case rsJAIL_FINE:		return "the jail fine";
	case rsSENT_TO_JAIL:	return "going to jail";
	case rsAUCTION:			return "auctions";
	case rsESTATE:			return "a bankrupt player's estate";
	case rsRENT_COLLECTION:	return "collecting rent";
	default:			return "unknown rule";
	}
}

namespace
{
	// --- the settings ---

	// Per Diem: every roll pays its total, from the bank.
	class PerDiem : public Setting
	{
	public:
		const char* Id() const override { return "per-diem"; }
		const char* Name() const override { return "Per Diem"; }
		const char* Summary() const override { return "Every roll pays you its total, from the bank."; }
		void OnDiceRoll(Server& server, uint8_t seat, uint8_t die1, uint8_t die2) override
		{
			Player* p = server.players[seat];
			const int32_t total = die1 + die2;
			server.ChangeMoney(p, total, mrPER_DIEM);
			ConsoleLog(lINFO, "Player %u collects $%d per diem. ($%d)", seat + 1, total, p->inventory.money);
		}
	};

	// No Doubles: a roll of doubles is just a roll. No extra turn and no jail for three in a row. With no
	// rolling out of jail, a jailed player pays the fine at the start of their next turn, then rolls as usual.
	class NoDoubles : public Setting
	{
	public:
		const char* Id() const override { return "no-doubles"; }
		const char* Name() const override { return "No Doubles"; }
		const char* Summary() const override { return "Doubles are just a roll. In jail, you pay the fine on your next turn."; }
		std::vector<RuleSlot> Claims() const override { return { rsDOUBLES, rsJAIL_ROLLS }; }
		void Install(Rules& rules) const override
		{
			rules.isDoubles = [](uint8_t, uint8_t) { return false; };
			rules.jailRolls = 0;
		}
	};

	// Random Turns: whoever plays next is drawn at random from the others still in the game.
	class RandomTurns : public Setting
	{
	public:
		const char* Id() const override { return "random-turns"; }
		const char* Name() const override { return "Random Turns"; }
		const char* Summary() const override { return "Who plays next is drawn at random."; }
		std::vector<RuleSlot> Claims() const override { return { rsNEXT_TURN }; }
		void Install(Rules& rules) const override
		{
			rules.nextTurn = [](const Server& server, uint8_t current)
			{
				uint8_t others[MAX_PLAYERS];
				int count = 0;
				for (uint8_t i = 0; i < server.numberOfPlayers; ++i)
				{
					if (i != current && nullptr != server.players[i] && server.players[i]->active)
						others[count++] = i;
				}
				return count > 0 ? others[RandomInt(0, count - 1)] : current;
			};
		}
	};

	// --- board settings ---

	// Turns every square of one type into another.
	void ReplaceSquares(Board& board, SlotType from, SlotType to)
	{
		for (Slot& s : board.slots)
		{
			if (from == s.type)
				s.type = to;
		}
	}

	// Land Shuffle: the ownable properties (streets, railroads and utilities) are dealt out at random over
	// the squares that hold properties. Corners, taxes and card squares stay where they are.
	class LandShuffle : public Setting
	{
	public:
		const char* Id() const override { return "land-shuffle"; }
		const char* Name() const override { return "Land Shuffle"; }
		const char* Summary() const override { return "The properties are dealt out at random over the board."; }
		std::vector<RuleSlot> Claims() const override { return { rsPROPERTY_ORDER }; }
		void OnBoardSetup(Board& board) override { board.ShuffleProperties(); }
	};

	// Rough Streets: the streets take the names of Houston's rougher neighborhoods. Railroads and utilities
	// keep theirs.
	class RoughStreets : public Setting
	{
	public:
		const char* Id() const override { return "rough-streets"; }
		const char* Name() const override { return "Rough Streets"; }
		const char* Summary() const override { return "The streets are named after Houston's rougher neighborhoods."; }
		std::vector<RuleSlot> Claims() const override { return { rsPROPERTY_NAMES }; }
		void OnBoardSetup(Board& board) override
		{
			// The standard name, then the rough one.
			static const char* const NAMES[][2] = {
				{ "Midtown", "Museum District" },		{ "EaDo", "Montrose" },
				{ "Medical Center", "Heights" },		{ "Main Street", "East End" },			{ "Buffalo Bayou", "Westchase" },
				{ "Discovery Green", "Spring Branch" },	{ "Greenway Plaza", "South Union" },	{ "Washington Ave.", "Channelview" },
				{ "Heights Blvd.", "Brays Oaks" },		{ "Montrose Blvd.", "Tidwell" },		{ "Bellaire Blvd.", "Northline" },
				{ "Kirby Dr.", "Alief" },				{ "Museum District", "Sharpstown" },	{ "Westheimer Rd.", "Bissonnet" },
				{ "Rice Village", "Edgebrook" },		{ "Uptown", "Gulfton" },				{ "Memorial Dr.", "Kashmere Gardens" },
				{ "Allen Pkwy.", "Fifth Ward" },		{ "Energy Corridor", "Third Ward" },	{ "Galleria", "South Park" },
				{ "River Oaks", "Sunnyside" },			{ "Space Center", "Greenspoint" },
			};
			// Rename by property, not square, and each only once ("Museum District" is a standard name and
			// a rough one).
			std::vector<Property*> renamed;
			for (const auto& pair : NAMES)
			{
				for (Slot& s : board.slots)
				{
					Property* prop = s.property;
					if (nullptr != prop && prop->name == pair[0]
						&& std::find(renamed.begin(), renamed.end(), prop) == renamed.end())
					{
						prop->name = pair[1];
						renamed.push_back(prop);
						break;
					}
				}
			}
		}
	};

	// No Chance / No Community Chest: those squares become vacant lots, where nothing happens.
	class NoChance : public Setting
	{
	public:
		const char* Id() const override { return "no-chance"; }
		const char* Name() const override { return "No Chance"; }
		const char* Summary() const override { return "Chance squares become vacant lots."; }
		std::vector<RuleSlot> Claims() const override { return { rsCHANCE_SQUARES }; }
		void OnBoardSetup(Board& board) override { ReplaceSquares(board, sCHANCE, sVACANT_LOT); }
	};

	class NoCommunityChest : public Setting
	{
	public:
		const char* Id() const override { return "no-community-chest"; }
		const char* Name() const override { return "No Community Chest"; }
		const char* Summary() const override { return "Community Chest squares become vacant lots."; }
		std::vector<RuleSlot> Claims() const override { return { rsCHEST_SQUARES }; }
		void OnBoardSetup(Board& board) override { ReplaceSquares(board, sCOMMUNITY_CHEST, sVACANT_LOT); }
	};

	// Extra Go's: Chance and Community Chest squares become Go squares, and passing any Go pays.
	class ExtraGos : public Setting
	{
	public:
		const char* Id() const override { return "extra-gos"; }
		const char* Name() const override { return "Extra Go's"; }
		const char* Summary() const override { return "Chance and Community Chest squares become Go squares, and all of them pay."; }
		std::vector<RuleSlot> Claims() const override { return { rsCHANCE_SQUARES, rsCHEST_SQUARES }; }
		void OnBoardSetup(Board& board) override
		{
			ReplaceSquares(board, sCHANCE, sGO);
			ReplaceSquares(board, sCOMMUNITY_CHEST, sGO);
		}
	};

	// Communism: Chance and Community Chest squares send you to jail. Free Parking Money is off with it.
	class Communism : public Setting
	{
	public:
		const char* Id() const override { return "communism"; }
		const char* Name() const override { return "Communism"; }
		const char* Summary() const override { return "Chance and Community Chest squares send you to jail."; }
		std::vector<std::string> Conflicts() const override { return { "free-parking-money" }; }
		std::vector<RuleSlot> Claims() const override { return { rsCHANCE_SQUARES, rsCHEST_SQUARES }; }
		void OnBoardSetup(Board& board) override
		{
			ReplaceSquares(board, sCHANCE, sGO_TO_JAIL);
			ReplaceSquares(board, sCOMMUNITY_CHEST, sGO_TO_JAIL);
		}
	};

	// --- property settings ---

	// Pioneer: an unowned property you land on is yours, free.
	class Pioneer : public Setting
	{
	public:
		const char* Id() const override { return "pioneer"; }
		const char* Name() const override { return "Pioneer"; }
		const char* Summary() const override { return "An unowned property you land on is yours, free."; }
		std::vector<RuleSlot> Claims() const override { return { rsUNOWNED_LANDING }; }
		void Install(Rules& rules) const override { rules.unownedLanding = Rules::FREE; }
	};

	// Compelled Purchase: land on an unowned property with the money for it and you buy it. Without the
	// money, it goes up for auction.
	class CompelledPurchase : public Setting
	{
	public:
		const char* Id() const override { return "compelled-purchase"; }
		const char* Name() const override { return "Compelled Purchase"; }
		const char* Summary() const override { return "You must buy an unowned property you land on if you have the money."; }
		std::vector<RuleSlot> Claims() const override { return { rsUNOWNED_LANDING }; }
		void Install(Rules& rules) const override { rules.unownedLanding = Rules::MUST_BUY; }
	};

	// No Monopoly: you can build on a street without owning the rest of its color.
	class NoMonopoly : public Setting
	{
	public:
		const char* Id() const override { return "no-monopoly"; }
		const char* Name() const override { return "No Monopoly"; }
		const char* Summary() const override { return "Build on a street without owning the rest of its color."; }
		void OnBoardSetup(Board& board) override { board.needWholeSet = false; }
	};

	// No Mortgage: properties can't be mortgaged, so someone in debt can only sell buildings.
	class NoMortgage : public Setting
	{
	public:
		const char* Id() const override { return "no-mortgage"; }
		const char* Name() const override { return "No Mortgage"; }
		const char* Summary() const override { return "Properties can't be mortgaged."; }
		void OnBoardSetup(Board& board) override { board.mortgages = false; }
	};

	// Tradeskys: landing on someone's property that isn't in a monopoly, you can pay the rent or swap one of
	// your own (also not in a monopoly) for it. The server asks (dkRENT); an AI swaps only when it can't pay,
	// and gives up its least valuable one.
	class Tradeskys : public Setting
	{
	public:
		const char* Id() const override { return "tradeskys"; }
		const char* Name() const override { return "Tradeskys"; }
		const char* Summary() const override { return "Swap a property of your own for the one you landed on, instead of paying rent."; }
		std::vector<RuleSlot> Claims() const override { return { rsRENT }; }
		void Install(Rules& rules) const override { rules.rentSwap = true; }
	};

	// Crazy Cards: five more Chance cards (Card.h: cnReverse, cnTradesky, cnNaturalDisaster, cnLandShuffle, cnClumsy; the
	// server's DoCard plays them). The Tradesky card is left out when the Tradeskys setting is on, since then
	// everyone can already swap.
	class CrazyCards : public Setting
	{
	public:
		const char* Id() const override { return "crazy-cards"; }
		const char* Name() const override { return "Crazy Cards"; }
		const char* Summary() const override { return "Adds five more cards to Chance."; }
		// Every setting's Install runs when it's switched on, in registry order, so Tradeskys (earlier) has
		// already set rentSwap if it's on.
		void Install(Rules& rules) const override { tradeskyCard = !rules.rentSwap; }
		void OnBoardSetup(Board& board) override
		{
			std::vector<Card*> cards;
			cards.push_back(new Card(cnReverse, 0, 0, sNONE, pNONE, "",
				"Reverse! From now on you move backward around the board, until you draw this card again."));
			if (tradeskyCard)
				cards.push_back(new Card(cnTradesky, 0, 0, sNONE, pNONE, "",
					"Tradesky: when you land on someone's property, you may swap one of your own for it instead of paying "
					"rent (neither can be part of a monopoly). Keep this card until needed, or sell it."));
			cards.push_back(new Card(cnNaturalDisaster, 0, 0, sNONE, pNONE, "",
				"Natural disaster! A storm blows away every house and hotel you own."));
			cards.push_back(new Card(cnLandShuffle, 0, 0, sNONE, pNONE, "",
				"Land shuffle! The properties trade places on the board. Owners, houses and mortgages go with them."));
			cards.push_back(new Card(cnClumsy, 0, 0, sNONE, pNONE, "",
				"Clumsy! You drop every card you're holding. They go back under their piles."));
			board.AddToPile(sCHANCE, cards);
		}
	private:
		mutable bool tradeskyCard = true;
	};

	// No Auction: a property someone passes on just stays unowned.
	class NoAuction : public Setting
	{
	public:
		const char* Id() const override { return "no-auction"; }
		const char* Name() const override { return "No Auction"; }
		const char* Summary() const override { return "A property someone passes on stays unowned."; }
		std::vector<RuleSlot> Claims() const override { return { rsAUCTION }; }
		void Install(Rules& rules) const override { rules.auctions = false; }
	};

	// Forced Upgrade: anyone who can afford to build must, as far as their money goes. Checked at the start of
	// every turn and whenever who owns what changes, so a swap or trade that completes a set builds at once.
	class ForcedUpgrade : public Setting
	{
	public:
		const char* Id() const override { return "forced-upgrade"; }
		const char* Name() const override { return "Forced Upgrade"; }
		const char* Summary() const override { return "Anyone who can afford to build must."; }
		void OnBeginTurn(Server& server, uint8_t) override { BuildAll(server); }
		void OnPropertiesChanged(Server& server) override { BuildAll(server); }
	private:
		static void BuildAll(Server& server)
		{
			for (uint8_t i = 0; i < server.numberOfPlayers; ++i)
			{
				Player* p = server.players[i];
				if (nullptr == p || !p->active)
					continue;
				bool announced = false;
				int slot;
				while ((slot = AutoPlayer::PickBuild(server.game.board, p, 0)) >= 0)
				{
					if (!announced)
						server.Announce(p->name + " has to build (Forced Upgrade).");
					announced = true;
					server.Build(p, static_cast<uint8_t>(slot), BuildKind::BUILD);
				}
			}
		}
	};

	// Warden: the Jail is a property ($200). It charges no rent; it collects the $50 fine from everyone who
	// pays to get out. Its owner is never locked up: sent to jail, they're just visiting.
	class Warden : public Setting
	{
	public:
		const char* Id() const override { return "warden"; }
		const char* Name() const override { return "Warden"; }
		const char* Summary() const override { return "The Jail can be bought. Its owner collects the jail fines and is never locked up."; }
		std::vector<std::string> Conflicts() const override { return { "communism" }; }
		std::vector<RuleSlot> Claims() const override { return { rsJAIL_FINE, rsSENT_TO_JAIL }; }
		void Install(Rules& rules) const override
		{
			// The setting outlives the game (it's in the registry), so the rules can ask it for the Jail.
			rules.jailFineTo = [this]() { return nullptr != jail && !jail->mortgaged ? jail->owner : nullptr; };
			rules.justVisiting = [this](const Player* p) { return nullptr != jail && nullptr != p && jail->owner == p; };
		}
		void OnBoardSetup(Board& board) override
		{
			for (uint8_t i = 0; i < 40 && nullptr == jail; ++i)
			{
				if (sJAIL != board.slots[i].type || nullptr != board.slots[i].property)
					continue;
				jail = new Property("Jail", cJAIL, 200, { 0, 0, 0, 0, 0, 0 }, 100, 0);
				jail->type = pJAIL;
				jail->houseLevel = 0;
				jail->owner = nullptr;
				jail->slotIndex = i;
				board.slots[i].property = jail;
			}
		}
		// Someone who comes to own the Jail while locked in it walks out.
		void OnBeginTurn(Server& server, uint8_t seat) override
		{
			Player* p = server.players[seat];
			if (nullptr != jail && nullptr != p && jail->owner == p && p->inJail)
			{
				server.Announce(p->name + " owns the Jail, so they let themselves out.");
				server.SetInJail(p, false);
			}
		}
	private:
		Property* jail = nullptr;
	};

	// --- money settings ---

	// Free Parking Money: taxes, card payments and jail fines paid to the bank go into a pot on Free Parking,
	// and whoever lands there takes it.
	class FreeParkingMoney : public Setting
	{
	public:
		const char* Id() const override { return "free-parking-money"; }
		const char* Name() const override { return "Free Parking Money"; }
		const char* Summary() const override { return "Taxes, fines and card payments go to whoever lands on Free Parking."; }
		void OnPayBank(Server& server, uint8_t, int32_t amount, uint8_t) override
		{
			server.SetFreeParkingPot(server.game.board.FreeParkingMoney + amount);
		}
		void OnLandOnSlot(Server& server, uint8_t seat, uint8_t slot) override
		{
			const int32_t pot = server.game.board.FreeParkingMoney;
			if (sFREE_PARKING != server.game.board.slots[slot].type || pot <= 0)
				return;
			Player* p = server.players[seat];
			server.ChangeMoney(p, pot, mrFREE_PARKING);
			server.SetFreeParkingPot(0);
			ConsoleLog(lINFO, "Player %u takes the Free Parking pot, $%d. ($%d)", seat + 1, pot, p->inventory.money);
		}
	};

	// Inheritance: a player who goes bankrupt owing another player leaves them everything.
	class Inheritance : public Setting
	{
	public:
		const char* Id() const override { return "inheritance"; }
		const char* Name() const override { return "Inheritance"; }
		const char* Summary() const override { return "A player bankrupted by another player leaves them everything."; }
		std::vector<RuleSlot> Claims() const override { return { rsESTATE }; }
		void Install(Rules& rules) const override
		{
			rules.heir = [](const Player* bankrupt) { return bankrupt->creditor; };
		}
	};

	// No collection in jail: an owner in jail collects no rent.
	class NoJailCollection : public Setting
	{
	public:
		const char* Id() const override { return "no-jail-collection"; }
		const char* Name() const override { return "No Collection in Jail"; }
		const char* Summary() const override { return "Owners in jail collect no rent."; }
		std::vector<RuleSlot> Claims() const override { return { rsRENT_COLLECTION }; }
		void Install(Rules& rules) const override
		{
			rules.collectsRent = [](const Player* owner) { return !owner->inJail; };
		}
	};

	// Lucky Break: roll doubles to get out of jail, then doubles again on the extra roll, and collect $100.
	class LuckyBreak : public Setting
	{
	public:
		const char* Id() const override { return "lucky-break"; }
		const char* Name() const override { return "Lucky Break"; }
		const char* Summary() const override { return "Roll doubles out of jail, then doubles again, and collect $100."; }
		std::vector<std::string> Conflicts() const override { return { "no-doubles" }; }
		void OnBeginTurn(Server&, uint8_t seat) override { escaped[seat] = false; }
		// Called before the server acts on the roll, so a jailed player is still in jail here.
		void OnDiceRoll(Server& server, uint8_t seat, uint8_t die1, uint8_t die2) override
		{
			Player* p = server.players[seat];
			const bool doubles = server.game.settings.rules.isDoubles(die1, die2);
			if (p->inJail)
			{
				escaped[seat] = doubles;
				return;
			}
			if (!escaped[seat])
				return;
			escaped[seat] = false;
			if (doubles)
			{
				server.Announce(p->name + " rolled doubles again after rolling out of jail: $" + std::to_string(BONUS) + " (Lucky Break).");
				server.ChangeMoney(p, BONUS, mrSETTING);
			}
		}
	private:
		static constexpr int32_t BONUS = 100;
		bool escaped[MAX_PLAYERS] = {};		// rolled doubles to get out of jail, and hasn't rolled again yet
	};

	// The registry: every setting, in the order they're switched on (so, in a conflict, the one that wins).
	std::vector<std::unique_ptr<Setting>> MakeRegistry()
	{
		std::vector<std::unique_ptr<Setting>> all;
		all.push_back(std::make_unique<PerDiem>());
		all.push_back(std::make_unique<NoDoubles>());
		all.push_back(std::make_unique<RandomTurns>());
		all.push_back(std::make_unique<LandShuffle>());
		all.push_back(std::make_unique<RoughStreets>());
		all.push_back(std::make_unique<Communism>());
		all.push_back(std::make_unique<ExtraGos>());
		all.push_back(std::make_unique<NoChance>());
		all.push_back(std::make_unique<NoCommunityChest>());
		all.push_back(std::make_unique<Warden>());			// after Land Shuffle, so the Jail isn't shuffled
		all.push_back(std::make_unique<Pioneer>());
		all.push_back(std::make_unique<CompelledPurchase>());
		all.push_back(std::make_unique<NoMonopoly>());
		all.push_back(std::make_unique<Tradeskys>());
		all.push_back(std::make_unique<NoAuction>());
		all.push_back(std::make_unique<NoMortgage>());
		all.push_back(std::make_unique<CrazyCards>());
		all.push_back(std::make_unique<ForcedUpgrade>());
		all.push_back(std::make_unique<FreeParkingMoney>());
		all.push_back(std::make_unique<Inheritance>());
		all.push_back(std::make_unique<NoJailCollection>());
		all.push_back(std::make_unique<LuckyBreak>());
		return all;
	}

	bool Contains(const std::vector<std::string>& list, const std::string& id)
	{
		return std::find(list.begin(), list.end(), id) != list.end();
	}
}

Settings::Settings()
	: registry(MakeRegistry())
{
	// The standard rules.
	rules.isDoubles = [](uint8_t die1, uint8_t die2) { return die1 == die2; };
	rules.nextTurn = [](const Server& server, uint8_t current)
	{
		// The next seat that's still in the game. Wrap on the number of seats, not the number of players
		// left, or bankrupt seats shift everyone's turn.
		uint8_t seat = current;
		for (uint8_t step = 0; step < server.numberOfPlayers; ++step)
		{
			seat = (seat + 1) % server.numberOfPlayers;
			if (nullptr != server.players[seat] && server.players[seat]->active)
				return seat;
		}
		return current;
	};
	rules.jailFineTo = []() -> Player* { return nullptr; };
	rules.justVisiting = [](const Player*) { return false; };
	rules.heir = [](const Player*) -> Player* { return nullptr; };
	rules.collectsRent = [](const Player*) { return true; };
}

std::vector<std::string> Settings::KnownIds()
{
	std::vector<std::string> ids;
	for (const auto& s : MakeRegistry())
		ids.push_back(s->Id());
	return ids;
}

std::vector<std::pair<std::string, std::string>> Settings::Summaries()
{
	std::vector<std::pair<std::string, std::string>> list;
	for (const auto& s : MakeRegistry())
		list.push_back({ s->Id(), s->Summary() });
	return list;
}

bool Settings::Known(const std::string& id)
{
	return Contains(KnownIds(), id);
}

bool Settings::IsOn(const std::string& id) const
{
	for (const Setting* s : active)
	{
		if (id == s->Id())
			return true;
	}
	return false;
}

void Settings::Configure(const std::vector<std::string>& ids)
{
	for (const std::string& id : ids)
	{
		if (!Known(id))
			ConsoleLog(lWARN, "There's no setting called \"%s\".", id.c_str());
	}

	for (const auto& candidate : registry)
	{
		if (!Contains(ids, candidate->Id()))
			continue;
		std::string why;
		for (const Setting* on : active)
		{
			if (Contains(candidate->Conflicts(), on->Id()) || Contains(on->Conflicts(), candidate->Id()))
			{
				why = std::string("it conflicts with ") + on->Name();
				break;
			}
		}
		for (const std::string& needed : candidate->Requires())
		{
			if (why.empty() && !IsOn(needed))
				why = "it needs " + needed + ", which isn't on";
		}
		for (RuleSlot slot : candidate->Claims())
		{
			if (why.empty() && nullptr != claimedBy[slot])
				why = std::string("the ") + RuleSlotName(slot) + " rule is already " + claimedBy[slot]->Name() + "'s";
		}
		if (!why.empty())
		{
			ConsoleLog(lWARN, "Setting %s is off: %s.", candidate->Name(), why.c_str());
			continue;
		}
		for (RuleSlot slot : candidate->Claims())
			claimedBy[slot] = candidate.get();
		candidate->Install(rules);
		active.push_back(candidate.get());
	}

	if (active.empty())
	{
		ConsoleLog(lINFO, "Playing with the standard rules.");
		return;
	}
	std::string names;
	for (const Setting* s : active)
		names += (names.empty() ? "" : ", ") + std::string(s->Name());
	ConsoleLog(lINFO, "Settings: %s.", names.c_str());
}
