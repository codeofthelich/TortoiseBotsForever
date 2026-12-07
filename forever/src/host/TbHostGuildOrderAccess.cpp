#include "host/TbHostGuildOrderAccess.h"

#include "TbBotMgr.h"
#include "host/TbCharStore.h"
#include "host/TbSqlNames.h"
#include "host/TbHostGuild.h"
#include "host/TbHostGuildOrderAccessPure.h"
#include "host/pool/TbPoolRegistry.h"
#include "runtime/HireLifecycle.h"

#include "Config.h"
#include "DatabaseEnv.h"
#include "Guild.h"
#include "GuildMgr.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "ObjectGuid.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "SharedDefines.h"
#include "WorldSession.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <ctime>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace tbhost
{
namespace guild_order_access
{

namespace
{

char const* const kRankTable = "tortoise_bots_guild_bot_rank";
char const* const kConfigKey = "TortoiseBots.World.GuildOrderBotRank";

// Same DDL as forever/sql/characters/2026_11_23_01_tb_guild_bot_rank.sql, run
// once so a server without the migration still works when its database user may
// create tables.
char const* const kCreate =
    "CREATE TABLE IF NOT EXISTS `tortoise_bots_guild_bot_rank` ("
    "`guild_id` int unsigned NOT NULL,"
    "`bot_rank` tinyint unsigned NOT NULL DEFAULT '1',"
    "`updated_at` bigint unsigned NOT NULL DEFAULT '0',"
    "PRIMARY KEY (`guild_id`)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";

struct State
{
    std::mutex mutex;
    bool loaded = false;
    bool available = false;
    bool warned = false;
    bool createTried = false;
    std::unordered_map<uint32_t, uint32_t> ranks;
    // guild -> "bots must not manage it"; written on the world thread only.
    std::unordered_map<uint32_t, bool> managementBlocked;
};

State& Store()
{
    static State s;
    return s;
}

void SetManagementBlocked(uint32_t guildId, bool blocked)
{
    if (!guildId)
        return;
    State& s = Store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.managementBlocked[guildId] = blocked;
}

struct RankRow
{
    uint32_t rid = 0;
    uint32_t order = 0;
    std::string name;
    uint32_t rights = 0;   // GuildBankRights mask from guild_rank.rights
    uint32_t moneyPerDay = 0; // guild_rank.BankMoneyPerDay, in copper
};

// ForeverCore aborts the world on a statement naming a missing table or column
// (MySQLConnection.cpp), so every characters read asks information_schema first:
// the query is this file's own single-table literal, its names are parsed out of
// it, and a table or column the guard does not find answers "nothing".
// Nullopt is the guard's refusal, the only "cannot read" answer: the pool's own
// null QueryResult is a query with zero rows (AdhocStatement.cpp), which callers
// must read as "no rows", not as a failure.
std::optional<QueryResult> QueryGuarded(std::string const& sql, char const* expectedTable)
{
    std::string table;
    std::set<std::string> columns;
    if (!TbSqlNames::SelectNames(sql, table, columns) || table != expectedTable)
    {
        TC_LOG_ERROR("tortoisebots", "TortoiseBots: guild-rank query refused: {}", sql);
        return std::nullopt;
    }
    if (!TbCharStore::HasColumns(table, columns))
        return std::nullopt;
    return TbCharStore::Query(sql);
}

bool EnsureSchema(State& s, bool create)
{
    if (create && !s.createTried)
    {
        s.createTried = true;
        TbCharStore::Execute(kCreate);
    }
    std::set<std::string> const columns = { "guild_id", "bot_rank", "updated_at" };
    s.available = TbCharStore::HasColumns(kRankTable, columns);
    if (!s.available && !s.warned)
    {
        s.warned = true;
        TC_LOG_WARN("tortoisebots", "TortoiseBots: `{}` is missing or lacks columns; the guild bot rank is not persisted. Apply forever/sql/characters/2026_11_23_01_tb_guild_bot_rank.sql.", kRankTable);
    }
    return s.available;
}

// The guild's ranks in RankOrder order. Empty when the guild has none or the
// table did not answer.
std::vector<RankRow> ReadRanks(uint32_t guildId)
{
    std::vector<RankRow> out;
    if (!guildId)
        return out;
    std::string const sql = "SELECT `rid`, `RankOrder`, `rname`, `rights`, `BankMoneyPerDay` FROM `guild_rank` WHERE `guildid` = "
        + std::to_string(guildId) + " ORDER BY `RankOrder`";
    std::optional<QueryResult> const result = QueryGuarded(sql, "guild_rank");
    if (!result || !*result)
        return out;
    do
    {
        Field* fields = (*result)->Fetch();
        RankRow row;
        row.rid = fields[0].GetUInt32();
        row.order = fields[1].GetUInt32();
        row.name = fields[2].GetString();
        row.rights = fields[3].GetUInt32();
        row.moneyPerDay = fields[4].GetUInt32();
        out.push_back(std::move(row));
    } while ((*result)->NextRow());
    std::sort(out.begin(), out.end(), [](RankRow const& a, RankRow const& b) { return a.order < b.order; });
    return out;
}

// The bot rank's per-tab rights, one entry per purchased tab in TabId order.
// A tab without a rights row is denied (0 rights, 0 slots). Nullopt when the tab
// list itself could not be read: an empty list means "no tab", and treating a
// failed read as that would buy and fund a second tab.
std::optional<std::vector<BankTabState>> ReadBankTabs(uint32_t guildId, uint32_t rankId)
{
    std::vector<BankTabState> out;
    if (!guildId)
        return out;
    std::vector<uint8_t> tabIds;
    {
        std::string const sql = "SELECT `TabId` FROM `guild_bank_tab` WHERE `guildid` = "
            + std::to_string(guildId) + " ORDER BY `TabId`";
        std::optional<QueryResult> const result = QueryGuarded(sql, "guild_bank_tab");
        if (!result)
            return std::nullopt;
        if (*result)
        {
            do
                tabIds.push_back(static_cast<uint8_t>((*result)->Fetch()[0].GetUInt32()));
            while ((*result)->NextRow());
        }
    }
    std::unordered_map<uint8_t, BankTabState> rightsByTab;
    {
        std::string const sql = "SELECT `TabId`, `gbright`, `SlotPerDay` FROM `guild_bank_right` WHERE `guildid` = "
            + std::to_string(guildId) + " AND `rid` = " + std::to_string(rankId);
        std::optional<QueryResult> const result = QueryGuarded(sql, "guild_bank_right");
        if (result && *result)
        {
            do
            {
                Field* fields = (*result)->Fetch();
                int8 const raw = fields[1].GetInt8();
                uint8_t const tabId = static_cast<uint8_t>(fields[0].GetUInt32());
                rightsByTab[tabId] = BankTabState{ tabId,
                    raw < 0 ? uint8_t(0xff) : static_cast<uint8_t>(raw), fields[2].GetInt32() };
            } while ((*result)->NextRow());
        }
    }
    out.reserve(tabIds.size());
    for (uint8_t tabId : tabIds)
    {
        auto const it = rightsByTab.find(tabId);
        out.push_back(it == rightsByTab.end() ? BankTabState{ tabId, 0, 0 } : it->second);
    }
    return out;
}

// One minute of tab rights per guild and rank, so an order tick does not read
// them again; a grant forgets the guild's entry so the next ask sees it.
struct BankTabCache
{
    std::mutex mutex;
    struct Entry
    {
        std::vector<BankTabState> tabs;
        std::time_t readAt = 0;
    };
    std::map<std::pair<uint32_t, uint32_t>, Entry> entries;
};

BankTabCache& BankTabs()
{
    static BankTabCache cache;
    return cache;
}

void ForgetBankTabs(uint32_t guildId)
{
    std::lock_guard<std::mutex> lock(BankTabs().mutex);
    for (auto it = BankTabs().entries.begin(); it != BankTabs().entries.end();)
    {
        if (it->first.first == guildId)
            it = BankTabs().entries.erase(it);
        else
            ++it;
    }
}

std::vector<BankTabState> CachedBankTabs(uint32_t guildId, uint32_t rankId)
{
    std::time_t const now = std::time(nullptr);
    std::pair<uint32_t, uint32_t> const key{ guildId, rankId };
    {
        std::lock_guard<std::mutex> lock(BankTabs().mutex);
        auto const it = BankTabs().entries.find(key);
        if (it != BankTabs().entries.end() && now - it->second.readAt < 60)
            return it->second.tabs;
    }
    std::optional<std::vector<BankTabState>> const tabs = ReadBankTabs(guildId, rankId);
    if (!tabs)
        return {};
    std::lock_guard<std::mutex> lock(BankTabs().mutex);
    BankTabs().entries[key] = BankTabCache::Entry{ *tabs, now };
    return *tabs;
}

// Guilds whose grant is stored but not yet loaded into the running core (the
// leader was offline). The shared check must not trust the stored rows for
// them: the core's in-memory rank still refuses the move.
struct RankApplyPendingState
{
    std::mutex mutex;
    std::unordered_set<uint32_t> guilds;
};

RankApplyPendingState& PendingRankApply()
{
    static RankApplyPendingState pending;
    return pending;
}

void SetRankApplyPending(uint32_t guildId, bool pending)
{
    if (!guildId)
        return;
    std::lock_guard<std::mutex> lock(PendingRankApply().mutex);
    if (pending)
        PendingRankApply().guilds.insert(guildId);
    else
        PendingRankApply().guilds.erase(guildId);
}

bool RankApplyPending(uint32_t guildId)
{
    std::lock_guard<std::mutex> lock(PendingRankApply().mutex);
    return PendingRankApply().guilds.count(guildId) != 0;
}

std::vector<uint32_t> RankIdsByOrder(std::vector<RankRow> const& ranks)
{
    std::vector<uint32_t> ids;
    ids.reserve(ranks.size());
    for (RankRow const& rank : ranks)
        ids.push_back(rank.rid);
    return ids;
}

// The rank order a member's rank id sits at, or false when the guild no longer
// has that rank.
bool OrderOfRank(std::vector<RankRow> const& ranks, uint32_t rankId, uint32_t& outOrder)
{
    for (RankRow const& rank : ranks)
    {
        if (rank.rid == rankId)
        {
            outOrder = rank.order;
            return true;
        }
    }
    return false;
}

// The rank id the bot rank names, or false when the guild has no such order.
bool RankIdOfOrder(std::vector<RankRow> const& ranks, uint32_t order, uint32_t& outRankId)
{
    return RankIdAtOrder(RankIdsByOrder(ranks), order, outRankId);
}

// True when a member other than `excludeGuidLow` is not an order bot. The core
// calls OnRemoveMember before it erases the member, so the leaver has to be
// named or a real player leaving would keep the guild mixed.
bool GuildHasRealPlayerMember(Guild const& guild, uint32_t excludeGuidLow = 0)
{
    for (auto const& [guid, member] : guild.GetMembers())
    {
        (void)member;
        if (guid.GetCounter() == excludeGuidLow)
            continue;
        if (!IsOrderBot(guid.GetCounter()))
            return true;
    }
    return false;
}

// Moves every module-owned bot of the guild to `rankId` and reports how many.
void MoveBotsToRank(Guild& guild, std::vector<RankRow> const& ranks, uint32_t rankId, uint32_t& moved)
{
    moved = 0;
    CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
    for (auto const& [guid, member] : guild.GetMembers())
    {
        if (!IsOrderBot(guid.GetCounter()))
            continue;
        uint32_t currentOrder = 0;
        if (!OrderOfRank(ranks, static_cast<uint8_t>(member.GetRankId()), currentOrder))
            continue;
        if (!BotRankMayMoveMember(currentOrder))
            continue;
        if (guild.ChangeMemberRank(trans, guid, GuildRankId(static_cast<uint8_t>(rankId))))
            ++moved;
    }
    CharacterDatabase.CommitTransaction(trans);
}

bool SessionIsRealPlayer(Player* player)
{
    WorldSession* const session = player ? player->GetSession() : nullptr;
    return session && !session->IsBot();
}

bool CanSetRank(uint32_t guildId, Player* asker)
{
    if (!asker || !SessionIsRealPlayer(asker) || !guildId || asker->GetGuildId() != guildId)
        return false;
    return MayChangeBotRank(true,
        tbhost::guild::HasAnyRankRight(guildId, asker->GetGUID(), GR_RIGHT_PROMOTE),
        tbhost::guild::HasAnyRankRight(guildId, asker->GetGUID(), GR_RIGHT_DEMOTE));
}

bool CanGiveOrders(uint32_t guildId, Player* asker)
{
    if (!asker || !guildId || asker->GetGuildId() != guildId)
        return false;
    return MayGiveOrders(SessionIsRealPlayer(asker), true,
        tbhost::guild::CanEditOfficerNotes(guildId, asker->GetGUID()));
}

void Refuse(std::string* outCode, std::string* outDetail, char const* code, char const* detail)
{
    if (outCode)
        *outCode = code;
    if (outDetail)
        *outDetail = detail;
}

} // namespace

bool HasUsableGuildBank(Player const* bot, uint64_t guildId, GuildBankOp op)
{
    if (!bot || !guildId || bot->GetGuildId() != guildId)
        return false;
    Guild const* guild = sGuildMgr->GetGuildById(guildId);
    if (!guild)
        return false;
    Guild::Member const* member = guild->GetMember(bot->GetGUID());
    if (!member)
        return false;
    // The leader GUID test covers a member the core still holds at the master
    // rank after a leadership hand-off.
    bool const guildMaster = member->GetRankId() == GuildRankId::GuildMaster ||
        guild->GetLeaderGUID() == bot->GetGUID();
    if (!guildMaster && RankApplyPending(uint32_t(guildId)))
        return false;
    return AnyTabServesGuildBankOp(
        CachedBankTabs(uint32_t(guildId), static_cast<uint8_t>(member->GetRankId())), op, guildMaster);
}

bool RankMayWithdrawItems(uint32_t guildId, uint32_t rankId)
{
    struct Entry
    {
        bool may = false;
        std::time_t readAt = 0;
    };
    static std::mutex mutex;
    static std::map<std::pair<uint32_t, uint32_t>, Entry> cache;
    if (!guildId)
        return false;
    std::time_t const now = std::time(nullptr);
    std::pair<uint32_t, uint32_t> const key{ guildId, rankId };
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto const it = cache.find(key);
        if (it != cache.end() && now - it->second.readAt < 60)
            return it->second.may;
    }

    // Ask the rows the core loads: a bought tab whose rank mask carries the
    // view right and whose daily slot budget is positive. One query, so a
    // caller that asks per bot tick does not walk up to eight tabs.
    std::string const sql =
        "SELECT r.`TabId` FROM `guild_bank_right` r "
        "INNER JOIN `guild_bank_tab` t ON t.`guildid` = r.`guildid` AND t.`TabId` = r.`TabId` "
        "WHERE r.`guildid` = " + std::to_string(guildId) + " AND r.`rid` = " + std::to_string(rankId) +
        " AND (r.`gbright` & " + std::to_string(kBankRightViewTab) + ") <> 0 AND r.`SlotPerDay` > 0 LIMIT 1";
    bool may = false;
    std::optional<QueryResult> const result = QueryGuarded(sql, "guild_bank_right");
    if (result && *result)
        may = (*result)->GetRowCount() > 0;

    std::lock_guard<std::mutex> lock(mutex);
    cache[key] = Entry{ may, now };
    return may;
}

bool BotRankEnabled()
{
    // Quiet: an older tortoisebots.conf lacks the key, and the bank flush reads
    // it every tick, so the core's default-on value must not spam the log.
    return sConfigMgr->GetBoolDefault(kConfigKey, true, true);
}

bool IsOrderBot(uint32_t guidLow)
{
    if (!guidLow)
        return false;
    ObjectGuid const guid = ObjectGuid::Create<HighGuid::Player>(guidLow);
    if (TortoiseBots::BotMgr::Instance().IsPoolBot(guid))
        return IsGuildOrderBot(true, false);
    for (TortoiseBots::pool::Character const& character : TortoiseBots::pool::Characters())
        if (character.guid == guidLow)
            return IsGuildOrderBot(true, false);
    // A player's own character is not a pool row, so it never gets here: the
    // narrower fact (pool membership) is what excludes it, online or offline.
    return false;
}

bool TakesGuildOrders(uint32_t guidLow)
{
    if (!guidLow)
        return false;
    ObjectGuid const guid = ObjectGuid::Create<HighGuid::Player>(guidLow);
    // A hired companion belongs to its master's party, not to the guild's work force.
    if (TortoiseBots::HireLifecycle::Instance().IsHired(guid))
        return false;
    return IsOrderBot(guidLow) || TortoiseBots::BotMgr::Instance().IsOwnedBot(guid);
}

std::optional<uint32_t> StoredBotRank(uint32_t guildId)
{
    if (!guildId || !BotRankEnabled())
        return std::nullopt;
    State& s = Store();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!s.loaded)
    {
        s.loaded = true;
        EnsureSchema(s, true);
        if (s.available)
        {
            std::optional<QueryResult> const result = QueryGuarded(
                "SELECT `guild_id`, `bot_rank` FROM `tortoise_bots_guild_bot_rank`", kRankTable);
            if (result && *result)
            {
                do
                {
                    Field* fields = (*result)->Fetch();
                    uint32_t const guild = fields[0].GetUInt32();
                    uint32_t const rank = fields[1].GetUInt32();
                    if (guild)
                        s.ranks[guild] = rank;
                } while ((*result)->NextRow());
            }
        }
    }
    auto const it = s.ranks.find(guildId);
    if (it == s.ranks.end())
        return std::nullopt;
    return it->second;
}

