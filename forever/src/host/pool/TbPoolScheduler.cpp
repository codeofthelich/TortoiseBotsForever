// W0 (FOREVER-W0-W4-SPEC.md, round W0-B): the pool scheduler, see host/pool/TbPoolScheduler.h. World thread only.
//
// The clock: a wall-clock base taken at the first call plus the process's steady clock, so the 60 s login window and a session's
// end are exact to the millisecond while a clock step of the host does not move them. `tb_pool_character`'s stamps are unix
// seconds, as the registry's `created` is.
#include "host/TbCoreGlue.h"
#include "host/pool/TbPoolScheduler.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef TORTOISEBOTS_SLICE1

#include "host/pool/TbPoolDayRhythm.h"
#include "host/pool/TbPoolRegistry.h"
#include "host/pool/TbPoolReset.h"
#include "host/pool/TbPoolScatter.h"
#include "host/pool/TbPoolSpawn.h"
#include "host/TbHostAltBots.h"
#include "host/TbHostGuildOrders.h"
#include "TbBotMgr.h"

#include "ai/playerbot/policy/world/PoolSchedulePolicy.h"
#include "runtime/AltBotPolicy.h"
#include "runtime/BotActivityLease.h"
#include "runtime/ClaimLifecycle.h"
#include "runtime/PlayerbotAIStorage.h"
#include "host/TbStrategyReapply.h"
#include "playerbot/AiFactory.h"
#include "runtime/PoolBotHealthPolicy.h"

// PlayerbotAIConfig.h is a legacy header: on ForeverCore the names it uses come from this prelude, which replaces the
// core's `sLog`, so the lines below log through Log::instance() as TbCompat_W2.h does.

#include "Config.h"
#include "CharacterCache.h"
#include "Log.h"
#include "ObjectGuid.h"
#include "Player.h"
#include "WorldSession.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "Random.h"
#include "StringFormat.h"
#include "World.h"

