// Pool bot spawn (owner's design, Oct 2026): the start level and the one-time gear kit of a fresh pool bot.
#include "host/TbCoreGlue.h"
#include "host/pool/TbPoolSpawn.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "TbBotMgr.h"
#include "host/TbCharStore.h"
#include "host/TbEngineBrain.h"
#include "host/gear/TbGearGen.h"
#include "host/pool/TbPoolLineageStore.h"

// PlayerbotAIConfig.h is a legacy header: on ForeverCore the names it uses come from this prelude, which replaces the
// core's `sLog`, so the lines below log through Log::instance() as TbCompat_W2.h does.

#include "Config.h"
#include "Log.h"
#include "Player.h"
#include "Random.h"

#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/RandomBotFacade.h"
#include "runtime/ClaimLifecycle.h"
#include "runtime/GearSeedMixPolicy.h"
#include "runtime/PoolBotHealthPolicy.h"
#include "runtime/PoolSpawnPolicy.h"
#include "runtime/ReplacedGear.h"

#include <cstdint>
#include <ctime>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace TortoiseBots
{
namespace poolspawn
{
namespace
{
char const* const kKeySeed = "TortoiseBots.Pool.GearOnCreate";
char const* const kTable = "tortoise_bots_player_flag";
char const* const kFlag = "pool-spawn";

// Same DDL as forever/sql/characters/2026_11_24_10_tb_player_flag.sql (the add-on hint's store): one CREATE IF NOT
// EXISTS, so a server whose database user may create tables needs no migration applied by hand.
char const* const kCreate =
    "CREATE TABLE IF NOT EXISTS `tortoise_bots_player_flag` ("
    "`guid` bigint unsigned NOT NULL,"
    "`flag` varchar(32) NOT NULL,"
    "`set_at` int unsigned NOT NULL DEFAULT '0',"
    "PRIMARY KEY (`guid`, `flag`)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";

enum class SpawnState : uint8_t
{
    No = 1,   // not a fresh pool bot, or the spawn already happened
    Yes = 2   // this login is the bot's spawn
};

struct State
{
    std::unordered_map<uint64_t, SpawnState> state;   // this login's answer, per character
    std::unordered_set<uint64_t> done;                // spawned during this server run
    std::unordered_set<uint64_t> scatterDue;          // the spawn login's one-shot scatter has not run yet
    bool storeReady = false;
    bool storeTried = false;
    bool storeWarned = false;
};

State& Store()
{
    static State s;
    return s;
}

bool s_seedEnabled = true;
bool s_applyingStartLevel = false;

int64_t NowSeconds()
{
    return static_cast<int64_t>(std::time(nullptr));
}

void EnsureStore()
{
    State& s = Store();
    if (!s.storeTried)
    {
        s.storeTried = true;
        TbCharStore::Execute(kCreate);
    }
    std::set<std::string> const columns = { "guid", "flag", "set_at" };
    s.storeReady = TbCharStore::HasColumns(kTable, columns);
    if (!s.storeReady && !s.storeWarned)
    {
        s.storeWarned = true;
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_WARN, "TortoiseBots: `{}` is missing or lacks columns; a pool bot's spawn is remembered for this server run only. Apply forever/sql/characters/2026_11_24_10_tb_player_flag.sql.", kTable);
    }
}

bool StoredSpawn(uint64_t key)
{
    State& s = Store();
    if (!s.storeReady)
        return false;
    QueryResult const result = TbCharStore::Query("SELECT `guid` FROM `tortoise_bots_player_flag` WHERE `guid` = " + std::to_string(key)
    + " AND `flag` = '" + kFlag + "'");
    return static_cast<bool>(result);
}

void MarkSpawned(uint64_t key)
{
    State& s = Store();
    if (s.storeReady)
        TbCharStore::Execute("INSERT IGNORE INTO `tortoise_bots_player_flag` (`guid`, `flag`, `set_at`) VALUES ("
        + std::to_string(key) + ", '" + kFlag + "', " + std::to_string(NowSeconds()) + ")");
    s.done.insert(key);
}

SpawnState Resolve(Player* bot)
{
    if (!bot)
        return SpawnState::No;

    uint64_t const key = bot->GetGUID().GetCounter();
    State& s = Store();
    if (s.done.count(key))
        return SpawnState::No;
    auto const it = s.state.find(key);
    if (it != s.state.end())
        return it->second;

    ObjectGuid const guid = bot->GetGUID();
    bool const pool = BotMgr::Instance().IsPoolBot(guid);
    bool const hasMaster = !BotMgr::Instance().MasterOf(guid).IsEmpty();
    bool const lineageAlt = pool::lineage::store::IsAlt(static_cast<std::uint32_t>(key));
    // Check the cheap facts first: StoredSpawn runs a synchronous SELECT on the world thread, and only a fresh spawn
    // subject can ever need it.
    bool const subject = PoolSpawnSubject(pool, hasMaster, lineageAlt);
    bool const spawnFlag = subject && bot->GetTotalPlayedTime() == 0 ? StoredSpawn(key) : false;
    bool configReady = engine::ConfigReady();
    if (subject && bot->GetTotalPlayedTime() == 0 && !spawnFlag && !configReady)
    {
        (void)engine::EnsureConfig();
        configReady = engine::ConfigReady();
    }
    PoolSpawnDecision const decision = DecidePoolSpawn(
        pool, hasMaster, lineageAlt, bot->GetTotalPlayedTime(), spawnFlag, configReady);
    if (decision == PoolSpawnDecision::DeferConfig)
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_WARN,
            "TortoiseBots: deferring spawn for fresh pool bot {} because aiplayerbot.conf is not loaded", bot->GetName());
    SpawnState const state = decision == PoolSpawnDecision::Spawn ? SpawnState::Yes : SpawnState::No;
    s.state.emplace(key, state);
    return state;
}
} // namespace

