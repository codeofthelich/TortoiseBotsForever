#pragma once

// When a pool bot is "spawned": its first login, decided like TB's start-level and gear-seed block
// (runtime/BotManager.cpp:1417-1470 in TortoiseBots). A spawn is
//   - a pool bot (BotMgr::IsPoolBot), never a bot with a master and never a player;
//   - fresh: played time 0 (characters.totaltime) and no persisted spawn row;
//   - finished once: an in-process mark and the `tortoise_bots_player_flag` row keep a relog from spawning it twice,
//     even when the first session ended before the core saved a non-zero played time.
//
// The start level, the starting purse and the kit are all applied on that one login; a bot that spawns below level 5
// keeps the starter outfit for good (it is not seeded later when it levels up).
//
// Pure and core-free, so tools/test_pool_spawn_policy.cpp includes it directly.

#include <cstdint>

namespace TortoiseBots
{
inline constexpr std::uint32_t kSpawnLevelLimit = 60;

inline bool PoolSpawnSubject(bool isPoolBot, bool hasMaster, bool isLineageAlt = false)
{
    return isPoolBot && !hasMaster && !isLineageAlt;
}

// `spawnFlag` is the persisted "this bot already spawned" row.
inline bool NeedsPoolSpawn(std::uint32_t playedTimeSeconds, bool spawnFlag)
{
    return playedTimeSeconds == 0 && !spawnFlag;
}

enum class PoolSpawnDecision : std::uint8_t
{
    Skip = 0,
    DeferConfig = 1,
    Spawn = 2
};

// Defers spawning when the engine config is not ready yet so uninitialized 0/0 defaults cannot strand a bot at level 1.
inline PoolSpawnDecision DecidePoolSpawn(bool isPoolBot, bool hasMaster, bool isLineageAlt,
                                         std::uint32_t playedTimeSeconds, bool spawnFlag, bool configReady)
{
    if (!PoolSpawnSubject(isPoolBot, hasMaster, isLineageAlt) || !NeedsPoolSpawn(playedTimeSeconds, spawnFlag))
        return PoolSpawnDecision::Skip;
    if (!configReady)
        return PoolSpawnDecision::DeferConfig;
    return PoolSpawnDecision::Spawn;
}

// A fresh pool spawn of this level or above is scattered once to a level-fitting zone on its first login, as TB's
// TryRandomTeleport does (runtime/BotManager.cpp:276-300). Lower levels keep their racial start: their quests are there.
// TortoiseBots.Pool.ScatterMinLevel overrides this default (1-60, clamped by NormalizeScatterMinLevel).
inline constexpr std::uint32_t kScatterMinLevel = 10;
inline constexpr std::uint32_t kScatterMinLevelMax = 60;

inline std::uint32_t NormalizeScatterMinLevel(std::int32_t value)
{
    if (value < 1)
        return 1;
    if (value > static_cast<std::int32_t>(kScatterMinLevelMax))
        return kScatterMinLevelMax;
    return static_cast<std::uint32_t>(value);
}

// The login scatter's eligibility. Every fact comes from the login: `due` is the spawn's scatter still being owed (its
// first login, or a retry of one that missed), `headless` its daemon session, `pinned` the engine facade's pinned-bot
// set, and the rest the bot's own state and the AiPlayerbot.EnableRandomTeleports switch. A miss leaves the bot where
// it spawned.
inline bool ScatterFreshPoolBotAllowed(bool due, bool headless, bool isPoolBot, bool hasMaster,
                                       bool isLineageAlt, bool grouped, bool pinned, bool alive, bool inWorld,
                                       bool beingTeleported, bool randomTeleportsEnabled, std::uint32_t level,
                                       std::uint32_t scatterMinLevel = kScatterMinLevel)
{
    if (!due || !headless || !randomTeleportsEnabled)
        return false;
    if (!PoolSpawnSubject(isPoolBot, hasMaster, isLineageAlt))
        return false;
    if (grouped || pinned || !alive || !inWorld || beingTeleported)
        return false;
    return level >= scatterMinLevel;
}

// A pool bot standing in a zone rated this many levels or more below its own, or on an island start map, is misplaced:
// its spawn scatter never landed (an island start has no destination on its own map) or the move failed before it
// became one-shot. A zone level of 0 is unrated, so only the map decides then.
inline constexpr std::int32_t kMisplacedZoneSlack = 10;

inline bool PoolBotZoneMisplaced(std::int32_t zoneLevel, std::uint32_t botLevel, bool overworldMap,
                                 std::uint32_t scatterMinLevel = kScatterMinLevel)
{
    // An island start has no destination and no way off, so a bot left there cannot level up to the scatter floor:
    // the floor only makes sense on a mainland racial start, where the low-level quests are.
    if (!overworldMap)
        return true;
    if (botLevel < scatterMinLevel)
        return false;
    return zoneLevel > 0 && zoneLevel + kMisplacedZoneSlack <= std::int32_t(botLevel);
}

// The scheduler sweep's eligibility for that one correction. `busy` is the day rhythm's fact (group, trade, instance,
// flight, queue, errand, guild order); `onTrip` is the travel target the bot is walking to, so a bot that is going
// somewhere is never ripped out of it.
inline bool MisplacedPoolBotMoveAllowed(bool enabled, bool headless, bool isPoolBot, bool hasMaster,
                                        bool isLineageAlt, bool pinned, bool alive, bool inWorld,
                                        bool beingTeleported, bool inCombat, bool busy, bool onTrip,
                                        bool zoneMisplaced)
{
    if (!enabled || !headless || !zoneMisplaced)
        return false;
    if (!PoolSpawnSubject(isPoolBot, hasMaster, isLineageAlt))
        return false;
    return !pinned && alive && inWorld && !beingTeleported && !inCombat && !busy && !onTrip;
}

struct SpawnLevelRange
{
    std::uint32_t minLevel = 1;
    std::uint32_t maxLevel = 1;
};

// AiPlayerbot.RandomBotStartLevelMin / .Max, clamped to the levels this build's gear tables cover. A maximum below
// the minimum is raised to the minimum, as TB's urand call does.
inline SpawnLevelRange NormalizeSpawnLevelRange(std::uint32_t minLevel, std::uint32_t maxLevel)
{
    std::uint32_t const lo = minLevel < 1 ? 1 : (minLevel > kSpawnLevelLimit ? kSpawnLevelLimit : minLevel);
    std::uint32_t hi = maxLevel < 1 ? 1 : (maxLevel > kSpawnLevelLimit ? kSpawnLevelLimit : maxLevel);
    if (hi < lo)
        hi = lo;
    return { lo, hi };
}

// The starting purse is one gold piece per rolled unit, and the roll runs from 1 to five per level (one at level 0),
// so a level-60 spawn gets 1-300 gold and a level-5 spawn 1-25 gold.
inline std::uint32_t StartingPurseRollBound(std::uint32_t level)
{
    std::uint32_t const bound = level * 5;
    return bound < 1 ? 1 : bound;
}

// Copper in the purse for a roll of `roll`; the roll is clamped to the level's range so the scaling stays total.
inline std::uint64_t StartingPurseCopper(std::uint32_t level, std::uint32_t roll)
{
    std::uint32_t const bound = StartingPurseRollBound(level);
    std::uint32_t const gold = roll < 1 ? 1 : (roll > bound ? bound : roll);
    return std::uint64_t(gold) * 10000;
}

// Only an empty purse is seeded: a re-spawn, re-gear, repair bill or purchase after the seed must never refill it.
inline bool NeedsStartingPurse(std::uint64_t currentMoney)
{
    return currentMoney == 0;
}
}
