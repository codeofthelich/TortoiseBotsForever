// Clamp existing pool bots' carried gold to the starting-purse curve's upper bound (see TbPoolPurse.h).
#include "host/pool/TbPoolPurse.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "host/TbCoreGlue.h"
#include "host/TbCharStore.h"
#include "host/TbHostAhBotSeller.h"
#include "host/hire/TbHireAccounts.h"
#include "host/pool/TbPoolRegistry.h"

#include "AccountMgr.h"
#include "DatabaseEnv.h"
#include "Log.h"
#include "ObjectGuid.h"
#include "Player.h"
#include "StringFormat.h"
#include "TbBotMgr.h"
#include "World.h"
#include "WorldSession.h"

#include "ai/playerbot/policy/world/PoolPurseFixPolicy.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "runtime/ClaimLifecycle.h"
#include "runtime/HireLifecycle.h"
#include "runtime/PoolSpawnPolicy.h"
#include "runtime/policy/ah/AhBotSellerAccountPolicy.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace pool
{
namespace
{

std::string MoneyText(std::uint64_t copper)
{
    std::uint64_t const gold = copper / 10000;
    std::uint64_t const rem = copper % 10000;
    std::uint64_t const silver = rem / 100;
    std::uint64_t const left = rem % 100;
    if (gold)
        return Trinity::StringFormat("{}g {}s {}c", gold, silver, left);
    if (silver)
        return Trinity::StringFormat("{}s {}c", silver, left);
    return Trinity::StringFormat("{}c", left);
}

ObjectGuid PlayerGuid(std::uint64_t guid)
{
    return ObjectGuid::Create<HighGuid::Player>(static_cast<std::uint32_t>(guid));
}

bool IsSystemAccount(std::uint32_t accountId, ObjectGuid const& guid)
{
    if (tbhost::ahbot::Seller::Instance().AccountId() == accountId)
        return true;
    if (tbhost::ahbot::Seller::Instance().IsSeller(guid))
        return true;
    std::string accountName;
    if (AccountMgr::GetName(accountId, accountName) &&
        ai::SellerAccountNameEquals(accountName, sPlayerbotAIConfig.ahBotAccountName))
        return true;
    return false;
}

struct CharacterRow
{
    bool found = false;
    std::uint32_t accountId = 0;
    std::string name;
    std::uint32_t level = 1;
    std::uint64_t money = 0;
};

// `characters` is the core's table, always present. The COUNT tells a missing row apart from a failed read.
bool ReadCharacterRow(std::uint64_t guid, CharacterRow& row)
{
    QueryResult count = TbCharStore::Query("SELECT COUNT(*) FROM `characters` WHERE `guid` = " + std::to_string(guid));
    if (!count)
        return false;
    if (count->Fetch()[0].GetUInt64() == 0)
        return true;
    QueryResult result = TbCharStore::Query("SELECT `account`, `name`, `level`, `money` FROM `characters` WHERE `guid` = "
        + std::to_string(guid) + " LIMIT 1");
    if (!result)
        return false;
    Field* fields = result->Fetch();
    row.found = true;
    row.accountId = fields[0].GetUInt32();
    row.name = fields[1].GetString();
    row.level = fields[2].GetUInt8();
    row.money = fields[3].GetUInt64();
    return true;
}

struct Target
{
    std::uint64_t guid = 0;
    std::string name;
    std::uint32_t level = 1;
    std::uint64_t money = 0;
    world::PoolPurseFixDecision decision;
};

} // namespace

PurseFixReport FixPurses(bool dryRun)
{
    PurseFixReport report;
    report.dryRun = dryRun;
    if (!Enabled())
    {
        report.message = "the pool is off (TortoiseBots.Pool.Enable = 0, or its tables are missing)";
        return report;
    }

    std::vector<StartingPursePoint> const curve = StartingPurseCurveFromText(sPlayerbotAIConfig.poolStartingPurseCurve);
    std::uint32_t const spread = sPlayerbotAIConfig.poolStartingPurseSpreadPercent;

    std::unordered_set<std::uint32_t> trustedAccounts;
    for (Account const& account : Accounts())
        trustedAccounts.insert(account.id);

    std::vector<Target> targets;
    for (Character const& character : Characters())
    {
        if (!character.guid)
            continue;
        ++report.scanned;
        if (!trustedAccounts.count(character.accountId))
        {
            ++report.skipped;
            continue;
        }
        ObjectGuid const guid = PlayerGuid(character.guid);
        bool const claimed = ClaimLifecycle::Instance().IsClaimed(static_cast<std::uint32_t>(character.guid));
        bool const hired = hire::IsHireAccount(character.accountId) || HireLifecycle::Instance().IsHired(guid);
        Player* const bot = BotMgr::Instance().FindBot(guid);
        bool const owned = BotMgr::Instance().IsOwnedBot(guid) ||
            (bot && !BotMgr::Instance().MasterOf(guid).IsEmpty());
        bool const systemAccount = IsSystemAccount(character.accountId, guid);
        WorldSession* const session = sWorld->FindSession(character.accountId);
        bool const humanSession = session && !session->IsBot();

        CharacterRow row;
        if (!ReadCharacterRow(character.guid, row))
        {
            report.message = "the characters database did not answer for pool character " + character.name;
            return report;
        }
        if (!row.found || row.accountId != character.accountId || row.name != character.name)
        {
            if (row.found)
                Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_WARN,
                    "TortoiseBots: pool purse fix: pool row {} ({}) no longer matches the characters table (account {} vs {}, name {} vs {}); left alone",
                    character.name, character.guid, character.accountId, row.accountId, character.name, row.name);
            ++report.skipped;
            continue;
        }

        world::PoolPurseFixFacts facts;
        facts.poolCharacter = true;
        facts.claimed = claimed;
        facts.hired = hired;
        facts.owned = owned || humanSession;
        facts.systemAccount = systemAccount;
        facts.level = row.level;
        facts.money = row.money;
        world::PoolPurseFixDecision const decision = world::DecidePoolPurseFix(facts, curve, spread);
        if (!decision.eligible)
        {
            ++report.skipped;
            continue;
        }
        if (!decision.clamp)
        {
            ++report.withinBound;
            continue;
        }
        Target target;
        target.guid = character.guid;
        target.name = row.name;
        target.level = row.level;
        target.money = row.money;
        target.decision = decision;
        targets.push_back(std::move(target));
    }

    for (Target const& target : targets)
    {
        std::string const line = Trinity::StringFormat("{}: {} (guid {}, level {}): {} -> {} (removed {})",
            dryRun ? "would clamp" : "clamped", target.name, target.guid, target.level,
            MoneyText(target.money), MoneyText(target.decision.newMoney), MoneyText(target.decision.removedCopper));
        report.lines.push_back(line);
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO,
            "TortoiseBots: pool purse fix {}: {} ({}, level {}): {} -> {} copper (removed {} copper)",
            dryRun ? "dry run" : "applied", target.name, target.guid, target.level,
            target.money, target.decision.newMoney, target.decision.removedCopper);
        if (dryRun)
            continue;

        TbCharStore::Execute("UPDATE `characters` SET `money` = " + std::to_string(target.decision.newMoney)
            + " WHERE `guid` = " + std::to_string(target.guid));
        if (Player* bot = BotMgr::Instance().FindBot(PlayerGuid(target.guid)))
            bot->SetMoney(target.decision.newMoney);
        ++report.clamped;
        report.removedCopper += target.decision.removedCopper;
    }
    if (dryRun)
    {
        report.clamped = static_cast<std::uint32_t>(targets.size());
        report.removedCopper = 0;
        for (Target const& target : targets)
            report.removedCopper += target.decision.removedCopper;
    }

    report.summary = Trinity::StringFormat("{}: {} pool character(s) scanned, {} {}, {} skipped, {} within the curve; total {} {}",
        dryRun ? "pool purse fix dry run" : "pool purse fix",
        report.scanned,
        dryRun ? static_cast<std::uint32_t>(targets.size()) : report.clamped,
        dryRun ? "would be clamped" : "clamped",
        report.skipped,
        report.withinBound,
        dryRun ? "that would be removed" : "removed",
        MoneyText(report.removedCopper));
    Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: {}", report.summary);
    report.ok = true;
    return report;
}

} // namespace pool
} // namespace TortoiseBots

#else

namespace TortoiseBots
{
namespace pool
{

PurseFixReport FixPurses(bool dryRun)
{
    PurseFixReport report;
    report.dryRun = dryRun;
    report.message = "the bot engine is not built in (TORTOISEBOTS_SLICE1 is off): the pool has nothing to fix";
    return report;
}

} // namespace pool
} // namespace TortoiseBots

#endif