uint32_t WantedBotRank(uint32_t guildId, uint32_t rankCount)
{
    if (!BotRankEnabled())
        return 0;
    std::optional<uint32_t> const stored = StoredBotRank(guildId);
    if (!stored)
        return DefaultBotRank(rankCount);
    return ClampBotRank(*stored, rankCount);
}

bool BuildAccessReport(uint32_t guildId, Player* asker, AccessReport& out)
{
    out = AccessReport();
    out.guildId = guildId;
    if (!guildId || !sGuildMgr->GetGuildById(guildId))
        return false;

    out.canGiveOrders = CanGiveOrders(guildId, asker);

    std::vector<RankRow> const ranks = ReadRanks(guildId);
    if (ranks.size() < 2)
        return true;
    uint32_t const botRank = WantedBotRank(guildId, static_cast<uint32_t>(ranks.size()));
    uint32_t rankId = 0;
    if (!botRank || !RankIdOfOrder(ranks, botRank, rankId))
        return true;
    uint32_t rankRights = 0;
    for (RankRow const& rank : ranks)
        if (rank.rid == rankId)
        {
            out.rankName = rank.name;
            rankRights = rank.rights;
        }

    std::vector<uint32_t> tabsOk, tabsDenied;
    std::vector<BankTabState> const tabs = ReadBankTabs(guildId, rankId).value_or(std::vector<BankTabState>{});
    std::vector<uint8_t> tabRights;
    tabRights.reserve(tabs.size());
    for (BankTabState const& tab : tabs)
        tabRights.push_back(tab.rights);
    SplitBankTabs(tabRights, kBankRightDepositItem, tabsOk, tabsDenied);
    out.enabled = true;
    out.botRank = botRank;
    out.tabsOk = FormatTabList(tabsOk);
    out.tabsDenied = FormatTabList(tabsDenied);
    // The access line's gold bit: a bank exists and the bot rank itself may
    // withdraw guild money (Forever keeps that as a rank right, not a rule
    // tied to the rank order).
    out.bankGold = !tabs.empty() && (rankRights & GR_RIGHT_WITHDRAW_GOLD) != 0;
    out.canSetRank = CanSetRank(guildId, asker);
    return true;
}

