#pragma once

// Core-free rules of the guild-order access control: who counts as a bot for the
// rank rule, which rank the bots hold, which ranks may place or move orders, and
// how the rank's bank tabs are split for the access report. The TB policy lives in
// runtime/GuildOrderAccessPolicy.h; this is its ForeverCore shape, where bank tab
// access is a per-rank right mask (`guild_bank_right.gbright`) instead of the
// Turtle table's per-tab minimum rank.
//
// Header-only and free of core types on purpose: forever/tools/test_guild_order_access_policy.cpp
// exercises the matrix standalone, the host code feeds plain values it already read.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace tbhost
{
namespace guild_order_access
{

// ForeverCore's GuildBankRights bits (Guild.h:186-193).
inline constexpr uint8_t kBankRightViewTab = 0x01;
inline constexpr uint8_t kBankRightPutItem = 0x02;
inline constexpr uint8_t kBankRightDepositItem = kBankRightViewTab | kBankRightPutItem;

// The first guild bank tab's price (BankTab.db2, Guild type, OrderIndex 0).
// Guild creation makes no tab, and only the guild master may buy one.
inline constexpr uint32_t kFirstGuildBankTabCopper = 1000000;

// The two ways guild orders use the bank: delivery puts stock in, the craft
// leg takes a reagent out.
enum class GuildBankOp : uint8_t
{
    Deposit = 0,
    Withdraw = 1,
};

// One bought tab and the bot rank's rights on it, as guild_bank_right holds
// them. `rights` is the unsigned view of the signed tinyint (-1 = FULL).
struct BankTabState
{
    uint8_t tabId = 0;
    uint8_t rights = 0;
    int32_t slots = 0;
};

// A deposit move needs VIEW|PUT (Guild.cpp:933-940). A withdrawal move is not
// an extra right bit: the core asks for VIEW and a positive daily slot budget
// (Guild.cpp:3421-3435), so a positive stored budget is the stand-in for one.
inline bool TabServesGuildBankOp(BankTabState const& tab, GuildBankOp op)
{
    if (op == GuildBankOp::Deposit)
        return (tab.rights & kBankRightDepositItem) == kBankRightDepositItem;
    return (tab.rights & kBankRightViewTab) != 0 && tab.slots > 0;
}

// The guild master bypasses the rank rights (Guild.cpp:3458-3468) and has
// unlimited withdrawals, so a bought tab is enough for it.
inline bool AnyTabServesGuildBankOp(std::vector<BankTabState> const& tabs, GuildBankOp op, bool guildMaster)
{
    if (tabs.empty())
        return false;
    if (guildMaster)
        return true;
    for (BankTabState const& tab : tabs)
        if (TabServesGuildBankOp(tab, op))
            return true;
    return false;
}

// What a bot-led guild's bank still needs before orders can use it. The master
// pays the tab from the guild bank's own money, so it deposits the shortfall
// first (the module mints the master's purse like the other bot cheats).
struct BotGuildBankSetup
{
    bool buyFirstTab = false;
    uint32_t depositCopper = 0;
};

inline BotGuildBankSetup PlanBotGuildBankSetup(bool botLedGuild, bool hasTab,
    uint64_t bankCopper, uint64_t tabCopper = kFirstGuildBankTabCopper)
{
    BotGuildBankSetup plan;
    if (!botLedGuild || hasTab)
        return plan;
    plan.buyFirstTab = true;
    plan.depositCopper = bankCopper < tabCopper ? uint32_t(tabCopper - bankCopper) : 0;
    return plan;
}

// Whether the guild already has its bank tab as far as the module can tell.
// The core adds a bought tab to the guild's in-memory list at once and writes
// the characters row on an async commit, so a read taken right after the
// purchase can miss the tab. Trusting only the read would mint and deposit the
// price a second time and ask for a tab the core no longer has free.
inline bool GuildBankTabExists(std::size_t storedTabs, bool boughtInCore)
{
    return storedTabs != 0 || boughtInCore;
}

// The tabs to plan the bot rank's grant from: the rows the read returned, or
// tab 0 with no rights yet when the core bought it and its row has not landed.
// The caller fills in the planned grant before handing the list to the core.
inline std::vector<BankTabState> BankTabsToGrant(std::vector<BankTabState> const& stored, bool purchasedRowPending)
{
    if (!stored.empty() || !purchasedRowPending)
        return stored;
    return { BankTabState{ 0, 0, 0 } };
}

// What the tab-list read answered. Only the column guard refusing the query
// (the table or its columns are missing) leaves the guild's state unknown; the
// characters pool answers a query with no rows with a null result, which is the
// normal "no tab yet" case a bot-led guild buys for.
enum class BankTabRead : uint8_t
{
    Unreadable = 0,
    NoTab,
    Tabs,
};

inline BankTabRead ClassifyBankTabRead(bool answered, std::size_t rows)
{
    if (!answered)
        return BankTabRead::Unreadable;
    return rows == 0 ? BankTabRead::NoTab : BankTabRead::Tabs;
}

// A member counts as an order bot for the rank rule when the module owns it: a
// pool character, online or offline. A player's own character running as a bot
// never counts, so the rank rule cannot move it.
inline bool IsGuildOrderBot(bool poolCharacter, bool playerOwnedAlt)
{
    return poolCharacter && !playerOwnedAlt;
}

// The rank newly joined bots get, and the fallback when the guild never picked
// one: the guild's lowest rank. Rank 0 is the master; a guild with only a master
// row keeps its bots at rank 0.
inline uint32_t DefaultBotRank(uint32_t rankCount)
{
    if (rankCount < 2)
        return 0;
    return rankCount - 1;
}

// Clamp a player-chosen bot rank to the guild's ranks. Rank 0 stays the
// master's own: choosing it would mix bots into the leader rank.
inline uint32_t ClampBotRank(uint32_t wanted, uint32_t rankCount)
{
    if (rankCount < 2)
        return DefaultBotRank(rankCount);
    if (wanted < 1)
        return 1;
    if (wanted >= rankCount)
        return rankCount - 1;
    return wanted;
}

// The guild master is never moved: in bot-led guilds the leader is a bot at
// rank 0, and moving it would leave the guild without a leader.
inline bool BotRankMayMoveMember(uint32_t currentRank)
{
    return currentRank != 0;
}

// The bot rank applies only in guilds with at least one real player member:
// all-bot pool guilds keep their ranks untouched (nobody gives orders there, and
// the bots' own guild management runs on those ranks). A disabled feature
// (rank 0) applies nowhere.
inline bool BotRankAppliesInGuild(bool hasRealPlayerMember, uint32_t botRank)
{
    return hasRealPlayerMember && botRank != 0;
}

// One bank tab's reachability for the ORDER_ACCESS report: tab numbers are
// 1-based on the wire. A tab is reachable when its rights for the bot rank carry
// the mask the caller asks for (deposit for orders).
inline void SplitBankTabs(std::vector<uint8_t> const& tabRights, uint8_t requiredMask,
    std::vector<uint32_t>& tabsOk, std::vector<uint32_t>& tabsDenied)
{
    tabsOk.clear();
    tabsDenied.clear();
    uint32_t tab = 0;
    for (uint8_t rights : tabRights)
    {
        ++tab;
        if ((rights & requiredMask) == requiredMask)
            tabsOk.push_back(tab);
        else
            tabsDenied.push_back(tab);
    }
}

// Comma-separated 1-based tab list, or "-" when empty.
inline std::string FormatTabList(std::vector<uint32_t> const& tabs)
{
    if (tabs.empty())
        return "-";
    std::string out;
    for (uint32_t tab : tabs)
    {
        if (!out.empty())
            out += ",";
        out += std::to_string(tab);
    }
    return out;
}

// The daily slot budget the startup pass writes when the row has none. The
// core's own unlimited constant only covers the guild master: a normal rank
// gets `slots != 0` from `remaining = slots - withdrawn`, so -1 reads as no
// withdrawals. The largest positive int is the effective unlimited a rank
// can hold.
inline constexpr int32_t kBotRankTabSlots = 0x7FFFFFFF;

// What the startup pass must write to guild_bank_right row (guild, tab 1, bot
// rank): nothing when the tab is not bought, the rank rule does not apply
// there, or the row already carries view and deposit rights with a positive
// daily slot budget. A short row is raised, never lowered: extra rights stay
// and a positive daily slot budget stays what the master set. An absent row
// (0 rights, 0 slots) gets the full deposit mask and kBotRankTabSlots.
struct BankTabGrant
{
    bool write = false;
    // guild_bank_right.gbright is a signed tinyint: -1 is the core's full
    // mask, so the value must go back to MySQL signed.
    int8_t rights = 0;
    int32_t slots = 0;
};

inline BankTabGrant PlanBotRankTabGrant(bool tabPurchased, bool appliesInGuild,
    uint8_t currentRights, int32_t currentSlots)
{
    if (!tabPurchased || !appliesInGuild)
        return {};
    bool const rightsShort = (currentRights & kBankRightDepositItem) != kBankRightDepositItem;
    bool const slotsShort = currentSlots <= 0;
    if (!rightsShort && !slotsShort)
        return {};
    BankTabGrant grant;
    grant.write = true;
    uint8_t const wanted = uint8_t(currentRights | kBankRightDepositItem);
    grant.rights = wanted > 127 ? int8_t(-1) : int8_t(wanted);
    grant.slots = slotsShort ? kBotRankTabSlots : currentSlots;
    return grant;
}

// One guild_bank_right write for a bought tab.
struct BankTabGrantWrite
{
    uint8_t tabId = 0;
    int8_t rights = 0;
    int32_t slots = 0;
};

// Every bought tab the bot rank cannot yet use: guild orders bank into and
// withdraw from any tried tab, so the grant covers them all. Same raise-only
// rule as PlanBotRankTabGrant.
inline std::vector<BankTabGrantWrite> PlanBotRankTabGrants(std::vector<BankTabState> const& tabs,
    bool appliesInGuild)
{
    std::vector<BankTabGrantWrite> out;
    if (!appliesInGuild)
        return out;
    for (BankTabState const& tab : tabs)
    {
        BankTabGrant const grant = PlanBotRankTabGrant(true, true, tab.rights, tab.slots);
        if (grant.write)
            out.push_back(BankTabGrantWrite{ tab.tabId, grant.rights, grant.slots });
    }
    return out;
}

// The rank id at a 0-based rank order, from the guild's ranks ordered by
// RankOrder. False when the guild has no rank there.
inline bool RankIdAtOrder(std::vector<uint32_t> const& rankIdsByOrder, uint32_t order, uint32_t& outRankId)
{
    if (order >= rankIdsByOrder.size())
        return false;
    outRankId = rankIdsByOrder[order];
    return true;
}

// Who may place, cancel or move an order: a real player (never a bot session or
// the console) in the bot's guild whose rank may edit officer notes. `sameGuild`
// compares the asker's guild with the order's.
inline bool MayGiveOrders(bool realPlayer, bool sameGuild, bool mayEditOfficerNotes)
{
    return realPlayer && sameGuild && mayEditOfficerNotes;
}

// Who may change the bots' rank: a real player of the guild whose rank may
// promote and demote members.
inline bool MayChangeBotRank(bool realPlayer, bool mayPromote, bool mayDemote)
{
    return realPlayer && mayPromote && mayDemote;
}

// Why a reassign is refused, in the order the checks run.
enum class ReassignVerdict : uint8_t
{
    Allowed = 0,
    NoOrder,
    SameBot,
    NoGuild,
    TargetElsewhere,
    TargetBusy,
    TargetNotOrderBot,
};

// Move an order row from one bot to another. The target must be online in the
// order's guild, carry no running or watched (`stocked`) order of its own, and be
// a bot the module owns.
inline ReassignVerdict CheckReassign(bool sourceHasOrder, bool targetIsSource, bool orderHasGuild,
    bool targetOnlineInOrderGuild, bool targetBusy, bool targetIsOrderBot)
{
    if (!sourceHasOrder)
        return ReassignVerdict::NoOrder;
    if (targetIsSource)
        return ReassignVerdict::SameBot;
    if (!orderHasGuild)
        return ReassignVerdict::NoGuild;
    if (!targetOnlineInOrderGuild)
        return ReassignVerdict::TargetElsewhere;
    if (targetBusy)
        return ReassignVerdict::TargetBusy;
    if (!targetIsOrderBot)
        return ReassignVerdict::TargetNotOrderBot;
    return ReassignVerdict::Allowed;
}

// A target's own row blocks only while it runs or watches the bank: finished
// rows and parked refund stubs do not.
inline bool OrderKeepsBotBusy(bool hasOrder, bool cancelled, bool finished, bool stocked)
{
    return hasOrder && !cancelled && (!finished || stocked);
}

} // namespace guild_order_access
} // namespace tbhost