namespace TortoiseBots
{
namespace pool
{
namespace PoolScheduler
{
namespace
{

std::int64_t NowMs()
{
    static std::chrono::steady_clock::time_point const started = std::chrono::steady_clock::now();
    static std::int64_t const base = std::int64_t(std::time(nullptr)) * 1000;
    return base + std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
}

std::int64_t UnixNow()
{
    return std::int64_t(std::time(nullptr));
}

// AiPlayerbot.RandomBotLoginWithPlayer: the engine config owns the key, and a disabled module never loads that config, so
// the switch reads off until the module is on.
bool LoginWhenPlayers()
{
    return BotMgr::Instance().Enabled() && sPlayerbotAIConfig.randomBotLoginWithPlayer;
}

// The sessions with a client: a bot session has no socket, and a session still at character selection has no Player yet.
std::uint32_t HumanSessions()
{
    std::uint32_t count = 0;
    for (auto const& entry : sWorld->GetAllSessions())
    {
        WorldSession* const session = entry.second;
        if (session && !session->IsBot() && session->GetPlayer())
            ++count;
    }
    return count;
}

ObjectGuid PlayerGuidOf(std::uint64_t guid)
{
    return ObjectGuid::Create<HighGuid::Player>(std::uint32_t(guid));
}

// What the scheduler knows of one pool character between passes. The registry is the source of truth for the pool's members and
// their stamps; `state` is the pass's working state (the policy's own type), `name` the registry key the stamps go by.
struct Tracked
{
    world::PoolBotState state;
    std::string name;
    bool departureFromTarget = false; // the walk began to lower the population, not because its session ended
    std::int64_t nextStrategyMs = 0;  // the timed strategy rotation's next due time (0 = not started this session)
    PoolStallWatch stallWatch;        // the no-experience clock (zero until the first pass sees the bot)
    std::int64_t seedBackstopDueMs = 0; // the next gear-backstop check (0 = not armed)
};

struct State
{
    bool configured = false;
    bool running = false;
    bool stopping = false;
    bool operatorStopped = false;
    bool autoStartPending = false;
    bool shutdownPending = false;    // a shutdown countdown is running: the drain starts when only its own seconds remain
    bool shutdownDrain = false;      // the shutdown drain has begun (the process-end teardown cannot wait)
    bool shutdownWasRunning = false; // ... and this is the schedule a cancelled shutdown puts back
    bool warnedOff = false;
    bool warnedReset = false;
    bool waitingForPlayers = false;   // AiPlayerbot.RandomBotLoginWithPlayer and no real session: the pool is draining
    std::uint32_t accMs = 0;
    bool ladderConfigTried = false;
    std::int64_t watchClockMs = 0;             // the stall watchdog's previous pass (0 = the next pass only starts it)
    world::PoolScheduleSettings settings;
    std::uint32_t baseTarget = 0;              // the configured target; the effective one is `settings.targetOnline`
    std::int64_t rhythmLastPassMs = 0;         // the ramp's clock (0 = the next pass only starts it)
    std::int64_t rhythmCarryMs = 0;            // the ramp's unspent time
    std::int64_t rhythmStartedAtMs = 0;        // `.tb pool start`: the first 10 minutes stagger the sessions
    std::uint32_t departuresThisPass = 0;
    std::uint32_t levelLadderLogMinutes = 5;   // host-only: the cadence of the per-band log line
    std::int64_t nextLadderBandLogMs = 0;
    std::int64_t nextLadderPassLogMs = 0;
    world::PoolFaction nextFaction = world::PoolFaction::Alliance;
    std::unordered_map<std::uint64_t, Tracked> bots;
    std::vector<std::int64_t> logins;     // when the scheduler started a login (the 60 s window)
    std::vector<std::int64_t> logouts;    // when it asked for a logout (the 5 per second drain)
    std::uint32_t lastPassUs = 0;
};

State& Get()
{
    static State state;
    return state;
}

std::int64_t MinutesMs(std::int32_t minutes)
{
    std::int32_t const capped = std::clamp<std::int32_t>(minutes, 0, 24 * 60);
    return std::int64_t(capped) * world::kPoolMinuteMs;
}

char const* FactionName(world::PoolFaction faction)
{
    return faction == world::PoolFaction::Alliance ? "alliance" : "horde";
}

// AiPlayerbot.MinRandomBotRandomizeTime / .Max: each bot's next gear-backstop check is rolled in this window. 0/0 = off,
// which leaves the backstop unarmed; a maximum below the minimum is raised to it.
std::int64_t SeedBackstopIntervalMs()
{
    std::uint32_t minSeconds = sPlayerbotAIConfig.minRandomBotRandomizeTime;
    std::uint32_t maxSeconds = sPlayerbotAIConfig.maxRandomBotRandomizeTime;
    if (maxSeconds < minSeconds)
        maxSeconds = minSeconds;
    if (!minSeconds && !maxSeconds)
        return 0;
    if (!minSeconds)
        minSeconds = 1;
    return std::int64_t(urand(minSeconds, maxSeconds)) * 1000;
}

// The no-experience stall watchdog (AiPlayerbot.RandomBotStallRelogMinutes): a free, online pool bot below level 60 that
// neither levels nor earns experience for the configured time is logged out; the scheduler's ordinary requeue brings it
// back. Battlegrounds, a bot bound to a master, a player's guild bot and a bot on an unfinished guild order are busy:
// their clock resets and they are never relogged for it.
void WatchStalls(State& s, std::int64_t now, std::int64_t elapsedMs)
{
    std::uint32_t const minutes = sPlayerbotAIConfig.randomBotStallRelogMinutes;
    if (!minutes)
    {
        for (auto& [guid, track] : s.bots)
            track.stallWatch = {};
        return;
    }

    std::uint32_t allowance = world::PoolLogoutAllowance(s.logouts, now);
    for (auto& [guid, track] : s.bots)
    {
        world::PoolBotState& bot = track.state;
        ObjectGuid const id = PlayerGuidOf(guid);
        if (bot.phase != world::PoolPhase::Online || bot.bound || bot.guild || bot.departingSinceMs
            || !BotMgr::Instance().IsFreeBot(id))
        {
            track.stallWatch = {};
            continue;
        }

        Player* const player = BotMgr::Instance().FindBot(id);
        if (!player)
        {
            track.stallWatch = {};
            continue;
        }

        bool const busy = player->InBattleground()
            || tbhost::guild_orders::HasOpenOrder(static_cast<std::uint32_t>(guid));
        track.stallWatch = PoolStallWatchStep(track.stallWatch, player->GetLevel(), player->GetXP(), elapsedMs, busy);
        if (!PoolStallRelogDue(track.stallWatch, minutes))
            continue;
        if (!allowance)
            continue;

        std::uint32_t const level = player->GetLevel();
        std::uint32_t const xp = player->GetXP();
        dayrhythm::NoteLogoutPoint(player);
        if (!BotMgr::Instance().Logout(id, "pool stall"))
            continue;
        --allowance;
        bot.phase = world::PoolPhase::Leaving;
        track.stallWatch = PoolStallWatch{ level, xp, 0 };
        s.logouts.push_back(now);
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO,
            "TortoiseBots: pool stall {} (level {}) earned no XP for {} minutes; relogging", track.name, level, minutes);
    }
}

// The unseeded-gear backstop on the rolled randomize window: poolspawn::BackstopSeedGear applies the one-time kit only
// when the fresh-bot gate passes and marks the bot, so earned gear is never overwritten and nobody is seeded twice.
void SeedBackstop(State& s, std::int64_t now)
{
    for (auto& [guid, track] : s.bots)
    {
        world::PoolBotState& bot = track.state;
        if (bot.phase != world::PoolPhase::Online)
            continue;                       // the window keeps running while the bot is away
        if (bot.bound || bot.guild || bot.departingSinceMs)
        {
            track.seedBackstopDueMs = 0;
            continue;
        }

        if (!track.seedBackstopDueMs)
        {
            std::int64_t const interval = SeedBackstopIntervalMs();
            if (interval)
                track.seedBackstopDueMs = now + interval;
            continue;
        }
        if (now < track.seedBackstopDueMs)
            continue;

        std::int64_t const interval = SeedBackstopIntervalMs();
        track.seedBackstopDueMs = interval ? now + interval : 0;
        if (Player* const player = BotMgr::Instance().FindBot(PlayerGuidOf(guid)))
            (void)poolspawn::BackstopSeedGear(player);
    }
}

// The scatter sweep: a retry of a missed login scatter or the one-time correction of a misplaced bot. At most one move a
// pass, so a start with many misplaced bots spreads the terrain loads a pick makes instead of stalling the world.
void ScatterSweep(State& s)
{
    if (!Enabled() || s.stopping || !sPlayerbotAIConfig.enableRandomTeleports)
        return;
    for (auto& [guid, track] : s.bots)
    {
        if (track.state.phase != world::PoolPhase::Online || track.state.departingSinceMs)
            continue;
        Player* const player = BotMgr::Instance().FindBot(PlayerGuidOf(guid));
        if (!player)
            continue;
        if (poolspawn::ScatterSweepBot(player))
            return;
    }
}

// The registry's ready rows are the pool. A row without a character (guid 0) is not the scheduler's; a row that is gone keeps its
// track while the bot is still in the world (the drain has to reach it) and drops it once the bot is offline.
void Refresh(State& s, std::int64_t now)
{
    std::map<std::uint64_t, Character const*> rows;
    for (Character const& row : Characters())
        if (row.guid)
            rows[row.guid] = &row;
    for (auto itr = s.bots.begin(); itr != s.bots.end();)
    {
        if (world::PoolTrackKept(itr->second.state, rows.count(itr->first) != 0))
            ++itr;
        else
        {
            dayrhythm::Forget(itr->first);
            itr = s.bots.erase(itr);
        }
    }
    for (auto const& [guid, row] : rows)
    {
        auto const found = s.bots.find(guid);
        if (found == s.bots.end())
        {
            Tracked bot;
            bot.name = row->name;
            world::PoolBotState& state = bot.state;
            state.guid = guid;
            state.accountId = row->accountId;
            state.faction = world::PoolFactionOfRace(row->race);
            state.lastLogoutMs = std::int64_t(row->lastLogout) * 1000;
            state.offlineUntilMs = world::PoolInitialOfflineUntilMs(row->lastLogin, row->lastLogout, now, s.settings.offlineMinMs);
            s.bots.emplace(guid, std::move(bot));
        }
        else
        {
            found->second.name = row->name;
            found->second.state.accountId = row->accountId;
            found->second.state.faction = world::PoolFactionOfRace(row->race);
        }
    }
}

// The accounts a bind leaves the pool: the policy's cap over the tracks as they stand. Asked only when a bot gets a master (the
// one moment the answer changes), so the pass allocates nothing for it.
std::uint32_t UsableAccounts(State const& s)
{
    std::vector<world::PoolBotState> states;
    states.reserve(s.bots.size());
    for (auto const& tracked : s.bots)
        states.push_back(tracked.second.state);
    return world::PoolAccountCount(states);
}

// The bot manager's answer for one track, turned into the pass's state by the policy (the phase, `bound`, the session clocks):
// the host only gathers the facts and writes the stamp of a logout. A bound bot logged out by the master's grace comes back to
// the pool's count (the policy clears `bound` when it leaves the world).
void Sync(State& s, Tracked& track, std::int64_t now)
{
    world::PoolBotState& bot = track.state;
    ObjectGuid const guid = PlayerGuidOf(bot.guid);
    world::PoolBotFacts facts;
    facts.logged = BotMgr::Instance().IsPoolBot(guid);
    Player* const player = facts.logged ? BotMgr::Instance().FindBot(guid) : nullptr;
    facts.inWorld = player != nullptr;
    if (player)
    {
        facts.alive = player->IsAlive();
        facts.inCombat = player->IsInCombat();
        facts.inBg = player->InBattleground();   // BG: hold the session through a match, not a queue entry
    }
    // The ladder's input: the world's answer while the bot is in it, the character cache (kept on level-up) while it is not.
    facts.level = player ? std::uint32_t(player->GetLevel()) : std::uint32_t(sCharacterCache->GetCharacterLevelByGuid(guid));
    facts.free = facts.logged && BotMgr::Instance().IsFreeBot(guid);
    facts.hasMaster = facts.logged && !BotMgr::Instance().MasterOf(guid).IsEmpty();
    // The day rhythm's busy fact: only an in-world free bot can be busy; a bound or loading one is never planned for a logout,
    // and with the switch off the fact is not gathered (the pass plans exactly as it did before).
    bot.busy = s.settings.dayRhythm && player && facts.free && !facts.hasMaster ? dayrhythm::Busy(player) : false;

    world::PoolSyncOutcome const outcome = world::PoolSyncBot(bot, facts, s.settings, now, [] { return rand32(); });
    if (outcome.wentOffline)
    {
        track.stallWatch = {};
        if (Enabled())
            MarkLogout(track.name, UnixNow());   // with the key or the tables gone the schedule still drains, without a stamp
    }
    if (outcome.boundSet)
    {
        // The bound bot keeps its account's session, so the pool can only refill the slot on another account. Say it when there
        // is none left: the count then stays short for as long as the binding lasts, and `.tb pool status` shows the cap.
        std::uint32_t const usable = UsableAccounts(s);
        if (s.settings.targetOnline > usable)
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: pool bot {} took a master: it leaves the pool's count and is never logged out by the pool; {} account(s) left for a target of {}, so its slot stays empty while it is bound",
                track.name, usable, s.settings.targetOnline);
        else
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: pool bot {} took a master: it leaves the pool's count and is never logged out by the pool", track.name);
    }
    if (outcome.boundCleared)
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: pool bot {} is free again: back in the pool's count with a fresh session", track.name);
}

void Trim(std::vector<std::int64_t>& times, std::int64_t now, std::int64_t windowMs)
{
    times.erase(std::remove_if(times.begin(), times.end(), [&](std::int64_t at) { return now - at >= windowMs; }), times.end());
}

std::string SessionWord(std::int64_t startedMs, std::int64_t nowMs)
{
    if (!startedMs || nowMs < startedMs)
        return std::string();
    return std::to_string((nowMs - startedMs) / world::kPoolMinuteMs) + " min";
}

std::vector<world::PoolBotState> StatesOf(State const& s)
{
    // D2: the account is busy when the world's own session is on it or any bot of the module (pool or not, loading or in the
    // world) sits on it; the pool's other characters are in `states` itself (the policy folds them in). The bot manager's
    // accounts are asked for once, not once per track.
    std::vector<std::uint32_t> const botAccounts = BotMgr::Instance().BotAccounts();
    std::vector<world::PoolBotState> states;
    states.reserve(s.bots.size());
    for (auto const& [guid, bot] : s.bots)
    {
        world::PoolBotState state = bot.state;
        state.guild = ClaimLifecycle::Instance().IsClaimed(std::uint32_t(state.guid));
        // Only a bot still holding its slot needs the fact; an offline one is not a logout candidate.
        state.guildOrder = state.phase != world::PoolPhase::Offline
            && tbhost::guild_orders::OrderKeepsBotOnline(std::uint32_t(state.guid));
        state.accountOnline = state.accountId
            && (sWorld->FindSession(state.accountId) != nullptr
                || std::binary_search(botAccounts.begin(), botAccounts.end(), state.accountId));
        states.push_back(state);
    }
    return states;
}

std::uint32_t Counted(State const& s, std::uint32_t* alliance = nullptr, std::uint32_t* horde = nullptr)
{
    std::uint32_t counted = 0, a = 0, h = 0;
    for (auto const& [guid, bot] : s.bots)
    {
        if (bot.state.bound || bot.state.phase == world::PoolPhase::Offline)
            continue;
        ++counted;
        (bot.state.faction == world::PoolFaction::Alliance ? a : h) += 1;
    }
    if (alliance)
        *alliance = a;
    if (horde)
        *horde = h;
    return counted;
}

std::uint32_t Draining(State const& s)
{
    std::uint32_t count = 0;
    for (auto const& [guid, bot] : s.bots)
        if (!bot.state.bound && (bot.state.phase == world::PoolPhase::Online || bot.state.phase == world::PoolPhase::Loading || bot.state.phase == world::PoolPhase::Leaving))
            ++count;
    return count;
}

// The shutdown countdown's last seconds are the only time the pool can still log out at the ordinary rate: the process-end
// teardown runs once and cannot wait. The drain starts when the countdown is as long as the bots in the world need at five per
// second, so a long restart warning keeps the population playing instead of emptying the world an hour early.
void MaybeStartShutdownDrain(State& s)
{
    if (!s.shutdownPending || s.shutdownDrain)
        return;
    std::uint32_t const left = Draining(s);
    if (left && sWorld->GetShutDownTimeLeft() > world::PoolShutdownDrainSeconds(left))
        return;
    s.shutdownDrain = true;
    s.running = false;
    s.stopping = true;
    if (left)
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO,
            "TortoiseBots: the server is shutting down: the pool drains its {} bot(s) at five per second", left);
}

// The ladder's two lines: a pass line a minute while the pool is short (so a live check can see why nothing logs in), and the
// online/target(pool) count per band every LevelLadderLogMinutes. Both read the tracks once per line, never per login.
void LadderLog(State& s, world::PoolPass const& plan, std::int64_t now)
{
    if (!s.settings.levelLadder)
        return;
    std::uint32_t const bands = world::PoolLadderBandCount(s.settings.maxLevel, s.settings.levelLadderBandSize);
    if (plan.counted < s.settings.targetOnline && now >= s.nextLadderPassLogMs)
    {
        s.nextLadderPassLogMs = now + world::kPoolMinuteMs;
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: level ladder pass: online {}/{}, added {}, offline eligible {}", plan.counted,
            s.settings.targetOnline, std::uint32_t(plan.logins.size()), plan.eligible);
    }
    if (now < s.nextLadderBandLogMs)
        return;
    s.nextLadderBandLogMs = now + std::int64_t(std::max<std::uint32_t>(1, s.levelLadderLogMinutes)) * world::kPoolMinuteMs;
    std::vector<std::uint32_t> online(bands, 0), pool(bands, 0);
    std::uint32_t reserve = 0, highest = 0;
    for (auto const& [guid, track] : s.bots)
    {
        world::PoolBotState const& bot = track.state;
        std::uint32_t const band = world::PoolLadderBandOf(bot.level, s.settings.maxLevel, s.settings.levelLadderBandSize);
        ++pool[band];
        highest = std::max(highest, std::uint32_t(bot.level));
        if (!bot.bound && bot.phase != world::PoolPhase::Offline)
            ++online[band];
        else
            ++reserve;
    }
    std::string line;
    for (std::uint32_t b = 0; b < bands; ++b)
    {
        if (b)
            line += ' ';
        line += world::PoolLadderBandName(b, s.settings.maxLevel, s.settings.levelLadderBandSize) + ":" + std::to_string(online[b]) + "/"
            + std::to_string(world::PoolLadderBandTarget(b, s.settings.targetOnline, s.settings.maxLevel,
                s.settings.levelLadderBandSize, s.settings.levelLadderMaxLevelSharePct))
            + "(" + std::to_string(pool[b]) + ")";
    }
    Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: level ladder online/target(pool) per band {} | reserve {}, highest level {}", line,
        reserve, highest);
}

