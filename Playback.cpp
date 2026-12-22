#include "Playback.h"
#include <chrono>
#include "Client.h"
#include "Player.h"
#include "Sound.h"
#include <algorithm>
#include <iterator>

namespace
{
	// How long each event holds the queue, in seconds. Every client uses the same values,
	// so the game plays at the same pace on every screen.
	constexpr double TURN_STARTED_TIME	= 0.3;
	constexpr double DICE_TIME			= 1.0;
	constexpr double STEP_TIME			= 0.25;		// one square
	constexpr double JUMP_TIME			= 0.7;		// straight to jail
	constexpr double MONEY_TIME			= 0.0;		// the float plays on (FLOAT_TIME) without holding up what comes next
	constexpr double FLOAT_STAGGER		= 0.3;		// gap between floats for the same player that arrive together
	constexpr double OWNER_TIME			= 0.3;
	constexpr double CARD_TIME			= 2.5;		// someone else's card; ours waits for O
	constexpr double JAIL_TIME			= 0.3;
	constexpr double BANKRUPT_TIME		= 1.0;
	constexpr double ANNOUNCE_TIME		= 0.5;
	constexpr double SHUFFLE_TIME		= 1.5;	// Crazy Cards' Land Shuffle: a moment to see the board change
	constexpr double NOTICE_TIME		= 5.0;		// shown for this long, without holding the queue

	// If the next event is due this soon after the last one ended, start it exactly when the last one
	// ended, so frame timing doesn't stretch a run of moves. A longer gap means the queue was empty.
	constexpr double CHAIN_SLACK		= 0.1;

	constexpr float OTHERS_LEVEL		= 0.5f;		// how loud other players' steps, money and building are
	constexpr double BANKRUPT_SOUND		= 1.7;		// how long the bankruptcy tune takes
	constexpr double GAVEL_SOUND		= 0.5;
	// The auction's last ticks, by the seconds left: they come faster toward the end.
	constexpr double AUCTION_TICKS[]	= { 3.0, 2.5, 2.0, 1.5, 1.0, 0.75, 0.5, 0.25 };

	constexpr size_t LOG_LINES			= 50;

	const char* DeckName(SlotType deck)
	{
		return sCHANCE == deck ? "Chance" : (sCOMMUNITY_CHEST == deck ? "Community Chest" : "a card");
	}
}

Playback::Playback(Client& c, SoundPlayer& s)
	: sounds(s), client(c)
{
}

float Playback::SoundLevel(int player) const
{
	return player == client.myIndex ? 1.0f : OTHERS_LEVEL;
}

void Playback::PlayMoney(const MoneyChanged& ev, double at)
{
	// A payment between players is two events. If it's ours, our half makes the sound; if not, the payer's does.
	const bool mine = (ev.player == client.myIndex);
	if (0 == ev.delta || mrBUILD == ev.reason)	// a build has its hammer
		return;
	if (!mine && ev.other >= 0 && (ev.other == client.myIndex || ev.delta > 0))
		return;
	if (ev.delta < 0 && (mrPURCHASE == ev.reason || mrAUCTION == ev.reason))
		sounds.Play(SoundId::PURCHASE, SoundLevel(ev.player), at + (mrAUCTION == ev.reason ? GAVEL_SOUND : 0.0));
	else
		sounds.Play(ev.delta > 0 ? SoundId::MONEY_IN : SoundId::MONEY_OUT, SoundLevel(ev.player), at);
}

void Playback::TickAuction()
{
	if (!AuctionShowing())
	{
		ticksDoneTo = 0.0;
		return;
	}
	const double left = AuctionSecondsLeft();
	if (left > AUCTION_TICKS[0])
		ticksDoneTo = 0.0;		// a bid restarted the timer
	double due = 0.0;
	for (double tick : AUCTION_TICKS)
	{
		if (left <= tick)
			due = tick;
	}
	if (due > 0.0 && left > 0.0 && (0.0 == ticksDoneTo || due < ticksDoneTo))
	{
		ticksDoneTo = due;
		sounds.Play(SoundId::TIME_TICK);
	}
}

Player* Playback::GetPlayer(int index) const
{
	if (index < 0 || index >= MAX_PLAYERS)
		return nullptr;
	return client.players[index];
}

std::string Playback::Name(int index) const
{
	Player* p = GetPlayer(index);
	if (nullptr != p && !p->name.empty())
		return p->name;
	return "Player " + std::to_string(index + 1);
}

void Playback::AddLog(const std::string& line)
{
	log.push_back(line);
	while (log.size() > LOG_LINES)
		log.pop_front();
	client.panelDirty = true;
}

