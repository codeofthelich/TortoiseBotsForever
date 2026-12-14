#pragma once

// The gathering node trip rule (issue #302), pure: no core header, so forever/tools/test_gather_trip_plan.cpp runs it.
// The world half (forever/src/host/TbHostTravelPurposes.cpp) reads the facts from the bot and the config, then asks here.
//
// Why the trip exists at all on this core: the bot brain cannot loot a node (UnportedFeatures GatheringLoot). The host
// gathers instead (tbhost::prof::TickFreeGather: a free bot standing still takes the best node within 150 yd) and only
// when TortoiseBots.World.Professions = 1. So the trip is offered only with that key on; with it off nothing changes.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace tbhost
{
namespace travel
{

// ai::TravelDestinationPurpose bits (pinned against TravelValues.h in TbHostTravelPurposes.cpp).
constexpr uint32_t kGatherMiningPurpose = 1u << 15;
constexpr uint32_t kGatherHerbalismPurpose = 1u << 16;

// SkillLine ids of the two node skills (SKILL_MINING, SKILL_HERBALISM; pinned in TbHostTravelPurposes.cpp).
constexpr uint32_t kSkillMining = 186;
constexpr uint32_t kSkillHerbalism = 182;

// Turtle rule (NeedTravelPurposeValue): below level 10 every herb/ore errand was a walk through mobs the bot could not
// fight (147 errand deaths there); the nodes it passes are gathered by the host's own 150 yd scan anyway.
constexpr uint32_t kGatherTripMinLevel = 10;

// The search window for a free bot, the same local window the grind and trainer searches use above level 5 (2500 yd),
// not the Turtle 10000 yd: a node trip is a side errand, not a journey. Owned bots never ask (see GatherTripWorthProbing).
constexpr float kGatherRequestWindowYd = 2500.0f;

// The purpose a node's lock skill gives it: Mining or Herbalism, nothing for any other lock (chests, fishing pools, ...).
inline uint32_t GatherPurposeForLockSkill(uint32_t skillId)
{
    if (skillId == kSkillMining)
        return kGatherMiningPurpose;
    if (skillId == kSkillHerbalism)
        return kGatherHerbalismPurpose;
    return 0;
}

// A herb or ore trip has arrived at its own selected spawn, never at the node's closest one (review of 7ea52871e): a bot
// standing at a depleted spawn A that picked spawn B 500 yd away was "in" the node (TravelDestination::IsIn measures to
// its nearest spawn), went to work at A and never walked to B. Arrived: the selected spawn's map, within the
// destination's arrival radius of it.
inline bool GatherArrived(bool sameMapAsSelected, float distanceToSelectedYd, float arrivalRadiusYd)
{
    return sameMapAsSelected && distanceToSelectedYd <= arrivalRadiusYd;
}

// The skill a gather purpose trains; 0 for every other purpose (skinning and fishing are never a node trip here).
inline uint32_t GatherSkillForPurpose(uint32_t purpose)
{
    if (purpose == kGatherMiningPurpose)
        return kSkillMining;
    if (purpose == kGatherHerbalismPurpose)
        return kSkillHerbalism;
    return 0;
}

// What the trip decision knows about one bot, read on the world thread.
struct GatherTripFacts
{
    uint32_t purpose = 0;          // the asked purpose bit
    bool professionsOn = false;    // TortoiseBots.World.Professions: the host gathers on arrival only then
    bool freeBot = false;          // sRandomBotFacade.IsFreeBot: a pool bot nobody owns (the host tick asks the same)
    bool realPlayerMaster = false; // a real player commands it
    uint32_t level = 0;
    bool hasSkill = false;         // the purpose's skill is known
    uint32_t skill = 0;            // its value
    // The rank's own maximum (Apprentice 75, Journeyman 150, ...), as the node rule reads it (IsPossibleAt,
    // GetPureMaxSkillValue): no skill-up past it. Not level x 5 (Unit::GetMaxSkillValueForLevel, the weapon and defense
    // cap): gathering rises past that. Live check of 5fed5a8ea on forever-test5: a level-11 herbalist at 55/75 was
    // refused every trip (cap 55) while its own nearby gathering took it to 57.
    uint32_t skillCap = 0;
    // The node's tool is carried (a mining pick for Mining; Herbalism needs none), the check the gather errand makes
    // on arrival (GatherNodePolicy.h EvaluateGatherNode, TbAutoToolsPure.h HasRequiredGatherTool). Review of 7ea52871e:
    // with AutoTools off a miner without a pick kept walking to ore it could not mine.
    bool hasTool = true;
    bool nodeInReach = false;      // the shared search returns a node the pick would accept (see GatherProbePointAccepted)
};

// Everything but the reach: the reach probe (a destination search) is the costly part, so it only runs when this holds.
// The trip's on switch (#511, review of 439867098): the node index is built once at start from
// TortoiseBots.World.Professions, while the host's gather errand follows a config reload. A trip is offered only when
// both say on: turning the key on after start needs a restart (the index is empty until then, so no probe is wasted);
// turning it off takes effect on reload (no trip to a node nobody gathers).
inline bool GatherTravelOn(bool indexBuiltOn, bool keyNow)
{
    return indexBuiltOn && keyNow;
}

// Why the need refuses before any probe, or nullptr when it may probe (the reason the need's log line names).
inline char const* GatherNeedRefusal(GatherTripFacts const& f)
{
    if (!GatherSkillForPurpose(f.purpose))
        return "not-a-gather-purpose";
    if (!f.professionsOn)
        return "professions-off";
    if (!f.freeBot)
        return "not-a-free-bot";
    if (f.realPlayerMaster)
        return "real-player-master";
    if (f.level < kGatherTripMinLevel)
        return "below-level-10";
    if (!f.hasSkill)
        return "no-skill";
    if (!f.hasTool)
        return "no-tool";
    if (f.skill >= f.skillCap)
        return "skill-at-cap";
    return nullptr;
}

inline bool GatherTripWorthProbing(GatherTripFacts const& f)
{
    return GatherNeedRefusal(f) == nullptr;
}

// "need travel purpose::32768/65536".
inline bool GatherTripNeeded(GatherTripFacts const& f)
{
    return GatherTripWorthProbing(f) && f.nodeInReach;
}

// A node the shared search returned counts for the probe only if the chooser's pick would take it too: active for the
// bot, and not refused by the bot's own memory, which the pick reads (SetBestTarget: an empty gather spot remembered,
// an errand the bot died on twice). Issue #460's first follow-up: a probe that approves what the pick drops raises the
// need for a search that ends empty, every minute.
inline bool GatherProbePointAccepted(bool active, bool emptySpotRemembered, bool errandParked)
{
    return active && !emptySpotRemembered && !errandParked;
}

// ---------------------------------------------------------------------------------------------------------------------
// The probe never searches on the bot's own thread (review of 1f1b0a71a, high: GetPartitions waits for one of the shared
// destination workers, GetPartitionsLock, and then walks every node destination; asked inline by every eligible bot
// whose 30 s answer ran out, that stalled the world update the way #387's stalls did). The search runs in the
// background instead, at most kGatherProbeBudget at a time over all bots; the bot keeps its last answer until the result
// is in and is collected on a later ask.
// ---------------------------------------------------------------------------------------------------------------------

// Times are monotonic milliseconds (steady clock), never the wall clock.
constexpr long long kGatherProbeTtlMs = 30000;        // a collected answer stands this long (as TravelProbeCache::kTtlSec)
constexpr long long kGatherResultMaxAgeMs = 60000;    // a search result older than this (from its request) is never used
constexpr float kGatherOriginDriftYd = 50.0f;         // nor once the bot is this far from where it was asked
// After a search result was dropped because the bot left the origin while it ran (or the stored answer went stale
// there), wait this long before launching another search. The need value asks every few seconds while the bot walks;
// without the backoff each dropped result immediately launched another search that was dropped again.
constexpr long long kGatherSearchBackoffMs = 60000;
constexpr long long kGatherSweepEveryMs = 10000;      // the reaper runs at most this often
constexpr long long kGatherReapAfterMs = 120000;      // a slot nobody asked for this long is dropped

// Background node searches allowed in flight over all bots. They bound the need's probes; the chooser never searches
// for a gather trip at all (it takes the probe's own validated candidates).
constexpr uint32_t kGatherProbeBudget = 2;

enum class ProbeStep
{
    UseAnswer,   // keep the answer the bot has (or false when it has none): fresh, or a search is still running
    Collect,     // the background search is done: evaluate its points now (on the bot's thread, cheap) and store the answer
    Launch,      // start a background search; the bot keeps its old answer meanwhile
    Defer,       // the budget is full: keep the old answer and ask again on a later tick
};

// One ask of the probe. Never "wait": a pending search is either collected (done, and the collection budget allows it)
// or left running.
inline ProbeStep NextProbeStep(bool haveAnswer, long long answerAgeMs, bool pending, bool pendingDone, uint32_t inFlight,
    uint32_t budget = kGatherProbeBudget, bool collectAllowed = true, bool backoffActive = false)
{
    if (pending)
        return pendingDone && collectAllowed ? ProbeStep::Collect : ProbeStep::UseAnswer;
    if (haveAnswer && answerAgeMs >= 0 && answerAgeMs < kGatherProbeTtlMs)
        return ProbeStep::UseAnswer;
    if (backoffActive)
        return ProbeStep::UseAnswer;
    if (inFlight >= budget)
        return ProbeStep::Defer;
    return ProbeStep::Launch;
}

// ---------------------------------------------------------------------------------------------------------------------
// Collecting a finished search on the bot's thread (review of 439867098, high 1). The worker already decided everything
// static: the node's skill, grey and lock rules, and each spawn's own area, outgrown and level gates (through its kept
// area key, below).
// The bot's thread only adds what changes from moment to moment and costs nothing: the errand park, the empty-spot
// memory, and - for a spawn within sight - whether the node is there. Nearest first, stop at the first pass (every kept
// spawn, review of a024157fd), and at most kGatherCollectsPerWindow collections per kGatherCollectWindowMs over all
// bots (a collection that does not fit waits for a later ask; the search result keeps).
// ---------------------------------------------------------------------------------------------------------------------
constexpr uint32_t kGatherCollectsPerWindow = 4;
constexpr long long kGatherCollectWindowMs = 100;

struct CollectWindow
{
    long long startMs = 0;
    uint32_t used = 0;
};

// Takes one collection from the shared window when it allows one (and opens a new window when the old one ran out).
inline bool TakeWindowSlot(CollectWindow& w, long long nowMs, uint32_t limit, long long windowMs);
inline bool TakeCollectSlot(CollectWindow& w, long long nowMs)
{
    return TakeWindowSlot(w, nowMs, kGatherCollectsPerWindow, kGatherCollectWindowMs);
}

// ---------------------------------------------------------------------------------------------------------------------
// Terrain stays off the worker (review of 64145bd1f, high): a spawn's area is read from the terrain only on a bot's own
// update thread (a map thread; the core frees terrain grids on the world thread once the map threads have joined,
// World::Update -> TerrainMgr::Update), and kept per spawn for the life of the server (spawns are static). The worker
// judges a spawn only through its kept area key; a spawn with none yet does not pass and is handed back (the nearest
// kGatherAreaMissMax), the bot's thread reads at most kGatherAreaFillsPerWindow of them per kGatherCollectWindowMs over
// all bots, and the next ask searches again when it read any.
// ---------------------------------------------------------------------------------------------------------------------
constexpr std::size_t kGatherAreaMissMax = 32;
constexpr uint32_t kGatherAreaFillsPerWindow = 32;

// A shared per-window allowance (collections, area reads): true and counted while the window has room.
inline bool TakeWindowSlot(CollectWindow& w, long long nowMs, uint32_t limit, long long windowMs = kGatherCollectWindowMs)
{
    if (w.startMs == 0 || nowMs - w.startMs >= windowMs || nowMs < w.startMs)
    {
        w.startMs = nowMs;
        w.used = 0;
    }
    if (w.used >= limit)
        return false;
    ++w.used;
    return true;
}

// A kept area key is asked of the terrain itself, never of the spawn (review of 8028ba2f7, medium 2): a TravelMgr spawn is
// an AsyncGuidPosition whose getAreaFlag returns the area it cached on its first read, so a cold first read (outdoor
// instead of the WMO area) stayed wrong even after the tile was loaded. `terrainArea(map, x, y, z)` is the core's
// GetAreaId on the loaded tile.
template <typename Spawn, typename TerrainArea>
inline uint16_t AreaKeyFromTerrain(Spawn const& spawn, TerrainArea&& terrainArea)
{
    return uint16_t(terrainArea(spawn.GetMapId(), spawn.getX(), spawn.getY(), spawn.getZ()));
}

// A spawn's area is read on the bot's thread only when the bot's own map has the spawn's grid loaded (review of
// 789d83666): such a grid holds its terrain tile (map and vmap), so the read loads no file and returns the tile's real
// area, WMO included. Any other spawn stays missing, unkept, for a later collection.
inline bool AreaReadAllowed(bool onBotsMap, bool gridLoaded)
{
    return onBotsMap && gridLoaded;
}

// After a collection: search again on the next ask (instead of keeping the answer kGatherProbeTtlMs) only when no point
// passed and this collection read area keys the last search lacked, so the new search can judge them.
inline bool ReaskAfterAreaFill(bool answer, std::size_t areaKeysRead)
{
    return !answer && areaKeysRead > 0;
}

// Only a held result that does not re-ask is kept for kGatherProbeTtlMs. A result dropped because the bot moved off
// the origin, and a held result that re-asks after area keys were read, both start the search backoff.
inline bool CollectedResultKept(bool held, bool reaskAfterAreaFill)
{
    return held && !reaskAfterAreaFill;
}

// The `limit` nearest of `items` (by `distanceOf`), nearest first, ties in their given order. The worker prepares the
// collection's walk with it (review of 64145bd1f, medium 3: the bot's thread no longer flattens the whole result).
template <typename T, typename Distance>
inline std::vector<T> NearestFirst(std::vector<T> items, std::size_t limit, Distance&& distanceOf)
{
    std::stable_sort(items.begin(), items.end(), [&](T const& a, T const& b) { return distanceOf(a) < distanceOf(b); });
    if (items.size() > limit)
        items.resize(limit);
    return items;
}

// The boot fill of the gather spawn areas frees the grids it released every this many grids (review of b7b5392f0): at
// most this many terrain grids it loaded stay in memory at once.
constexpr std::size_t kBootFillCleanupEvery = 16;
// The elapsed time the boot fill hands TerrainInfo::CleanUpGrids to make its timer pass now (review of b9c09a130, high):
// CleanUpGrids(uint32) feeds TimeTracker::Update(int32), so the value must be a positive int32. UINT32_MAX became -1 and
// pushed the timer back: nothing was freed until the fill ended.
constexpr uint32_t kBootFillCleanupElapsedMs = uint32_t(std::numeric_limits<int32_t>::max());
static_assert(kBootFillCleanupElapsedMs <= uint32_t(std::numeric_limits<int32_t>::max()), "TimeTracker::Update takes int32");
static_assert(kBootFillCleanupElapsedMs > 60000u, "must pass TerrainInfo::CleanupInterval (1 min) at once");

// The spawns handed back for an area read (review of 80aa4eb3b): only those whose grid the bot's map had loaded when the
// bot asked (`loadedGrids`, sorted ids), nearest first, at most `limit`. The nearest missing spawns alone could all sit
// in unloaded grids, where nothing is read, and a loaded one farther away never got its turn. A spawn in an unloaded
// grid is left for a later search, when its grid may be loaded.
template <typename T, typename GridOf, typename Distance>
inline std::vector<T> MissingOnLoadedGrids(std::vector<T> missing, std::vector<uint32_t> const& loadedGrids,
    std::size_t limit, GridOf&& gridOf, Distance&& distanceOf)
{
    std::vector<T> onLoaded;
    for (T& m : missing)
        if (std::binary_search(loadedGrids.begin(), loadedGrids.end(), gridOf(m)))
            onLoaded.push_back(std::move(m));
    return NearestFirst(std::move(onLoaded), limit, std::forward<Distance>(distanceOf));
}

// The spawns the pick refused at its route or navmesh gate (review of 42152385): kept, all of them, in the bot's probe
// slot while the refusals still belong to where the bot is (same map, instance and session, within
// kGatherRefusalDriftYd of where the first was noted, for at most kGatherRefusalKeepMs, about a node respawn). Each
// search skips them before its 4-per-node cut, so a reachable spawn behind any number of refused nearer ones is
// reached; the set is bounded by the spawns in the search window and is dropped when the bot moves on.
constexpr float kGatherRefusalDriftYd = 250.0f;
constexpr long long kGatherRefusalKeepMs = 15LL * 60 * 1000;

inline bool RefusalsStillHold(bool sameMap, bool sameInstance, bool sameSession, float driftYd, long long ageMs)
{
    return sameMap && sameInstance && sameSession && driftYd <= kGatherRefusalDriftYd && ageMs >= 0 &&
        ageMs <= kGatherRefusalKeepMs;
}

// A node stands at a spawn only when a game object of the node's own entry is there, within the spot radius of that
// spawn (review of a592825b0, medium 2): the entry alone let a standing spawn B validate an empty spawn A in sight.
inline bool NodeStandsAtSpawn(bool sameEntry, float distance2dSqToSpawn, float spotRadiusYd)
{
    return sameEntry && distance2dSqToSpawn <= spotRadiusYd * spotRadiusYd;
}

// The cheap live check of one collected spawn: not parked, not remembered empty, and - within sight - seen standing.
inline bool LiveSpawnPasses(bool errandParked, bool emptySpotRemembered, bool withinSight, bool nodeSeen)
{
    return !errandParked && !emptySpotRemembered && (!withinSight || nodeSeen);
}

// The same check in cost order (review of 776de27c3, medium): the parked and remembered-empty lookups first, and the
// sight test (`seen`, a scan of the standing nodes) only for a spawn that passed both. Each is asked lazily.
template <typename Parked, typename Empty, typename Seen>
inline bool LiveSpawnPassesInOrder(Parked&& parked, Empty&& empty, bool withinSight, Seen&& seen)
{
    if (parked() || empty())
        return false;
    return !withinSight || seen();
}

// A herb or ore node standing in the bot's sight, resolved ONCE per collection from the bot's nearby game-object list
// (review of 776de27c3, medium): before, every in-sight candidate copied and scanned that whole list again.
struct StandingNode
{
    uint32_t entry = 0;
    float x = 0.0f;
    float y = 0.0f;
};

// Whether one of `standing` of entry `goEntry` stands at the spawn (NodeStandsAtSpawn on each node of that entry).
inline bool NodeStandsAmong(std::vector<StandingNode> const& standing, uint32_t goEntry, float spawnX, float spawnY,
    float spotRadiusYd)
{
    for (StandingNode const& node : standing)
    {
        float const dx = node.x - spawnX;
        float const dy = node.y - spawnY;
        if (NodeStandsAtSpawn(node.entry == goEntry, dx * dx + dy * dy, spotRadiusYd))
            return true;
    }
    return false;
}

// Over the collected points, nearest first: the first that passes ends the walk (review of a024157fd, medium 2: no fixed
// prefix, so 16 depleted nearer spawns cannot hide a 17th that stands). The walk is bounded by what the worker kept:
// every spawn within sight (the sight circle bounds them) and at most kGatherSpawnsPerEntry beyond it per node in the
// window. A point beyond sight passes unless parked or remembered empty, so the walk ends at the first such point.
// `pass(i)` is asked lazily.
template <typename Pass>
inline bool FirstLivePass(std::size_t count, Pass&& pass, std::size_t* looked = nullptr)
{
    for (std::size_t i = 0; i < count; ++i)
        if (pass(i))
        {
            if (looked)
                *looked = i + 1;
            return true;
        }
    if (looked)
        *looked = count;
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// The need on a chosen trip (review of 439867098, high 2): the chooser keeps "need travel purpose::<gather>" as the trip's
// continuing condition. The location-scoped probe only admits a trip; once the bot is on a selected trip of that purpose
// (ready, travelling or working), the need is the bot's own eligibility (Professions on, free, level, skill headroom),
// so walking away from the probe's origin never cancels the walk to the node it chose. The destination's own activity is
// judged separately by the travel target.
// ---------------------------------------------------------------------------------------------------------------------
inline bool GatherNeedAnswer(bool worthProbing, bool onSelectedTripOfPurpose, bool probeAnswer)
{
    if (!worthProbing)
        return false;
    return onSelectedTripOfPurpose || probeAnswer;
}

// A search result (and the answer built from it) belongs to the place and session it was asked from (review of
// 4eba29dd5, medium 1): a bot that changed map or instance, relogged (another session), walked off, or whose result is
// old gets nothing from it.
inline bool ResultUsable(bool sameMap, bool sameInstance, bool sameSession, float driftYd, long long ageMs)
{
    return sameMap && sameInstance && sameSession && driftYd <= kGatherOriginDriftYd && ageMs >= 0 &&
        ageMs <= kGatherResultMaxAgeMs;
}

// A slot the reaper drops: nothing running (or the run is done) and nobody asked for kGatherReapAfterMs.
inline bool SlotReapable(bool pending, bool pendingDone, long long idleMs)
{
    if (pending && !pendingDone)
        return false;
    return idleMs < 0 || idleMs >= kGatherReapAfterMs;
}

// ---------------------------------------------------------------------------------------------------------------------
// The node search's candidates (reviews of 1f1b0a71a and 4eba29dd5): a node destination is one template with all its
// spawns. GetPartitions keeps one point per destination and drops the whole template when its CLOSEST partition holds no
// spawn that passes the gates, so a nearer empty, refused or invalid spawn hid every other one. The search gates every
// spawn of the template first, keeps the nearest kGatherSpawnsPerEntry that pass, and files each under its own distance
// partition (the key GetCurrentPartition uses: the square of the first partition the distance fits under).
// ---------------------------------------------------------------------------------------------------------------------
constexpr std::size_t kGatherSpawnsPerEntry = 4;

struct SpawnCandidate
{
    float distance = 0.0f;        // from the search centre
    bool sameMap = false;
    bool levelValid = false;      // TravelMgr::IsLocationLevelValid for the purpose
    bool rememberedEmpty = false; // in the bot's empty-spot memory when it asked (a snapshot, GatherSpotPolicy.h)
    // The pick's own refusals, applied before the cut (review of 2de4d5ef8, medium 2): four spawns the pick would refuse
    // could fill the kept places and hide a fifth it would take.
    bool deathSpotAvoided = false; // in the bot's death-spot memory when it asked (the pick's "death spot avoided")
    bool unreachable = false;      // refused by the pick's route or navmesh gate here before (RefusalsStillHold)
    bool enemyHomeZone = false;    // in the enemy faction's home zone, by its kept area (the pick's "enemy home zone")
    bool hostileTown = false;      // among guards hostile to the bot (the pick's "hostile town guards", review of a024157fd)
    bool inSight = false;         // within InSightOfOrigin: the collection needs to see the node there
};

inline bool SpawnPasses(SpawnCandidate const& c, float window)
{
    return c.sameMap && c.levelValid && !c.rememberedEmpty && !c.deathSpotAvoided && !c.enemyHomeZone && !c.hostileTown && !c.unreachable &&
        (window <= 0.0f || c.distance <= window);
}

// Adversarial review of 718013e82, medium 2: the kept spawns are not a fixed four nearest that the live rules may all
// refuse. The empty-spot memory is applied before the pick (the worker gets a snapshot of it), and the pick keeps the
// nearest kGatherSpawnsPerEntry within sight AND the nearest kGatherSpawnsPerEntry beyond it: a spawn beyond sight passes
// the live rules unless its whole node is parked, so a nearby group of empty spawns no one remembers yet cannot hide them.
// "Within sight" counts from the search centre with kGatherOriginDriftYd to spare, the most the bot may have moved before
// its collection (ResultUsable), so a spawn beyond it is beyond the bot's sight then too.
inline bool InSightOfOrigin(float distanceYd, float sightYd)
{
    return distanceYd <= sightYd + kGatherOriginDriftYd;
}

// The indices of the nearest passing spawns, nearest first: every one within sight, and at most kGatherSpawnsPerEntry
// beyond it.
inline std::vector<std::size_t> PickSpawns(std::vector<SpawnCandidate> const& candidates, float window)
{
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < candidates.size(); ++i)
        if (SpawnPasses(candidates[i], window))
            out.push_back(i);
    std::sort(out.begin(), out.end(), [&](std::size_t a, std::size_t b)
    {
        return candidates[a].distance < candidates[b].distance || (candidates[a].distance == candidates[b].distance && a < b);
    });
    std::vector<std::size_t> kept;
    std::size_t beyond = 0;
    for (std::size_t i : out)
    {
        // Within sight every passing spawn is kept (reviews of 8028ba2f7 and 00ff2674b): only the collection sees which
        // stand, so any cap there let depleted spawns hide a standing one, every probe again. The sight circle bounds
        // them (InSightOfOrigin). Beyond sight the kGatherSpawnsPerEntry nearest are kept: those pass unless parked.
        if (candidates[i].inSight)
            kept.push_back(i);
        else if (beyond < kGatherSpawnsPerEntry)
        {
            ++beyond;
            kept.push_back(i);
        }
    }
    return kept;
}

// The partition key of a distance: partition * partition of the first partition above it; 0 past the last one.
template <typename Partitions>
inline uint32_t PartitionKeyFor(float distance, Partitions const& partitions)
{
    for (auto partition : partitions)
        if (distance < float(partition))
            return uint32_t(partition) * uint32_t(partition);
    return 0;
}

// The probe's answer over the points the search returned, in order: any point the pick would take.
struct ProbePoint
{
    bool active = false;
    bool emptySpotRemembered = false;
    bool errandParked = false;
};

template <typename Points>
inline bool AnyProbePointAccepted(Points const& points)
{
    for (ProbePoint const& p : points)
        if (GatherProbePointAccepted(p.active, p.emptySpotRemembered, p.errandParked))
            return true;
    return false;
}

} // namespace travel
} // namespace tbhost