// The ladder's four knobs are the engine config's (AiPlayerbot.LevelLadder*), and the engine reads aiplayerbot.conf lazily on
// its first brain: read them on every pass, not only at LoadConfig, so a key set in that file applies without a pool restart.
void ApplyLadderConfig(State& s)
{
    s.settings.levelLadder = sPlayerbotAIConfig.levelLadder;
    s.settings.levelLadderBandSize = sPlayerbotAIConfig.levelLadderBandSize;
    s.settings.levelLadderMaxLevelSharePct = std::min<std::uint32_t>(100, sPlayerbotAIConfig.levelLadderMaxLevelSharePct);
    s.levelLadderLogMinutes = std::max<std::uint32_t>(1, sPlayerbotAIConfig.levelLadderLogMinutes);
}

// The day curve's goal for the current server-local hour, over the configured target.
std::uint32_t DayRhythmGoalNow(State const& s)
{
    world::DayRhythmSettings const& settings = dayrhythm::Settings();
    std::uint32_t hour = 0, minute = 0;
    dayrhythm::LocalHourMinute(hour, minute);
    return world::DayRhythmGoal(s.baseTarget, world::DayRhythmPercent(settings.curve, hour, minute), settings.minOnline);
}

// `.tb pool status`'s rhythm fragment: the switch, the hour (the GM pin marked), the curve's percent, the goal and the
// effective target the pass plans with, and how many bots are walking out.
std::string DayRhythmLine(State const& s)
{
    world::DayRhythmSettings const& settings = dayrhythm::Settings();
    std::uint32_t hour = 0, minute = 0;
    dayrhythm::LocalHourMinute(hour, minute);
    std::uint32_t const pct = world::DayRhythmPercent(settings.curve, hour, minute);
    return Trinity::StringFormat("rhythm=on hour={:02}{} pct={} goal={} effective={} walking={}", hour,
        dayrhythm::PinnedHour() >= 0 ? "(pinned)" : "", pct, world::DayRhythmGoal(s.baseTarget, pct, settings.minOnline),
        s.settings.targetOnline, dayrhythm::Walking());
}