bool SetBotRank(uint32_t guildId, uint32_t wanted, std::string* outCode, std::string* outDetail, uint32_t* moved)
{
    if (moved)
        *moved = 0;
    if (!BotRankEnabled())
    {
        Refuse(outCode, outDetail, "disabled", "TortoiseBots.World.GuildOrderBotRank is 0.");
        return false;
    }
    Guild* guild = guildId ? sGuildMgr->GetGuildById(guildId) : nullptr;
    if (!guild)
    {
        Refuse(outCode, outDetail, "not-guild", "You are not in a guild.");
        return false;
    }
    std::vector<RankRow> const ranks = ReadRanks(guildId);
    if (ranks.size() < 2 || wanted < 1 || wanted >= ranks.size())
    {
        Refuse(outCode, outDetail, "invalid", "Rank must be between 1 and the lowest rank.");
        return false;
    }
    uint32_t const rankId = RankIdsByOrder(ranks)[wanted];

    {
        State& s = Store();
        std::lock_guard<std::mutex> lock(s.mutex);
        if (!EnsureSchema(s, true))
        {
            Refuse(outCode, outDetail, "store-unavailable", "tortoise_bots_guild_bot_rank missing");
            return false;
        }
        std::string const sql = "REPLACE INTO `tortoise_bots_guild_bot_rank` (`guild_id`, `bot_rank`, `updated_at`) VALUES ("
            + std::to_string(guildId) + ", " + std::to_string(wanted) + ", "
            + std::to_string(static_cast<uint64_t>(std::time(nullptr))) + ")";
        TbCharStore::Execute(sql);
        s.ranks[guildId] = wanted;
    }

    bool const applies = BotRankAppliesInGuild(GuildHasRealPlayerMember(*guild), wanted);
    SetManagementBlocked(guildId, applies);
    if (!applies)
    {
        TC_LOG_INFO("tortoisebots", "[W9] botrank guild={} rank={} applies=no (no real player member)", guildId, wanted);
        EnsureGuildBankAccess(guildId);
        return true;
    }
    uint32_t count = 0;
    MoveBotsToRank(*guild, ranks, rankId, count);
    if (moved)
        *moved = count;
    TC_LOG_INFO("tortoisebots", "[W9] botrank guild={} rank={} bots={}", guildId, wanted, count);
    EnsureGuildBankAccess(guildId);
    return true;
}