void LoadConfig()
{
    s_seedEnabled = sConfigMgr->GetBoolDefault(kKeySeed, true);
}

void LoadAtStartup()
{
    if (BotMgr::Instance().Enabled())
        EnsureStore();
}

void ApplyStartLevel(Player* bot)
{
    if (Resolve(bot) != SpawnState::Yes)
        return;

    SpawnLevelRange const range = NormalizeSpawnLevelRange(
        sPlayerbotAIConfig.randomBotStartLevelMin, sPlayerbotAIConfig.randomBotStartLevelMax);
    uint32 const seedLevel = range.minLevel + urand(0, range.maxLevel - range.minLevel);
    uint32 const level = bot->GetLevel();
    if (level >= seedLevel)
        return;

    s_applyingStartLevel = true;
    bot->GiveLevel(seedLevel);
    s_applyingStartLevel = false;
    Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: fresh pool bot {} spawned at level {} (start range {}-{})",
        bot->GetName(), seedLevel, range.minLevel, range.maxLevel);
}

bool ApplyingStartLevel()
{
    return s_applyingStartLevel;
}

void SeedSpawnKit(Player* bot)
{
    if (!bot || Resolve(bot) != SpawnState::Yes)
        return;

    uint64_t const key = bot->GetGUID().GetCounter();
    // The login block scatters this spawn after the kit; the marker is consumed there, so a relog never moves the bot.
    Store().scatterDue.insert(key);
    // One attempt per spawn, whatever the outcome: a bot that finds no legal item, or spawns below level 5, keeps
    // what it has and progresses on drops from there.
    Store().state[key] = SpawnState::No;

    uint32 const level = bot->GetLevel();
    // The purse belongs to the spawn alone, and the empty-purse guard keeps a re-spawn, a re-gear or a repair from
    // refilling it. It is granted before the level-5 kit gate, so a bot that spawns below 5 starts with coin too.
    if (NeedsStartingPurse(bot->GetMoney()))
    {
        std::vector<StartingPursePoint> const curve = StartingPurseCurveFromText(sPlayerbotAIConfig.poolStartingPurseCurve);
        StartingPurseRange const range = StartingPurseBounds(curve, level, sPlayerbotAIConfig.poolStartingPurseSpreadPercent);
        uint64 const money = StartingPurseCopper(range, urand(0, 100));
        bot->SetMoney(money);
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_DEBUG,
            "TortoiseBots: pool bot {} seeded with {} copper (level {}, range {}-{})",
            bot->GetName(), money, level, range.minCopper, range.maxCopper);
    }
    if (!s_seedEnabled)
    {
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: spawn kit for {} is off ({} = 0); it keeps the starter outfit",
            bot->GetName(), kKeySeed);
    }
    else if (!SpawnSeedReady(level))
    {
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: pool bot {} spawned at level {}: below level {}, it keeps the starter outfit for good",
            bot->GetName(), level, kSpawnSeedMinLevel);
    }
    else
    {
        // A fresh character's starting outfit is throwaway: the kit replaces it, and nothing of it belongs to a player.
        TortoiseBots::ThrowawayGearScope throwawayGear(bot, true);
        gear::GearSetOutcome const outcome = gear::SeedGearForTarget(bot, level);
        if (outcome.ok)
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: spawned pool bot {} at level {} with {} kit piece(s) ({} slot(s) left empty)",
                bot->GetName(), level, outcome.equipped, outcome.failed);
        else
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_WARN, "TortoiseBots: spawn kit for pool bot {} at level {} was refused ({}: {})",
                bot->GetName(), level, outcome.errorCode, outcome.errorDetail);
    }

    // The in-process mark keeps the randomize-tick backstop from re-seeding a bot that already got its kit this run;
    // characters.totaltime covers a restart (the store itself is memory only).
    if (s_seedEnabled && SpawnSeedReady(level))
        sRandomBotFacade.SetValue(static_cast<uint32>(key), "seeded", 1);

    // Persist the start level, synced spells/talents/professions and spawn kit before stamping the flag, so a crash
    // before the periodic character save cannot leave the bot at level 1 with pool-spawn already recorded.
    bot->SaveToDB();
    MarkSpawned(key);
}