// A stop ends every walk at once: the drain then logs those bots out at its own rate. Turning the rhythm off also ends the
// walks, but the pool's target returns to the configured peak, so the walkers rejoin that pass's plan instead.
void EndAllDepartures(State& s)
{
    for (auto& [guid, track] : s.bots)
    {
        if (!track.state.departingSinceMs)
            continue;
        dayrhythm::EndDeparture(PlayerGuidOf(guid));
        track.state.departingSinceMs = 0;
        track.departureFromTarget = false;
    }
}

// The bots in the world that are not walking and not bound: the count the cancellation compares with the target. A walker's
// own slot is already given up, so it is not part of it.
std::uint32_t ActiveOnline(State const& s)
{
    std::uint32_t active = 0;
    for (auto const& [guid, track] : s.bots)
    {
        world::PoolBotState const& bot = track.state;
        if (!bot.bound && !bot.departingSinceMs
            && (bot.phase == world::PoolPhase::Online || bot.phase == world::PoolPhase::Loading))
            ++active;
    }
    return active;
}

// The walkers this pass, as the planner wants them: the step of each walk (which also moves it) and the facts the
// cancellation and the allowance read. A bot that left the world is an abort: its walk is over without a logout.
std::vector<world::DayRhythmWalk> WalksOf(State const& s, std::int64_t now)
{
    std::vector<world::DayRhythmWalk> walks;
    walks.reserve(dayrhythm::Walking());
    for (auto const& [guid, track] : s.bots)
    {
        world::PoolBotState const& bot = track.state;
        if (!bot.departingSinceMs)
            continue;
        Player* const player = BotMgr::Instance().FindBot(PlayerGuidOf(guid));
        bool const sessionEnded = bot.sessionEndsMs && now >= bot.sessionEndsMs;
        world::DayRhythmWalk walk;
        walk.guid = guid;
        walk.startedMs = bot.departingSinceMs;
        walk.fromTarget = track.departureFromTarget;
        // Its session ended during the walk: it leaves either way, so the target must not spend a cancellation slot on it.
        walk.cancellable = track.departureFromTarget && !bot.bound && bot.phase == world::PoolPhase::Online && !sessionEnded;
        // A bound walker never fills the target, and one whose bot left the world is already offline: their abort returns
        // neither a slot nor a counted bot.
        walk.returns = player != nullptr && !bot.bound;
        walk.step = player ? dayrhythm::TickDeparture(player, now) : world::DepartureStep::Abort;
        walks.push_back(walk);
    }
    return walks;
}

// How a walk that is over ended, for the log line. A walk a shutdown ended where it stood never reached its step.
char const* StepWord(world::DepartureStep step)
{
    switch (step)
    {
        case world::DepartureStep::Arrived: return "arrived";
        case world::DepartureStep::Timeout: return "timeout";
        case world::DepartureStep::Stuck: return "stuck";
        case world::DepartureStep::Continue:
        case world::DepartureStep::Abort: break;
    }
    return "shutdown";
}

// One pass over the walks. An abort returns the bot to the pass's plan, a cancelled walk gives it back to the world, and a walk
// that is over leaves inside the shared allowance. The order is the policy's (PlanDayRhythmWalks): an interrupted bot holds its
// slot before the cancellation counts the target's room, and a shutdown ends every walk where it stands but keeps the reason it
// began with, so a target cut still waits for the five per second instead of its session clock freeing it.
void WalkDepartures(State& s, std::int64_t now, bool shuttingDown)
{
    std::vector<world::DayRhythmWalk> const walks = WalksOf(s, now);
    if (walks.empty())
        return;
    world::DayRhythmWalkPlan const plan = world::PlanDayRhythmWalks(walks, ActiveOnline(s),
        PoolTargetWithAlts(s.settings.targetOnline, tbhost::altbots::PoolSlotCount()),
        world::PoolLogoutAllowance(s.logouts, now), shuttingDown);

    for (std::uint64_t const guid : plan.aborted)
    {
        auto const itr = s.bots.find(guid);
        if (itr == s.bots.end())
            continue;
        dayrhythm::EndDeparture(PlayerGuidOf(guid));
        itr->second.state.departingSinceMs = 0;
        itr->second.departureFromTarget = false;
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_DEBUG, "TortoiseBots: pool departure {} aborted: it is busy, bound or interrupted", itr->second.name);
    }
    for (std::uint64_t const guid : plan.cancelled)
    {
        auto const itr = s.bots.find(guid);
        if (itr == s.bots.end())
            continue;
        // A walk begun only to lower the population stops being a departure once the ramped target catches up with the bots
        // still in the world: the bot goes back into this pass's plan instead of logging out and forcing a replacement login.
        dayrhythm::EndDeparture(PlayerGuidOf(guid));
        itr->second.state.departingSinceMs = 0;
        itr->second.departureFromTarget = false;
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: pool departure {} cancelled: the day's target recovered", itr->second.name);
    }
    for (std::uint64_t const guid : plan.logouts)
    {
        auto const itr = s.bots.find(guid);
        if (itr == s.bots.end())
            continue;
        Tracked& track = itr->second;
        world::PoolBotState& bot = track.state;
        ObjectGuid const id = PlayerGuidOf(guid);
        Player* const player = BotMgr::Instance().FindBot(id);
        std::int64_t const walkedSeconds = (now - bot.departingSinceMs) / 1000;
        bool const sessionEnded = bot.sessionEndsMs && now >= bot.sessionEndsMs;
        char const* word = "shutdown";        // only a shutdown logs out a walk that had not reached its step
        for (world::DayRhythmWalk const& walk : walks)
        {
            if (walk.guid != guid)
                continue;
            word = StepWord(walk.step);
            break;
        }
        dayrhythm::EndDeparture(id);
        dayrhythm::NoteLogoutPoint(player);
        bot.departingSinceMs = 0;
        track.departureFromTarget = false;
        if (!BotMgr::Instance().Logout(id, "pool rhythm"))
            continue;
        bot.phase = world::PoolPhase::Leaving;
        s.logouts.push_back(now);
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: pool departure {} ended: {} after {} s, reason={}",
            track.name, word, walkedSeconds, sessionEnded ? "session" : "target");
    }
    for (world::DayRhythmWalk const& walk : walks)
    {
        bool const left = std::find(plan.logouts.begin(), plan.logouts.end(), walk.guid) != plan.logouts.end();
        bool const cancelled = std::find(plan.cancelled.begin(), plan.cancelled.end(), walk.guid) != plan.cancelled.end();
        if (left || cancelled || !walk.fromTarget || walk.step == world::DepartureStep::Abort
            || (walk.step == world::DepartureStep::Continue && !shuttingDown))
            continue;
        auto const itr = s.bots.find(walk.guid);
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_DEBUG, "TortoiseBots: pool departure {} is ready but the logout budget is spent: retrying next pass",
            itr != s.bots.end() ? itr->second.name : std::string("?"));
    }
}