void ApplyBotRankOnJoin(Player* joiner, uint32_t guildId)
{
    if (!joiner || !guildId || !BotRankEnabled())
        return;
    Guild* guild = sGuildMgr->GetGuildById(guildId);
    if (!guild || joiner->GetGuildId() != guildId)
        return;
    if (!IsOrderBot(joiner->GetGUID().GetCounter()))
        return;
    std::vector<RankRow> const ranks = ReadRanks(guildId);
    uint32_t const wanted = WantedBotRank(guildId, static_cast<uint32_t>(ranks.size()));
    if (!BotRankAppliesInGuild(GuildHasRealPlayerMember(*guild), wanted))
        return;
    uint32_t rankId = 0;
    if (!RankIdOfOrder(ranks, wanted, rankId))
        return;
    CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
    guild->ChangeMemberRank(trans, joiner->GetGUID(), GuildRankId(static_cast<uint8_t>(rankId)));
    CharacterDatabase.CommitTransaction(trans);
    TC_LOG_INFO("tortoisebots", "[W9] botrank guild={} join={} rank={}", guildId, joiner->GetName(), wanted);
    EnsureGuildBankAccess(guildId);
}

bool MayGiveOrders(uint32_t guildId, Player* asker, std::string& outCode, std::string& outDetail)
{
    outCode.clear();
    outDetail.clear();
    if (!asker)
    {
        outCode = "forbidden";
        outDetail = "Only a real player can give orders.";
        return false;
    }
    bool const realPlayer = SessionIsRealPlayer(asker);
    bool const sameGuild = guildId != 0 && asker->GetGuildId() == guildId;
    bool const mayEdit = sameGuild && tbhost::guild::CanEditOfficerNotes(guildId, asker->GetGUID());
    if (MayGiveOrders(realPlayer, sameGuild, mayEdit))
        return true;
    if (!realPlayer)
    {
        outCode = "forbidden";
        outDetail = "Only a real player can give orders.";
    }
    else if (!sameGuild)
    {
        outCode = "not-guild";
        outDetail = "The bot is not in your guild.";
    }
    else
    {
        outCode = "no-rank-right";
        outDetail = "requires edit officer notes";
    }
    return false;
}