void Playback::Update(double time)
{
	now = time;

	if (!notice.empty() && now >= noticeUntil)
	{
		notice.clear();
		client.panelDirty = true;
	}
	floats.erase(std::remove_if(floats.begin(), floats.end(),
		[this](const MoneyFloat& f) { return now - f.start >= FLOAT_TIME; }), floats.end());
	if (card.visible && !card.mine && now >= card.until)
		card.visible = false;

	NetworkMessage nm;
	while (!waitingForCardOk && now >= busyUntil && client.PopMessage(nm))
	{
		double start = (now - busyUntil < CHAIN_SLACK) ? busyUntil : now;
		busyUntil = start + Apply(nm, start);
	}
	TickAuction();
}

bool Playback::CanAct() const
{
	return client.myIndex >= 0 && decisionPlayer == client.myIndex && !actionPending && !gameOver && !waitingForCardOk;
}

bool Playback::CanAct(DecisionKind kind) const
{
	return CanAct() && decisionKind == kind;
}

bool Playback::JailCardChoice() const
{
	const Player* me = Me();
	if (nullptr == me || !me->inJail || !CanAct(dkROLL))
		return false;
	for (const Card* c : me->inventory.cards)
	{
		if (cnOutOfJail == c->nature)
			return true;
	}
	return false;
}

void Playback::RequestAction(TurnActionKind action, uint8_t slot)
{
	if (!CanAct())
		return;
	swapPicking = false;
	client.SendTurnAction(action, slot);
	actionPending = true;
	client.panelDirty = true;
}

void Playback::CloseCard()
{
	if (!waitingForCardOk)
		return;
	card.visible = false;
	waitingForCardOk = false;
}

// The players only change on this (the window) thread, so these can read them without game.lock.
bool Playback::NeedsColor() const
{
	const Player* me = GetPlayer(client.myIndex);
	return nullptr != me && !me->automatic && NO_PLAYER_COLOR == me->color;
}

bool Playback::ColorTaken(uint8_t color) const
{
	for (int i = 0; i < MAX_PLAYERS; ++i)
	{
		if (nullptr != client.players[i] && client.players[i]->color == color)
			return true;
	}
	return false;
}

void Playback::RequestColor(uint8_t color)
{
	if (!NeedsColor() || colorPending || ColorTaken(color))
		return;
	client.SendChooseColor(color);
	colorPending = true;
}

bool Playback::NeedsName() const
{
	const Player* me = GetPlayer(client.myIndex);
	return nullptr != me && !me->automatic && NO_PLAYER_COLOR != me->color && !me->named;
}

void Playback::RequestName(const std::string& name)
{
	if (!NeedsName() || namePending || CleanPlayerName(name).empty())
		return;
	client.SendChooseName(name);
	namePending = true;
}

void Playback::SetSwapPicking(bool on)
{
	if (on && !CanAct(dkRENT))
		on = false;
	if (swapPicking != on)
	{
		swapPicking = on;
		client.panelDirty = true;
	}
}

void Playback::SetBuildMode(bool on)
{
	const bool myDebt = client.myIndex >= 0 && decisionPlayer == client.myIndex && dkDEBT == decisionKind;
	if (on && !myDebt && (client.myIndex < 0 || currentTurn != client.myIndex || gameOver || AuctionShowing()))
		on = false;
	if (buildMode != on)
	{
		buildMode = on;
		client.panelDirty = true;	// the status line under the buttons says so
	}
}

bool Playback::TradeInvolvesMe() const
{
	return trade.open && client.myIndex >= 0 && 0 != (trade.involved & (1u << client.myIndex));
}

bool Playback::TradeWaitingOnMe() const
{
	return TradeInvolvesMe() && 0 == (trade.accepted & (1u << client.myIndex)) && !tradeAnswerPending && !gameOver;
}

void Playback::RespondToTrade(bool accept)
{
	if (!TradeInvolvesMe() || tradeAnswerPending)
		return;
	client.SendTradeResponse(trade.id, accept ? trACCEPT : trREJECT);
	tradeAnswerPending = true;
	client.panelDirty = true;	// the status line stops asking
}

void Playback::ProposeTradeItems(const std::vector<TradeItem>& items)
{
	if (items.empty() || tradeProposalPending || client.myIndex < 0)
		return;
	client.SendProposeTrade(items);
	tradeProposalPending = true;
}

bool Playback::TakeTradeProposalAccepted()
{
	bool taken = tradeProposalAccepted;
	tradeProposalAccepted = false;
	return taken;
}

std::string Playback::DescribeTradeItem(const TradeItem& item) const
{
	return Name(item.from) + " gives " + TradeThing(item) + " to " + Name(item.to) + ".";
}

