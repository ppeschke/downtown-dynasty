#include "NetworkMessage.h"
#include "common.h"
#include <cstring>

void SetUpNetworkMessage(NetworkMessage* nm, const char* gameSession, const char* playerSession)
{
    nm->hSocket = INVALID_SOCKET;
    nm->comregs.clear();
    nm->header = {};
    nm->header.version = CURRENT_COMREG_VERSION;
    memcpy(nm->header.game, gameSession, 8);
    memcpy(nm->header.session, playerSession, 8);
}

void AddComreg(NetworkMessage* nm, uint8_t linkType, const void* comreg, size_t size)
{
    if (nm->comregs.size() >= UINT8_MAX)
    {
        ConsoleLog(lERROR, "AddComreg: message already has %u links; dropping %s.", UINT8_MAX, ComregTypeName(linkType));
        return;
    }
    if (size > UINT16_MAX)
    {
        ConsoleLog(lERROR, "AddComreg: %s is too large (%zu bytes).", ComregTypeName(linkType), size);
        return;
    }

    LinkEntry le;
    le.header.length = static_cast<uint16_t>(size);
    le.header.linkType = linkType;
    if (size > 0)
    {
        const char* src = static_cast<const char*>(comreg);
        le.bytes.assign(src, src + size);
    }
    nm->comregs.push_back(std::move(le));
    nm->header.linksCount = static_cast<uint8_t>(nm->comregs.size());
}

void AddString(NetworkMessage* nm, const string& s)
{
    AddComreg(nm, ctSTRING, s.data(), s.size());
}

vector<char> FlattenMessage(const NetworkMessage& nm)
{
    NetworkHeader header = nm.header;
    size_t dataLength = 0;
    for (const LinkEntry& e : nm.comregs)
        dataLength += e.bytes.size();

    header.linksCount = static_cast<uint8_t>(nm.comregs.size());
    header.finalLength = static_cast<uint32_t>(sizeof(NetworkHeader) + sizeof(LinkHeader) * nm.comregs.size() + dataLength);

    vector<char> out;
    out.reserve(header.finalLength);
    const char* h = reinterpret_cast<const char*>(&header);
    out.insert(out.end(), h, h + sizeof(NetworkHeader));
    for (const LinkEntry& e : nm.comregs)
    {
        LinkHeader lh = e.header;
        lh.length = static_cast<uint16_t>(e.bytes.size());
        const char* l = reinterpret_cast<const char*>(&lh);
        out.insert(out.end(), l, l + sizeof(LinkHeader));
    }
    for (const LinkEntry& e : nm.comregs)
        out.insert(out.end(), e.bytes.begin(), e.bytes.end());
    return out;
}

const char* ComregTypeName(uint8_t linkType)
{
    static const char* names[] = {
        "JoinGame", "PlayerInfo", "PlayerInventoryInfo", "SlotInfo", "PropertyInfo",
        "SetName", "String", "UInt8Array", "UInt32Array", "CardInfo",
        "TurnStarted", "DiceRolled", "PlayerMoved", "MoneyChanged", "OwnerChanged", "CardDrawn",
        "JailChanged", "Bankrupt", "Decision", "GameOver", "TurnAction", "Notice", "Chat",
        "ChooseColor", "ColorChanged", "ChooseName", "NameChanged",
        "Build", "HousesChanged", "PropertyDeclined", "ConnectionChanged", "JoinRefused",
        "Ping", "Pong", "SeatBusy", "Bid", "Auction", "AuctionEnded",
        "ProposeTrade", "TradeItem", "Trade", "TradeResponse", "TradeQueued", "TradeEnded", "CardMoved",
        "Settings", "FreeParking", "MortgageChanged", "LandShuffled", "Announce", "GameStats"
    };
    if (linkType < sizeof(names) / sizeof(names[0]))
        return names[linkType];
    return "Unknown";
}

bool IsNameChar(unsigned int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
        || ' ' == c || '-' == c || '\'' == c || '_' == c;
}

string CleanPlayerName(const string& name)
{
    string clean;
    for (char c : name)
    {
        if (!IsNameChar(static_cast<unsigned char>(c)))
            continue;
        if (' ' == c && (clean.empty() || ' ' == clean.back()))
            continue;
        clean.push_back(c);
    }
    if (clean.size() > MAX_PLAYER_NAME_LENGTH)
        clean.resize(MAX_PLAYER_NAME_LENGTH);
    while (!clean.empty() && ' ' == clean.back())
        clean.pop_back();
    return clean;
}

string CleanChatText(const string& text)
{
    string clean;
    for (char c : text)
    {
        if (c >= 32 && c <= 126 && clean.size() < MAX_CHAT_LENGTH)
            clean.push_back(c);
    }
    size_t first = clean.find_first_not_of(' ');
    if (string::npos == first)
        return string();
    return clean.substr(first, clean.find_last_not_of(' ') - first + 1);
}