bool TakeFreshSpawnScatter(Player* bot)
{
    if (!bot)
        return false;
    return Store().scatterDue.erase(bot->GetGUID().GetCounter()) != 0;
}

bool BackstopSeedGear(Player* bot)
{
    if (!bot || !s_seedEnabled)
        return false;

    uint64_t const key = bot->GetGUID().GetCounter();
    if (!BotMgr::Instance().IsPoolBot(bot->GetGUID()))
        return false;

    uint32 const level = bot->GetLevel();
    if (!SpawnSeedReady(level))
        return false;

    // Never overwrite earned gear: only a bot whose played time is still zero and that carries no mark qualifies.
    if (!NeedsInitialGearSeeding(bot->GetTotalPlayedTime(), sRandomBotFacade.GetValue(static_cast<uint32>(key), "seeded")))
        return false;
    if (ClaimLifecycle::Instance().IsClaimed(static_cast<uint32>(key)))
        return false;

    TortoiseBots::ThrowawayGearScope throwawayGear(bot, true);
    gear::GearSetOutcome const outcome = gear::SeedGearForTarget(bot, level);
    sRandomBotFacade.SetValue(static_cast<uint32>(key), "seeded", 1);
    if (outcome.ok)
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: unseeded pool bot {} (level {}) got {} kit piece(s) ({} slot(s) left empty)",
            bot->GetName(), level, outcome.equipped, outcome.failed);
    else
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_WARN, "TortoiseBots: unseeded pool bot {} (level {}) was refused its kit ({}: {})",
            bot->GetName(), level, outcome.errorCode, outcome.errorDetail);
    return true;
}

void Forget(ObjectGuid guid)
{
    Store().state.erase(guid.GetCounter());
    Store().scatterDue.erase(guid.GetCounter());
}
} // namespace poolspawn
} // namespace TortoiseBots

#endif