// The timed strategy rotation (TB RandomBotService.cpp:1992 with RandomBotFacade::ChangeStrategy): every
// Min..MaxRandomBotChangeStrategyTime seconds a free pool bot re-applies the pool's RandomBot* lists, so an operator's
// edit changes the kit of bots already in the world. The hold rule is runtime/StrategyReapplyPolicy.h: a bot in a real
// player's party, or one carrying a forced role while grouped, keeps the kit the group built; a dungeon crew's bot is
// left alone; MinRandomBotChangeStrategyTime = 0 switches the rotation off. A bot that leaves the world drops its
// deadline, so a new session starts a whole interval instead of rotating at login.
void RotateStrategies(State& s, std::int64_t now)
{
    if (s.stopping || !Enabled())
        return;
    std::uint32_t const minSeconds = sPlayerbotAIConfig.minRandomBotChangeStrategyTime;
    std::uint32_t const maxSeconds = sPlayerbotAIConfig.maxRandomBotChangeStrategyTime;
    for (auto& [guid, track] : s.bots)
    {
        ObjectGuid const botGuid = PlayerGuidOf(guid);
        Player* const player = BotMgr::Instance().FindBot(botGuid);
        if (!player)
        {
            track.nextStrategyMs = 0;
            continue;
        }
        std::uint32_t const interval = StrategyReapplyIntervalSeconds(minSeconds, maxSeconds, rand32());
        if (!interval)
        {
            track.nextStrategyMs = 0;
            continue;
        }
        if (!track.nextStrategyMs)
        {
            track.nextStrategyMs = now + std::int64_t(interval) * 1000;
            continue;
        }
        if (now < track.nextStrategyMs)
            continue;
        track.nextStrategyMs = now + std::int64_t(interval) * 1000;
        if (!BotMgr::Instance().IsFreeBot(botGuid))
            continue;
        if (BotActivityLeaseManager::Instance().GetActivity(std::uint32_t(guid)) == BotActivity::Dungeon)
            continue;
        PlayerbotAI* const ai = PlayerbotAIStorage::Instance().GetAI(player);
        if (!ai)
            continue;
        if (StrategyReapplyHoldsKit(StrategyReapplyInputsFor(player, ai)))
            continue;
        AiFactory::ReapplyPoolStrategies(player, ai);
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: pool strategies rotated for {}", track.name);
    }
}

// One pass: the states in, the policy's plan out, the core's Login/Logout and the registry's stamps. Returns true when a login
// was started.
bool Pass(State& s)
{
    std::int64_t const now = NowMs();
    std::int64_t const elapsedMs = s.watchClockMs ? std::max<std::int64_t>(0, now - s.watchClockMs) : 0;
    s.watchClockMs = now;
    if (Enabled())
        Refresh(s, now);                  // a disabled pool keeps its tracks: the drain needs them, the registry does not answer
    for (auto& [guid, bot] : s.bots)
        Sync(s, bot, now);

    // Pool health: a stalled bot leaves before the plan counts it, and a fresh unseeded one gets its kit on its window.
    WatchStalls(s, now, elapsedMs);
    SeedBackstop(s, now);
    // A missed spawn scatter and a bot stranded in a zone far below its level are corrected, one move a pass.
    ScatterSweep(s);

    // A running shutdown countdown: once only the seconds the drain needs remain, the pass below becomes the stopping pass.
    MaybeStartShutdownDrain(s);

    // AiPlayerbot.RandomBotLoginWithPlayer: with no real session the pass plans no login and drains the random pool bots,
    // so an empty (or test) realm stays quiet without depending on who was online when the server started.
    bool const loginWhenPlayers = LoginWhenPlayers();
    std::uint32_t const humanSessions = loginWhenPlayers ? HumanSessions() : 0;
    bool const waitingForPlayers = loginWhenPlayers && !humanSessions;
    if (loginWhenPlayers && waitingForPlayers != s.waitingForPlayers)
    {
        s.waitingForPlayers = waitingForPlayers;
        if (waitingForPlayers)
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO,
                "TortoiseBots: no real player is online: the pool plans no logins and logs out its {} bot(s) (AiPlayerbot.RandomBotLoginWithPlayer = 1)",
                Draining(s));
        else
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: a real player is online again: the pool resumes its logins");
    }
    else if (!loginWhenPlayers)
        s.waitingForPlayers = false;

    // The day rhythm: this pass's watchers, the walkers, then the effective target the plan reads. A stop or a disabled pool
    // ends every walk at once and the drain logs those bots out at its own rate. A shutdown ends the walks where they stand
    // and keeps each walk's reason, so a target cut still leaves inside the same five per second.
    bool const rhythm = s.settings.dayRhythm;
    if (rhythm)
    {
        dayrhythm::BeginPass();
        // The ramp comes first: this pass's walkers are cancelled or completed against the target the plan below reads, never
        // against the one of the pass before.
        std::uint32_t const goal = DayRhythmGoalNow(s);
        std::int64_t const elapsed = s.rhythmLastPassMs ? now - s.rhythmLastPassMs : 0;
        s.settings.targetOnline = world::DayRhythmRamp(s.settings.targetOnline, goal, elapsed,
            dayrhythm::Settings().rampPerMinute, s.rhythmCarryMs);
        s.rhythmLastPassMs = now;
        bool const shuttingDown = sWorld->IsShuttingDown();
        if (s.stopping || !Enabled())
            EndAllDepartures(s);
        else
            WalkDepartures(s, now, shuttingDown);
    }
    else if (dayrhythm::Walking())
        EndAllDepartures(s);

    std::vector<world::PoolBotState> const states = StatesOf(s);
    world::PoolPassInput in;
    in.bots = &states;
    in.settings = s.settings;
    // Each alt playing on its own takes one pool slot (TB F37); an alt whose displaced bot is still logged out does not count
    // twice, and the scheduler's own trim covers the rest of the pass.
    in.settings.targetOnline = PoolTargetWithAlts(s.settings.targetOnline, tbhost::altbots::PoolSlotCount());
    in.nowMs = now;
    in.stopping = s.stopping;
    in.shuttingDown = sWorld->IsShuttingDown();   // a pending shutdown plans no logins; the logouts still run
    in.loginWhenPlayers = loginWhenPlayers;
    in.humanSessions = humanSessions;
    in.nextFaction = s.nextFaction;
    in.recentLoginsMs = &s.logins;
    in.recentLogoutsMs = &s.logouts;
    auto const started = std::chrono::steady_clock::now();
    world::PoolPass const plan = world::PlanPoolPass(in);
    s.lastPassUs = std::uint32_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
    s.nextFaction = plan.nextFaction;

    bool loggedIn = false;
    for (std::uint64_t const guid : plan.logins)
    {
        auto const itr = s.bots.find(guid);
        if (itr == s.bots.end())
            continue;
        Tracked& track = itr->second;
        world::PoolBotState& bot = track.state;
        if (rhythm && !dayrhythm::ArrivalAllowed(guid))
        {
            // Someone was at the spot it left: come back in a minute, not in front of them.
            bot.offlineUntilMs = now + world::kPoolMinuteMs;
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_DEBUG, "TortoiseBots: pool arrival of {} deferred: a player is near its last spot", track.name);
            continue;
        }
        std::string const error = BotMgr::Instance().Login(PlayerGuidOf(guid), ObjectGuid::Empty, true, true);
        if (!error.empty())
        {
            // The world says no (already in the world by hand, the account is loading, the session limit): one line a minute.
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_WARN, "TortoiseBots: pool login of {} refused: {}", track.name, error);
            bot.offlineUntilMs = now + world::kPoolMinuteMs;
            continue;
        }
        bot.phase = world::PoolPhase::Loading;
        track.stallWatch = {};
        world::PoolStartSession(bot, s.settings, now, rand32());
        if (rhythm && s.rhythmStartedAtMs && now - s.rhythmStartedAtMs < world::kDayRhythmStaggerWindowMs)
        {
            // The pool just started: shorten the first sessions so they do not all end in the same minute.
            std::int64_t const full = bot.sessionEndsMs - bot.sessionStartMs;
            bot.sessionEndsMs = now + world::DayRhythmStaggeredLengthMs(full, rand32());
        }
        s.logins.push_back(now);
        MarkLogin(track.name, UnixNow());
        if (s.settings.levelLadder)
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: pool login {} ({}, level {}, band {})", track.name, FactionName(bot.faction),
                std::uint32_t(bot.level),
                world::PoolLadderBandName(world::PoolLadderBandOf(bot.level, s.settings.maxLevel, s.settings.levelLadderBandSize),
                    s.settings.maxLevel, s.settings.levelLadderBandSize));
        else
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: pool login {} ({})", track.name, FactionName(bot.faction));
        loggedIn = true;
    }

    s.departuresThisPass = 0;
    for (std::uint64_t const guid : plan.logouts)
    {
        auto const itr = s.bots.find(guid);
        if (itr == s.bots.end())
            continue;
        Tracked& track = itr->second;
        world::PoolBotState& bot = track.state;
        bool const sessionEnded = bot.sessionEndsMs && now >= bot.sessionEndsMs;
        char const* const reason = s.shutdownDrain ? "server shutdown" : (s.stopping ? "pool stop" : (waitingForPlayers ? "no players" : (sessionEnded ? "pool session" : "pool target")));
        char const* const word = s.shutdownDrain ? "shutdown" : (s.stopping ? "stop" : (waitingForPlayers ? "no players" : (sessionEnded ? "session" : "target")));
        Player* const player = BotMgr::Instance().FindBot(PlayerGuidOf(guid));
        if (rhythm && !s.stopping && !sWorld->IsShuttingDown() && player)
        {
            if (dayrhythm::Walking() >= dayrhythm::Settings().maxWalking || s.departuresThisPass >= 2)
                continue;                 // this pass's departure budget is spent: the plan names it again next pass
            if (dayrhythm::BeginDeparture(player, now))
            {
                bot.departingSinceMs = now;
                track.departureFromTarget = !sessionEnded;
                ++s.departuresThisPass;
                Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: pool departure {}: walking to {} ({} yd), reason={}",
                    track.name, dayrhythm::DepartureDestinationIsInn(player) ? "inn" : "cover",
                    dayrhythm::DepartureDistanceYd(player), word);
                continue;
            }
        }
        if (rhythm)
            dayrhythm::NoteLogoutPoint(player);
        if (!BotMgr::Instance().Logout(PlayerGuidOf(guid), reason))
            continue;                     // already gone: the next pass takes it offline and stamps it
        bool const dead = sessionEnded && !bot.alive;
        std::string const length = SessionWord(bot.sessionStartMs, now);
        bot.phase = world::PoolPhase::Leaving;
        s.logouts.push_back(now);
        if (dead)
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: pool logout {}: reason={}, session {}, dead (the corpse run had its 10 min)", track.name, word, length);
        else if (!length.empty())
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: pool logout {}: reason={}, session {}", track.name, word, length);
        else
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: pool logout {}: reason={}", track.name, word);
    }

    Trim(s.logins, now, world::kPoolLoginWindowMs);
    Trim(s.logouts, now, world::kPoolLogoutWindowMs);
    RotateStrategies(s, now);

    if (s.stopping && !Draining(s))
    {
        s.stopping = false;
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: the pool stopped: no pool bot is left in the world");
    }
    LadderLog(s, plan, now);
    return loggedIn;
}

} // namespace