bool MayChangeBotRank(uint32_t guildId, Player* asker, std::string& outCode, std::string& outDetail)
{
    outCode.clear();
    outDetail.clear();
    if (!asker || !guildId || asker->GetGuildId() != guildId)
    {
        outCode = "not-guild";
        outDetail = "You are not in a guild.";
        return false;
    }
    if (!SessionIsRealPlayer(asker))
    {
        outCode = "forbidden";
        outDetail = "Only a real player can change the bots' rank.";
        return false;
    }
    if (!MayChangeBotRank(true,
            tbhost::guild::HasAnyRankRight(guildId, asker->GetGUID(), GR_RIGHT_PROMOTE),
            tbhost::guild::HasAnyRankRight(guildId, asker->GetGUID(), GR_RIGHT_DEMOTE)))
    {
        outCode = "forbidden";
        outDetail = "Your guild rank may not change ranks.";
        return false;
    }
    return true;
}

void LoadBotRankAtStartup()
{
    if (!BotRankEnabled())
    {
        TC_LOG_INFO("tortoisebots", "[W9] guild bot rank is off (TortoiseBots.World.GuildOrderBotRank = 0)");
        return;
    }
    State& s = Store();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!s.loaded)
    {
        s.loaded = true;
        EnsureSchema(s, true);
        if (s.available)
        {
            std::optional<QueryResult> const result = QueryGuarded(
                "SELECT `guild_id`, `bot_rank` FROM `tortoise_bots_guild_bot_rank`", kRankTable);
            if (result && *result)
            {
                do
                {
                    Field* fields = (*result)->Fetch();
                    uint32_t const guild = fields[0].GetUInt32();
                    uint32_t const rank = fields[1].GetUInt32();
                    if (guild)
                        s.ranks[guild] = rank;
                } while ((*result)->NextRow());
            }
        }
    }
    TC_LOG_INFO("tortoisebots", "[W9] loaded {} guild bot ranks", uint32_t(s.ranks.size()));
}

bool BotRankBlocksManagement(uint32_t guildId)
{
    if (!guildId)
        return false;
    State& s = Store();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.managementBlocked.find(guildId);
    return it != s.managementBlocked.end() && it->second;
}

void RefreshBotRankManagement(uint32_t guildId, uint32_t excludeGuidLow)
{
    Guild* guild = guildId ? sGuildMgr->GetGuildById(guildId) : nullptr;
    bool blocked = false;
    if (guild && BotRankEnabled() && GuildHasRealPlayerMember(*guild, excludeGuidLow))
    {
        uint32_t const rankCount = static_cast<uint32_t>(ReadRanks(guildId).size());
        blocked = BotRankAppliesInGuild(true, WantedBotRank(guildId, rankCount));
    }
    SetManagementBlocked(guildId, blocked);
}

