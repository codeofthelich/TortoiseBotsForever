// The managed pool's startup reset, see host/pool/TbPoolReset.h. World thread only.
//
// This file gathers facts from the registry, the core's characters table, the session table and the guild tables, and
// hands them to ai/playerbot/policy/world/PoolResetSafetyPolicy.h; the setting and one-shot rules are
// runtime/policy/infra/PoolResetPolicy.h's. It deletes a character only through Player::DeleteFromDB, one per tick,
// after re-reading every fact for that one target, and records the generation only after the characters table proves
// the targets gone. No query here is built from configuration text: a token is escaped as a string literal and every
// other value is a number.
#include "host/pool/TbPoolReset.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "Log.h"

#ifdef TORTOISEBOTS_SLICE1

#include "host/pool/TbPoolCreate.h"
#include "host/pool/TbPoolLineageStore.h"
#include "host/pool/TbPoolRegistry.h"
#include "host/hire/TbHireAccounts.h"
#include "runtime/ClaimLifecycle.h"
#include "runtime/HireLifecycle.h"
#include "TbBotMgr.h"

#include "ai/playerbot/policy/world/ForeverRacePairs.h"
#include "ai/playerbot/policy/world/PoolPurgePolicy.h"
#include "ai/playerbot/policy/world/PoolResetSafetyPolicy.h"
#include "runtime/policy/infra/PoolResetPolicy.h"

#include "host/TbCharStore.h"
#include "host/gear/TbGearMode.h"
#include "host/pool/TbPoolDb.h"
#include "DatabaseEnv.h"
#include "Group.h"
#include "ObjectAccessor.h"
#include "ObjectGuid.h"
#include "Player.h"
#include "StringFormat.h"
#include "World.h"
#include "WorldSession.h"

namespace TortoiseBots
{
namespace pool
{
namespace Reset
{
namespace
{

// One row of the reset's own state table; "random" is the pool TurtleBots's reset names, kept for the same meaning.
constexpr char const* kPoolName = "random";
constexpr char const* kStateTable = "tb_pool_state";

// A session that refuses to close must stop the reset, never become "delete anyway".
constexpr std::uint32_t kDrainTimeoutMs = 120000;
constexpr std::uint32_t kDeleteStallTimeoutMs = 120000;
// Player::DeleteFromDB commits through the character database's queue, so a deletion can be visible for a moment.
constexpr std::uint32_t kVerifyTimeoutMs = 15000;
constexpr std::uint32_t kProgressEvery = 25;

enum class Phase
{
    Disabled,
    Planning,
    Deleting,
    Verifying,
    Rebuilding,
    Complete,
    Failed,
};

char const* PhaseText(Phase phase)
{
    switch (phase)
    {
        case Phase::Planning:   return "planning";
        case Phase::Deleting:   return "deleting";
        case Phase::Verifying:  return "verifying";
        case Phase::Rebuilding: return "rebuilding";
        case Phase::Complete:   return "complete";
        case Phase::Failed:     return "failed";
        case Phase::Disabled:   break;
    }
    return "disabled";
}

struct Target
{
    std::uint64_t guid = 0;
    std::uint32_t accountId = 0;
    std::string name;
    std::string username;
};

struct State
{
    // A startup reset records a generation and refills the pool; a `.tb pool purge confirm` deletes the same targets and
    // stops there, leaving the pause latch stored so nothing refills until `.tb pool start`.
    enum class Mode : std::uint8_t
    {
        StartupReset,
        Purge,
        PairsFix,
    };