void LoadConfig()
{
    State& s = Get();
    s.configured = true;
    s.baseTarget = std::uint32_t(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Pool.TargetOnline", 20), 0, std::int32_t(world::kPoolTargetMax)));
    s.settings.populationLow = std::uint32_t(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Pool.PopulationLow", 10), 0, std::int32_t(world::kPoolTargetMax)));
    s.settings.populationHigh = std::uint32_t(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Pool.PopulationHigh", 50), 0, std::int32_t(world::kPoolTargetMax)));
    s.settings.loginsPerMinute = std::uint32_t(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Pool.LoginsPerMinute", 1800), 0, 1800));
    s.settings.sessionMinMs = MinutesMs(sConfigMgr->GetIntDefault("TortoiseBots.Pool.SessionMinutes.Min", 30));
    s.settings.sessionMaxMs = MinutesMs(sConfigMgr->GetIntDefault("TortoiseBots.Pool.SessionMinutes.Max", 90));
    if (s.settings.sessionMaxMs < s.settings.sessionMinMs)
        s.settings.sessionMaxMs = s.settings.sessionMinMs;
    s.settings.offlineMinMs = MinutesMs(sConfigMgr->GetIntDefault("TortoiseBots.Pool.OfflineMinutes.Min", 5));
    s.settings.offlineMaxMs = MinutesMs(sConfigMgr->GetIntDefault("TortoiseBots.Pool.OfflineMinutes.Max", 20));
    if (s.settings.offlineMaxMs < s.settings.offlineMinMs)
        s.settings.offlineMaxMs = s.settings.offlineMinMs;
    // The day rhythm: the curve is a ceiling under the target, the ramp paces the change, and the departure knobs bound the
    // walks. A curve string that is not 24 values in 0..100 is refused whole, with the default kept and one line naming the key.
    world::DayRhythmSettings rhythm;
    rhythm.on = sConfigMgr->GetBoolDefault("AiPlayerbot.WorldDayRhythm", false);
    std::string const curve = sConfigMgr->GetStringDefault("AiPlayerbot.WorldDayRhythm.Curve",
        "55,45,35,30,30,30,35,45,55,60,65,70,75,75,75,80,85,90,95,100,100,100,90,70");
    if (!world::ParseDayRhythmCurve(curve, rhythm.curve))
    {
        rhythm.curve = world::kDayRhythmDefaultCurve;
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_ERROR, "TortoiseBots: AiPlayerbot.WorldDayRhythm.Curve is not 24 values in 0..100: the default day curve is used");
    }
    rhythm.minOnline = std::uint32_t(std::clamp<int32>(sConfigMgr->GetIntDefault("AiPlayerbot.WorldDayRhythm.MinOnline", 5), 1, std::int32_t(world::kPoolTargetMax)));
    rhythm.rampPerMinute = std::uint32_t(std::clamp<int32>(sConfigMgr->GetIntDefault("AiPlayerbot.WorldDayRhythm.RampPerMinute", 3), 1, 60));
    rhythm.walkMs = std::int64_t(std::clamp<int32>(sConfigMgr->GetIntDefault("AiPlayerbot.WorldDayRhythm.WalkSeconds", 90), 10, 300)) * 1000;
    rhythm.maxWalking = std::uint32_t(std::clamp<int32>(sConfigMgr->GetIntDefault("AiPlayerbot.WorldDayRhythm.MaxWalking", 10), 1, 50));
    rhythm.watchYd = float(std::clamp<int32>(sConfigMgr->GetIntDefault("AiPlayerbot.WorldDayRhythm.WatchYards", 100), 30, 200));
    rhythm.innYd = float(std::clamp<int32>(sConfigMgr->GetIntDefault("AiPlayerbot.WorldDayRhythm.InnYards", 200), 50, 500));
    dayrhythm::Configure(rhythm);
    s.settings.dayRhythm = rhythm.on;
    s.rhythmLastPassMs = 0;
    s.rhythmCarryMs = 0;
    dayrhythm::PinHour(-1);
    // The effective target is the configured one with the rhythm off and whenever no schedule is live. A reload while the
    // rhythm runs keeps the ramped value, so it is not thrown back to the day's peak for the ramp to walk down again.
    if (!rhythm.on || !s.running)
        s.settings.targetOnline = s.baseTarget;
    // The ladder's band math is built on the server's own level cap, never a hard-coded 60: a server with another cap splits
    // its levels the same way. Its four knobs are the engine's own (AiPlayerbot.LevelLadder*), already read on this build.
    s.settings.maxLevel = std::uint32_t(std::clamp<int32>(sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL), 2, 255));
    s.ladderConfigTried = false;
    ApplyLadderConfig(s);
    s.nextLadderBandLogMs = 0;
    s.nextLadderPassLogMs = 0;
}

LadderSettings LadderConfig()
{
    State& s = Get();
    if (!s.configured)
        LoadConfig();
    LadderSettings out;
    out.targetOnline = s.settings.targetOnline;
    out.maxLevel = s.settings.maxLevel;
    out.bandSize = s.settings.levelLadderBandSize;
    out.maxLevelSharePct = s.settings.levelLadderMaxLevelSharePct;
    out.levelLadder = s.settings.levelLadder;
    out.sessionMinMs = s.settings.sessionMinMs;
    out.sessionMaxMs = s.settings.sessionMaxMs;
    return out;
}

std::uint32_t StartupTargetOnline()
{
    State& s = Get();
    if (!s.configured)
        LoadConfig();
    return s.settings.targetOnline;
}

void StartAtStartup()
{
    State& s = Get();
    if (!s.configured)
        LoadConfig();
    world::PoolAutoStartInput const in{
        BotMgr::Instance().Enabled(),
        Enabled(),
        Reset::PoolAvailable(),
        Reset::PurgePaused(),
        s.settings.targetOnline,
        s.operatorStopped,
        s.running,
        s.stopping,
    };
    if (world::PoolShouldAutoStart(in))
    {
        s.autoStartPending = false;
        Start();
        return;
    }
    if (in.moduleEnabled && in.poolEnabled && in.purgePaused)
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO,
            "TortoiseBots: the pool is paused after a purge; `.tb pool start` resumes it");
    if (in.moduleEnabled && in.poolEnabled && !in.poolAvailable && Reset::Active()
        && in.targetOnline > 0 && !in.operatorStopped && !in.running && !in.stopping)
    {
        s.autoStartPending = true;
    }
}

bool Update(std::uint32_t diff)
{
    State& s = Get();
    if (!s.configured)
        LoadConfig();
    if (s.autoStartPending)
    {
        world::PoolAutoStartInput const in{
            BotMgr::Instance().Enabled(),
            Enabled(),
            Reset::PoolAvailable(),
            Reset::PurgePaused(),
            s.settings.targetOnline,
            s.operatorStopped,
            s.running,
            s.stopping,
        };
        if (world::PoolShouldAutoStart(in))
        {
            s.autoStartPending = false;
            Start();
        }
        else if (!Reset::Active())
            s.autoStartPending = false;
    }
    if (!s.running && !s.stopping)
        return false;
    if (!Enabled())
    {
        // The key went off (or a table vanished): no new logins, and the bots that are in the world are drained rather than left
        // behind with no one to end their sessions.
        if (!s.warnedOff)
        {
            s.warnedOff = true;
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_WARN, "TortoiseBots: the pool is off (TortoiseBots.Pool.Enable = 0, or its tables are missing): {}",
                Draining(s) ? "draining the bots in the world" : "nothing is scheduled");
        }
        s.running = false;
        s.stopping = Draining(s) != 0;
    }
    else if (!Reset::PoolAvailable())
    {
        // A startup reset is running (or failed): no new logins, but the bots in the world are still drained.
        if (!s.warnedReset)
        {
            s.warnedReset = true;
            Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_WARN, "TortoiseBots: the pool reset is in progress or failed: no new logins until the reset finishes or the server restarts; {}",
                Draining(s) ? "draining the bots in the world" : "nothing is scheduled");
        }
        s.running = false;
        s.stopping = Draining(s) != 0;
    }
    else
    {
        s.warnedOff = false;
        s.warnedReset = false;
    }
    s.accMs += diff;
    if (s.accMs < 1000)
        return false;
    s.accMs = 0;                          // one pass a second, whatever the tick's diff was
    // The engine reads aiplayerbot.conf lazily, on its first brain, and a pool with no brain in the world (EngineByDefault = 0)
    // may never build one: load it here, now that the world's stores are up, or the four ladder keys stay at the C++ defaults.
    // Once per config load only: a failed Initialize reads the whole file and the DB, so it must not run once a second.
    if (!s.ladderConfigTried)
    {
        s.ladderConfigTried = true;
        if (!engine::ConfigReady())
            (void)engine::EnsureConfig();
    }
    ApplyLadderConfig(s);
    return Pass(s);
}