void LoadBotRankManagementAtStartup()
{
    if (!BotRankEnabled())
        return;
    // One read of every guild's rank count, not one query per guild.
    std::unordered_map<uint32_t, uint32_t> rankCounts;
    {
        std::optional<QueryResult> const result = QueryGuarded("SELECT `guildid`, `rid` FROM `guild_rank`", "guild_rank");
        if (result && *result)
        {
            do
                ++rankCounts[(*result)->Fetch()[0].GetUInt32()];
            while ((*result)->NextRow());
        }
    }
    for (auto const& entry : sGuildMgr->GetGuildStore())
    {
        Guild* guild = entry.second.get();
        if (!guild)
            continue;
        uint32_t const guildId = static_cast<uint32_t>(entry.first);
        bool blocked = false;
        if (GuildHasRealPlayerMember(*guild))
            blocked = BotRankAppliesInGuild(true, WantedBotRank(guildId, rankCounts[guildId]));
        SetManagementBlocked(guildId, blocked);
    }
}

void ForgetBotRankManagement(uint32_t guildId)
{
    if (!guildId)
        return;
    State& s = Store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.managementBlocked.erase(guildId);
}

namespace
{

// A guild whose tab was just bought. The core logs the purchase before it
// commits the tab row, so the grant runs on the next world tick.
std::unordered_set<uint32_t>& PendingBankAccess()
{
    static std::unordered_set<uint32_t> pending;
    return pending;
}

std::atomic<bool>& PendingBankAccessAny()
{
    static std::atomic<bool> any{ false };
    return any;
}

std::mutex& PendingBankAccessMutex()
{
    static std::mutex mutex;
    return mutex;
}

void QueueBankAccess(uint32_t guildId)
{
    if (!guildId)
        return;
    std::lock_guard<std::mutex> lock(PendingBankAccessMutex());
    PendingBankAccess().insert(guildId);
    PendingBankAccessAny().store(true);
}

std::unordered_set<uint32_t> TakePendingBankAccess()
{
    if (!PendingBankAccessAny().load())
        return {};
    std::unordered_set<uint32_t> pending;
    std::lock_guard<std::mutex> lock(PendingBankAccessMutex());
    pending.swap(PendingBankAccess());
    PendingBankAccessAny().store(false);
    return pending;
}

// Guilds whose core Guild created a bank tab during this run. The characters
// row is committed asynchronously, so a read can still miss the tab; the mark
// is the in-memory authority that stops a second buy and deposit. World thread
// only, like the pending set.
std::unordered_set<uint32_t>& BankTabsBoughtInCore()
{
    static std::unordered_set<uint32_t> bought;
    return bought;
}

void MarkBankTabBoughtInCore(uint32_t guildId)
{
    if (guildId)
        BankTabsBoughtInCore().insert(guildId);
}

bool BankTabBoughtInCore(uint32_t guildId)
{
    return BankTabsBoughtInCore().count(guildId) != 0;
}

void ForgetBankTabBoughtInCore(uint32_t guildId)
{
    BankTabsBoughtInCore().erase(guildId);
}

class tortoisebots_guild_management : public GuildScript
{
public:
    tortoisebots_guild_management() : GuildScript("tortoisebots_guild_management") { }

    void OnAddMember(Guild* guild, Player* /*player*/, uint8 /*plRank*/) override
    {
        if (guild)
            RefreshBotRankManagement(static_cast<uint32_t>(guild->GetId()), 0);
    }

    void OnRemoveMember(Guild* guild, ObjectGuid guid, bool isDisbanding, bool /*isKicked*/) override
    {
        if (!guild)
            return;
        // The core calls this before it erases the member (Guild::DeleteMember), so
        // the leaver still counts in the roster unless it is excluded.
        if (isDisbanding)
            ForgetBotRankManagement(static_cast<uint32_t>(guild->GetId()));
        else
            RefreshBotRankManagement(static_cast<uint32_t>(guild->GetId()), static_cast<uint32_t>(guid.GetCounter()));
    }

    void OnDisband(Guild* guild) override
    {
        if (!guild)
            return;
        ForgetBotRankManagement(static_cast<uint32_t>(guild->GetId()));
        ForgetBankTabBoughtInCore(static_cast<uint32_t>(guild->GetId()));
    }

    void OnBankEvent(Guild* guild, uint8 eventType, uint8 /*tabId*/, ObjectGuid::LowType,
        uint64 /*itemOrMoney*/, uint16 /*itemStackCount*/, uint8 /*destTabId*/) override
    {
        if (guild && eventType == GUILD_BANK_LOG_BUY_TAB)
        {
            // The core logs the purchase after the guild already lists the tab
            // and before the characters row commits.
            MarkBankTabBoughtInCore(static_cast<uint32_t>(guild->GetId()));
            QueueBankAccess(static_cast<uint32_t>(guild->GetId()));
        }
    }
};
} // namespace

void AddScripts()
{
    new tortoisebots_guild_management();
}

std::string RankName(uint32_t guildId, uint32_t rankId)
{
    for (RankRow const& rank : ReadRanks(guildId))
        if (rank.rid == rankId)
            return rank.name;
    return std::string();
}