    PoolResetSetting setting;
    Mode mode = Mode::StartupReset;
    Phase phase = Phase::Disabled;
    bool maintenance = false;
    bool haveApplied = false;
    std::string applied;
    std::vector<Target> targets;
    std::uint32_t kept = 0;
    std::vector<std::string> keptNames;
    std::size_t next = 0;
    std::uint32_t stallMs = 0;
};

State& Get()
{
    static State state;
    return state;
}

void ResetState(State& s)
{
    s = State();
}

std::string SqlText(std::string const& value)
{
    std::string out = "'";
    for (char const c : value)
    {
        if (c == '\'' || c == '\\')
            out += '\\';
        out += c;
    }
    out += '\'';
    return out;
}

std::string IdList(std::vector<std::uint64_t> const& ids)
{
    std::string list;
    for (std::uint64_t const id : ids)
        list += (list.empty() ? "" : ",") + std::to_string(id);
    return list;
}

std::string AccountIdList(std::set<std::uint32_t> const& ids)
{
    std::string list;
    for (std::uint32_t const id : ids)
        list += (list.empty() ? "" : ",") + std::to_string(id);
    return list;
}

// `once:<token>` / `always` / `off`, as the status line reports it.
std::string SettingText(PoolResetSetting const& setting)
{
    switch (setting.mode)
    {
        case PoolResetMode::Once:    return "once:" + setting.token;
        case PoolResetMode::Always:  return "always";
        case PoolResetMode::Invalid: return "invalid";
        case PoolResetMode::Off:     break;
    }
    return "off";
}

void Abort(std::string const& reason)
{
    State& s = Get();
    s.phase = Phase::Failed;
    TC_LOG_ERROR("tortoisebots", "TortoiseBots: random pool reset aborted before any deletion: {}", reason);
}

void Fail(std::string const& reason)
{
    State& s = Get();
    s.phase = Phase::Failed;
    if (s.mode == State::Mode::Purge)
        TC_LOG_ERROR("tortoisebots", "TortoiseBots: pool purge failed: {}", reason);
    else
        TC_LOG_ERROR("tortoisebots", "TortoiseBots: random pool reset failed: {}", reason);
    if (s.maintenance && s.mode == State::Mode::Purge)
        TC_LOG_ERROR("tortoisebots", "TortoiseBots: the pool stays paused after the purge; after a restart, run `.tb pool purge confirm` again to delete the remaining characters");
    else if (s.maintenance)
        TC_LOG_ERROR("tortoisebots", "TortoiseBots: random pool consumers stay paused and the generation was NOT recorded, so the next server start resumes the reset");
}

bool EnsureStateTable()
{
    TbCharStore::Execute(Trinity::StringFormat(
        "CREATE TABLE IF NOT EXISTS `{}` ("
        "`pool_name` varchar(32) NOT NULL,"
        "`applied_generation` varchar(128) NOT NULL DEFAULT '',"
        "`completed_at` datetime DEFAULT NULL,"
        "`pool_paused` tinyint(1) NOT NULL DEFAULT 0,"
        "PRIMARY KEY (`pool_name`)"
        ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4", kStateTable));
    std::set<std::string> const columns = { "pool_name", "applied_generation", "completed_at" };
    return TbCharStore::HasColumns(kStateTable, columns);
}

// True when the table answered (an empty table is an answer); `out` is the generation, empty when no row is stored.
bool LoadAppliedGeneration(std::string& out)
{
    out.clear();
    QueryResult count = TbCharStore::Query(Trinity::StringFormat("SELECT COUNT(*) FROM `{}` WHERE `pool_name` = {}", kStateTable, SqlText(kPoolName)));
    if (!count)
        return false;
    if (!count->Fetch()[0].GetUInt64())
        return true;
    QueryResult row = TbCharStore::Query(Trinity::StringFormat("SELECT `applied_generation` FROM `{}` WHERE `pool_name` = {}", kStateTable, SqlText(kPoolName)));
    if (!row)
        return false;
    out = row->Fetch()[0].GetString();
    return true;
}

// The generation is recorded last, after verification. `always` writes only the completion time and never overwrites a
// stored one-shot token.
bool ApplyGeneration(PoolResetSetting const& setting)
{
    std::set<std::string> const columns = { "pool_name", "applied_generation", "completed_at" };
    if (!TbCharStore::HasColumns(kStateTable, columns))
        return false;
    if (setting.mode == PoolResetMode::Once)
    {
        TbCharStore::Execute(Trinity::StringFormat(
            "INSERT INTO `{}` (`pool_name`, `applied_generation`, `completed_at`) VALUES ({}, {}, NOW()) "
            "ON DUPLICATE KEY UPDATE `applied_generation` = VALUES(`applied_generation`), `completed_at` = NOW()",
            kStateTable, SqlText(kPoolName), SqlText(setting.token)));
        std::string applied;
        if (!LoadAppliedGeneration(applied))
            return false;
        return applied == setting.token;
    }
    TbCharStore::Execute(Trinity::StringFormat(
        "INSERT INTO `{}` (`pool_name`, `applied_generation`, `completed_at`) VALUES ({}, '', NOW()) "
        "ON DUPLICATE KEY UPDATE `completed_at` = NOW()", kStateTable, SqlText(kPoolName)));
    std::string applied;
    return LoadAppliedGeneration(applied);
}

// The persisted purge pause: one column of the state table's row. It is written before a purge's first deletion and read at
// every start by the reset, the refill and the scheduler, so a pool retired on Monday is still retired after the restart. The
// cached answer is refreshed only by this file's own writes: a manual SQL change is seen at the next server start.
bool s_pauseKnown = false;
bool s_pausePaused = false;

world::PoolPauseLatch ReadPauseLatch()
{
    if (!TbCharStore::HasColumns(kStateTable, { "pool_name", "pool_paused" }))
        return world::PoolPauseLatchFromRead(true, false, false);
    QueryResult result = TbCharStore::Query(Trinity::StringFormat(
        "SELECT COUNT(*) FROM `{}` WHERE `pool_name` = {} AND `pool_paused` = 1", kStateTable, SqlText(kPoolName)));
    if (!result)
        return world::PoolPauseLatchFromRead(false, false, false);
    return world::PoolPauseLatchFromRead(false, true, result->Fetch()[0].GetUInt64() != 0);
}

bool WritePauseLatch(bool paused, std::string& why)
{
    if (!TbCharStore::HasColumns(kStateTable, { "pool_name", "pool_paused" }))
    {
        why = Trinity::StringFormat("`{}` has no pause column; apply forever/sql/characters/2026_12_10_00_tb_pool_pause.sql", kStateTable);
        return false;
    }
    // The row carries the generation; the latch only ever touches its own column (a new row starts from an empty generation).
    TbCharStore::Execute(Trinity::StringFormat(
        "INSERT INTO `{}` (`pool_name`, `applied_generation`, `completed_at`, `pool_paused`) VALUES ({}, '', NULL, {}) "
        "ON DUPLICATE KEY UPDATE `pool_paused` = {}",
        kStateTable, SqlText(kPoolName), paused ? 1 : 0, paused ? 1 : 0));
    world::PoolPauseLatch const now = ReadPauseLatch();
    if (now != (paused ? world::PoolPauseLatch::Paused : world::PoolPauseLatch::Clear))
    {
        s_pauseKnown = false;
        why = "the pause row could not be written";
        return false;
    }
    s_pauseKnown = true;
    s_pausePaused = paused;
    return true;
}

// A pool bot still in the world is drained, never deleted; a human session is final.
bool Drain(State& s, std::string& why, bool& busy)
{
    busy = false;
    for (Target const& target : s.targets)
    {
        if (WorldSession* session = sWorld->FindSession(target.accountId))
        {
            if (!session->IsBot())
            {
                why = Trinity::StringFormat("pool character {} ({}) has a session that is not a headless bot; human sessions are never deleted",
                    target.name, target.guid);
                return false;
            }
        }
        if (BotMgr::Instance().IsBot(ObjectGuid::Create<HighGuid::Player>(std::uint32_t(target.guid))))
        {
            BotMgr::Instance().Logout(ObjectGuid::Create<HighGuid::Player>(std::uint32_t(target.guid)),
                s.mode == State::Mode::Purge ? "pool purge"
                : s.mode == State::Mode::PairsFix ? "pool pair repair" : "pool reset");
            busy = true;
            continue;
        }
        if (ObjectAccessor::FindConnectedPlayer(ObjectGuid::Create<HighGuid::Player>(std::uint32_t(target.guid))))
            busy = true;
    }
    return true;
}

struct MemberRow
{
    std::uint64_t guid = 0;
    bool characterKnown = false;
    std::uint32_t accountId = 0;
    std::string name;
    std::uint8_t race = 0;
    std::uint8_t klass = 0;
    std::string guildName;
    std::uint64_t leaderGuid = 0;
};

// The pool's account ids and its ready character guids: the only membership a guild may hold.
struct PoolScope
{
    std::set<std::uint32_t> accounts;
    std::set<std::uint64_t> readyCharacters;
};

PoolScope ScopeOfPool()
{
    PoolScope scope;
    for (Account const& account : Accounts())
        scope.accounts.insert(account.id);
    for (Character const& character : Characters())
        if (character.state == world::PoolRowState::Ready && character.guid)
            scope.readyCharacters.insert(character.guid);
    return scope;
}

// The join is the whole safety rule: a member is outside the pool when the characters table has no row for it, when its
// account is not a ready pool account, or when no ready pool row names it. The safe form needs no list of 4000 guids.
constexpr char const* kGuildJoins =
    " FROM `guild` g JOIN `guild_member` gm ON gm.`guildid` = g.`guildid` "
    "LEFT JOIN `characters` c ON c.`guid` = gm.`guid` "
    "LEFT JOIN `tb_pool_character` p ON p.`guid` = gm.`guid` AND p.`state` = 'ready'";

std::string OutsideClause(PoolScope const& scope)
{
    std::string clause = " AND (c.`account` IS NULL OR p.`guid` IS NULL";
    if (!scope.accounts.empty())
        clause += " OR c.`account` NOT IN (" + AccountIdList(scope.accounts) + ")";
    return clause + ")";
}

bool CountGuildOutsiders(std::string const& filter, PoolScope const& scope, std::uint64_t& count)
{
    count = 0;
    QueryResult result = TbCharStore::Query("SELECT COUNT(*)" + std::string(kGuildJoins) + " WHERE " + filter + OutsideClause(scope));
    if (!result)
        return false;
    count = result->Fetch()[0].GetUInt64();
    return true;
}

// Only called once the count above proved at least one outsider, so a null answer is a failed read.
bool ReadGuildOutsiders(std::string const& filter, PoolScope const& scope, std::vector<MemberRow>& out)
{
    out.clear();
    QueryResult result = TbCharStore::Query("SELECT gm.`guid`, c.`account`, c.`name` AS `member_name`, g.`name` AS `guild_name`, g.`leaderguid`" + std::string(kGuildJoins) +
    " WHERE " + filter + OutsideClause(scope));
    if (!result)
        return false;
    do
    {
        Field* fields = result->Fetch();
        MemberRow row;
        row.guid = fields[0].GetUInt64();
        row.characterKnown = !fields[1].IsNull();
        row.accountId = fields[1].GetUInt32();
        row.name = fields[2].GetString();
        row.guildName = fields[3].GetString();
        row.leaderGuid = fields[4].GetUInt64();
        out.push_back(std::move(row));
    } while (result->NextRow());
    return true;
}

std::string GuildBlockText(MemberRow const& member)
{
    return "guild '" + member.guildName + "' is led by pool character " + std::to_string(member.leaderGuid) +
        " but holds a member outside the managed pool (character " + std::to_string(member.guid) +
        (member.name.empty() ? std::string() : " '" + member.name + "'") + "); reset aborted";
}

// The SQL join already filters outsiders; the module's own predicate re-decides the fetched rows, so a statement that
// drifted from the rule cannot make the reset delete around a real member. A count that the detail disagrees with is a
// failed re-check, never "clear".
bool FirstGuildOutsider(std::vector<MemberRow> const& rows, PoolScope const& scope, MemberRow const*& offender)
{
    offender = nullptr;
    for (MemberRow const& row : rows)
    {
        world::PoolResetMemberFacts facts;
        facts.guid = row.guid;
        facts.characterKnown = row.characterKnown;
        facts.poolAccount = scope.accounts.count(row.accountId) != 0;
        facts.readyPoolRow = scope.readyCharacters.count(row.guid) != 0;
        if (world::PoolResetMemberOutsidePool(facts))
        {
            offender = &row;
            return true;
        }
    }
    return false;
}

// The startup preflight: one COUNT over every guild the targets lead; the detail read only names the first offender.
// `unanswered` (optional) tells a caller whether a false return was a read failure (the guild state is unknown) or an
// outsider in a guild the targets lead (a known obligation).
bool CheckGuilds(std::vector<Target> const& targets, PoolScope const& scope, std::string& why, bool* unanswered = nullptr)
{
    if (unanswered)
        *unanswered = false;
    if (targets.empty())
        return true;
    std::vector<std::uint64_t> guids;
    guids.reserve(targets.size());
    for (Target const& target : targets)
        guids.push_back(target.guid);
    std::string const filter = "g.`leaderguid` IN (" + IdList(guids) + ")";
    std::uint64_t count = 0;
    if (!CountGuildOutsiders(filter, scope, count))
    {
        why = "the guild preflight query failed";
        if (unanswered)
            *unanswered = true;
        return false;
    }
    if (!count)
        return true;
    std::vector<MemberRow> offenders;
    MemberRow const* offender = nullptr;
    if (!ReadGuildOutsiders(filter, scope, offenders) || !FirstGuildOutsider(offenders, scope, offender))
    {
        why = "the guild membership preflight query failed";
        if (unanswered)
            *unanswered = true;
        return false;
    }
    why = GuildBlockText(*offender);
    return false;
}

// Guild gold the character still holds or owes: an order row with unspent
// guild gold, or a refund-ledger stub. The reset deletes both rows with the
// recycled guid, so the gold must already be back in the bank.
enum class GuildGoldDebt : std::uint8_t { Clear, Owed, Unknown };

GuildGoldDebt ReadGuildGoldDebt(std::uint64_t guid)
{
    struct Probe
    {
        char const* table;
        char const* condition;
        std::set<std::string> columns;
    };
    static Probe const probes[] = {
        { "tortoise_bots_guild_order", "`guild_gold_held` > 0", { "bot_guid", "guild_gold_held" } },
        { "tortoise_bots_guild_order_refund", "`gold_owed` > 0", { "bot_guid", "gold_owed" } },
    };
    for (Probe const& probe : probes)
    {
        // A table this install never made carries no debt.
        if (!TbCharStore::HasColumns(probe.table, probe.columns))
            continue;
        QueryResult result = TbCharStore::Query(Trinity::StringFormat(
            "SELECT COUNT(*) FROM `{}` WHERE `bot_guid` = {} AND {}", probe.table, guid, probe.condition));
        if (!result)
            return GuildGoldDebt::Unknown;
        if (result->Fetch()[0].GetUInt64())
            return GuildGoldDebt::Owed;
    }
    return GuildGoldDebt::Clear;
}

bool OwnsAuctions(std::uint64_t guid, std::uint64_t& count, bool& answered)
{
    answered = false;
    count = 0;
    QueryResult result = TbCharStore::Query(Trinity::StringFormat(
        "SELECT COUNT(*) FROM `auctionhouse` WHERE `owner` = {}", guid));
    if (!result)
        return false;
    answered = true;
    count = result->Fetch()[0].GetUInt64();
    return true;
}

// One query per deletion, re-run for the guilds this target leads.
bool RecheckGuildsOfLeader(std::uint64_t guid, PoolScope const& scope, std::string& why, bool& blocked)
{
    blocked = false;
    std::string const filter = Trinity::StringFormat("g.`leaderguid` = {}", guid);
    std::uint64_t count = 0;
    if (!CountGuildOutsiders(filter, scope, count))
    {
        why = "the guild membership re-check failed";
        return false;
    }
    if (!count)
        return true;
    std::vector<MemberRow> offenders;
    MemberRow const* offender = nullptr;
    if (!ReadGuildOutsiders(filter, scope, offenders) || !FirstGuildOutsider(offenders, scope, offender))
    {
        why = "the guild membership re-check failed";
        return false;
    }
    blocked = true;
    why = GuildBlockText(*offender);
    return true;
}

void DeleteModuleRows(std::uint64_t guid)
{
    struct Table
    {
        char const* table;
        char const* column;
    };
    // Only tables whose column is proven: the columns are literals, the guid a number.
    static Table const tables[] = {
        { "ai_playerbot_db_store", "guid" },
        { "ai_playerbot_custom_strategy", "owner" },
        { "tb_commander_binding", "commander_guid" },
        { "tortoise_bots_guild_order", "bot_guid" },
        { "tortoise_bots_guild_order_refund", "bot_guid" },
        { "tortoise_bots_guild_disenchant", "bot_guid" },
    };
    for (Table const& table : tables)
    {
        if (!TbCharStore::HasColumns(table.table, { table.column }))
            continue;
        TbCharStore::Execute(Trinity::StringFormat("DELETE FROM `{}` WHERE `{}` = {}",
            table.table, table.column, guid));
    }
    // The recycled guid must not inherit the old character's gear mode, and the in-memory copy has to go with the row.
    gear::ForgetGearMode(static_cast<std::uint32_t>(guid));
}

// The kept characters of the pool's accounts, one query: the reset reports them and never touches them.
bool ReadPoolAccountCharacters(std::set<std::uint32_t> const& accounts, std::vector<MemberRow>& out, bool& answered)
{
    out.clear();
    answered = false;
    if (accounts.empty())
    {
        answered = true;
        return true;
    }
    QueryResult result = TbCharStore::Query(Trinity::StringFormat(
        "SELECT `guid`, `account`, `name`, `race`, `class` FROM `characters` WHERE `account` IN ({})", AccountIdList(accounts)));
    if (!result)
        return true;                 // answered stays false: a null result is an empty table or a failed read
    answered = true;
    do
    {
        Field* fields = result->Fetch();
        MemberRow row;
        row.guid = fields[0].GetUInt64();
        row.characterKnown = true;
        row.accountId = fields[1].GetUInt32();
        row.name = fields[2].GetString();
        row.race = fields[3].GetUInt8();
        row.klass = fields[4].GetUInt8();
        out.push_back(std::move(row));
    } while (result->NextRow());
    return true;
}

// The pair repair's facts about a bot that must not be touched (#1285): a guild claim, a hire, a player's master/owner,
// any guild membership, or a current party with a real player. `failed` means a database read did not answer, which the
// caller treats as a refusal (never "safe to delete").
bool IsInGuild(std::uint64_t guid, bool& answered)
{
    answered = false;
    QueryResult result = TbCharStore::Query(Trinity::StringFormat(
        "SELECT COUNT(*) FROM `guild_member` WHERE `guid` = {}", guid));
    if (!result)
        return false;
    answered = true;
    return result->Fetch()[0].GetUInt64() != 0;
}

bool GroupedWithRealPlayer(ObjectGuid guid)
{
    Player* bot = ObjectAccessor::FindConnectedPlayer(guid);
    if (!bot)
        return false;
    Group* group = bot->GetGroup();
    if (!group)
        return false;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        if (slot.guid.GetCounter() == guid.GetCounter())
            continue;
        Player* member = ObjectAccessor::FindConnectedPlayer(slot.guid);
        WorldSession* session = member ? member->GetSession() : nullptr;
        if (session && !session->IsBot())
            return true;
    }
    return false;
}

std::string PairsFixSkipReason(std::uint32_t accountId, std::uint64_t guid, bool& failed)
{
    failed = false;
    if (ClaimLifecycle::Instance().IsClaimed(static_cast<std::uint32_t>(guid)))
        return "guild-claimed";
    ObjectGuid const playerGuid = ObjectGuid::Create<HighGuid::Player>(static_cast<std::uint32_t>(guid));
    if (hire::IsHireAccount(accountId) || HireLifecycle::Instance().IsHired(playerGuid))
        return "hired";
    if (BotMgr::Instance().IsOwnedBot(playerGuid) || !BotMgr::Instance().MasterOf(playerGuid).IsEmpty())
        return "mastered by a player";
    bool guildAnswered = false;
    bool const inGuild = IsInGuild(guid, guildAnswered);
    if (!guildAnswered)
    {
        failed = true;
        return "guild membership could not be read";
    }
    if (inGuild)
        return "in a guild";
    if (GroupedWithRealPlayer(playerGuid))
        return "grouped with a real player";
    return {};
}

std::string PairLabel(std::uint8_t race, std::uint8_t klass)
{
    return Trinity::StringFormat("{} {}", world::ForeverRaceName(race), world::ForeverClassName(klass));
}

bool CountCharacters(std::vector<std::uint64_t> const& guids, std::uint64_t& count)
{
    count = 0;
    if (guids.empty())
        return true;
    QueryResult result = TbCharStore::Query(Trinity::StringFormat(
        "SELECT COUNT(*) FROM `characters` WHERE `guid` IN ({})", IdList(guids)));
    if (!result)
        return false;
    count = result->Fetch()[0].GetUInt64();
    return true;
}

enum class Step
{
    Deleted,   // the target is gone, its row removed and its module rows cleaned
    Waiting,   // still a bot or a Player in the world; the caller counts the stall
    Skipped,   // the characters table no longer has it; the row was removed
    Stop,      // the reset stops here (`why` says why); nothing more is deleted
};

// The pair repair's rebuild: no generation is recorded, the rest of the pool's lineage history stays, and the deleted
// bots are re-created with valid pairs through the normal pool creation job.
void FinishPairsFix(State& s)
{
    s.phase = Phase::Complete;
    s.maintenance = false;
    std::uint32_t const count = static_cast<std::uint32_t>(s.targets.size());
    TC_LOG_INFO("tortoisebots", "TortoiseBots: pool pair repair complete: {} character(s) deleted; creating {} replacement(s) with valid pairs",
        count, count);
    if (count && Enabled() && CreatePerMinute() > 0)
    {
        CreateStart const start = StartCreate(count);
        if (!start.started)
            TC_LOG_WARN("tortoisebots", "TortoiseBots: the pair repair's replacement creation did not start: {}", start.message);
    }
}

// One target's step, every fact read now.
Step DeleteOne(State& s, PoolScope const& scope, std::string& why)
{
    Target& target = s.targets[s.next];
    ObjectGuid const guid = ObjectGuid::Create<HighGuid::Player>(std::uint32_t(target.guid));

    // A claim made after the preflight turns a pool character into a player's guild bot: the purge must not take it.
    if (s.mode == State::Mode::Purge && ClaimLifecycle::Instance().IsClaimed(std::uint32_t(target.guid)))
    {
        why = Trinity::StringFormat("pool character {} ({}) was guild-claimed after the preview; a player's guild bot is never purged", target.name, target.guid);
        return Step::Stop;
    }

    world::PoolResetTargetFacts facts;

    // The row itself is re-read: a row that stopped being ready, or now names another guid or account, is a stop.
    Character rowNow;
    if (!pool::FindCharacterRow(target.name, rowNow))
    {
        why = Trinity::StringFormat("pool character {} ({}) has no readable registry row any more; reset aborted", target.name, target.guid);
        return Step::Stop;
    }
    facts.rowReady = rowNow.state == world::PoolRowState::Ready && rowNow.guid == target.guid && rowNow.accountId == target.accountId;

    std::string accountWhy;
    facts.accountTrusted = target.accountId && VerifyAccount(target.accountId, target.username, accountWhy) == world::PoolAccountCheck::Trusted;
    if (!facts.rowReady || !facts.accountTrusted)
    {
        why = Trinity::StringFormat("character {} ({}) is not deleted: its row is no longer a ready pool row on its account ({})",
            target.name, target.guid, facts.accountTrusted ? "the row changed" : accountWhy.empty() ? "its account row is gone" : accountWhy);
        return Step::Stop;
    }

    bool found = false;
    std::uint64_t nowGuid = 0;
    std::uint32_t nowAccount = 0;
    if (!CharacterOwner(target.name, found, nowGuid, nowAccount))
    {
        why = Trinity::StringFormat("character {} ({}) could not be read back", target.name, target.guid);
        return Step::Stop;
    }
    facts.guidExists = found;
    facts.sameAccount = found && nowGuid == target.guid && nowAccount == target.accountId;
    if (!facts.sameAccount && found)
    {
        why = Trinity::StringFormat("character {} ({}) moved to account {} during the reset", target.name, target.guid, nowAccount);
        return Step::Stop;
    }

    if (WorldSession* session = sWorld->FindSession(target.accountId))
        facts.humanSession = !session->IsBot();

    bool auctionsAnswered = false;
    std::uint64_t owned = 0;
    if (!OwnsAuctions(target.guid, owned, auctionsAnswered))
    {
        why = Trinity::StringFormat("the auctions of character {} ({}) could not be read", target.name, target.guid);
        return Step::Stop;
    }
    facts.ownsAuctions = owned != 0;

    switch (ReadGuildGoldDebt(target.guid))
    {
        case GuildGoldDebt::Unknown:
            why = Trinity::StringFormat("the guild gold of character {} ({}) could not be read", target.name, target.guid);
            return Step::Stop;
        case GuildGoldDebt::Owed:
            facts.hasGuildGoldDebt = true;
            break;
        case GuildGoldDebt::Clear:
            break;
    }

    if (s.mode == State::Mode::PairsFix)
    {
        bool skipFailed = false;
        std::string const skip = PairsFixSkipReason(target.accountId, target.guid, skipFailed);
        if (skipFailed)
        {
            why = Trinity::StringFormat("pool character {} ({}) was not repaired: {}", target.name, target.guid, skip);
            return Step::Stop;
        }
        if (!skip.empty())
        {
            why = Trinity::StringFormat("pool character {} ({}) is now {}: it is skipped and the pair repair stops", target.name, target.guid, skip);
            return Step::Stop;
        }
    }

    bool guildBlocked = false;
    if (facts.sameAccount && !RecheckGuildsOfLeader(target.guid, scope, why, guildBlocked))
        return Step::Stop;
    if (guildBlocked)
        return Step::Stop;           // why is the guild's message

    facts.inWorld = ObjectAccessor::FindConnectedPlayer(guid) != nullptr;
    facts.botRegistered = BotMgr::Instance().IsBot(guid);

    switch (world::DecidePoolResetTarget(facts))
    {
        case world::PoolResetTargetAction::Delete:
            break;
        case world::PoolResetTargetAction::Wait:
            if (facts.botRegistered)
                BotMgr::Instance().Logout(guid, s.mode == State::Mode::Purge ? "pool purge" : "pool reset");
            return Step::Waiting;
        case world::PoolResetTargetAction::Gone:
            pool::DeleteCharacterRow(target.name);
            ++s.next;
            return Step::Skipped;
        case world::PoolResetTargetAction::Refuse:
            if (facts.humanSession)
                why = Trinity::StringFormat("pool character {} ({}) gained a session that is not a headless bot; human sessions are never deleted", target.name, target.guid);
            else if (facts.ownsAuctions)
                why = Trinity::StringFormat("character {} ({}) owns {} auction listing(s) the core deletion does not remove", target.name, target.guid, owned);
            else if (facts.hasGuildGoldDebt)
                why = Trinity::StringFormat("character {} ({}) still holds guild gold the refund pass has not returned; the reset would lose it", target.name, target.guid);
            else
                why = Trinity::StringFormat("character {} ({}) is no longer the pool's; it is not deleted", target.name, target.guid);
            return Step::Stop;
    }

    Player::DeleteFromDB(guid, target.accountId, true, true);
    if (!pool::DeleteCharacterRow(target.name))
    {
        why = Trinity::StringFormat("character {} ({}) was deleted, but its pool row could not be removed", target.name, target.guid);
        return Step::Stop;
    }
    DeleteModuleRows(target.guid);
    ++s.next;
    return Step::Deleted;
}

// What a clear preflight hands the confirmed purge: the targets DeleteOne deletes one per tick, and the characters on the
// pool's accounts it must never touch.
struct PurgePlan
{
    std::vector<Target> targets;
    std::uint32_t claimed = 0;
    std::uint32_t kept = 0;
    std::vector<std::string> keptNames;
};

// The preview and the confirm share this read: every fact DeleteOne will re-read for each target, gathered once for the
// whole pool, plus the class counts the policy takes. `confirm` also proves the pause latch can be stored. Nothing here
// deletes or marks a row; a blocked purge fills `report.lines` and returns false with every count already in `report`.
bool BuildPurgePlan(PurgePlan& plan, bool confirm, PurgeReport& report)
{
    report = PurgeReport();
    world::PoolPurgeFacts facts;

    if (!Enabled())
    {
        report.lines.push_back("the pool is off (TortoiseBots.Pool.Enable = 0, or its tables are missing): see the server log");
        world::DecidePoolPurge(facts);
        return false;
    }
    facts.poolEnabled = true;
    report.poolOn = true;

    // The reset owns the targets and the phase machine, so a running (or failed) reset is never overwritten by a purge.
    if (Active() || !PoolAvailable())
    {
        facts.resetRunning = true;
        report.lines.push_back("a pool reset is in progress or failed: nothing is purged until the pool is clean (restart the server)");
        world::DecidePoolPurge(facts);
        return false;
    }

    // A `.tb pool create` job still holds its claim rows and its remaining count. A purge would park it on the pause
    // guards and `.tb pool start` would let it resume, refilling the pool the admin just retired; prune refuses the
    // same state for the same reason.
    if (Creating())
    {
        facts.createRunning = true;
        report.lines.push_back("a pool creation is running: wait for it to finish before purging");
        world::DecidePoolPurge(facts);
        return false;
    }

    // Every ready row is a target. A guild-claimed bot is included (not hidden) and counted, because the claim is a
    // player's guild obligation the purge must leave alone.
    std::set<std::uint32_t> accountIds;
    for (Character const& character : Characters())
    {
        if (character.state != world::PoolRowState::Ready)
            continue;
        if (!character.guid || !character.accountId || character.name.empty())
        {
            facts.unprovenOwnership = true;
            report.lines.push_back(Trinity::StringFormat("pool row {} is ready but names no character or account", character.name));
            continue;
        }
        Target target;
        target.guid = character.guid;
        target.accountId = character.accountId;
        target.name = character.name;
        accountIds.insert(target.accountId);
        if (ClaimLifecycle::Instance().IsClaimed(std::uint32_t(target.guid)))
        {
            ++plan.claimed;
            if (plan.claimed <= 5)
                report.lines.push_back(Trinity::StringFormat(
                    "guild-claimed pool character {} ({}) holds a player's guild obligation; release the claim before purging",
                    target.name, target.guid));
        }
        plan.targets.push_back(std::move(target));
    }
    if (plan.claimed > 5)
        report.lines.push_back(Trinity::StringFormat("... and {} more guild-claimed pool character(s)", plan.claimed - 5));

    // Every ready row must be in the snapshot: a row whose account the module cannot prove (the auth database did not
    // answer, a stale row) is not a target, and purging around it would leave it behind on an account the purge believes empty.
    std::size_t readyRows = 0;
    for (Character const& row : ReadRows().characters)
        if (row.state == world::PoolRowState::Ready)
            ++readyRows;
    if (readyRows != plan.targets.size())
    {
        facts.unprovenOwnership = true;
        report.lines.push_back(Trinity::StringFormat(
            "the pool registry holds {} ready row(s) but only {} could be proven the pool's (a stale row, or the auth database did not answer)",
            readyRows, plan.targets.size()));
    }
    facts.registryAnswered = true;

    // Every account is re-proved from the account list; the username is kept for DeleteOne's VerifyAccount.
    std::vector<Account> const accounts = Accounts();
    facts.accountsAnswered = true;
    for (Target& target : plan.targets)
    {
        auto const account = std::find_if(accounts.begin(), accounts.end(), [&](Account const& row) { return row.id == target.accountId; });
        if (account == accounts.end())
        {
            facts.accountsAnswered = false;
            report.lines.push_back(Trinity::StringFormat("target account #{} is no longer the pool's (its row is gone)", target.accountId));
            continue;
        }
        target.username = account->username;
        world::PoolAccountCheck const check = pool::CheckAccount(*account);
        if (check != world::PoolAccountCheck::Trusted)
        {
            facts.accountsAnswered = false;
            report.lines.push_back(Trinity::StringFormat("target account #{} is no longer the pool's ({})",
                target.accountId, world::PoolAccountCheckText(check)));
        }
    }

    PoolScope const scope = ScopeOfPool();

    // The characters table is the authority for what exists on the pool's accounts: targets must still be there, on their
    // own account, and everything else on those accounts is kept.
    std::vector<MemberRow> accountCharacters;
    bool charactersAnswered = false;
    ReadPoolAccountCharacters(scope.accounts, accountCharacters, charactersAnswered);
    if (!charactersAnswered && !scope.accounts.empty())
    {
        std::uint64_t count = 0;
        if (!TbPoolDb::CharactersOnAccounts(scope.accounts, count) || count != 0)
            charactersAnswered = false;
        else
            charactersAnswered = true;
    }
    facts.charactersAnswered = charactersAnswered;
    if (!charactersAnswered)
        report.lines.push_back("the characters database did not answer which characters the pool's accounts hold");
    else
    {
        std::set<std::uint64_t> targetGuids;
        for (Target const& target : plan.targets)
            targetGuids.insert(target.guid);
        std::set<std::uint64_t> present;
        for (MemberRow const& row : accountCharacters)
        {
            present.insert(row.guid);
            if (!targetGuids.count(row.guid))
                continue;
            Target const& target = *std::find_if(plan.targets.begin(), plan.targets.end(),
                [&](Target const& candidate) { return candidate.guid == row.guid; });
            if (row.accountId != target.accountId || row.name != target.name)
            {
                facts.unprovenOwnership = true;
                report.lines.push_back(Trinity::StringFormat(
                    "character {} ({}) is not on its pool account #{} any more (the database says {} on #{})",
                    target.name, target.guid, target.accountId, row.name, row.accountId));
            }
        }
        for (Target const& target : plan.targets)
        {
            if (!present.count(target.guid))
            {
                facts.unprovenOwnership = true;
                report.lines.push_back(Trinity::StringFormat("pool character {} ({}) is not in the characters table", target.name, target.guid));
            }
        }
        // Not a pool row, so never a target: a player's character on a pool account stays, and so does anything else the
        // module did not make.
        for (MemberRow const& row : accountCharacters)
        {
            if (targetGuids.count(row.guid))
                continue;
            ++plan.kept;
            if (plan.keptNames.size() < 8)
                plan.keptNames.push_back(row.name);
        }
    }

    // A human session on a target's account stops the purge before anything is deleted.
    facts.humanSession = false;
    for (std::uint32_t const accountId : accountIds)
    {
        if (WorldSession* session = sWorld->FindSession(accountId))
        {
            if (!session->IsBot())
            {
                facts.humanSession = true;
                report.lines.push_back(Trinity::StringFormat("account #{} carries a session that is not a headless bot; human sessions are never touched", accountId));
            }
        }
    }

    // Auctions: the character deletion leaves them behind, so none may be owned.
    facts.auctionsAnswered = true;
    if (!plan.targets.empty())
    {
        std::vector<std::uint64_t> guids;
        for (Target const& target : plan.targets)
            guids.push_back(target.guid);
        QueryResult result = TbCharStore::Query(Trinity::StringFormat(
            "SELECT COUNT(*) FROM `auctionhouse` WHERE `owner` IN ({})", IdList(guids)));
        if (!result)
        {
            facts.auctionsAnswered = false;
            report.lines.push_back("the auction preflight query failed");
        }
        else
        {
            std::uint64_t const listings = result->Fetch()[0].GetUInt64();
            facts.auctions = std::uint32_t(listings);
            if (listings)
                report.lines.push_back(Trinity::StringFormat("{} auction listing(s) are owned by pool characters; settle them first", listings));
        }
    }

    // Guild gold the character holds or owes goes with the recycled guid, so it must already be back in the bank.
    facts.debtsAnswered = true;
    for (Target const& target : plan.targets)
    {
        switch (ReadGuildGoldDebt(target.guid))
        {
            case GuildGoldDebt::Unknown:
                facts.debtsAnswered = false;
                report.lines.push_back(Trinity::StringFormat("the guild gold of pool character {} ({}) could not be read", target.name, target.guid));
                break;
            case GuildGoldDebt::Owed:
                if (!facts.guildDebts)
                    report.lines.push_back(Trinity::StringFormat(
                        "pool character {} ({}) still holds guild gold the refund pass has not returned", target.name, target.guid));
                ++facts.guildDebts;
                break;
            case GuildGoldDebt::Clear:
                break;
        }
    }

    std::string guildWhy;
    bool guildsUnanswered = false;
    facts.guildsAnswered = true;
    if (!CheckGuilds(plan.targets, scope, guildWhy, &guildsUnanswered))
    {
        if (guildsUnanswered)
            facts.guildsAnswered = false;
        else
            facts.guildOutsider = true;
        report.lines.push_back(guildWhy);
    }

    // `confirm` writes the pause latch before the first deletion: without the column the purge would delete into a pool
    // that could refill on the next restart.
    facts.pauseWritable = true;
    if (confirm)
    {
        if (!EnsureStateTable() || !TbCharStore::HasColumns(kStateTable, { "pool_name", "pool_paused" }))
        {
            facts.pauseWritable = false;
            report.lines.push_back(Trinity::StringFormat(
                "the pool pause cannot be stored: `{}` has no pause column; apply forever/sql/characters/2026_12_10_00_tb_pool_pause.sql",
                kStateTable));
        }
    }

    report.targets = std::uint32_t(plan.targets.size());
    report.claimed = plan.claimed;
    report.kept = plan.kept;
    facts.targets = report.targets;
    facts.claimed = plan.claimed;

    char const* reason = nullptr;
    if (world::DecidePoolPurge(facts, &reason) != world::PoolPurgeVerdict::Clear)
    {
        if (report.lines.empty() && reason)
            report.lines.push_back(reason);
        return false;
    }
    report.clear = true;
    return true;
}

} // namespace

PairsFixReport FixPairs(bool dryRun)
{
    PairsFixReport report;
    report.dryRun = dryRun;
    auto fail = [&](std::string const& message)
    {
        report.message = message;
        TC_LOG_ERROR("tortoisebots", "TortoiseBots: pool pairs fix: {}", message);
        return report;
    };
    if (!Enabled())
        return fail("the pool is off (TortoiseBots.Pool.Enable = 0, or its tables are missing)");
    if (Active() || !PoolAvailable())
        return fail("a pool reset is in progress or failed: wait for it to finish (or restart the server)");
    if (Creating())
        return fail("a pool creation is running: wait for it to finish before repairing pairs");
    if (!dryRun && !CreatePerMinute())
        return fail("TortoiseBots.Pool.CreatePerMinute is 0, so the repaired bots could not be re-created");

    std::vector<Account> const accounts = Accounts();
    std::map<std::uint32_t, std::string> usernames;
    for (Account const& account : accounts)
        if (account.id && pool::CheckAccount(account) == world::PoolAccountCheck::Trusted)
            usernames[account.id] = account.username;

    std::vector<Character> ready;
    std::set<std::uint32_t> accountIds;
    for (Character const& character : Characters())
    {
        if (character.state != world::PoolRowState::Ready)
            continue;
        if (!character.guid || !character.accountId || character.name.empty() || !usernames.count(character.accountId))
        {
            return fail(Trinity::StringFormat("a ready pool row ({}) could not be proven the pool's: nothing was changed", character.name));
        }
        ready.push_back(character);
        accountIds.insert(character.accountId);
    }

    std::vector<MemberRow> accountCharacters;
    bool charactersAnswered = false;
    ReadPoolAccountCharacters(accountIds, accountCharacters, charactersAnswered);
    if (!charactersAnswered && !accountIds.empty())
        return fail("the characters database did not answer which characters the pool's accounts hold");
    if (accountIds.empty())
        charactersAnswered = true;
    if (!charactersAnswered)
        return fail("the characters database did not answer which characters the pool's accounts hold");
    std::map<std::uint64_t, MemberRow const*> byGuid;
    for (MemberRow const& row : accountCharacters)
        byGuid[row.guid] = &row;

    std::vector<Target> targets;
    std::map<std::uint32_t, std::uint32_t> badByPair;
    std::map<std::uint32_t, std::uint32_t> targetsByPair;
    for (Character const& character : ready)
    {
        auto const found = byGuid.find(character.guid);
        if (found == byGuid.end() || found->second->accountId != character.accountId || found->second->name != character.name)
            return fail(Trinity::StringFormat("pool character {} ({}) is not in the characters table on its pool account: nothing was changed",
                character.name, character.guid));
        MemberRow const& row = *found->second;
        ++report.scanned;
        if (world::IsForeverPair(row.race, row.klass))
            continue;
        ++report.bad;
        std::uint32_t const pairKey = (std::uint32_t(row.race) << 8) | row.klass;
        ++badByPair[pairKey];
        bool skipFailed = false;
        std::string skip = PairsFixSkipReason(character.accountId, character.guid, skipFailed);
        if (!skipFailed && skip.empty())
        {
            // The core's deletion leaves `auctionhouse` rows behind, so a bot with a live listing waits for a
            // later run (listings expire); the others are repaired now instead of the whole run stopping.
            std::uint64_t listings = 0;
            bool answered = false;
            if (!OwnsAuctions(character.guid, listings, answered) || !answered)
                return fail(Trinity::StringFormat("pool character {} ({}): the auction query failed: nothing was changed",
                    character.name, character.guid));
            if (listings)
                skip = Trinity::StringFormat("owns {} live auction listing(s); run the fix again after they end", listings);
        }
        if (skipFailed)
            return fail(Trinity::StringFormat("pool character {} ({}): {}: nothing was changed", character.name, character.guid, skip));
        if (!skip.empty())
        {
            ++report.skipped;
            std::string const line = Trinity::StringFormat("skip {} (guid {}): {} {}", character.name, character.guid,
                PairLabel(row.race, row.klass), skip);
            report.lines.push_back(line);
            TC_LOG_INFO("tortoisebots", "TortoiseBots: pool pairs fix: {}", line);
            continue;
        }
        Target target;
        target.guid = character.guid;
        target.accountId = character.accountId;
        target.name = character.name;
        target.username = usernames[character.accountId];
        targets.push_back(std::move(target));
        ++targetsByPair[pairKey];
        report.lines.push_back(Trinity::StringFormat("{} {} (guid {}): {} -> repair",
            dryRun ? "would repair" : "repair", character.name, character.guid, PairLabel(row.race, row.klass)));
    }

    for (auto const& [pairKey, count] : badByPair)
    {
        std::uint8_t const race = std::uint8_t(pairKey >> 8);
        std::uint8_t const klass = std::uint8_t(pairKey & 0xff);
        std::uint32_t const repairing = targetsByPair.count(pairKey) ? targetsByPair[pairKey] : 0;
        report.pairLines.push_back(Trinity::StringFormat("{}: {} bot(s) ({} to repair, {} skipped)",
            PairLabel(race, klass), count, repairing, count - repairing));
    }
    report.targets = static_cast<std::uint32_t>(targets.size());

    if (dryRun)
    {
        report.ok = true;
        report.summary = Trinity::StringFormat(
            "pairs fix dry run: {} pool character(s) scanned, {} with a pair Forever does not offer, {} to repair, {} skipped; total {}",
            report.scanned, report.bad, report.targets, report.skipped, report.bad);
        TC_LOG_INFO("tortoisebots", "TortoiseBots: {}", report.summary);
        return report;
    }

    if (targets.empty())
    {
        report.ok = true;
        report.summary = Trinity::StringFormat(
            "pairs fix: {} pool character(s) scanned, {} with a pair Forever does not offer, 0 to repair, {} skipped; nothing to repair",
            report.scanned, report.bad, report.skipped);
        TC_LOG_INFO("tortoisebots", "TortoiseBots: {}", report.summary);
        return report;
    }

    // The same auction guard as the reset: the core's character deletion leaves `auctionhouse` rows behind.
    {
        std::vector<std::uint64_t> guids;
        for (Target const& target : targets)
            guids.push_back(target.guid);
        QueryResult result = TbCharStore::Query(Trinity::StringFormat(
            "SELECT COUNT(*) FROM `auctionhouse` WHERE `owner` IN ({})", IdList(guids)));
        if (!result)
            return fail("the auction preflight query failed; nothing was changed");
        std::uint64_t const listings = result->Fetch()[0].GetUInt64();
        if (listings)
            return fail(Trinity::StringFormat(
                "{} auction listing(s) are owned by the bots to repair and the repair does not settle them; nothing was changed", listings));
    }

    State& s = Get();
    ResetState(s);
    s.mode = State::Mode::PairsFix;
    s.targets = std::move(targets);
    s.maintenance = true;
    s.phase = Phase::Planning;
    s.next = 0;
    s.stallMs = 0;
    report.ok = true;
    report.started = true;
    report.summary = Trinity::StringFormat(
        "pairs fix started: {} pool character(s) to delete and re-create with valid pairs, one per world tick; {} skipped",
        report.targets, report.skipped);
    TC_LOG_INFO("tortoisebots", "TortoiseBots: {}", report.summary);
    return report;
}

void PlanAtStartup(std::string const& configuredValue)
{
    State& s = Get();
    ResetState(s);
    s.setting = ParsePoolResetSetting(configuredValue);

    if (s.setting.mode == PoolResetMode::Off)
    {
        TC_LOG_INFO("tortoisebots", "TortoiseBots: random pool reset off");
        return;
    }

    std::string failure;
    if (s.setting.mode == PoolResetMode::Invalid)
    {
        failure = s.setting.error;
        Abort(failure);
        return;
    }

    if (!pool::Enabled())
    {
        TC_LOG_INFO("tortoisebots", "TortoiseBots: random pool reset skipped: the pool is off (TortoiseBots.Pool.Enable = 0, or its tables are missing)");
        return;
    }

    if (!EnsureStateTable())
    {
        failure = Trinity::StringFormat("`{}` is missing and could not be created; apply forever/sql/characters/2026_11_23_03_tb_pool_state.sql", kStateTable);
        Abort(failure);
        return;
    }

    // A purge retires the pool; the reset must not refill it on the next start before an admin runs `.tb pool start`.
    if (PurgePaused())
    {
        TC_LOG_INFO("tortoisebots", "TortoiseBots: random pool reset skipped: the pool is paused after a purge (`.tb pool start` clears the pause)");
        return;
    }

    std::string applied;
    s.haveApplied = LoadAppliedGeneration(applied);
    s.applied = applied;
    if (!s.haveApplied)
    {
        failure = "the applied generation could not be read";
        Abort(failure);
        return;
    }

    world::PoolResetPlanFacts plan;
    plan.settingOff = false;
    plan.settingInvalid = false;
    plan.poolEnabled = true;
    plan.refillPossible = CreatePerMinute() > 0;
    plan.stateAnswered = true;
    plan.generationPending = ShouldResetForGeneration(s.setting, applied);
    plan.targetsAnswered = true;

    if (!plan.generationPending)
    {
        TC_LOG_INFO("tortoisebots", "TortoiseBots: random pool generation '{}' already applied; reset skipped", applied);
        return;
    }

    if (!plan.refillPossible)
    {
        failure = "TortoiseBots.Pool.CreatePerMinute is 0, so a reset could not refill the pool";
        Abort(failure);
        return;
    }

    // Snapshot: only ready rows. A ready row always names a character; a row that does not is a broken registry and
    // stops the reset (nothing is guessed).
    std::set<std::uint32_t> accountIds;
    for (Character const& character : Characters())
    {
        if (character.state != world::PoolRowState::Ready || ClaimLifecycle::Instance().IsClaimed(std::uint32_t(character.guid)))
            continue;
        if (!character.guid || !character.accountId || character.name.empty())
        {
            failure = Trinity::StringFormat("pool row {} is ready but names no character or account", character.name);
            Abort(failure);
            return;
        }
        Target target;
        target.guid = character.guid;
        target.accountId = character.accountId;
        target.name = character.name;
        s.targets.push_back(std::move(target));
        accountIds.insert(s.targets.back().accountId);
    }

    // Every ready row must be in the snapshot. A ready row whose account the module cannot prove (the auth database did
    // not answer, a stale row) is not a target; recording the generation while it exists would burn the token without
    // resetting the pool. Fail closed: nothing is deleted and the next start plans again.
    std::size_t readyRows = 0;
    for (Character const& row : ReadRows().characters)
        if (row.state == world::PoolRowState::Ready && !ClaimLifecycle::Instance().IsClaimed(std::uint32_t(row.guid)))
            ++readyRows;
    if (readyRows != s.targets.size())
    {
        failure = Trinity::StringFormat("the pool registry holds {} ready row(s) but only {} could be proven the pool's (a stale row, or the auth database did not answer); reset aborted",
            std::uint32_t(readyRows), std::uint32_t(s.targets.size()));
        plan.accountsTrusted = false;
        Abort(failure);
        return;
    }

    // Every account is re-proved from the account manager, and its username is kept for the per-delete re-check.
    std::vector<Account> const accounts = Accounts();
    for (Target& target : s.targets)
    {
        auto const account = std::find_if(accounts.begin(), accounts.end(),
            [&](Account const& row) { return row.id == target.accountId; });
        if (account != accounts.end())
            target.username = account->username;
    }
    for (std::uint32_t const accountId : accountIds)
    {
        Account row;
        bool haveRow = false;
        for (Account const& account : accounts)
        {
            if (account.id == accountId)
            {
                row = account;
                haveRow = true;
                break;
            }
        }
        if (!haveRow || pool::CheckAccount(row) != world::PoolAccountCheck::Trusted)
        {
            failure = Trinity::StringFormat("target account #{} is no longer the pool's ({}); nothing is deleted",
                accountId, haveRow ? world::PoolAccountCheckText(pool::CheckAccount(row)) : "its row is gone");
            plan.accountsTrusted = false;
            Abort(failure);
            return;
        }
    }
    plan.accountsTrusted = true;

    PoolScope const scope = ScopeOfPool();

    // The characters table is the authority for what exists on the pool's accounts: targets must still be there, on
    // their own account, and everything else is kept.
    std::vector<MemberRow> accountCharacters;
    bool charactersAnswered = false;
    ReadPoolAccountCharacters(scope.accounts, accountCharacters, charactersAnswered);
    if (!charactersAnswered && !scope.accounts.empty())
    {
        // A null result may be an empty table; a COUNT of the same accounts separates them.
        std::uint64_t count = 0;
        if (!TbPoolDb::CharactersOnAccounts(scope.accounts, count) || count != 0)
        {
            plan.targetsAnswered = false;
            failure = "the characters database did not answer which characters the pool's accounts hold";
            Abort(failure);
            return;
        }
        charactersAnswered = true;
    }
    if (!charactersAnswered)
    {
        plan.targetsAnswered = false;
        failure = "the characters database did not answer which characters the pool's accounts hold";
        Abort(failure);
        return;
    }

    std::set<std::uint64_t> targetGuids;
    for (Target const& target : s.targets)
        targetGuids.insert(target.guid);
    std::set<std::uint64_t> accountCharacterGuids;
    for (MemberRow const& row : accountCharacters)
    {
        accountCharacterGuids.insert(row.guid);
        if (targetGuids.count(row.guid))
        {
            Target const& target = *std::find_if(s.targets.begin(), s.targets.end(),
                [&](Target const& candidate) { return candidate.guid == row.guid; });
            if (row.accountId != target.accountId || row.name != target.name)
            {
                plan.targetsAnswered = false;
                failure = Trinity::StringFormat("character {} ({}) is not on its pool account #{} any more (the database says {} on #{}); reset aborted",
                    target.name, target.guid, target.accountId, row.name, row.accountId);
                Abort(failure);
                return;
            }
        }
    }
    for (Target const& target : s.targets)
    {
        if (!accountCharacterGuids.count(target.guid))
        {
            plan.targetsAnswered = false;
            failure = Trinity::StringFormat("pool character {} ({}) is not in the characters table; reset aborted", target.name, target.guid);
            Abort(failure);
            return;
        }
    }
    for (MemberRow const& row : accountCharacters)
    {
        if (targetGuids.count(row.guid))
            continue;
        ++s.kept;
        if (s.keptNames.size() < 8)
            s.keptNames.push_back(row.name);
    }

    // A human session on a target's account stops it before anything is deleted.
    plan.noHumanSession = true;
    for (std::uint32_t const accountId : accountIds)
    {
        if (WorldSession* session = sWorld->FindSession(accountId))
        {
            if (!session->IsBot())
            {
                plan.noHumanSession = false;
                failure = Trinity::StringFormat("account #{} carries a session that is not a headless bot; human sessions are never deleted", accountId);
                Abort(failure);
                return;
            }
        }
    }

    // Auctions: the core deletion leaves them, so a target that owns one refuses the whole reset.
    plan.noAuctions = true;
    if (!s.targets.empty())
    {
        std::vector<std::uint64_t> guids;
        for (Target const& target : s.targets)
            guids.push_back(target.guid);
        QueryResult result = TbCharStore::Query(Trinity::StringFormat(
            "SELECT COUNT(*) FROM `auctionhouse` WHERE `owner` IN ({})", IdList(guids)));
        if (!result)
        {
            plan.noAuctions = false;
            failure = "the auction preflight query failed";
            Abort(failure);
            return;
        }
        std::uint64_t const listings = result->Fetch()[0].GetUInt64();
        if (listings)
        {
            plan.noAuctions = false;
            failure = Trinity::StringFormat("{} auction listing(s) are owned by pool characters and the reset does not settle them; reset aborted", listings);
            Abort(failure);
            return;
        }
    }

    std::string guildWhy;
    plan.guildsClear = CheckGuilds(s.targets, scope, guildWhy);
    if (!plan.guildsClear)
    {
        Abort(guildWhy);
        return;
    }

    char const* reason = nullptr;
    if (world::DecidePoolResetPlan(plan, &reason) != world::PoolResetPlanAction::Schedule)
    {
        Abort(reason ? reason : "the plan was refused");
        return;
    }

    s.maintenance = true;
    s.phase = Phase::Planning;
    s.stallMs = 0;
    std::string const generation = s.setting.mode == PoolResetMode::Once
        ? "'" + s.setting.token + "'"
        : std::string("(always)");
    TC_LOG_INFO("tortoisebots", "TortoiseBots: random pool generation {}; reset scheduled for {} characters on {} managed accounts",
        generation, std::uint32_t(s.targets.size()), std::uint32_t(accountIds.size()));
}

void Update(std::uint32_t diff)
{
    State& s = Get();
    switch (s.phase)
    {
        case Phase::Planning:
        {
            std::string why;
            bool busy = false;
            if (!Drain(s, why, busy))
            {
                Fail(why);
                return;
            }
            if (busy)
            {
                s.stallMs += diff;
                if (s.stallMs >= kDrainTimeoutMs)
                    Fail("pool sessions did not close within 120 seconds");
                return;
            }
            s.stallMs = 0;
            s.phase = Phase::Deleting;
            s.next = 0;
            TC_LOG_INFO("tortoisebots", "TortoiseBots: random pool reset: {} character(s) to delete, one per world tick",
                std::uint32_t(s.targets.size()));
            return;
        }

        case Phase::Deleting:
        {
            if (s.next >= s.targets.size())
            {
                s.phase = Phase::Verifying;
                s.stallMs = 0;
                return;
            }
            std::string why;
            switch (DeleteOne(s, ScopeOfPool(), why))
            {
                case Step::Stop:
                    Fail(why);
                    return;
                case Step::Waiting:
                    s.stallMs += diff;
                    if (s.stallMs >= kDeleteStallTimeoutMs)
                        Fail(Trinity::StringFormat("character {} ({}) stayed busy for 120 seconds",
                            s.targets[s.next].name, s.targets[s.next].guid));
                    return;
                case Step::Skipped:
                case Step::Deleted:
                    break;
            }
            s.stallMs = 0;
            if (s.next % kProgressEvery == 0 || s.next >= s.targets.size())
                TC_LOG_INFO("tortoisebots", "TortoiseBots: random pool reset progress: {}/{} characters deleted",
                    std::uint32_t(s.next), std::uint32_t(s.targets.size()));
            if (s.next >= s.targets.size())
            {
                s.phase = Phase::Verifying;
                s.stallMs = 0;
            }
            return;
        }

        case Phase::Verifying:
        {
            std::vector<std::uint64_t> guids;
            for (Target const& target : s.targets)
                guids.push_back(target.guid);
            std::uint64_t remaining = 0;
            if (!CountCharacters(guids, remaining))
            {
                s.stallMs += diff;
                if (s.stallMs < kVerifyTimeoutMs)
                    return;
                Fail("the characters database did not answer the verification");
                return;
            }
            // Rows left in the registry would mean a deletion that did not finish; the character count is the authority.
            std::size_t rowsLeft = 0;
            for (Character const& row : ReadRows().characters)
                if (row.guid && std::find(guids.begin(), guids.end(), row.guid) != guids.end())
                    ++rowsLeft;
            if (remaining || rowsLeft)
            {
                s.stallMs += diff;
                if (s.stallMs < kVerifyTimeoutMs)
                    return;
                Fail(Trinity::StringFormat("{} of {} pool character(s) and {} registry row(s) remain after deletion",
                    remaining, std::uint32_t(s.targets.size()), std::uint32_t(rowsLeft)));
                return;
            }
            s.stallMs = 0;
            if (s.mode == State::Mode::Purge)
                TC_LOG_INFO("tortoisebots", "TortoiseBots: pool purge verified: {} of {} pool characters remain; {} character(s) on pool accounts kept (not pool rows)",
                    std::uint32_t(remaining), std::uint32_t(s.targets.size()), s.kept);
            else
                TC_LOG_INFO("tortoisebots", "TortoiseBots: random pool reset verified: {} of {} pool characters remain; {} character(s) on pool accounts kept (not pool rows)",
                    std::uint32_t(remaining), std::uint32_t(s.targets.size()), s.kept);
            if (!s.keptNames.empty())
            {
                std::string names;
                for (std::size_t i = 0; i < s.keptNames.size(); ++i)
                    names += (i ? ", " : "") + s.keptNames[i];
                TC_LOG_INFO("tortoisebots", "TortoiseBots: random pool reset kept {} character(s) that are not pool rows: {}",
                    s.kept, names);
            }
            s.phase = Phase::Rebuilding;
            return;
        }

        case Phase::Rebuilding:
        {
            if (s.mode == State::Mode::PairsFix)
            {
                FinishPairsFix(s);
                return;
            }
            // A purge retires the pool: no generation and no refill, and the pause latch stored at confirm keeps the next
            // start from rebuilding it.
            if (s.mode == State::Mode::Purge)
            {
                lineage::store::Reset();
                Invalidate();
                s.phase = Phase::Complete;
                s.maintenance = false;
                TC_LOG_INFO("tortoisebots", "TortoiseBots: pool purge complete: {} character(s) deleted; the pool stays paused until `.tb pool start`",
                    std::uint32_t(s.targets.size()));
                return;
            }
            if (!ApplyGeneration(s.setting))
            {
                Fail("the applied generation could not be recorded");
                return;
            }
            if (s.setting.mode == PoolResetMode::Once)
                s.applied = s.setting.token;
            // The new world has no lineage history: the rows and their memory go with the pool's characters.
            lineage::store::Reset();
            Invalidate();
            s.phase = Phase::Complete;
            s.maintenance = false;
            if (s.setting.mode == PoolResetMode::Once)
                TC_LOG_INFO("tortoisebots", "TortoiseBots: random pool generation '{}' applied; pool rebuild starts now", s.setting.token);
            else
                TC_LOG_INFO("tortoisebots", "TortoiseBots: random pool reset complete (development 'always' mode); pool rebuild starts now");
            if (Enabled() && CreatePerMinute() > 0)
            {
                CreateStart const start = StartCreate(MaxCharacters());
                if (!start.started)
                    TC_LOG_WARN("tortoisebots", "TortoiseBots: the pool refill did not start: {}", start.message);
            }
            return;
        }

        case Phase::Disabled:
        case Phase::Complete:
        case Phase::Failed:
            return;
    }
}

void Shutdown()
{
    ResetState(Get());
    s_pauseKnown = false;
    s_pausePaused = false;
}

bool Active()
{
    Phase const phase = Get().phase;
    return phase == Phase::Planning || phase == Phase::Deleting || phase == Phase::Verifying || phase == Phase::Rebuilding;
}

bool PoolAvailable()
{
    // A refusal before maintenance never pauses the pool; a failure after it keeps maintenance on until a restart.
    return !Get().maintenance;
}

std::string StatusLine()
{
    State& s = Get();
    return Trinity::StringFormat("reset={} phase={} targets={} applied={}",
        SettingText(s.setting), PhaseText(s.phase), std::uint32_t(s.targets.size()), s.applied);
}

PurgeReport PreviewPurge()
{
    PurgePlan plan;
    PurgeReport report;
    if (!BuildPurgePlan(plan, false, report))
        return report;
    report.lines.push_back(Trinity::StringFormat(
        "purge preview: {} pool character(s) would be deleted, one per world tick; {} character(s) on those accounts are kept "
        "(not pool rows); accounts and player characters are never touched. The pool stays paused until `.tb pool start`.",
        std::uint32_t(plan.targets.size()), plan.kept));
    return report;
}

PurgeReport StartPurge()
{
    PurgePlan plan;
    PurgeReport report;
    if (!BuildPurgePlan(plan, true, report))
        return report;

    // Stored before the first deletion: a crash mid-purge then restarts into a paused pool, never a refilled one.
    std::string why;
    if (!WritePauseLatch(true, why))
    {
        report.clear = false;
        report.lines.push_back("the purge did not start: " + why);
        return report;
    }

    State& s = Get();
    ResetState(s);
    s.mode = State::Mode::Purge;
    s.targets = std::move(plan.targets);
    s.kept = plan.kept;
    s.keptNames = plan.keptNames;
    s.maintenance = true;
    s.phase = Phase::Planning;
    s.next = 0;
    s.stallMs = 0;
    report.clear = true;
    report.started = true;
    report.targets = std::uint32_t(s.targets.size());
    TC_LOG_INFO("tortoisebots", "TortoiseBots: pool purge: {} character(s) to delete, one per world tick; the pool stays paused until `.tb pool start`",
        std::uint32_t(s.targets.size()));
    return report;
}

bool PurgePaused()
{
    if (!s_pauseKnown)
    {
        world::PoolPauseLatch const latch = ReadPauseLatch();
        if (latch == world::PoolPauseLatch::Unreadable)
            TC_LOG_ERROR("tortoisebots", "TortoiseBots: the pool pause could not be read: the pool stays paused until `.tb pool start` or a restart");
        s_pausePaused = world::PoolPurgeBlocksStart(latch);   // a missing column or a clear row starts; an unreadable one fails closed
        s_pauseKnown = true;
    }
    return s_pausePaused;
}

bool ClearPurgePause(std::string& why)
{
    return WritePauseLatch(false, why);
}

} // namespace Reset
} // namespace pool
} // namespace TortoiseBots

#else

namespace TortoiseBots
{
namespace pool
{
namespace Reset
{

void PlanAtStartup(std::string const& /*configuredValue*/)
{
    TC_LOG_INFO("tortoisebots", "TortoiseBots: random pool reset off (the bot engine is not built in: TORTOISEBOTS_SLICE1 is off)");
}

void Update(std::uint32_t /*diff*/) {}
void Shutdown() {}
bool PoolAvailable() { return true; }
bool Active() { return false; }
std::string StatusLine() { return "reset=off phase=disabled targets=0 applied="; }

PurgeReport PreviewPurge()
{
    PurgeReport report;
    report.lines.push_back("the bot engine is not built in (TORTOISEBOTS_SLICE1 is off): the pool has nothing to purge");
    return report;
}

PurgeReport StartPurge()
{
    return PreviewPurge();
}

bool PurgePaused() { return false; }
bool ClearPurgePause(std::string& /*why*/) { return true; }

PairsFixReport FixPairs(bool dryRun)
{
    PairsFixReport report;
    report.dryRun = dryRun;
    report.message = "the bot engine is not built in (TORTOISEBOTS_SLICE1 is off): the pool has nothing to repair";
    return report;
}

} // namespace Reset
} // namespace pool
} // namespace TortoiseBots

#endif