SwitchResult Start()
{
    State& s = Get();
    if (!s.configured)
        LoadConfig();
    SwitchResult result;
    if (!Enabled())
    {
        result.message = "the pool is off (TortoiseBots.Pool.Enable = 0) or its tables are missing: see the server log";
        return result;
    }
    if (!Reset::PoolAvailable())
    {
        result.message = "the pool reset is in progress or failed: no new logins until it finishes or the server restarts";
        return result;
    }
    if (s.running)
    {
        std::uint32_t alliance = 0, horde = 0;
        std::uint32_t const counted = Counted(s, &alliance, &horde);
        result.ok = true;
        result.message = Trinity::StringFormat("the pool is already running (target {}, {} online: {} alliance, {} horde)",
            s.settings.targetOnline, counted, alliance, horde);
        return result;
    }
    // An explicit start is the admin act that un-retires a purged pool; the stored pause must clear before the pool may run,
    // otherwise the next restart would stop it again.
    std::string pauseWhy;
    if (Reset::PurgePaused() && !Reset::ClearPurgePause(pauseWhy))
    {
        result.message = "the pool was retired by a purge and the pause could not be cleared: " + pauseWhy;
        return result;
    }
    s.running = true;
    s.stopping = false;
    s.operatorStopped = false;
    s.autoStartPending = false;
    s.accMs = 0;
    s.watchClockMs = 0;
    for (auto& [guid, track] : s.bots)
        track.stallWatch = {};
    // The rhythm starts at the hour's goal, not at yesterday's target: the login cap paces the fill.
    s.settings.targetOnline = s.settings.dayRhythm ? DayRhythmGoalNow(s) : s.baseTarget;
    s.rhythmLastPassMs = NowMs();
    s.rhythmCarryMs = 0;
    s.rhythmStartedAtMs = s.rhythmLastPassMs;
    Refresh(s, NowMs());
    result.ok = true;
    result.message = Trinity::StringFormat("pool start: target {}, {} character(s) in the pool, logins {} per minute, sessions {}..{} min, offline {}..{} min",
        s.settings.targetOnline, s.bots.size(), s.settings.loginsPerMinute, s.settings.sessionMinMs / world::kPoolMinuteMs,
        s.settings.sessionMaxMs / world::kPoolMinuteMs, s.settings.offlineMinMs / world::kPoolMinuteMs, s.settings.offlineMaxMs / world::kPoolMinuteMs);
    Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: {}", result.message);
    return result;
}