namespace
{

bool PoolHas(std::unordered_set<uint32_t> const& pool, ObjectGuid const& guid)
{
    return pool.count(guid.GetCounter()) != 0;
}

bool GuildHasRealPlayerMemberIn(Guild const& guild, std::unordered_set<uint32_t> const& pool)
{
    for (auto const& [guid, member] : guild.GetMembers())
    {
        (void)member;
        if (!pool.count(guid.GetCounter()))
            return true;
    }
    return false;
}

RankRow const* RankRowOf(std::vector<RankRow> const& ranks, uint32_t rid)
{
    for (RankRow const& rank : ranks)
        if (rank.rid == rid)
            return &rank;
    return nullptr;
}

// Loads a grant into the core's in-memory Guild through the public rank
// handler. The core reads guild_bank_right only in GuildMgr::LoadGuilds, so a
// stored grant alone would wait for the next restart; the handler is the write
// path that updates the loaded rank as well. Only the guild master may call it,
// and only a leader who is online can.
bool ApplyRankRightsToCore(Guild& guild, RankRow const& rank, std::vector<BankTabState> const& tabs)
{
    Player* leader = ObjectAccessor::FindConnectedPlayer(guild.GetLeaderGUID());
    if (!leader || !leader->GetSession() || leader->GetGuildId() != guild.GetId())
        return false;
    std::array<GuildBankRightsAndSlots, GUILD_BANK_MAX_TABS> rightsAndSlots;
    for (uint8_t tabId = 0; tabId < GUILD_BANK_MAX_TABS; ++tabId)
    {
        int8_t rights = 0;
        int32_t slots = 0;
        for (BankTabState const& tab : tabs)
            if (tab.tabId == tabId)
            {
                rights = tab.rights > 127 ? int8_t(-1) : int8_t(tab.rights);
                slots = tab.slots;
                break;
            }
        rightsAndSlots[tabId] = GuildBankRightsAndSlots(tabId, rights, slots);
    }
    // The rank handler takes gold units; round up so the stored copper limit is
    // never lowered (the core's own editor writes whole gold).
    uint32_t const goldPerDay = rank.moneyPerDay / GOLD + (rank.moneyPerDay % GOLD ? 1u : 0u);
    guild.HandleSetRankInfo(leader->GetSession(), GuildRankId(static_cast<uint8_t>(rank.rid)),
        rank.name, rank.rights, goldPerDay, rightsAndSlots);
    return true;
}

// One guild's setup: buy tab 1 for a bot-led guild whose master is online, then
// grant the bot rank every bought tab through the core. Returns whether the
// guild now has a bought tab the bot rank may use.
bool EnsureGuildBankAccessIn(Guild& guild, std::unordered_set<uint32_t> const& pool)
{
    uint32_t const guildId = static_cast<uint32_t>(guild.GetId());
    std::vector<RankRow> const ranks = ReadRanks(guildId);
    if (ranks.empty())
        return false;
    uint32_t const botRank = WantedBotRank(guildId, static_cast<uint32_t>(ranks.size()));
    bool const botLed = PoolHas(pool, guild.GetLeaderGUID());
    if (!botLed && !BotRankAppliesInGuild(GuildHasRealPlayerMemberIn(guild, pool), botRank))
        return false;
    uint32_t rankId = 0;
    if (!RankIdOfOrder(ranks, botRank, rankId))
        return false;

    ForgetBankTabs(guildId);
    std::optional<std::vector<BankTabState>> const read = ReadBankTabs(guildId, rankId);
    BankTabRead const bankTabRead = ClassifyBankTabRead(read.has_value(),
        read ? read->size() : std::size_t(0));
    if (bankTabRead == BankTabRead::Unreadable)
    {
        TC_LOG_WARN("tortoisebots", "[W9] bank-access guild={} bank tab rows are unreadable; nothing bought",
            guildId);
        return false;
    }
    std::vector<BankTabState> tabs = read.value_or(std::vector<BankTabState>{});
    if (!GuildBankTabExists(tabs.size(), BankTabBoughtInCore(guildId)))
    {
        BotGuildBankSetup const plan = PlanBotGuildBankSetup(botLed, false, guild.GetBankMoney());
        if (!plan.buyFirstTab)
            return false;
        Player* master = ObjectAccessor::FindConnectedPlayer(guild.GetLeaderGUID());
        if (!master || !master->GetSession() || master->GetGuildId() != guildId)
        {
            TC_LOG_INFO("tortoisebots", "[W9] bank-tab-1 guild={} waits for the bot master's login", guildId);
            return false;
        }
        if (plan.depositCopper)
        {
            uint64_t const need = plan.depositCopper;
            if (master->GetMoney() < need)
            {
                uint64_t const minted = need - master->GetMoney();
                master->SetMoney(need);
                TC_LOG_INFO("tortoisebots", "[W9] bank-tab-1 guild={} master={} minted={}",
                    guildId, master->GetName(), minted);
            }
            guild.HandleMemberDepositMoney(master->GetSession(), need);
            TC_LOG_INFO("tortoisebots", "[W9] bank-tab-1 guild={} master={} deposit={}",
                guildId, master->GetName(), need);
        }
        guild.HandleBuyBankTab(master->GetSession(), 0);
        // The core raises the buy-tab event synchronously from inside
        // HandleBuyBankTab, so an absent mark means the purchase did not run;
        // the characters row is still uncommitted here and proves nothing.
        if (!BankTabBoughtInCore(guildId))
        {
            TC_LOG_WARN("tortoisebots", "[W9] bank-tab-1 guild={} not bought (bank={} master={})",
                guildId, guild.GetBankMoney(), master->GetName());
            return false;
        }
        TC_LOG_INFO("tortoisebots", "[W9] bank-tab-1 guild={} master={} bought=1",
            guildId, master->GetName());
    }
    // The core holds the tab the moment it logs the purchase; the characters
    // row follows on an async commit, so a read can still miss it here. When it
    // does, plan tab 0 from the core's tab list instead.
    bool const purchasedRowPending = tabs.empty() && BankTabBoughtInCore(guildId);
    tabs = BankTabsToGrant(tabs, purchasedRowPending);
    // The guild master already has full rights on every tab (the core forces
    // them); a write would only downgrade the stored row.
    if (rankId == 0)
        return !tabs.empty();

    std::vector<BankTabGrantWrite> const writes = PlanBotRankTabGrants(tabs, true);
    for (BankTabGrantWrite const& write : writes)
    {
        // A row the core's own commit is about to insert must not be written
        // from here: this is a synchronous connection while the purchase is on
        // the async queue, so the REPLACE could land first and the purchase's
        // INSERT ... ON DUPLICATE would then put the empty rights back. The
        // core's rank handler below queues its write behind the commit instead.
        if (!purchasedRowPending)
            TbCharStore::Execute("REPLACE INTO `guild_bank_right` (`guildid`, `TabId`, `rid`, `gbright`, `SlotPerDay`) VALUES ("
                + std::to_string(guildId) + ", " + std::to_string(uint32_t(write.tabId)) + ", " + std::to_string(rankId) + ", "
                + std::to_string(int32_t(write.rights)) + ", " + std::to_string(write.slots) + ")");
        for (BankTabState& tab : tabs)
            if (tab.tabId == write.tabId)
            {
                tab.rights = write.rights < 0 ? uint8_t(0xff) : static_cast<uint8_t>(write.rights);
                tab.slots = write.slots;
            }
    }
    RankRow const* rank = RankRowOf(ranks, rankId);
    bool const applied = rank && ApplyRankRightsToCore(guild, *rank, tabs);
    if (applied)
        SetRankApplyPending(guildId, false);
    else if (!writes.empty())
        SetRankApplyPending(guildId, true);
    TC_LOG_INFO("tortoisebots", "[W9] bank-access guild={} rank={} tabs={} writes={} {}",
        guildId, botRank, uint32_t(tabs.size()), uint32_t(writes.size()),
        applied ? "applied=now" : "stored=next-leader-login");
    return AnyTabServesGuildBankOp(tabs, GuildBankOp::Deposit, rankId == 0);
}

std::unordered_set<uint32_t> PoolCharacters()
{
    std::unordered_set<uint32_t> pool;
    for (TortoiseBots::pool::Character const& character : TortoiseBots::pool::Characters())
        pool.insert(character.guid);
    return pool;
}

} // namespace