std::string Playback::TradeThing(const TradeItem& item) const
{
	std::string what;
	switch (item.kind)
	{
	case tiPROPERTY:
	{
		const Property* prop = item.what < 40 ? client.game.board.slots[item.what].property : nullptr;
		what = (nullptr != prop) ? prop->name : "a property";
		if (nullptr != prop && prop->houseLevel > 0)
			what += prop->houseLevel >= HOTEL_LEVEL ? " (with its hotel)"
				: " (with " + std::to_string(prop->houseLevel) + (1 == prop->houseLevel ? " house)" : " houses)");
		break;
	}
	case tiMONEY:
		what = "$" + std::to_string(item.amount);
		break;
	case tiCARD:
		what = HeldCardName(item.what);
		break;
	default:
		what = "something";
		break;
	}
	return what;
}

const Player* Playback::Me() const
{
	return GetPlayer(client.myIndex);
}

void Playback::LocalNotice(const std::string& text)
{
	notice = text;
	noticeUntil = now + NOTICE_TIME;
	client.panelDirty = true;
}

bool Playback::CanBid() const
{
	const Player* me = GetPlayer(client.myIndex);
	return AuctionShowing() && nullptr != me && me->active && !me->bankrupt
		&& auction.highBidder != client.myIndex && !bidPending;
}

bool Playback::RequestBid(int32_t amount)
{
	if (!CanBid())
		return false;
	const Player* me = GetPlayer(client.myIndex);
	if (amount <= auction.highBid || amount > me->inventory.money)
		return false;
	client.SendBid(amount);
	bidPending = true;
	return true;
}

double Playback::AuctionSecondsLeft() const
{
	return std::max(0.0, auction.endsAt - now);
}

float Playback::AuctionFractionLeft() const
{
	if (auction.length <= 0.0)
		return 0.0f;
	return static_cast<float>(std::min(1.0, AuctionSecondsLeft() / auction.length));
}

void Playback::RequestBuild(uint8_t slot, BuildAction action)
{
	if (!CanBuild())
		return;
	client.SendBuild(slot, action);
	buildPending = true;
}

double Playback::Apply(const NetworkMessage& nm, double start)
{
	EnterLockWrapper(client.game.lock);
	double duration = 0.0;
	if (client.ApplySetupMessage(nm))
	{
		if (ctJOINGAME == nm.comregs.front().header.linkType)
			seatBusy.clear();	// we're seated

		// Tokens jump to wherever the setup put them.
		for (Move& m : moves)
			m.active = false;
	}
	else
	{
		duration = ApplyEvent(nm, start);
	}
	LeaveLockWrapper(client.game.lock);
	return duration;
}