SwitchResult Stop()
{
    State& s = Get();
    s.operatorStopped = true;
    s.autoStartPending = false;
    SwitchResult result;
    if (!s.running && !s.stopping)
    {
        result.message = "the pool is not running";
        return result;
    }
    if (s.stopping)
    {
        result.ok = true;
        result.message = Trinity::StringFormat("the pool is already stopping: {} pool bot(s) left", Draining(s));
        return result;
    }
    s.stopping = true;
    s.running = false;
    std::uint32_t const left = Draining(s);
    result.ok = true;
    result.message = Trinity::StringFormat("pool stop: {} pool bot(s) will be logged out, 5 per second", left);
    Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: {}", result.message);
    return result;
}

// A shutdown countdown starts: keep playing until only the seconds the drain needs remain (MaybeStartShutdownDrain, from the
// pass). A countdown too short to drain is drained as far as it goes; whatever is left meets the final teardown.
void ShutdownInitiated()
{
    State& s = Get();
    if (!s.configured)
        LoadConfig();
    if (s.shutdownPending)
        return;
    s.shutdownPending = true;
    s.shutdownWasRunning = s.running;
    std::uint32_t const left = Draining(s);
    if (left)
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO,
            "TortoiseBots: shutdown countdown started: the pool keeps playing and drains its {} bot(s) at five per second in the last {} s",
            left, world::PoolShutdownDrainSeconds(left));
}

void ShutdownCancelled()
{
    State& s = Get();
    if (!s.shutdownPending)
        return;
    s.shutdownPending = false;
    bool const drained = s.shutdownDrain;
    bool const resume = s.shutdownWasRunning;
    s.shutdownDrain = false;
    s.shutdownWasRunning = false;
    if (!drained || !resume)
        return;                       // nothing had started: the schedule is where it was
    s.running = true;
    s.stopping = false;
    Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: the server shutdown was cancelled: the pool resumes its schedule");
}

SwitchResult SetPopulation(std::string const& word)
{
    State& s = Get();
    if (!s.configured)
        LoadConfig();
    SwitchResult result;
    world::PoolPopulationTarget const resolved = world::PoolResolvePopulationTarget(word, s.settings.populationLow, s.settings.populationHigh);
    if (!resolved.ok)
    {
        result.message = resolved.error;
        return result;
    }
    std::uint32_t const previous = s.baseTarget;
    s.baseTarget = resolved.target;
    // Running, the rhythm's ramp takes the new peak to the hour's goal; a stopped pool has no pass to ramp, and its status
    // reads the effective target, so it takes the peak directly (LoadConfig already treats a stopped pool that way).
    if (!s.settings.dayRhythm || !s.running)
        s.settings.targetOnline = resolved.target;
    char const* then = s.stopping ? "the pool is stopping: it applies at the next start"
        : (!s.running ? "the pool is not running: run `.tb pool start`" : "the pool adds or logs out bots gradually");
    result.ok = true;
    result.message = Trinity::StringFormat("pool population target {} (was {}); {}", resolved.target, previous, then);
    Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO, "TortoiseBots: {}", result.message);
    return result;
}

std::vector<std::string> Status()
{
    State& s = Get();
    std::vector<std::string> lines;
    std::uint32_t alliance = 0, horde = 0;
    std::uint32_t const counted = Counted(s, &alliance, &horde);
    std::uint32_t due = 0;
    std::uint32_t inBg = 0;
    char const* state = s.stopping ? "stopping" : (s.running ? "running" : "stopped");
    std::vector<world::PoolBotState> states;
    states.reserve(s.bots.size());
    std::int64_t const now = NowMs();
    for (auto const& [guid, bot] : s.bots)
    {
        states.push_back(bot.state);
        if (bot.state.inBg)
            ++inBg;
        if (!bot.state.bound && bot.state.phase == world::PoolPhase::Offline && now >= bot.state.offlineUntilMs)
            ++due;
    }
    // D2: one session per account, so the pool cannot hold more online bots than the accounts its characters sit on.
    std::uint32_t const accounts = world::PoolAccountCount(states);
    std::string line = Trinity::StringFormat(
        "pool: state={} target={} online={} alliance={} horde={} size={} due={} in_bg={} logins_60s={} drain={} last_pass_us={}",
        state, s.settings.targetOnline, counted, alliance, horde, s.bots.size(), due, inBg,
        world::PoolRecentCount(s.logins, now, world::kPoolLoginWindowMs), Draining(s), s.lastPassUs);
    if (s.settings.targetOnline > accounts)
        line += Trinity::StringFormat(" capped by accounts: {}", accounts);
    if (s.settings.dayRhythm)
        line += " " + DayRhythmLine(s);
    lines.push_back(std::move(line));
    return lines;
}

SwitchResult RhythmStatus()
{
    State& s = Get();
    if (!s.configured)
        LoadConfig();
    SwitchResult result;
    if (!s.settings.dayRhythm)
    {
        result.message = "the day rhythm is off (AiPlayerbot.WorldDayRhythm = 0)";
        return result;
    }
    result.ok = true;
    result.message = DayRhythmLine(s);
    return result;
}

SwitchResult SetRhythmHour(std::string const& word)
{
    State& s = Get();
    if (!s.configured)
        LoadConfig();
    SwitchResult result;
    if (!s.settings.dayRhythm)
    {
        result.message = "the day rhythm is off (AiPlayerbot.WorldDayRhythm = 0)";
        return result;
    }
    if (word == "off")
    {
        dayrhythm::PinHour(-1);
        result.ok = true;
        result.message = "the day rhythm hour is the server's own again";
        return result;
    }
    if (word.empty() || !std::all_of(word.begin(), word.end(), [](char c) { return c >= '0' && c <= '9'; })
        || word.size() > 2 || std::stoi(word) > 23)
    {
        result.message = "usage: `.tb pool rhythm hour <0-23|off>`";
        return result;
    }
    int const hour = std::stoi(word);
    dayrhythm::PinHour(hour);
    result.ok = true;
    result.message = Trinity::StringFormat("the day rhythm hour is pinned at {:02} (in memory only; `.tb pool rhythm hour off` or `.reload config` clears it)", hour);
    return result;
}

} // namespace PoolScheduler
} // namespace pool
} // namespace TortoiseBots

#else

namespace TortoiseBots
{
namespace pool
{
namespace PoolScheduler
{

void LoadConfig() {}

void StartAtStartup() {}

std::uint32_t StartupTargetOnline()
{
    return 0;
}

bool Update(std::uint32_t /*diff*/)
{
    return false;
}

SwitchResult Start()
{
    SwitchResult result;
    result.message = "the bot engine is not built in (TORTOISEBOTS_SLICE1 is off): the pool neither starts nor schedules";
    return result;
}

SwitchResult Stop()
{
    SwitchResult result;
    result.message = "the bot engine is not built in (TORTOISEBOTS_SLICE1 is off): the pool is not running";
    return result;
}

void ShutdownInitiated() {}

void ShutdownCancelled() {}

SwitchResult SetPopulation(std::string const& /*word*/)
{
    SwitchResult result;
    result.message = "the bot engine is not built in (TORTOISEBOTS_SLICE1 is off): the pool has no target";
    return result;
}

SwitchResult RhythmStatus()
{
    SwitchResult result;
    result.message = "the bot engine is not built in (TORTOISEBOTS_SLICE1 is off): the pool has no day rhythm";
    return result;
}

SwitchResult SetRhythmHour(std::string const& /*word*/)
{
    SwitchResult result;
    result.message = "the bot engine is not built in (TORTOISEBOTS_SLICE1 is off): the pool has no day rhythm";
    return result;
}

std::vector<std::string> Status()
{
    return { "pool: state=off (the bot engine is not built in: TORTOISEBOTS_SLICE1 is off)" };
}

} // namespace PoolScheduler
} // namespace pool
} // namespace TortoiseBots

#endif