bool EnsureGuildBankAccess(uint32_t guildId)
{
    if (!guildId || !BotRankEnabled())
        return false;
    Guild* guild = sGuildMgr->GetGuildById(guildId);
    if (!guild)
        return false;
    // The write names a core table: on a database without it the statement
    // would abort the world, so nothing runs before this guard.
    if (!TbCharStore::HasColumns("guild_bank_right",
            { "guildid", "TabId", "rid", "gbright", "SlotPerDay" }))
    {
        TC_LOG_WARN("tortoisebots", "[W9] bank-access: guild_bank_right is missing; the bot rank's tabs stay as they are");
        return false;
    }
    return EnsureGuildBankAccessIn(*guild, PoolCharacters());
}

void FlushPendingGuildBankAccess()
{
    for (uint32_t guildId : TakePendingBankAccess())
        EnsureGuildBankAccess(guildId);
}

void EnsureGuildBankAccessOnLogin(Player* player)
{
    if (!player || !player->GetGuildId() || !BotRankEnabled())
        return;
    uint32_t const guildId = static_cast<uint32_t>(player->GetGuildId());
    Guild* guild = sGuildMgr->GetGuildById(guildId);
    if (!guild || guild->GetLeaderGUID() != player->GetGUID())
        return;
    EnsureGuildBankAccess(guildId);
}

void ApplyGuildBankAccessAtStartup()
{
    if (!BotRankEnabled())
    {
        TC_LOG_INFO("tortoisebots", "[W9] guild bank access is off (TortoiseBots.World.GuildOrderBotRank = 0)");
        return;
    }
    if (!TbCharStore::HasColumns("guild_bank_right",
            { "guildid", "TabId", "rid", "gbright", "SlotPerDay" }))
    {
        TC_LOG_WARN("tortoisebots", "[W9] bank-access: guild_bank_right is missing; the bot rank's tabs stay as they are");
        return;
    }
    // One pool read for the whole sweep: asking every guild's roster with
    // IsOrderBot is quadratic on a full server.
    std::unordered_set<uint32_t> const pool = PoolCharacters();
    uint32_t ready = 0;
    for (auto const& entry : sGuildMgr->GetGuildStore())
    {
        Guild* guild = entry.second.get();
        if (guild && EnsureGuildBankAccessIn(*guild, pool))
            ++ready;
    }
    TC_LOG_INFO("tortoisebots", "[W9] bank-access: {} guild(s) ready for the bot rank", ready);
}

} // namespace guild_order_access
} // namespace tbhost