// Called with game.lock held.
double Playback::ApplyEvent(const NetworkMessage& nm, double start)
{
	const LinkEntry& link = nm.comregs.front();
	uint8_t type = link.header.linkType;

	// Anything that happens means the server is no longer waiting on the decision we were showing.
	if (ctDECISION != type && ctNOTICE != type && ctCOLORCHANGED != type && ctNAMECHANGED != type
		&& ctCONNECTIONCHANGED != type && ctSEATBUSY != type && ctTRADE != type && ctTRADEQUEUED != type
		&& ctTRADEENDED != type && ctCARDMOVED != type && ctSETTINGS != type && ctFREEPARKING != type)
	{
		decisionPlayer = -1;
		swapPicking = false;
	}

	switch (type)
	{
	case ctTURNSTARTED:
	{
		const TurnStarted* ev = link.As<TurnStarted>();
		if (nullptr == ev || nullptr == GetPlayer(ev->player))
			break;
		currentTurn = static_cast<int8_t>(ev->player);
		if (currentTurn != client.myIndex)
			SetBuildMode(false);
		else
			sounds.Play(SoundId::MY_TURN, 1.0f, start);
		AddLog(Name(ev->player) + "'s turn.");
		return TURN_STARTED_TIME;
	}
	case ctDICEROLLED:
	{
		const DiceRolled* ev = link.As<DiceRolled>();
		if (nullptr == ev)
			break;
		die1 = ev->die1;
		die2 = ev->die2;
		diceOwner = static_cast<int8_t>(ev->player);
		diceStart = start;
		sounds.Play(SoundId::DICE, 1.0f, start);
		AddLog(Name(ev->player) + " rolled " + std::to_string(ev->die1) + " and " + std::to_string(ev->die2)
			+ (ev->doubles ? ". Doubles!" : "."));
		return DICE_TIME;
	}
	case ctSETTINGS:
	{
		const SettingsInfo* ev = link.As<SettingsInfo>();
		if (nullptr == ev)
			break;
		// Each setting is its id, then its name. The client runs no settings, except that it knows No Monopoly's
		// building rule, so build mode agrees with the server.
		settingNames.clear();
		client.game.board.needWholeSet = true;
		client.game.board.mortgages = true;
		std::vector<std::string> strings;
		for (auto it = std::next(nm.comregs.begin()); it != nm.comregs.end() && strings.size() < 2u * ev->count; ++it)
		{
			if (ctSTRING == it->header.linkType)
				strings.push_back(it->AsString());
		}
		for (size_t i = 0; i + 1 < strings.size(); i += 2)
		{
			settingNames.push_back(strings[i + 1]);
			if ("no-monopoly" == strings[i])
				client.game.board.needWholeSet = false;
			if ("no-mortgage" == strings[i])
				client.game.board.mortgages = false;
		}
		std::string list;
		for (const std::string& name : settingNames)
			list += (list.empty() ? "" : ", ") + name;
		if (!settingNames.empty())
			AddLog("Settings: " + list + ".");
		return 0.0;
	}
	case ctPLAYERMOVED:
	{
		const PlayerMoved* ev = link.As<PlayerMoved>();
		Player* p = (nullptr == ev) ? nullptr : GetPlayer(ev->player);
		if (nullptr == p || ev->to >= 40 || ev->from >= 40)
			break;
		double duration = (mvJUMP == ev->kind) ? JUMP_TIME : STEP_TIME;
		p->slot = ev->to;
		moves[ev->player] = { true, ev->from, ev->to, start, duration };
		sounds.Play(SoundId::STEP, SoundLevel(ev->player), start + duration);	// as it lands
		return duration;
	}
	case ctMONEYCHANGED:
	{
		const MoneyChanged* ev = link.As<MoneyChanged>();
		Player* p = (nullptr == ev) ? nullptr : GetPlayer(ev->player);
		if (nullptr == p)
			break;
		p->inventory.money = ev->balance;
		// Money events don't hold the queue, so several for one player can land together
		// (collecting from every player, say). Stagger their floats so they don't sit on top of each other.
		double floatStart = start;
		for (const MoneyFloat& f : floats)
		{
			if (f.player == ev->player)
				floatStart = std::max(floatStart, f.start + FLOAT_STAGGER);
		}
		floats.push_back({ ev->player, p->slot, ev->delta, floatStart });
		PlayMoney(*ev, floatStart);
		client.panelDirty = true;

		// A payment between players is two events; describe it once, from the payer's side.
		std::string who = Name(ev->player);
		std::string amount = "$" + std::to_string(ev->delta < 0 ? -static_cast<int64_t>(ev->delta) : ev->delta);
		if (mrTRADE == ev->reason)
		{
			// the trade's lines said it
		}
		else if (ev->other >= 0)
		{
			if (ev->delta < 0 && mrJAIL_FINE == ev->reason)
				AddLog(who + " paid the " + amount + " jail fine to " + Name(ev->other) + ", who owns the Jail.");
			else if (ev->delta < 0)
				AddLog(who + " paid " + amount + (mrRENT == ev->reason ? " rent" : "") + " to " + Name(ev->other) + ".");
		}
		else
		{
			switch (ev->reason)
			{
			case mrPASS_GO:		AddLog(who + " collected " + amount + " for passing Go."); break;
			case mrTAX:			AddLog(who + " paid " + amount + " in tax."); break;
			case mrJAIL_FINE:	AddLog(who + " paid the " + amount + " fine to get out of jail."); break;
			case mrPURCHASE:	break;	// the ownership change says it
			case mrBUILD:
			case mrSELL_BUILDING:
			case mrMORTGAGE:
			case mrUNMORTGAGE: break;	// the houses or mortgage change says it
			case mrAUCTION:		break;	// the auction's end says it
			case mrPER_DIEM:	AddLog(who + " collected " + amount + " per diem."); break;
			case mrFREE_PARKING:	AddLog(who + " collected " + amount + " from Free Parking."); break;
			case mrSETTING:		break;	// its announcement says it
			default:			AddLog(who + (ev->delta < 0 ? " paid " : " received ") + amount + "."); break;
			}
		}
		return MONEY_TIME;
	}
	case ctOWNERCHANGED:
	{
		const OwnerChanged* ev = link.As<OwnerChanged>();
		if (nullptr == ev || ev->slot >= 40 || nullptr == client.game.board.slots[ev->slot].property)
			break;
		Property* prop = client.game.board.slots[ev->slot].property;
		prop->owner = GetPlayer(ev->owner);
		prop->mortgaged = (0 != ev->mortgaged);
		client.MarkSlotDirty(ev->slot);
		client.panelDirty = true;
		auto settled = std::find_if(tradeSettling.begin(), tradeSettling.end(),
			[&](const TradeItem& t) { return t.what == ev->slot && t.to == ev->owner; });
		if (auctionWonSlot == ev->slot)
			auctionWonSlot = -1;
		else if (settled != tradeSettling.end())
			tradeSettling.erase(settled);	// the trade's lines said it
		else if (nullptr != prop->owner && 0 == ev->quiet)	// a quiet one was announced
			AddLog(Name(ev->owner) + " bought " + prop->name + ".");
		return OWNER_TIME;
	}
	case ctCARDDRAWN:
	{
		const CardDrawn* ev = link.As<CardDrawn>();
		Player* p = (nullptr == ev) ? nullptr : GetPlayer(ev->player);
		if (nullptr == p)
			break;
		std::string text;
		auto next = std::next(nm.comregs.begin());
		if (next != nm.comregs.end() && ctSTRING == next->header.linkType)
			text = next->AsString();

		if (IsKeptCard(static_cast<CardNature>(ev->nature)))
		{
			Card* kept = new Card();
			kept->deck = static_cast<SlotType>(ev->deck);
			kept->nature = static_cast<CardNature>(ev->nature);
			kept->message = text;
			p->inventory.cards.push_back(kept);
			client.panelDirty = true;
		}

		card.visible = true;
		sounds.Play(SoundId::CARD, 1.0f, start);
		card.mine = (ev->player == client.myIndex && !p->automatic);
		card.player = ev->player;
		card.deck = static_cast<SlotType>(ev->deck);
		card.text = text;
		AddLog(Name(ev->player) + " drew " + DeckName(card.deck) + ": " + text);
		if (card.mine)
		{
			waitingForCardOk = true;	// holds everything until we press O
			return 0.0;
		}
		card.until = start + CARD_TIME;
		return CARD_TIME;
	}
	case ctJAILCHANGED:
	{
		const JailChanged* ev = link.As<JailChanged>();
		Player* p = (nullptr == ev) ? nullptr : GetPlayer(ev->player);
		if (nullptr == p)
			break;
		p->inJail = (0 != ev->inJail);
		if (p->inJail)
			sounds.Play(SoundId::JAIL, 1.0f, start);
		AddLog(Name(ev->player) + (p->inJail ? " went to jail." : " got out of jail."));
		return JAIL_TIME;
	}
	case ctBANKRUPT:
	{
		const BankruptInfo* ev = link.As<BankruptInfo>();
		Player* p = (nullptr == ev) ? nullptr : GetPlayer(ev->player);
		if (nullptr == p)
			break;
		p->bankrupt = true;
		bankruptAt = start;
		sounds.Play(SoundId::BANKRUPT, 1.0f, start);
		AddLog(Name(ev->player) + " went bankrupt.");
		return BANKRUPT_TIME;
	}
	case ctDECISION:
	{
		const DecisionRequired* ev = link.As<DecisionRequired>();
		if (nullptr == ev || nullptr == GetPlayer(ev->player))
			break;
		decisionPlayer = static_cast<int8_t>(ev->player);
		decisionKind = static_cast<DecisionKind>(ev->kind);
		decisionSlot = ev->slot % 40;
		decisionAuction = (0 != ev->auction);
		decisionAmount = ev->amount;
		if (dkRENT != decisionKind || decisionPlayer != client.myIndex)
			swapPicking = false;
		if (dkDEBT == decisionKind && decisionPlayer == client.myIndex)
			buildMode = true;		// the way to raise the money
		else if (buildMode && decisionPlayer != client.myIndex && currentTurn != client.myIndex)
			buildMode = false;		// our debt is settled and it's someone else's turn
		actionPending = false;
		client.panelDirty = true;
		return 0.0;
	}
	case ctGAMESTATS:
	{
		const GameStats* ev = link.As<GameStats>();
		if (nullptr == ev || ev->samples < 2 || ev->players > MAX_PLAYERS)
			break;
		StatsView view;
		std::copy(std::begin(ev->landings), std::end(ev->landings), std::begin(view.landings));
		view.turns = ev->turns;
		view.samples = ev->samples;
		for (auto it = std::next(nm.comregs.begin()); it != nm.comregs.end() && view.cash.size() < ev->players; ++it)
		{
			if (ctUINT32ARRAY != it->header.linkType || it->bytes.size() != view.samples * sizeof(int32_t))
				continue;
			std::vector<int32_t> cash(view.samples);
			memcpy(cash.data(), it->bytes.data(), it->bytes.size());
			view.cash.push_back(cash);
		}
		view.ready = view.cash.size() == ev->players;
		stats = view;
		return 0.0;
	}
	case ctGAMEOVER:
	{
		const GameOver* ev = link.As<GameOver>();
		if (nullptr == ev)
			break;
		if (gameOver)
			break;		// we reconnected afterwards, and were told again
		gameOver = true;
		winner = ev->winner;
		// Not if we've only just joined and are being told how it ended.
		if (winner >= 0 && currentTurn >= 0)
			sounds.Play(SoundId::WIN, 1.0f, std::max(start, bankruptAt + BANKRUPT_SOUND));
		SetBuildMode(false);
		// Our session is kept until the window closes, so a crash now can still come back to the stats.
		client.panelDirty = true;
		AddLog(winner >= 0 ? Name(winner) + " wins the game!" : "The game is over.");
		return 0.0;
	}
	case ctNOTICE:
		notice = link.AsString();
		noticeUntil = start + NOTICE_TIME;
		actionPending = false;
		colorPending = false;		// a refused pick: choose again
		namePending = false;		// a refused name: type another
		buildPending = false;		// a refused build: the notice says why
		bidPending = false;			// a refused bid: bid again
		tradeAnswerPending = false;
		tradeProposalPending = false;	// a refused proposal: the notice says why, and the draft is still there
		client.panelDirty = true;
		return 0.0;
	case ctCOLORCHANGED:
	{
		const ColorChanged* ev = link.As<ColorChanged>();
		Player* p = (nullptr == ev) ? nullptr : GetPlayer(ev->player);
		if (nullptr == p)
			break;
		p->color = ev->color;
		if (ev->player == client.myIndex)
		{
			colorPending = false;
			notice.clear();			// an earlier "someone took that" no longer applies
		}
		client.dirtySlots |= Client::ALL_SLOTS;	// owner marks show the color
		client.panelDirty = true;
		return 0.0;
	}
	case ctJOINREFUSED:
		joinRefusal = link.AsString();
		if (joinRefusal.empty())
			joinRefusal = "The server won't let us join.";
		return 0.0;
	case ctAUCTION:
	{
		const AuctionState* ev = link.As<AuctionState>();
		if (nullptr == ev || ev->slot >= 40 || nullptr == client.game.board.slots[ev->slot].property)
			break;
		const std::string& name = client.game.board.slots[ev->slot].property->name;
		bool opening = !auction.open || auction.slot != ev->slot;
		if (opening)
		{
			SetBuildMode(false);
			auction = AuctionView();
			auction.open = true;
			auction.slot = ev->slot;
		}
		if (ev->highBidder >= 0 && (ev->highBidder != auction.highBidder || ev->highBid != auction.highBid))
		{
			AddLog(Name(ev->highBidder) + " bid $" + std::to_string(ev->highBid) + " for " + name + ".");
			if (!opening)		// otherwise we've joined partway through
				sounds.Play(SoundId::BID, 1.0f, start);
		}
		else if (opening && ev->highBidder < 0)
			AddLog(name + " is up for auction.");
		auction.highBidder = ev->highBidder;
		auction.highBid = ev->highBid;
		// Time left as of when it arrived: it may have waited in the queue behind the move that led here,
		// and the server's clock has kept running.
		const uint64_t nowMs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
		double waited = (0 != nm.receivedMs && nowMs > nm.receivedMs) ? (nowMs - nm.receivedMs) / 1000.0 : 0.0;
		double left = std::max(0.0, ev->msLeft / 1000.0 - waited);
		auction.endsAt = now + left;
		auction.length = std::max(auction.length, left);
		bidPending = false;
		client.panelDirty = true;
		return 0.0;
	}
	case ctAUCTIONENDED:
	{
		const AuctionEnded* ev = link.As<AuctionEnded>();
		if (nullptr == ev || ev->slot >= 40 || nullptr == client.game.board.slots[ev->slot].property)
			break;
		const std::string& name = client.game.board.slots[ev->slot].property->name;
		auction = AuctionView();
		bidPending = false;
		sounds.Play(SoundId::GAVEL, 1.0f, start);
		if (ev->winner >= 0)
		{
			auctionWonSlot = ev->slot;
			AddLog(Name(ev->winner) + " won " + name + " for $" + std::to_string(ev->price) + ".");
		}
		else
		{
			AddLog("Nobody bid for " + name + ". It stays unowned.");
		}
		client.panelDirty = true;
		return 0.0;
	}
	case ctTRADE:
	{
		const TradeState* ev = link.As<TradeState>();
		if (nullptr == ev || ev->proposer >= MAX_PLAYERS)
			break;
		std::vector<TradeItem> items;
		for (auto it = std::next(nm.comregs.begin()); it != nm.comregs.end(); ++it)
		{
			const TradeItem* item = (ctTRADEITEM == it->header.linkType) ? it->As<TradeItem>() : nullptr;
			if (nullptr != item && item->from < MAX_PLAYERS && item->to < MAX_PLAYERS)
				items.push_back(*item);
		}
		bool fresh = !trade.open || trade.id != ev->id;
		uint8_t newlyAccepted = static_cast<uint8_t>(ev->accepted & ~(fresh ? (1u << ev->proposer) : trade.accepted));
		trade.open = true;
		trade.id = ev->id;
		trade.proposer = ev->proposer;
		trade.involved = ev->involved;
		trade.accepted = ev->accepted;
		trade.queued = ev->queued;
		trade.items = items;
		trade.endsAt = start + ev->msLeft / 1000.0;
		tradeAnswerPending = false;
		if (fresh)
		{
			if (ev->proposer == client.myIndex && tradeProposalPending)
			{
				tradeProposalPending = false;
				tradeProposalAccepted = true;
			}
			std::string with;
			int others = 0;
			for (int i = 0; i < MAX_PLAYERS; ++i)
			{
				if (i == ev->proposer || 0 == (ev->involved & (1u << i)))
					continue;
				with += (others > 0 ? ", " : "") + (i == client.myIndex ? std::string("you") : Name(i));
				++others;
			}
			AddLog(Name(ev->proposer) + " proposed a trade with " + with + "."
				+ (TradeWaitingOnMe() ? " Press T to see it." : ""));
			if (TradeWaitingOnMe())
				sounds.Play(SoundId::TRADE, 1.0f, start);
		}
		for (int i = 0; i < MAX_PLAYERS; ++i)
		{
			if (newlyAccepted & (1u << i))
				AddLog(Name(i) + " accepted the trade.");
		}
		client.panelDirty = true;
		return 0.0;
	}
	case ctTRADEQUEUED:
	{
		const TradeQueued* ev = link.As<TradeQueued>();
		if (nullptr == ev)
			break;
		tradeProposalPending = false;
		tradeProposalAccepted = true;
		AddLog("Your trade is waiting its turn (" + std::to_string(ev->ahead) + " ahead of it).");
		return 0.0;
	}
	case ctTRADEENDED:
	{
		const TradeEnded* ev = link.As<TradeEnded>();
		if (nullptr == ev)
			break;
		std::string reason;
		auto next = std::next(nm.comregs.begin());
		if (next != nm.comregs.end() && ctSTRING == next->header.linkType)
			reason = next->AsString();
		std::string who = Name(ev->player);
		switch (ev->outcome)
		{
		case toCOMPLETED:
			AddLog("The trade went through:");
			for (const TradeItem& item : trade.items)
				AddLog("  " + DescribeTradeItem(item));
			tradeSettling.clear();
			for (const TradeItem& item : trade.items)
			{
				if (tiPROPERTY == item.kind)
					tradeSettling.push_back(item);
			}
			break;
		case toREJECTED:	AddLog(who + " rejected the trade."); break;
		case toWITHDRAWN:	AddLog(who + " withdrew the trade."); break;
		case toEXPIRED:		AddLog("The trade ran out of time."); break;
		case toIMPOSSIBLE:	AddLog("The trade is off: " + reason); break;
		default:			AddLog("The trade was called off."); break;
		}
		trade = TradeView();
		tradeAnswerPending = false;
		client.panelDirty = true;
		return 0.0;
	}
	case ctCARDMOVED:
	{
		const CardMoved* ev = link.As<CardMoved>();
		Player* from = (nullptr == ev) ? nullptr : GetPlayer(ev->from);
		Player* to = (nullptr == ev) ? nullptr : GetPlayer(ev->to);
		if (nullptr == from || (nullptr == to && CARD_TO_PILE != ev->to))
			break;
		for (auto it = from->inventory.cards.begin(); it != from->inventory.cards.end(); ++it)
		{
			if (HeldCardKey(**it) == ev->card)
			{
				if (nullptr != to)
					to->inventory.cards.push_back(*it);
				else
					delete *it;		// back under its pile (an announcement says why): the client only kept a copy
				from->inventory.cards.erase(it);
				break;
			}
		}
		client.panelDirty = true;
		return 0.0;
	}
	case ctSEATBUSY:
		seatBusy = link.AsString();
		if (seatBusy.empty())
			seatBusy = "Your seat is in use. Waiting for it to be free...";
		return 0.0;
	case ctMORTGAGECHANGED:
	{
		const MortgageChanged* ev = link.As<MortgageChanged>();
		if (nullptr == ev || ev->slot >= 40 || nullptr == client.game.board.slots[ev->slot].property)
			break;
		Property* prop = client.game.board.slots[ev->slot].property;
		prop->mortgaged = (0 != ev->mortgaged);
		if (ev->player == client.myIndex)
			buildPending = false;
		client.MarkSlotDirty(ev->slot);
		client.panelDirty = true;
		if (ev->player >= MAX_PLAYERS)
			return 0.0;
		if (prop->mortgaged)
			AddLog(Name(ev->player) + " mortgaged " + prop->name + " for $" + std::to_string(prop->mortgage) + ".");
		else
			AddLog(Name(ev->player) + " paid off the mortgage on " + prop->name + " ($" + std::to_string(UnmortgageCost(prop->mortgage)) + ").");
		return 0.0;
	}
	case ctLANDSHUFFLED:
	{
		// Square i now holds what was on square from[i]. Owners, houses and mortgages are the properties' own, so
		// they come along; tokens stay where they are. The open deal names properties by square: move it along.
		const LandShuffled* ev = link.As<LandShuffled>();
		if (nullptr == ev)
			break;
		Board& board = client.game.board;
		Property* was[40];
		for (uint8_t i = 0; i < 40; ++i)
			was[i] = board.slots[i].property;
		uint8_t to[40];
		for (uint8_t i = 0; i < 40; ++i)
			to[i] = i;
		for (uint8_t i = 0; i < 40; ++i)
		{
			if (ev->from[i] < 40 && nullptr != was[ev->from[i]])
			{
				board.slots[i].property = was[ev->from[i]];
				board.slots[i].property->slotIndex = i;
				to[ev->from[i]] = i;
			}
			client.MarkSlotDirty(i);
		}
		for (TradeItem& item : trade.items)
		{
			if (tiPROPERTY == item.kind && item.what < 40)
				item.what = to[item.what];
		}
		std::copy(std::begin(to), std::end(to), std::begin(lastShuffle));
		++shuffles;
		client.panelDirty = true;
		AddLog("The properties have traded places on the board!");
		return SHUFFLE_TIME;
	}
	case ctFREEPARKING:
	{
		const FreeParkingPot* ev = link.As<FreeParkingPot>();
		if (nullptr == ev)
			break;
		client.game.board.FreeParkingMoney = ev->amount;
		client.game.board.showPot = true;
		for (uint8_t i = 0; i < 40; ++i)
		{
			if (sFREE_PARKING == client.game.board.slots[i].type)
				client.MarkSlotDirty(i);
		}
		return 0.0;
	}
	case ctANNOUNCE:
		AddLog(link.AsString());
		return ANNOUNCE_TIME;
	case ctPROPERTYDECLINED:
	{
		const PropertyDeclined* ev = link.As<PropertyDeclined>();
		if (nullptr == ev || ev->slot >= 40 || nullptr == client.game.board.slots[ev->slot].property)
			break;
		const std::string& name = client.game.board.slots[ev->slot].property->name;
		AddLog(Name(ev->player) + (ev->auction ? " put " + name + " up for auction." : " passed on " + name + "."));
		return 0.0;
	}
	case ctCONNECTIONCHANGED:
	{
		const ConnectionChanged* ev = link.As<ConnectionChanged>();
		Player* p = (nullptr == ev) ? nullptr : GetPlayer(ev->player);
		if (nullptr == p)
			break;
		p->connected = (0 != ev->connected);
		AddLog(Name(ev->player) + (p->connected ? " is back." : " lost their connection."));
		client.panelDirty = true;
		return 0.0;
	}
	case ctHOUSESCHANGED:
	{
		const HousesChanged* ev = link.As<HousesChanged>();
		if (nullptr == ev || ev->slot >= 40 || ev->level > HOTEL_LEVEL || nullptr == client.game.board.slots[ev->slot].property)
			break;
		Property* prop = client.game.board.slots[ev->slot].property;
		uint8_t was = prop->houseLevel;
		prop->houseLevel = ev->level;
		if (ev->player == client.myIndex)
			buildPending = false;
		client.MarkSlotDirty(ev->slot);
		client.panelDirty = true;

		if (ev->player >= MAX_PLAYERS)
			return 0.0;		// the bank took them back; its announcement said so
		std::string who = Name(ev->player);
		if (ev->level > was)
			sounds.Play(HOTEL_LEVEL == ev->level ? SoundId::HOTEL : SoundId::HOUSE, SoundLevel(ev->player), start);
		if (ev->level > was)
			AddLog(who + (HOTEL_LEVEL == ev->level ? " built a hotel on " : " built a house on ") + prop->name + ".");
		else
			AddLog(who + (HOTEL_LEVEL == was ? " sold the hotel on " : " sold a house on ") + prop->name + ".");
		return 0.0;		// a run of builds plays straight through
	}
	case ctNAMECHANGED:
	{
		const NameChanged* ev = link.As<NameChanged>();
		Player* p = (nullptr == ev) ? nullptr : GetPlayer(ev->player);
		auto next = std::next(nm.comregs.begin());
		if (nullptr == p || next == nm.comregs.end() || ctSTRING != next->header.linkType)
			break;
		std::string name = CleanPlayerName(next->AsString());
		if (name.empty())
			break;
		std::string was = Name(ev->player);
		p->name = name;
		p->named = true;
		if (ev->player == client.myIndex)
		{
			namePending = false;
			notice.clear();
		}
		AddLog(was + " is now " + name + ".");
		client.panelDirty = true;
		return 0.0;
	}
	default:
		FileLog(lWARN, "Unhandled message starting with %s.", ComregTypeName(type));
		return 0.0;
	}

	FileLog(lERROR, "Malformed %s event.", ComregTypeName(type));
	return 0.0;
}
