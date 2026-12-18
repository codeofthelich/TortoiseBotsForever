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

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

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

// A pool bot at or above the scatter floor standing in a zone rated this many levels or more below its own, or on an
// island start map, is misplaced: its spawn scatter never landed (an island start has no destination on its own map) or
// the move failed before it became one-shot. A zone level of 0 is unrated, so only the map decides then. Below the
// floor the racial start keeps the bot, island starts included.
inline constexpr std::int32_t kMisplacedZoneSlack = 10;

inline bool PoolBotZoneMisplaced(std::int32_t zoneLevel, std::uint32_t botLevel, bool overworldMap,
                                 std::uint32_t scatterMinLevel = kScatterMinLevel)
{
    if (botLevel < scatterMinLevel)
        return false;
    if (!overworldMap)
        return true;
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

// The starting purse follows a configurable curve of level:gold points, interpolated linearly in level
// (AiPlayerbot.PoolStartingPurseCurve, default L1 0, L10 2g, L20 8g, L30 25g, L40 60g, L50 120g, L60 220g) and
// rolled within a +/- spread percent (AiPlayerbot.PoolStartingPurseSpreadPercent, default 50).
inline constexpr char const* kDefaultStartingPurseCurve = "1:0,10:2,20:8,30:25,40:60,50:120,60:220";
inline constexpr std::uint32_t kDefaultStartingPurseSpreadPercent = 50;
inline constexpr std::uint32_t kStartingPurseMaxSpreadPercent = 100;
inline constexpr std::uint64_t kStartingPurseCopperPerGold = 10000;
// A curve point above this (1,000,000 gold) is rejected so the spread arithmetic cannot overflow.
inline constexpr std::uint64_t kStartingPurseMaxPointCopper = 10000000000ULL;

struct StartingPursePoint
{
    std::uint32_t level = 1;
    std::uint64_t copper = 0;
};

namespace detail
{
inline std::string TrimPurseToken(std::string const& text)
{
    std::size_t const first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return std::string();
    std::size_t const last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

inline bool ParsePurseGold(std::string const& text, std::uint64_t& copper)
{
    std::size_t const dot = text.find('.');
    std::string whole = dot == std::string::npos ? text : text.substr(0, dot);
    std::string frac = dot == std::string::npos ? std::string() : text.substr(dot + 1);
    if (dot != std::string::npos && (text.find('.', dot + 1) != std::string::npos || frac.empty() || frac.size() > 4))
        return false;
    if (whole.empty() && frac.empty())
        return false;
    if (whole.empty())
        whole = "0";
    std::uint64_t gold = 0;
    for (char const c : whole)
    {
        if (c < '0' || c > '9')
            return false;
        gold = gold * 10 + std::uint64_t(c - '0');
        if (gold > kStartingPurseMaxPointCopper / kStartingPurseCopperPerGold)
            return false;
    }
    std::uint64_t fraction = 0;
    for (std::size_t i = 0; i < 4; ++i)
    {
        fraction *= 10;
        if (i < frac.size())
        {
            if (frac[i] < '0' || frac[i] > '9')
                return false;
            fraction += std::uint64_t(frac[i] - '0');
        }
    }
    copper = gold * kStartingPurseCopperPerGold + fraction;
    return copper <= kStartingPurseMaxPointCopper;
}

inline bool ParsePursePoint(std::string const& token, StartingPursePoint& out)
{
    std::size_t const colon = token.find(':');
    if (colon == std::string::npos || token.find(':', colon + 1) != std::string::npos)
        return false;
    std::string const levelText = TrimPurseToken(token.substr(0, colon));
    std::string const goldText = TrimPurseToken(token.substr(colon + 1));
    if (levelText.empty() || goldText.empty())
        return false;
    std::uint32_t level = 0;
    for (char const c : levelText)
    {
        if (c < '0' || c > '9')
            return false;
        level = level * 10 + std::uint32_t(c - '0');
        if (level > kSpawnLevelLimit)
            return false;
    }
    if (level < 1)
        return false;
    std::uint64_t copper = 0;
    if (!ParsePurseGold(goldText, copper))
        return false;
    out.level = level;
    out.copper = copper;
    return true;
}
} // namespace detail

// Parses `level:gold` points separated by commas, in any order; levels are 1-60, gold may carry up to four decimal
// places (copper precision). Duplicate levels or any malformed token fail the whole curve.
inline bool ParseStartingPurseCurve(std::string const& text, std::vector<StartingPursePoint>& out)
{
    out.clear();
    std::vector<StartingPursePoint> parsed;
    std::size_t start = 0;
    while (start <= text.size())
    {
        std::size_t const comma = text.find(',', start);
        std::string const token = detail::TrimPurseToken(text.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
        if (token.empty())
            return false;
        StartingPursePoint point;
        if (!detail::ParsePursePoint(token, point))
            return false;
        parsed.push_back(point);
        if (comma == std::string::npos)
            break;
        start = comma + 1;
    }
    if (parsed.empty())
        return false;
    std::sort(parsed.begin(), parsed.end(), [](StartingPursePoint const& a, StartingPursePoint const& b) { return a.level < b.level; });
    for (std::size_t i = 1; i < parsed.size(); ++i)
        if (parsed[i].level == parsed[i - 1].level)
            return false;
    out = std::move(parsed);
    return true;
}

inline std::vector<StartingPursePoint> DefaultStartingPurseCurve()
{
    return {
        { 1, 0 },
        { 10, 2 * kStartingPurseCopperPerGold },
        { 20, 8 * kStartingPurseCopperPerGold },
        { 30, 25 * kStartingPurseCopperPerGold },
        { 40, 60 * kStartingPurseCopperPerGold },
        { 50, 120 * kStartingPurseCopperPerGold },
        { 60, 220 * kStartingPurseCopperPerGold },
    };
}

// The configured curve when it parses, otherwise the default curve.
inline std::vector<StartingPursePoint> StartingPurseCurveFromText(std::string const& text)
{
    std::vector<StartingPursePoint> curve;
    if (ParseStartingPurseCurve(text, curve))
        return curve;
    return DefaultStartingPurseCurve();
}

// Expected copper before the spread: linear between the two points around `level` (rounded to the nearest copper),
// clamped to the first/last point outside the curve's levels.
inline std::uint64_t StartingPurseBaseCopper(std::vector<StartingPursePoint> const& curve, std::uint32_t level)
{
    if (curve.empty())
        return 0;
    std::uint32_t const lvl = level < 1 ? 1 : (level > kSpawnLevelLimit ? kSpawnLevelLimit : level);
    if (lvl <= curve.front().level)
        return curve.front().copper;
    if (lvl >= curve.back().level)
        return curve.back().copper;
    for (std::size_t i = 0; i + 1 < curve.size(); ++i)
    {
        StartingPursePoint const& a = curve[i];
        StartingPursePoint const& b = curve[i + 1];
        if (lvl < a.level || lvl > b.level)
            continue;
        std::uint64_t const span = b.level - a.level;
        std::uint64_t const offset = lvl - a.level;
        if (b.copper >= a.copper)
            return a.copper + ((b.copper - a.copper) * offset + span / 2) / span;
        return a.copper - ((a.copper - b.copper) * offset + span / 2) / span;
    }
    return curve.back().copper;
}

struct StartingPurseRange
{
    std::uint64_t minCopper = 0;
    std::uint64_t maxCopper = 0;
};

// The spread is a percentage of the expected value, clamped to 0-100.
inline StartingPurseRange StartingPurseBounds(std::vector<StartingPursePoint> const& curve, std::uint32_t level,
    std::uint32_t spreadPercent = kDefaultStartingPurseSpreadPercent)
{
    std::uint64_t const base = StartingPurseBaseCopper(curve, level);
    std::uint32_t const spread = spreadPercent > kStartingPurseMaxSpreadPercent
        ? kStartingPurseMaxSpreadPercent : spreadPercent;
    StartingPurseRange range;
    range.minCopper = base * (100 - spread) / 100;
    range.maxCopper = base * (100 + spread) / 100;
    return range;
}

// Copper in the purse for a roll of 0..100 between the range's lower and upper bound (clamped to the range).
inline std::uint64_t StartingPurseCopper(StartingPurseRange const& range, std::uint32_t roll)
{
    std::uint32_t const r = roll > 100 ? 100 : roll;
    return range.minCopper + (range.maxCopper - range.minCopper) * r / 100;
}

// Only an empty purse is seeded: a re-spawn, re-gear, repair bill or purchase after the seed must never refill it.
inline bool NeedsStartingPurse(std::uint64_t currentMoney)
{
    return currentMoney == 0;
}
}
