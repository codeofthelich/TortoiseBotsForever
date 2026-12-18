// Slice 6, package F6 (facts): the PURE half of the run leader's facts reader (forever/docs/RUN-S6-F-NOTES.md).
//
// `DungeonRun::Facts` (runtime/DungeonRunPolicy.h:1561) is what the run leader's decision header sees of the world. The ForeverCore reader
// (TbRunFacts.cpp) is split in two so that everything that is a DECISION about the numbers can be run and checked without a server:
//   * this header: plain data in, `Facts` out. No core type, no legacy type, only the policy header and the standard library. It holds the config
//     rules (what the glue forces), the guid handle table, the party roll-up, the reading of a step's creatures (units, patrollers, residue,
//     boss corpse, the pack-cleared gate's nearest leftover), the path readings (approach hop, island, good path) and the boss search.
//   * TbRunFacts.cpp: the core's public API (Group, Map, PathGenerator, Creature ...) that fills the plain structs below, on the world thread.
// `forever/tools/test_run_facts.cpp` includes this header alone and runs it on a synthetic party (g++ -std=c++17, the build VM).
//
// Every fact the glue cannot read gets the value that makes the run do LESS (findings rule of slice 1): see RUN-S6-F-FIELDS.tsv, one line per field.
#pragma once

#include "runtime/DungeonRunPolicy.h"
#include "runtime/RaidLayoutPolicy.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace TortoiseBots
{
namespace run
{
namespace facts
{
using DungeonRun::Facts;
using DungeonRun::MemberFact;
using DungeonRun::PackSpawnFact;
using DungeonRun::UnitFact;

// ---- the bounded work of one read (the per-bot budget of the spec, section 5.3) ----
// Lists are capped so one read never grows with the world: a list past its cap is cut (nearest first where the reader sorts) and `Cut` counts it.
constexpr std::size_t kMaxMembers = 40;         // the group's slots (a dungeon party is 5)
constexpr std::size_t kMaxListed = 48;          // units in `units`, `patrollers`, `packResidue`, `engagedUnits`, `partyAttackers`
constexpr std::size_t kMaxHopUnits = 8;         // hop-pull candidates examined
constexpr std::size_t kMaxHopPaths = 4;         // path queries for them (the rest are not listed: a hop unit not read is not pulled first)
constexpr std::uint32_t kWalkBackPullCap = 40;  // pulls a walk back may make on its way before it pauses (the policy's own cap is 8: ForeverCore respawns the dungeon's packs, 7200 s in WC)
constexpr float kWalkBackSeeYd = 30.0f;          // a walk back pulls the hostile that stands this close to the lead bot (see ReadHopUnits)
constexpr std::size_t kHandleCap = 4096;        // guid handles kept per run
// The step's OWN fight record (Run::stepOwnFought) resolved per tick, one object lookup each; a guid past it stays Unknown (alive until
// proven gone), so a long fight's record can never grow the read without bound.
constexpr std::size_t kStepFightLookups = 64;

// Whether the step's own fight record (Run::stepOwnFought) is the current step's. The host resolves the record every tick
// before the policy drops a finished step's one (TickBody): read without this, the row that starts after a step change
// takes the row just left for its own, a released runner among its units, and pulls or waits on it.
inline bool StepFightRecordOfStep(DungeonRun::Run const& run)
{
    return run.stepFoughtStep == run.step;
}

// #351: the fight read's own budget. `engagedUnits` keeps kMaxListed units, and the glue visits at most this many candidates (an attacker set entry,
// a victim, a PvE combat reference) to find them: four a kept unit, enough to meet a pack's units more than once. Without it a raid in a dense pull
// visits every reference of every bot, so the tick grows with the pack instead of the group.
constexpr std::size_t kMaxCombatVisits = 4 * kMaxListed;

// #1013: the rescue read of a plan point (ReadRescueFacts) is a read only when every grid its scan box touches is loaded: Map::Visit skips an
// unloaded grid without a word, and an empty answer from it used to read as "no hostile here" (live Stratholme: the wipe return judged the
// camp's point clear while the party stood far away). The flee and corpse reads already refuse such a scan; this is their rule for the rescue.
inline bool RescueScanIsRead(bool gridsLoaded)
{
    return gridsLoaded;
}

// #1013: where a creature holds a point the rescue read judges. A creature running home (evade mode) is invulnerable and walks to its home
// position, where it wakes on whoever stands there: it is read at its home, not on the way (the old read dropped it, and the wipe's killers
// stand in evade mode right after the wipe, so the return's read saw an empty camp). Every other creature holds where it stands.
struct HoldSpot
{
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
inline HoldSpot RescueHoldSpot(bool evading, HoldSpot const& now, HoldSpot const& home)
{
    return evading ? home : now;
}

// #1013 (live Stratholme: a lone Plagued Insect stalled every resume): a creature the rescue read leaves out because it cannot threaten the
// party. A critter or one-hp ambient creature, a passive or unattackable one, a civilian or trigger creature never wakes on a point
// (RescueUnitIgnored). A non-elite unit no plan row lists, at or below the party's lowest level, is lone trash (RescueUnitTrash) and left out
// only when it stands ALONE (DropLoneTrash: no other unit of the read within kRescueLoneYd (30 yd) of it): two or more together, or one above the
// party's level, are a camp no row owns (Dire Maul East) and hold the point. An elite, or a unit a plan row lists, is never left out.
struct RescueUnitObs
{
    bool ambient = false;
    bool passive = false;
    bool unattackable = false;
    bool civilian = false;
    bool trigger = false;
    bool normalRank = false;   // creature_template rank is not elite
    bool planListed = false;   // some plan row lists its entry
    std::uint32_t level = 0;
};
inline bool RescueUnitIgnored(RescueUnitObs const& o, std::uint32_t partyLowestLevel)
{
    if (o.ambient || o.passive || o.unattackable || o.civilian || o.trigger)
        return true;
    return false;
}
// Lone-trash candidate: a non-elite unit no plan row lists, no higher than the party's lowest level.
inline bool RescueUnitTrash(RescueUnitObs const& o, std::uint32_t partyLowestLevel)
{
    return o.normalRank && !o.planListed && o.level <= partyLowestLevel;
}
constexpr float kRescueLoneYd = 30.0f; // past a unit's aggro reach and its link radius: a camp spread 11-25 yd apart is no string of lone units
struct TrashObs
{
    HoldSpot at;
    bool trash = false; // RescueUnitTrash
};
// Which units of a read are dropped: a trash unit with no other unit of the read within kRescueLoneYd. `units` holds every unit the read kept
// (trash or not); the answer has one flag per unit.
inline std::vector<bool> DropLoneTrash(std::vector<TrashObs> const& units)
{
    std::vector<bool> drop(units.size(), false);
    for (std::size_t i = 0; i < units.size(); ++i)
    {
        if (!units[i].trash)
            continue;
        bool alone = true;
        for (std::size_t j = 0; j < units.size() && alone; ++j)
        {
            if (i == j)
                continue;
            float const dx = units[i].at.x - units[j].at.x;
            float const dy = units[i].at.y - units[j].at.y;
            float const dz = units[i].at.z - units[j].at.z;
            alone = dx * dx + dy * dy + dz * dz > kRescueLoneYd * kRescueLoneYd;
        }
        drop[i] = alone;
    }
    return drop;
}

// One fight read's visit budget: `Take` once per candidate the glue is about to look at; false = the budget is spent, and the read is incomplete this
// tick (`cut` counts the candidates it did not reach). A candidate never visited may be an engaged unit, so an incomplete read never claims nothing
// is engaged.
struct CombatBudget
{
    std::size_t visits = 0;
    std::size_t cut = 0;
    bool Take()
    {
        if (visits >= kMaxCombatVisits)
        {
            ++cut;
            return false;
        }
        ++visits;
        return true;
    }
    bool Complete() const { return cut == 0; }
};

// ---- configuration ----
// What the reader takes from the module's `aiplayerbot.conf` (the keys of PlayerbotAIConfig). Plain numbers, filled by TbRunFacts.cpp.
struct Config
{
    bool linkedDeath = false;
    bool fightForward = true;
    bool lightRest = true;
    // TortoiseBots.Run.RestCapExtend (default on): a full-flag rest row's cap waits on while the party is safe and
    // still recovering (DungeonRunPolicy's rest cap extension).
    bool restCapExtend = true;
    bool reviveRouteReturn = true;
    std::uint32_t routeReturnStallSec = 60;
    float routeReturnFarYd = 30.0f;
    float moveReachYd = 150.0f;             // AiPlayerbot.ReactDistance: one `walk`'s own far limit
    float followYd = 4.0f;                  // AiPlayerbot.RaidFollowDistance: the executor's stay deadband in a dungeon
    // TortoiseBots.Run.QuestSteps: the run's `quest` rows run (default 1). Off, a quest row pauses with its reason.
    bool questSteps = false;
    std::uint32_t routeReturnFightCeilingSec = 120;
    bool walkBackAfterWonFight = false;
    bool retreatAt2Dead = false;
    bool losPull = false;
    // AiPlayerbot.DungeonRunLootFfa (default 0): a loot step whose order is refused on the loot rules switches the
    // party to free-for-all for the carrier's loot and puts the method back after (DungeonRunPolicy.h LootFfaStep).
    bool lootFfa = false;
    float packClearMarginYd = 0.0f;
    std::uint32_t packClearRepulls = 0;
    std::uint32_t nearWipeStop = 0;
    std::uint32_t nearWipeStopMinutes = 0;
    bool nearWipeStopParty = false;
    // The rescue switches the run editor turns on when a plan stops making progress (the policy reads them every tick, so a conf
    // reload counts at once): the straggler pull, the respawn nest, the firing stand and its clearance and discipline, the
    // walk-back rescue and the pull's aggro estimate with its ceiling and ring.
    bool stragglerPull = false;
    bool respawnNest = false;
    bool pullStand = false;
    bool standClearance = false;
    bool standDiscipline = false;
    bool standPullLosPause = false;
    bool standPullLeash = true;
    bool standPullPlainFallback = false;   // #1028: a stand pull's patroller that never came into shot is pulled plain, no pause
    bool walkBackRescue = true;
    bool stallGuards = false;
    bool resumeLiveGate = true; // AiPlayerbot.DungeonRunResumeLiveGate (#1013)
    bool aggroEstimate = false;
    std::uint32_t aggroCeiling = 0;
    bool aggroWalkRing = false;
    // The automatic crowd control (AiPlayerbot.DungeonRunAutoCc): the run marks the pack from the families the party
    // knows when the pull brings more than autoCcAbove bodies; the fear families only with autoCcRisky.
    bool autoCc = false;
    std::uint32_t autoCcAbove = 2;
    bool autoCcRisky = false;
    // AiPlayerbot.DungeonRunSwim: the run's moves may swim (MoveMaySwim, the swim rule of TbRunLiquid.h).
    bool swim = false;
    // The pull's healer mana gate (AiPlayerbot.DungeonRunPullHealerMana / ...AfterDeath / ...WaitSec / ...Floor):
    // the line a healer must reach before a pull, the higher line after a death, how long the rest is held and the floor
    // under which the run pauses instead of pulling.
    std::uint32_t pullHealerMana = 40;
    std::uint32_t pullHealerManaAfterDeath = 70;
    std::uint32_t pullHealerWaitSec = 90;
    std::uint32_t pullHealerFloor = 20;
    // The party's walk back after a graveyard return and the fight ceiling's wait for a returning member (#930, #921).
    std::uint32_t fightWalkerWaitSec = 600;
    float returnWalkBackYd = 60.0f;
    std::uint32_t returnWalkBackIdleSec = 30;
    std::uint32_t returnWalkBackTries = 3;
};

// Copies what the glue implements and FORCES the rest to its OFF value, whatever the conf says (a feature whose reader is not ported must not
// run on facts it never gets): the firing stand, the pull-aggro estimate, totem focus, the aura-gated skip, the respawn nest, the straggler
// pull, the rez hold, loot free-for-all, the dry walk, the rescue and return teleports (GM powers: walk-back rescue, teleport return,
// the revive stand-still hold) and the raid sub-rules (a raid run sets raid.on in RollUpRaid; everything under it but the facts is forced off).
inline void ApplyConfig(Facts& f, Config const& c)
{
    f.fightForward = c.fightForward;
    f.lightRest = c.lightRest;
    f.restCapExtend = c.restCapExtend;
    f.reviveRouteReturn = c.reviveRouteReturn;
    f.routeReturnStallMs = c.routeReturnStallSec * 1000u;
    f.routeReturnFarYd = c.routeReturnFarYd;
    f.moveReachYd = c.moveReachYd;
    f.followYd = c.followYd;
    f.questStepsOn = c.questSteps;
    f.routeReturnFightCeilingMs = c.routeReturnFightCeilingSec * 1000u;
    f.walkBackAfterWonFight = c.walkBackAfterWonFight;
    f.retreatAt2Dead = c.retreatAt2Dead;
    f.losPull = c.losPull;
    f.packClearMarginYd = c.packClearMarginYd;
    f.packClearRepulls = c.packClearRepulls;
    f.linkedDeath = c.linkedDeath;
    f.nearWipeStopCount = DungeonRun::NearWipeStopCount(false, c.nearWipeStopParty, c.nearWipeStop);
    f.nearWipeStopWindowMs = c.nearWipeStopMinutes * 60000u;
    f.swim = c.swim;
    // on here: the pull's healer gate (WC run 8: the tank died first, out of its healer's reach) and the respawn-aware walk back's pull cap
    f.healerPullGate = true;
    f.pullHealerMana = c.pullHealerMana;
    f.pullHealerManaAfterDeath = c.pullHealerManaAfterDeath;
    f.pullHealerWaitMs = c.pullHealerWaitSec * 1000u;
    f.pullHealerFloor = c.pullHealerFloor;
    f.fightWalkerWaitMs = c.fightWalkerWaitSec * 1000u;
    f.returnWalkBackYd = c.returnWalkBackYd;
    f.returnWalkBackIdleMs = c.returnWalkBackIdleSec * 1000u;
    f.returnWalkBackTries = c.returnWalkBackTries;
    f.walkBackPullCap = kWalkBackPullCap;
    // The rescue switches: read from the conf every tick (a reload switches them mid-run).
    f.stragglerPull = c.stragglerPull;
    f.respawnNest = c.respawnNest;
    f.pullStand = c.pullStand;
    f.standClearance = c.standClearance;
    f.standDiscipline = c.standDiscipline;
    f.standPullLosPause = c.standPullLosPause;
    f.standPullLeash = c.standPullLeash;
    f.standPullPlainFallback = c.standPullPlainFallback;
    f.walkBackRescue = c.walkBackRescue;
    f.stallGuards = c.stallGuards;
    f.resumeLiveGate = c.resumeLiveGate;
    f.joinerCeiling = c.aggroEstimate ? c.aggroCeiling : 0;
    f.aggroWalkRing = c.aggroEstimate && c.aggroWalkRing;
    f.autoCc = c.autoCc;
    f.autoCcAbove = c.autoCcAbove;
    f.autoCcRisky = c.autoCc && c.autoCcRisky;
    // forced off (no reader ported, or a feature this host does not carry out)
    f.standPullPreCc = false;
    f.totemFocus = false;
    f.auraGatedTargets = false;
    f.packFocusSparesTacticUnits = false;
    f.dryWalk = false;
    f.teleportReturnYd = 0.0f;
    f.reviveHoldYd = 0.0f;
    f.lootFfaOn = false;
    f.rezHold = false;
    f.botKeysForPlayers = false;
}

// ---- the run cc families a class knows ----
// WoW class ids (SharedDefines.h CLASS_*): the pure half carries no core header.
constexpr std::uint8_t kClassPaladin = 2;
constexpr std::uint8_t kClassHunter = 3;
constexpr std::uint8_t kClassRogue = 4;
constexpr std::uint8_t kClassPriest = 5;
constexpr std::uint8_t kClassWarlock = 9;
constexpr std::uint8_t kClassDruid = 11;

template <class KnowsSpell, class Spell, std::size_t N>
inline bool KnowsAnyRunCcSpell(KnowsSpell const& knows, Spell const (&spells)[N])
{
    for (Spell spell : spells)
        if (knows(spell))
            return true;
    return false;
}

// The run cc families a class carries besides Polymorph: a family only while the bot has learned one of its ranks. The
// mage's Polymorph is MemberFact::polymorph (MemberCc adds it), so a mage carries no bit here; a class with no run
// family of its own (warrior, shaman, ...) carries none.
template <class KnowsSpell>
inline std::uint32_t KnownRunCcForClass(std::uint8_t cls, KnowsSpell const& knows)
{
    using DungeonRun::CcBit;
    using DungeonRun::CcFamily;
    switch (cls)
    {
        case kClassPriest:
            return KnowsAnyRunCcSpell(knows, DungeonRun::kShackleUndeadSpells) ? CcBit(CcFamily::Shackle) : 0u;
        case kClassWarlock:
            return (KnowsAnyRunCcSpell(knows, DungeonRun::kBanishSpells) ? CcBit(CcFamily::Banish) : 0u) |
                (KnowsAnyRunCcSpell(knows, DungeonRun::kFearSpells) ? CcBit(CcFamily::Fear) : 0u);
        case kClassRogue:
            return KnowsAnyRunCcSpell(knows, DungeonRun::kSapSpells) ? CcBit(CcFamily::Sap) : 0u;
        case kClassDruid:
            return KnowsAnyRunCcSpell(knows, DungeonRun::kHibernateSpells) ? CcBit(CcFamily::Hibernate) : 0u;
        case kClassHunter:
            return (KnowsAnyRunCcSpell(knows, DungeonRun::kFreezingTrapSpells) ? CcBit(CcFamily::FreezingTrap) : 0u) |
                (KnowsAnyRunCcSpell(knows, DungeonRun::kScareBeastSpells) ? CcBit(CcFamily::ScareBeast) : 0u);
        case kClassPaladin:
            return KnowsAnyRunCcSpell(knows, DungeonRun::kRepentanceSpells) ? CcBit(CcFamily::Repentance) : 0u;
        default:
            return 0u;
    }
}

// ---- guid handles ----
// P keys units by `std::uint64_t` (UnitFact::guid); a ForeverCore ObjectGuid has 128 bits and a hash cannot be turned back (WIDE-PASS-R1-NOTES.md:101).
// A handle is a counter handed out once per guid and kept for the run: stable across ticks, never reused, 0 = none. A handle the table dropped
// (older than `kKeepMs` with the table at its cap) no longer resolves: an unresolved handle is "gone", never a guess.
template <class Key>
class HandleTable
{
public:
    static constexpr std::uint32_t kKeepMs = 600000;

    std::uint64_t Handle(Key const& key, std::uint32_t nowMs)
    {
        auto const it = _byKey.find(key);
        if (it != _byKey.end())
        {
            it->second.seenMs = nowMs;
            return it->second.handle;
        }
        if (_byKey.size() >= kHandleCap)
            Trim(nowMs);
        std::uint64_t const handle = _next++;
        _byKey.emplace(key, Entry{handle, nowMs});
        _byHandle.emplace(handle, key);
        return handle;
    }
    bool Resolve(std::uint64_t handle, Key& out) const
    {
        auto const it = _byHandle.find(handle);
        if (it == _byHandle.end())
            return false;
        out = it->second;
        return true;
    }
    std::size_t Size() const { return _byKey.size(); }
    std::uint64_t Issued() const { return _next - 1; }

private:
    struct Entry
    {
        std::uint64_t handle;
        std::uint32_t seenMs;
    };
    // Drops what was not seen for kKeepMs; when that frees nothing the older half goes (a handle stays valid for ten minutes at least).
    void Trim(std::uint32_t nowMs)
    {
        for (auto it = _byKey.begin(); it != _byKey.end();)
        {
            if (nowMs - it->second.seenMs > kKeepMs)
            {
                _byHandle.erase(it->second.handle);
                it = _byKey.erase(it);
            }
            else
                ++it;
        }
        if (_byKey.size() < kHandleCap)
            return;
        std::vector<std::uint32_t> ages;
        for (auto const& kv : _byKey)
            ages.push_back(kv.second.seenMs);
        std::nth_element(ages.begin(), ages.begin() + ages.size() / 2, ages.end());
        std::uint32_t const cut = ages[ages.size() / 2];
        for (auto it = _byKey.begin(); it != _byKey.end();)
        {
            if (it->second.seenMs <= cut)
            {
                _byHandle.erase(it->second.handle);
                it = _byKey.erase(it);
            }
            else
                ++it;
        }
    }
    std::map<Key, Entry> _byKey;
    std::unordered_map<std::uint64_t, Key> _byHandle;
    std::uint64_t _next = 1;
};

// The row's own recorded units as full guids, the shape a map thread's chase veto can compare a live target against
// (RunRec::chaseRowOwn): the record keeps the read's handles, and a key that does not resolve is no unit any more. Two
// records are the row's own, and both are published: the units its fight took (Run::stepOwnFought) and the pack its pull
// took (Run::joinerPack) — a unit the row itself listed for the pull, which the tank must reach whether or not the fight has
// recorded it yet. Nothing else decides: a handle is published whether its unit read alive, dead or gone, and whether it fell
// past the tick's kStepFightLookups budget. The host publishes after every facts read and again after the policy's tick,
// which is what records both.
template <class Guid, class Resolve>
void FillChaseRowOwn(DungeonRun::Run const& r, Resolve&& resolve, std::unordered_set<Guid>& out)
{
    out.clear();
    auto const publish = [&out, &resolve](std::uint64_t handle)
    {
        Guid guid;
        if (resolve(handle, guid))
            out.insert(guid);
    };
    for (std::uint64_t handle : r.stepOwnFought)
        publish(handle);
    for (std::uint64_t handle : r.joinerPack)
        publish(handle);
}

// ---- the party ----
// One slot of the lead's group, as the world gave it. `present` = a player in the world on a map (not logging in or out, not being teleported):
// an absent member counts as dead and far (spec 5.3 "Roster, roles"), so P waits and never pulls.

// #968 r2: who counts as the party's resurrector (Facts::rezzer, the near-wipe's partial-loss test in WipePartyCollapsed). The
// same rule as `.tb state` (TbPartyState.cpp CrewFacts, h3::MemberKnowsOocResurrection): a priest, paladin or shaman counts
// only once it KNOWS its out-of-combat resurrection (a paladin or shaman under level 12 does not), and a druid counts when it
// has a Rebirth ready (known, off cooldown, its reagent in the bags) and the regroup's rez hold is on (RezHoldPolicy.h RezClass::Druid casts it there; forced on on this host,
// TbRunFacts.cpp ReadRezRoster).
inline bool RunRezzerCounts(bool knowsOocResurrection, bool rebirthReady, bool rezHoldOn)
{
    return knowsOocResurrection || (rebirthReady && rezHoldOn);
}

struct PartyEntry
{
    std::string name;
    bool present = false;
    bool alive = false;
    bool isLead = false;
    bool inCombat = false;          // the bot or its living pet
    bool usesMana = false;
    bool healer = false;
    bool dps = false;               // not a tank, not a healer
    bool tank = false;              // IsTankMember: read on a dead member too, for the raid's tank totals
    bool eating = false;            // a seated meal or drink
    // Dead and released already, running back to its corpse (PLAYER_FLAGS_GHOST; dead rows only): its own resurrection,
    // not the run's revive, brings it back, so the revive bring covers only the members revive raised (RevivePartySent),
    // and a full wipe's return waits for it (WipeGhostReturn).
    bool ghost = false;
    bool canResurrect = false;      // RunRezzerCounts: a known out-of-combat resurrection, or a known Rebirth under the rez hold
    std::uint32_t healthPct = 100;
    std::uint32_t manaPct = 100;
    MemberFact fact;                // name, yd, dz, x, y, z, inCombat, attackers, offPlanMap, ... (living members only)
};

// The party loop of ReadRunFacts (commands/Commander.cpp:11936-12075), without the raid and cc branches.
inline void RollUpParty(Facts& f, std::vector<PartyEntry> const& party)
{
    for (PartyEntry const& e : party)
    {
        ++f.total;
        if (!e.present || !e.alive)
        {
            ++f.dead;
            f.deadNames.push_back(e.name);
            if (e.present && e.ghost)
            {
                ++f.ghosts;
                f.ghostNames.push_back(e.name);
            }
            if (!e.present)
            {
                f.absentNames.push_back(e.name);
                f.maxMemberYd = std::max(f.maxMemberYd, 1000.0f);
            }
            continue;
        }
        ++f.alive;
        if (e.inCombat)
            f.anyInCombat = true;
        if (e.isLead)
            f.leadInCombat = e.inCombat;
        f.maxMemberYd = std::max(f.maxMemberYd, e.fact.yd);
        f.members.push_back(e.fact);
        if (e.eating)
            ++f.eating;
        if (e.canResurrect && !e.inCombat)
            f.rezzer = true;
        if (e.canResurrect)
            f.rezzerAlive = true; // #968 r5: in combat or not
        f.minHealthPct = std::min(f.minHealthPct, e.healthPct);
        if (e.usesMana)
        {
            if (e.healer)
                f.minHealerManaPct = std::min(f.minHealerManaPct, e.manaPct);
            else
                f.minManaPct = std::min(f.minManaPct, e.manaPct);
        }
        if (e.dps)
            ++f.dpsAlive;
    }
}

// The raid half of the roll-up (#351), called right after RollUpParty for a raid run only: the party loop above fills what a party and a
// raid share (total, alive, dead, the member rows, the roles' own floors), and this adds the raid's shape and the raid's rest floor.
//
// Per run tick (1 s) the cost of a raid run is bounded by the group, not by the world: <= 40 member rows read (kMaxMembers), no line-of-sight
// query in the party read (the healer pull gate is off, HealerOutOfReach returns early on raid.on), a rez roster of <= 40 entries only while
// someone is dead, ONE run order a tick (a party-wide batch of <= 40 entries), <= 40 binding slots per sync, and death / off-map events are
// edge triggered (<= 40 of each a tick) into the existing 1024-event ring. One-time: <= 39 role sets at the start, <= 39 restores and <= 40
// `stay` at the end. First version: pathing and trash only, no raid boss rules, no off-tank guard order, no healer guard.
inline void RollUpRaid(Facts& f, std::vector<PartyEntry> const& party, Config const& c)
{
    f.raid.on = true;
    f.raid.tanksTotal = f.raid.tanksDead = 0;
    f.raid.healersTotal = f.raid.healersDead = 0;
    std::vector<std::uint32_t> health, mana;   // the living, present members' readings (an absent one is no reading)
    for (PartyEntry const& e : party)
    {
        // An absent member is not "alive and able" (spec 5.3 "Roster, roles"): its last known role keeps it in the role totals, counted dead, the
        // same way RollUpParty counts it in the group's dead. A raid that loses its only healer therefore reads every healer dead (the core down),
        // not zero healers, and the wipe check sees the loss of all healing.
        bool const able = e.present && e.alive;
        bool const tank = e.tank;
        bool const heal = !e.tank && e.healer;
        if (tank)
        {
            ++f.raid.tanksTotal;
            if (!able)
                ++f.raid.tanksDead;
        }
        if (heal)
        {
            ++f.raid.healersTotal;
            if (!able)
                ++f.raid.healersDead;
        }
        if (!able)
            continue;
        health.push_back(e.healthPct);
        if (e.usesMana && !e.healer)
            mana.push_back(e.manaPct);
    }
    // The raid's rest floor ignores the lowest kRaidRestIgnorePct of the readings: one bot at 5 % does not rest a 20-member raid, while a
    // party rule would (RollUpParty's plain minimum, above).
    if (!health.empty())
        f.minHealthPct = RaidLayout::RestFloor(health, RaidLayout::kRaidRestIgnorePct);
    if (!mana.empty())
        f.minManaPct = RaidLayout::RestFloor(mana, RaidLayout::kRaidRestIgnorePct);
    // The near-wipe stop is a raid's (AiPlayerbot.DungeonRunNearWipeStop); a party gets it only with its own key.
    f.nearWipeStopCount = DungeonRun::NearWipeStopCount(true, c.nearWipeStopParty, c.nearWipeStop);
    // Everything else of the raid's rules is forced off: this version runs a raid's pathing and trash, not its boss fights.
    f.raid.bossRules = false;
    f.raid.healerGuard = false;
    f.raid.guardLeavesAssigned = false;
    f.raid.auraTactics = false;
    f.raid.tankPost = false;
    f.raid.guardClockHittable = false;
    f.raid.tanks.clear();
    f.raid.offTanksAlive.clear();
    f.raid.bossOffTanksAlive.clear();
    f.raid.walkAttackers.clear();
}

// ---- creatures of a step ----
// One creature the grid search found, with what the policy classifies it by. `handle` is the guid handle.
struct CreatureObs
{
    std::uint64_t handle = 0;
    std::uint32_t entry = 0;
    std::uint32_t formOf = 0;       // the entry a script changed it away from: ForeverCore has no such record, so always 0 (not known)
    bool alive = true;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float distLead = 0.0f;
    bool hasSpawn = false;          // a database spawn row (CreatureData)
    float spawnX = 0.0f, spawnY = 0.0f, spawnZ = 0.0f;
    bool ownWaypoint = false;       // its default movement type is WAYPOINT
    bool followsWaypointLeader = false;
    // The formation it walks in (fx::FormationOf: its CreatureGroup's leader handle, or its own handle when it walks in
    // none; 0: not read). Kept on the facts on a stand-pull pull row only (UnitFact::formation, ScopeStandPullFacts).
    std::uint64_t formation = 0;
    // The step's authored spawn identity: the step has a resolved unit row of this creature's entry, and this
    // creature's own spawn row is one of the step's rows (PullReadIn::stepAuthoredSpawn/authoredSpawn).
    bool stepAuthoredSpawn = false;
    bool authoredSpawn = false;
    bool airborne = false;
    bool hostile = true;
    bool stealthed = false;
    bool evading = false;
    // Running from the fight at low health (UNIT_STATE_FLEEING, or a flee / seek-assistance motion): UnitFact::fleeing.
    bool fleeing = false;
    bool attackable = true;
    bool selectable = true;
    bool caster = false;
    bool normalRank = false;
    std::uint32_t level = 0;
    // A units hold's wave unit: awake and fighting (a victim), and whom it is on: the lead bot, a healer (HoldEngageTarget sends the tank at it).
    bool engaged = false;
    // In combat right now (Unit::IsInCombat): the key NPC of a crew-guard event fighting holds the party's rest (KeyNpcRestHolds).
    bool inCombat = false;
    bool victimLead = false;
    bool victimHealer = false;
    // Its victim's handle (Ctx::H), 0 for none: a hold unit whose victim is the escort NPC (Facts::eventNpcGuid) is the
    // escort's attacker.
    std::uint64_t victim = 0;
    // Its victim is a friendly creature of the world (no owner: not a pet or guardian; friendly to the lead bot, not a party bot), and where
    // that creature stands: the freed crew of a kPlanFlagCrewGuard hold (UnitFact::victimCrew).
    bool victimCrew = false;
    float crewX = 0.0f, crewY = 0.0f, crewZ = 0.0f;
    std::uint32_t creatureType = 0;
    // G8 crowd control: a run crowd-control aura on it (polymorph family), its soonest-ending remaining time (0: none or not read) and the families it is immune to (CcBit).
    bool polymorphed = false;
    std::uint32_t ccRemainMs = 0;
    std::uint32_t ccImmune = 0;
    float healthPct = -1.0f;        // -1: not read
    bool protectionCleared = false; // only a positive attackability check on the event target
};

// The floor under a flier: found + z. Asked only when AirborneFloorAsked says (one height query).
using GroundFn = std::function<bool(CreatureObs const&, float& groundZ)>;

inline float Dist3(float ax, float ay, float az, float bx, float by, float bz)
{
    return ai::PlanDistance(ax, ay, az, bx, by, bz);
}

// ---- the fear families' room (UnitFact::fleeRoomYd) ----
// A living creature the glue's nearby scan found around the step point (before the pull) or the lead bot (in a fight):
// any entry, where it stood and, when it has a database spawn, where that spawn is. The room's only source.
struct NearbyObs
{
    std::uint64_t handle = 0;
    std::uint32_t entry = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    // A DB spawn (CreatureData): the pack's own members are the creatures spawned inside the step's radius
    // (kSpawnOwnTolYd, the pull read's rule), not every creature of its entry (two adjacent packs may share one).
    bool hasSpawn = false;
    float spawnX = 0.0f, spawnY = 0.0f, spawnZ = 0.0f;
};

// The 3D distance from a unit to the nearest creature `nearby` lists that is none of its own pack (`own`), and never the
// unit itself. -1: the scan found none that is not its pack, which is the full scan radius of open space or more.
inline float FleeRoomYd(UnitFact const& unit, std::vector<NearbyObs> const& nearby,
    std::function<bool(NearbyObs const&)> const& own)
{
    float best = -1.0f;
    for (NearbyObs const& other : nearby)
    {
        if (!other.handle || other.handle == unit.guid || own(other))
            continue;
        float const yd = Dist3(other.x, other.y, other.z, unit.x, unit.y, unit.z);
        if (best < 0.0f || yd < best)
            best = yd;
    }
    return best;
}

// The unit's room to run: read only while the automatic crowd control's risky key is on, the nearby scan answered this
// tick and a fear family fits the unit (Fear works on every creature type, Scare Beast on beasts). A read with no other
// pack in it is open room, so the policy's 35 yd threshold passes. -1 otherwise: no fear family is picked.
inline float FearRoomFor(Facts const& f, UnitFact const& unit, std::vector<NearbyObs> const& nearby,
    std::function<bool(NearbyObs const&)> const& own, bool read)
{
    using DungeonRun::CcBit;
    using DungeonRun::CcFamily;
    if (!f.autoCc || !f.autoCcRisky || !read)
        return -1.0f;
    bool const fear = DungeonRun::CcFits(CcFamily::Fear, unit.creatureType) && !(unit.ccImmune & CcBit(CcFamily::Fear));
    bool const scare = DungeonRun::CcFits(CcFamily::ScareBeast, unit.creatureType) && !(unit.ccImmune & CcBit(CcFamily::ScareBeast));
    if (!fear && !scare)
        return -1.0f;
    float const room = FleeRoomYd(unit, nearby, own);
    return room >= 0.0f ? room : 1000.0f;   // nothing else stands near: the scan's radius of open space at least
}

// The room of a pull step's units: its pack is the creatures the step already reads plus every creature whose database
// spawn lies within its radius (kSpawnOwnTolYd): two adjacent packs of one entry stay apart, so the second one closes
// the room. A pack member that walked away is still the step's own (its spawn says so).
inline void FillFleeRoomForPack(Facts& f, float x, float y, float z, float radius, std::vector<NearbyObs> const& nearby,
    bool read)
{
    if (!f.autoCc || !f.autoCcRisky)
        return;
    std::unordered_set<std::uint64_t> pack;
    for (std::vector<UnitFact> const* const list : {&f.units, &f.patrollers, &f.packResidue})
        for (UnitFact const& u : *list)
            pack.insert(u.guid);
    auto const own = [&pack, x, y, z, radius](NearbyObs const& other)
    {
        if (pack.count(other.handle))
            return true;
        return other.hasSpawn && Dist3(other.spawnX, other.spawnY, other.spawnZ, x, y, z) <= radius + DungeonRun::kSpawnOwnTolYd;
    };
    for (UnitFact& u : f.units)
        u.fleeRoomYd = FearRoomFor(f, u, nearby, own, read);
}

// The room of the fight's attackers: every unit the fight already reads is its pack (engaged, attacking a party bot,
// kill-first, holding the lead), so only a creature the fight does not hold closes it. A candidate whose whole 35 yd
// around it the scan did not cover keeps -1: a pack just past the scan's edge is no clearance.
inline void FillFleeRoomForFight(Facts& f, float x, float y, float z, float scanRadius,
    std::vector<NearbyObs> const& nearby, bool read)
{
    if (!f.autoCc || !f.autoCcRisky)
        return;
    std::unordered_set<std::uint64_t> pack;
    for (UnitFact const& u : f.engagedUnits)
        pack.insert(u.guid);
    for (UnitFact const& u : f.partyAttackers)
        pack.insert(u.guid);
    for (UnitFact const& u : f.killFirst)
        pack.insert(u.guid);
    for (DungeonRun::LeadAttackerFact const& u : f.leadAttackers)
        pack.insert(u.guid);
    auto const own = [&pack](NearbyObs const& other) { return pack.count(other.handle) != 0; };
    for (UnitFact& u : f.partyAttackers)
    {
        bool const covered = Dist3(u.x, u.y, u.z, x, y, z) + DungeonRun::kRunCcFleeRoomYd <= scanRadius;
        u.fleeRoomYd = covered ? FearRoomFor(f, u, nearby, own, read) : -1.0f;
    }
}

// The boss step's own spawn row (nearest to the step's point) looked up by spawn id: loaded creature, or not loaded.
struct OwnBossObs
{
    bool known = false;             // the glue has a spawn id for it (a matched unit row of the plan check)
    bool loaded = false;            // the creature object exists on the map
    bool alive = false;
    bool respawnPending = false;    // not loaded, and the map holds a future respawn time for the spawn: he died and the corpse is gone
    std::uint32_t entry = 0;
    std::uint32_t formOf = 0;
    std::uint64_t handle = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float rowX = 0.0f, rowY = 0.0f; // where the spawn row puts him
};

// The pull / boss case of ReadRunFacts (Commander.cpp:12211-12440): `creatures` are the grid search's finds for the step's entries (every entry
// once, dead and alive), `ground` answers the flier floor query. Writes units, patrollers, packResidue, packNearestLeft(+Read), hopUnits is the
// move case below, and for a boss step the corpse and boss fields. `bossOwnBossHpDone` is internal.
inline void ReadStepCreatures(Facts& f, DungeonRun::Run const& run, ai::PlanStep const& step, float toPoint,
    std::vector<CreatureObs> const& creatures, OwnBossObs const& own, GroundFn const& ground)
{
    using namespace DungeonRun;
    bool const boss = step.kind == ai::PlanStepKind::Boss;
    bool const pullStep = step.kind == ai::PlanStepKind::Pull;
    // A stand-pull pull row that is the run's own step: its units carry their formation and whether their spawn lies in
    // its radius (ScopeStandPullFacts scopes the read to the pack's formations; StandPullAwayWait, the gate's own-
    // formation skip and FillStandPatrols tell the pack from another patrol by it), as the Turtle glue's read did.
    bool const standPull = pullStep && DungeonRun::StandPullPullRow(run) && DungeonRun::Current(run) == &step;
    float bossCorpseFromSpot = 0.0f;
    if (boss && own.known)
    {
        if (own.loaded && !own.alive)
        {
            float const ownFromSpot2d = std::sqrt((own.rowX - step.x) * (own.rowX - step.x) + (own.rowY - step.y) * (own.rowY - step.y));
            if (OwnSpawnIsTheBoss(own.entry, own.formOf, step.entry, ownFromSpot2d))
            {
                f.bossOwnDead = true;
                f.bossOwnDeadEntry = own.entry;
                f.bossCorpseGuid = own.handle;
                f.bossCorpseX = own.x;
                f.bossCorpseY = own.y;
                f.bossCorpseZ = own.z;
                bossCorpseFromSpot = Dist3(own.x, own.y, own.z, step.x, step.y, step.z);
            }
        }
        else if (!own.loaded && own.respawnPending)
        {
            // He died and his body is gone (despawned): down, wherever it lay. No corpse place is known, so the corpse fields stay 0.
            f.bossOwnDead = true;
            f.bossOwnDeadEntry = step.entry;
        }
    }
    float packNearestYd = -1.0f;
    float const marginYd = f.packClearMarginYd;
    // The creatures this read classified as Left: a matched spawn of the row's among them is not the row's to pull,
    // and the pack hold must not wait on it (a row dev clears at once would wait out the spawn bound).
    std::unordered_set<std::uint64_t> leftHandles;
    auto addPatroller = [&](CreatureObs const& c, float fromPoint, PullReadIn const& read)
    {
        bool const spawnOwned = marginYd > 0.0f && SpawnOwned(read, step.radius);
        if (!spawnOwned && run.plan && ai::OwnedByLaterStep(*run.plan, run.step, c.entry, c.x, c.y, c.z, f.team))
            return;
        for (UnitFact const& have : f.patrollers)
            if (have.guid == c.handle)
                return;
        if (f.patrollers.size() >= kMaxListed)
            return;
        UnitFact u;
        u.guid = c.handle;
        u.entry = c.entry;
        u.distLead = c.distLead;
        u.distSpot = fromPoint;
        u.x = c.x;
        u.y = c.y;
        u.z = c.z;
        u.hostile = c.hostile;
        u.evading = c.evading;
        u.fleeing = c.fleeing;
        u.spawnOwned = spawnOwned || (standPull && SpawnOwned(read, step.radius));
        u.formation = standPull ? c.formation : 0;
        u.spawnYd = read.spawnYd;
        u.hasSpawn = c.hasSpawn;
        u.spawnX = c.spawnX;
        u.spawnY = c.spawnY;
        u.spawnZ = c.spawnZ;
        f.patrollers.push_back(u);
    };
    for (CreatureObs const& c : creatures)
    {
        float const fromPoint = Dist3(c.x, c.y, c.z, step.x, step.y, step.z);
        bool const bossEntry = boss && (c.entry == step.entry || (c.formOf != 0 && c.formOf == step.entry));
        if (!c.alive)
        {
            if (bossEntry && fromPoint <= step.radius + kSeeYd)
                f.bossDeadNearSpot = true;
            if (bossEntry && c.distLead <= kSeeYd)
                f.bossDeadNearLead = true;
            if (!f.bossOwnDead && bossEntry && (fromPoint <= step.radius + kSeeYd || c.distLead <= kSeeYd) &&
                (!f.bossCorpseGuid || fromPoint < bossCorpseFromSpot))
            {
                f.bossCorpseGuid = c.handle;
                f.bossCorpseX = c.x;
                f.bossCorpseY = c.y;
                f.bossCorpseZ = c.z;
                bossCorpseFromSpot = fromPoint;
            }
            continue;
        }
        if (bossEntry && f.bossHpPct < 0 && c.healthPct >= 0.0f)
            f.bossHpPct = static_cast<int>(c.healthPct);
        PullReadIn read;
        bool residue = false;
        if (pullStep)
        {
            read.fromPoint = fromPoint;
            float const dx = c.x - step.x, dy = c.y - step.y;
            read.fromPoint2d = std::sqrt(dx * dx + dy * dy);
            read.dz = c.z - step.z;
            if (c.hasSpawn)
            {
                read.hasSpawn = true;
                read.spawnYd = Dist3(c.spawnX, c.spawnY, c.spawnZ, step.x, step.y, step.z);
            }
            read.ownWaypoint = c.ownWaypoint;
            read.followsWaypointLeader = c.followsWaypointLeader;
            read.stepAuthoredSpawn = c.stepAuthoredSpawn;
            read.authoredSpawn = c.authoredSpawn;
            read.airborne = c.airborne;
            read.fleeing = c.fleeing;
            // ReadStepFacts reads a pull row's creatures by the row's own entries (CreaturesOfEntry per entry), so a
            // creature in this list is of the step's own entry; the check keeps a list built any other way honest.
            read.ownEntry = c.entry == step.entry ||
                std::find(step.entries.begin(), step.entries.end(), c.entry) != step.entries.end();
            // Did this step fight it: its handle was recorded in combat on the step (Run::stepFoughtGuids), whatever
            // its health is now and whether it disengaged.
            read.foughtThisStep = StepFightRecordOfStep(run) && run.stepFoughtGuids.count(c.handle) != 0;
            if (AirborneFloorAsked(read, step.radius, marginYd) && ground)
            {
                float groundZ = 0.0f;
                bool const found = ground(c, groundZ);
                read.airborneSameFloor = SameFloorUnder(found, groundZ, step.z);
            }
            switch (ClassifyPullRead(read, step.radius, marginYd, kPatrolSeeYd))
            {
                case PullRead::Patroller:
                    addPatroller(c, fromPoint, read);
                    continue;
                case PullRead::Left:
                    leftHandles.insert(c.handle);
                    if (packNearestYd < 0.0f || fromPoint < packNearestYd)
                    {
                        packNearestYd = fromPoint;
                        f.packNearestLeft = UnitFact();
                        f.packNearestLeft.guid = c.handle;
                        f.packNearestLeft.entry = c.entry;
                        f.packNearestLeft.distSpot = read.fromPoint2d;
                        f.packNearestLeft.x = c.x;
                        f.packNearestLeft.y = c.y;
                        f.packNearestLeft.z = c.z;
                        f.packNearestLeft.formation = standPull ? c.formation : 0; // StandPullAwayWait pulls it
                        // The read's own eligibility: the away wait pulls this unit where it walks, and one running home
                        // (evade) or not attackable yet is no pull (StandPullAwayWait holds instead).
                        f.packNearestLeft.attackable = c.attackable;
                        f.packNearestLeft.evading = c.evading;
                        f.packNearestLeft.stealthed = c.stealthed;
                        f.packNearestLeftRead = read;
                    }
                    continue;
                case PullRead::Unit:
                    break;
                case PullRead::Residue:
                    residue = true;
                    break;
            }
        }
        else if (fromPoint > step.radius)
            continue; // a boss step lists no patrollers
        bool known = false;
        for (UnitFact const& have : f.units)
            known = known || have.guid == c.handle;
        if (residue)
            for (UnitFact const& have : f.packResidue)
                known = known || have.guid == c.handle;
        if (known)
            continue;
        UnitFact u;
        u.guid = c.handle;
        u.entry = c.entry;
        u.formOf = c.formOf;
        u.distLead = c.distLead;
        u.x = c.x;              // the side the event comes from (HoldStands), and where the tank is sent
        u.y = c.y;
        u.z = c.z;
        u.hasSpawn = c.hasSpawn;
        u.spawnX = c.spawnX;
        u.spawnY = c.spawnY;
        u.spawnZ = c.spawnZ;
        u.hostile = c.hostile;
        u.stealthed = c.stealthed;
        u.evading = c.evading;
        u.fleeing = c.fleeing;
        // The step read gives a percentage (CreatureObs::healthPct), not hit points: 0-100 keeps the policy's own
        // percentage math exact, and -1 (not read) stays no health at all. A living creature's positive share reads at
        // least 1 % (LiveHealthPct): 0 is "not read", and a runner at 0.4 % read 0 and was pulled again.
        if (c.healthPct >= 0.0f)
        {
            u.health = DungeonRun::LiveHealthPct(c.healthPct);
            u.maxHealth = 100;
        }
        u.creatureType = c.creatureType;
        u.normalRank = c.normalRank;
        u.caster = c.caster;
        u.level = c.level;
        u.polymorphed = c.polymorphed;
        u.ccRemainMs = c.ccRemainMs;
        u.ccImmune = c.ccImmune;
        u.attackable = c.attackable;
        if (standPull)
        {
            u.formation = c.formation;
            u.spawnOwned = SpawnOwned(read, step.radius);
        }
        if (residue)
        {
            u.x = c.x;
            u.y = c.y;
            u.distSpot = read.fromPoint2d;
            u.spawnOwned = SpawnOwned(read, step.radius);
            u.spawnYd = read.spawnYd;
            u.aloft = read.airborne && read.airborneSameFloor && std::fabs(read.dz) > kPackResidueZYd;
            if (f.packResidue.size() < kMaxListed)
                f.packResidue.push_back(u);
            continue;
        }
        if (f.units.size() < kMaxListed)
            f.units.push_back(u);
    }
    // A matched spawn whose creature this read classified as Left is not the row's to pull. Facts are rebuilt every
    // tick, so the flag is set here and never sticks from an earlier read.
    for (PackSpawnFact& s : f.stepPackSpawns)
        if (s.guid && leftHandles.count(s.guid))
            s.readLeft = true;
    (void)toPoint;
}

// `.tb run start <leader> <plan> from step N | from leg L` (a placed start): the plan index the run begins at. `N` of `from step` is the number
// `.tb run status` shows as `step=` (the plan index, counted from 0); the policy's resolver (the Turtle `from step`) counts from 1, so it is
// asked for N + 1. A leg is resolved as the Turtle does. A start inside a scripted event moves back to the step that starts it.
inline DungeonRun::FromResult ResolvePlacedStart(ai::DungeonPlan const& plan, DungeonRun::StartFrom from, std::string value, std::size_t& step)
{
    if (from == DungeonRun::StartFrom::Step && DungeonRun::AllDigits(value))
        value = std::to_string(std::strtoul(value.c_str(), nullptr, 10) + 1);
    return DungeonRun::ResolveStartStep(plan, from, value, step);
}

// A hostile near the step's point on a move step: what is read about it before it is a hop unit.
struct HopObs
{
    std::uint64_t handle = 0;
    std::uint32_t entry = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float distLead = 0.0f;
    bool inCombat = false;
    bool stealthed = false;
    bool evading = false;
    bool attackable = true;
    bool los = false;
    // The lead's path to it (one query each, at most kMaxHopPaths): valid false = not read, the unit is NOT listed (a pull before the move is
    // never ordered on a path nobody read).
    bool pathRead = false;
    bool noPath = false, incomplete = false, shortcut = false, notUsingPath = false;
    float endX = 0.0f, endY = 0.0f, endZ = 0.0f;
    float pathYd = 0.0f;
    float straightYd = 0.0f;
};

// The move case's hostile loop (Commander.cpp:12594-12648). A hop unit is one within kHopPullYd of the point the facts are read for. A WALK BACK
// (run.walkBack) also lists every hostile within kWalkBackSeeYd of the lead bot (WC run 8: after a wipe the party walked from the entrance to step 81
// through packs that had respawned, 7200 s after they were cleared, and was caught by them in mid-walk, 34 deaths at step 82): each respawned pack
// on the way is pulled one at a time, with the pull's gather, rest and healer gate, instead of being walked into.
inline void ReadHopUnits(Facts& f, DungeonRun::Run const& run, float cx, float cy, float cz, std::vector<HopObs> const& around,
    float leadX, float leadY, float leadZ)
{
    using namespace DungeonRun;
    for (HopObs const& h : around)
    {
        bool const nearPoint = Dist3(h.x, h.y, h.z, cx, cy, cz) <= kHopPullYd;
        bool const nearLead = run.walkBack && Dist3(h.x, h.y, h.z, leadX, leadY, leadZ) <= kWalkBackSeeYd;
        if ((!nearPoint && !nearLead) || h.inCombat)
            continue;
        if (run.plan && ai::PlanNamesEventUnit(*run.plan, h.entry))
            continue;
        if (run.plan && ai::OwnedByLaterStep(*run.plan, OwnerFrom(run), h.entry, h.x, h.y, h.z, f.team))
            continue;
        if (h.stealthed || h.evading || !h.attackable || !h.los || !h.pathRead)
            continue;
        if (!HopUnitReachable(h.los, h.noPath, h.incomplete, h.shortcut, h.notUsingPath, h.endX, h.endY, h.endZ, h.x, h.y, h.z, h.pathYd,
                h.straightYd))
            continue;
        UnitFact u;
        u.guid = h.handle;
        u.entry = h.entry;
        u.distLead = h.distLead;
        u.x = h.x;   // where it stands: HopUnitsAtReach leaves out the ones deep under the lead bot (bfd-978)
        u.y = h.y;
        u.z = h.z;
        u.stealthed = h.stealthed;
        u.evading = h.evading;
        u.attackable = h.attackable;
        f.hopUnits.push_back(u);
    }
}

// ---- the boss search (spec 5.3 "Boss"; Commander.cpp:10113-10170) ----
struct BossSpawnObs
{
    std::uint64_t handle = 0;       // guid handle of the loaded creature (0 when not loaded)
    bool isOwn = false;             // the step's own spawn
    bool loaded = false;
    bool gridLoaded = true;         // the spawn's grid is loaded
    bool alive = false;
    bool respawnPending = false;    // not loaded and a future respawn time: dead, body gone
    std::uint32_t entry = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

inline void ReadBossSearch(Facts& f, ai::PlanStep const& step, std::vector<BossSpawnObs> const& spawns)
{
    f.bossSearchRead = true;
    float nearestCorpseYd = 0.0f;
    for (BossSpawnObs const& s : spawns)
    {
        if (!s.loaded && !s.respawnPending)
        {
            if (!s.gridLoaded)
                f.bossSearchUnloaded = true;
            continue;
        }
        if (!s.loaded)
        {
            // Dead and gone: the body has despawned. The step's own spawn still supplies the place; any other spawn of the entry
            // proves the kill alone (the corpse fields stay 0), which is how a pooled boss is recorded at whichever spot he died.
            if (s.isOwn)
                f.bossSearchOwnDead = true;
            else
                f.bossSearchDead = true;
            continue;
        }
        if (s.alive)
        {
            if (!f.bossSearchAlive)
            {
                f.bossSearchAlive = true;
                f.bossSearchAliveEntry = s.entry;
                f.bossAliveX = s.x;
                f.bossAliveY = s.y;
                f.bossAliveZ = s.z;
            }
            continue;
        }
        float const fromSpot = Dist3(s.x, s.y, s.z, step.x, step.y, step.z);
        if (s.isOwn)
            f.bossSearchOwnDead = true;
        // The corpse fields are chosen apart from the kill evidence: a dead-and-gone spawn sets bossSearchDead with no place, so a
        // loaded corpse later in the list must still be recorded (the nearest to the spot wins among non-own corpses).
        if (s.isOwn || (!f.bossSearchOwnDead && (!f.bossSearchCorpseGuid || fromSpot < nearestCorpseYd)))
        {
            f.bossSearchDead = true;
            f.bossSearchCorpseGuid = s.handle;
            f.bossSearchCorpseX = s.x;
            f.bossSearchCorpseY = s.y;
            f.bossSearchCorpseZ = s.z;
            nearestCorpseYd = fromSpot;
        }
    }
}

// ---- paths ----
// A navmesh path the lead's own search gave (PathGenerator): `valid` false = no query could be made (no map, no lead in the world).
struct PathObs
{
    bool valid = false;
    bool calculated = false;        // CalculatePath's own answer: the query ran to a result
    bool noPath = false;            // PATHFIND_NOPATH
    bool incomplete = false;        // PATHFIND_INCOMPLETE
    bool shortcut = false;          // PATHFIND_SHORTCUT
    bool notUsingPath = false;      // PATHFIND_NOT_USING_PATH
    float endX = 0.0f, endY = 0.0f, endZ = 0.0f;
    std::vector<DungeonRun::PathPoint> points;
    float lengthYd = 0.0f;
};

// The island reading and the good-path reading of a path toward (x,y,z) (Commander.cpp NoteLeadWay). No path read: both false (P then hops or pauses,
// and never walks straight).
inline void NoteLeadWay(Facts& f, PathObs const& p, float leadX, float leadY, float leadZ, float x, float y, float z)
{
    if (!p.valid)
    {
        f.leadIsland = false;
        f.leadPathGood = false;
        return;
    }
    float const endFromLead = Dist3(leadX, leadY, leadZ, p.endX, p.endY, p.endZ);
    f.leadIsland = DungeonRun::LeadOnIsland(p.noPath, p.incomplete, endFromLead, Dist3(leadX, leadY, leadZ, x, y, z));
    f.leadPathGood = DungeonRun::LeadPathGood(p.noPath, p.incomplete, endFromLead);
}

// What the host's own Detour question answered (TbRunNavProbe.cpp ProbeRoute): does the member stand on the walkable mesh?
// The only fall it can prove is a member standing off it. It never asks whether a route exists: a no-route answer over a mesh
// with unloaded tiles proved nothing (#1248 rounds 5-10), so none is asked and none can authorize anything.
enum class NavProbe : std::uint8_t
{
    NotRun,         // no probe was made (no mesh or query for the map)
    TileMissing,    // the navmesh tile at the member or the lead bot is not loaded
    MemberOffMesh,  // the member's tile is loaded and no polygon lies within the walkable box around it, the lead bot stands
                    // on a polygon, and both polygon sets are complete: THE proof
    MemberOnMesh,   // the member stands on a polygon: nothing is proven either way
    LeadOffMesh,    // the lead bot stands on no polygon
    Failed          // a Detour call failed or took invalid input, or a polygon set is incomplete
};

// The way-back read's cache (the glue's ReadMemberWayBack): reuse it, take a new sample, or hold no read at all because
// the member or the lead bot is aboard a transport (an elevator, a boat, a platform stands on no mesh and moves). Aboard
// always wins and drops the stored read, so the sample taken before boarding can never be served as fresh, and the first
// call after disembarking samples again.
enum class WayCache : std::uint8_t { Reuse, Resample, Aboard };

struct WayCacheFacts
{
    bool haveRead = false;
    bool botAboard = false;
    bool leadAboard = false;
    bool mapChanged = false;
    bool copyChanged = false;
    bool moved = false;         // either end moved more than kFellWayMoveYd since the sample
    std::uint32_t ageMs = 0;
};

inline WayCache DecideWayCache(WayCacheFacts const& f)
{
    if (f.botAboard || f.leadAboard)
        return WayCache::Aboard;
    if (!f.haveRead || f.mapChanged || f.copyChanged || f.moved || f.ageMs >= DungeonRun::kFellWayReadMs)
        return WayCache::Resample;
    return WayCache::Reuse;
}

// The first off-mesh sighting of a member (ConfirmOffMesh): when, and where.
struct OffMeshSeen
{
    bool seen = false;
    std::uint32_t atMs = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

// The two-read rule. A MemberOffMesh read authorizes only when an earlier off-mesh read of the same member lies at least
// kFellOffMeshConfirmMs back and within kFellOffMeshConfirmYd of where it stands now; the first sighting (or one from
// another spot) is recorded and reads as Truncated, no proof. Any other kind forgets the sighting. A member that is still in
// the air or has moved on is never confirmed.
inline DungeonRun::NavWay ConfirmOffMesh(OffMeshSeen& seen, DungeonRun::NavWay kind, std::uint32_t nowMs, float x, float y, float z)
{
    if (kind != DungeonRun::NavWay::MemberOffMesh)
    {
        seen = OffMeshSeen();
        return kind;
    }
    if (seen.seen && Dist3(seen.x, seen.y, seen.z, x, y, z) <= DungeonRun::kFellOffMeshConfirmYd)
    {
        if (nowMs >= seen.atMs && nowMs - seen.atMs >= DungeonRun::kFellOffMeshConfirmMs)
            return DungeonRun::NavWay::MemberOffMesh;
        return DungeonRun::NavWay::Truncated; // the same spot, too soon: keep the first sighting's clock
    }
    seen.seen = true;
    seen.atMs = nowMs;
    seen.x = x;
    seen.y = y;
    seen.z = z;
    return DungeonRun::NavWay::Truncated;
}

// A member's own way back from one query (the glue's ReadMemberWayBack), as a NavWay. The core's path (`p`) decides only
// whether a route reaches (x,y,z); everything it cannot reach is decided by the host's own probe (`probe`), never by the
// core's NOPATH/INCOMPLETE bits or its text. In order: a query that could not be made, a failed calculation and a fallback
// (a straight line or a shortcut) are named and conclude nothing; a complete route that ends at (x,y,z) is Reaches (a
// walk, however long, with its length); a core path that does not reach it is a fall ONLY if the probe proves the member
// stands off the mesh (MemberOffMesh) and is neither in water nor falling. A member on the mesh with no route is MemberOnMesh: Truncated, no proof. Every other
// probe answer is its own non-evidence kind. No bit of `p` other than reaches/fallback is read.
inline DungeonRun::NavWay ClassifyMemberWay(PathObs const& p, NavProbe probe, float x, float y, float z, float& pathLenYd,
    bool memberInWater = false, bool memberFalling = false)
{
    pathLenYd = 0.0f;
    if (!p.valid)
        return DungeonRun::NavWay::NoQuery;
    if (!p.calculated)
        return DungeonRun::NavWay::CalcFailed;
    if (DungeonRun::NavPathIsFallback(p.shortcut, p.notUsingPath))
        return DungeonRun::NavWay::Fallback;
    if (p.lengthYd > 0.0f &&
        DungeonRun::NavPathReaches(p.noPath, p.incomplete, p.shortcut, p.notUsingPath, p.endX, p.endY, p.endZ, x, y, z))
    {
        pathLenYd = p.lengthYd;
        return DungeonRun::NavWay::Reaches;
    }
    switch (probe)
    {
        case NavProbe::MemberOffMesh:
            // A member swimming at mid depth is over 5 yd from both the surface polygons and the bottom, and one in the air
            // (a fall, a knockback arc) stands on no polygon: neither is off the mesh. Nothing is read of it then.
            if (memberInWater || memberFalling)
                return DungeonRun::NavWay::NoQuery;
            return DungeonRun::NavWay::MemberOffMesh;
        case NavProbe::MemberOnMesh:
            return DungeonRun::NavWay::Truncated;
        case NavProbe::TileMissing:
            return DungeonRun::NavWay::TileMissing;
        case NavProbe::LeadOffMesh:
            return DungeonRun::NavWay::LeadOffMesh;
        case NavProbe::Failed:
            return DungeonRun::NavWay::ProbeFailed;
        case NavProbe::NotRun:
            break;
    }
    return DungeonRun::NavWay::ProbeUnavailable;
}

// The next approach hop along a path (Commander.cpp ApproachHopOn).
inline bool ApproachHop(std::vector<DungeonRun::PathPoint> const& points, float x, float y, float z, float& ox, float& oy, float& oz)
{
    if (points.size() < 2)
        return false;
    float walked = 0.0f;
    for (std::size_t i = 1; i < points.size(); ++i)
    {
        auto const& from = points[i - 1];
        auto const& to = points[i];
        walked += Dist3(from.x, from.y, from.z, to.x, to.y, to.z);
        if (Dist3(to.x, to.y, to.z, x, y, z) <= DungeonRun::kApproachYd || walked >= DungeonRun::kApproachHopYd || i + 1 == points.size())
        {
            ox = to.x;
            oy = to.y;
            oz = to.z;
            return true;
        }
    }
    return false;
}

// ApproachOnPath's reading of one path (Commander.cpp:7266): the island/good-path facts when `way`, `approachIncomplete` when `incomplete`, and the hop.
// Returns whether a hop is known. `whole` gets the path's points (for the walk back's cross-pack test; not used on ForeverCore, the pack check needs
// the live creatures and is answered false = "not known" by the glue).
inline bool ReadApproach(Facts& f, PathObs const& p, float leadX, float leadY, float leadZ, float x, float y, float z, bool way, bool incomplete)
{
    if (way)
        NoteLeadWay(f, p, leadX, leadY, leadZ, x, y, z);
    if (incomplete)
    {
        // A path that could not be read is a path a walk may not take.
        f.approachIncomplete = !p.valid || !DungeonRun::PathWalkable(p.noPath, p.incomplete, leadX, leadY, leadZ, p.endX, p.endY, p.endZ, x, y, z);
    }
    if (!p.valid || p.noPath)
        return false;
    return ApproachHop(p.points, x, y, z, f.approachX, f.approachY, f.approachZ);
}

// The fight-forward and replay-shortcut reads (Commander.cpp DirectNavPath): a genuine navmesh route that is no detour.
inline bool DirectNav(PathObs const& p, float leadX, float leadY, float leadZ, float x, float y, float z)
{
    if (!p.valid)
        return false;
    if (!DungeonRun::NavPathReaches(p.noPath, p.incomplete, p.shortcut, p.notUsingPath, p.endX, p.endY, p.endZ, x, y, z))
        return false;
    return p.points.size() >= 2 && DungeonRun::PathFitsStraight(p.lengthYd, Dist3(leadX, leadY, leadZ, x, y, z));
}

// ---- the lead's ground (Commander.cpp:11796-11830) ----
struct LeadGround
{
    bool mmapLoaded = false;        // a navmesh exists for the lead's map (without it the floor cannot be judged: leadOffFloor stays false)
    float mapFloorZ = 0.0f;
    bool probeFound = false;
    float probeZ = 0.0f;
    bool surfaceFound = false;
    float surfaceZ = 0.0f;
    bool onTransport = false;
    bool inWater = false;
};

struct LeadGroundRead
{
    bool offFloor = false;
    float floorZ = 0.0f;
    bool floorUnread = true;
};

inline LeadGroundRead JudgeLeadGround(float leadZ, LeadGround const& g)
{
    LeadGroundRead out;
    out.floorZ = DungeonRun::LeadFloorZ(g.mapFloorZ, g.probeFound, g.probeZ);
    out.offFloor = DungeonRun::LeadOffFloorRead(leadZ, g.mmapLoaded, g.mapFloorZ, g.probeFound, g.probeZ, g.inWater,
        g.onTransport, g.surfaceFound, g.surfaceZ);
    // No navmesh, or no height at all (the floor fell back to the lead's own Z): leadOffFloor false is then "not judged", not "on its floor".
    // Water and a transport are judged states (the lead bot is not hovering), so they stay valid readings.
    out.floorUnread = !g.mmapLoaded || (!g.surfaceFound && !g.probeFound && !g.inWater && !g.onTransport);
    return out;
}

inline void ReadLeadGround(Facts& f, float leadZ, LeadGround const& g)
{
    LeadGroundRead const read = JudgeLeadGround(leadZ, g);
    f.leadFloorZ = read.floorZ;
    f.leadOffFloor = read.offFloor;
    f.leadOnTransport = g.onTransport;
    f.leadFloorUnread = read.floorUnread;
}

// ---- the lead and the guard reads ----
// Everything the glue reads of the lead bot itself in one plain struct (Commander.cpp:11796-11935 and ReadGuardFacts' Lead mode, :9661).
struct LeadObs
{
    bool alive = true;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    std::string name;
    bool alliance = true;
    bool moving = false;
    bool casting = false;
    bool inWater = false;
    bool falling = false;           // Unit::IsFalling: the off-floor rescue never teleports a lead bot in the air
    bool resting = false;           // a seated meal, or not standing
    bool moveFailed = false;
    std::string moveFailReason;
    LeadGround ground;
    std::uint64_t icons[8] = {};    // the group's raid marks as guid handles (0: empty)
    bool iconsRead = false;
    // the guard read (only in a fight, GuardRead::Lead)
    bool guardRead = false;
    bool isTank = false;
    bool staying = false;
    bool stayKnown = false;
    float stayX = 0.0f, stayY = 0.0f, stayZ = 0.0f;
    bool hit = false;               // a mob with the lead as its victim in melee reach
    bool hasAttacker = false;
    UnitFact attacker;              // the nearest such mob
    bool reaching = false;          // the lead's own pull is still reaching its target
    std::uint32_t reachAggro = 0;
    bool pullRead = false;          // the lead's pull strategy was asked (#1016)
    bool pullActive = false;        // PullStrategy::HasPullStarted() || IsCommandActive()
};

inline void ReadLeadFacts(Facts& f, LeadObs const& l)
{
    f.leadAlive = l.alive;
    f.leadX = l.x;
    f.leadY = l.y;
    f.leadZ = l.z;
    f.carrier = l.name;
    f.team = l.alliance ? ai::kPlanFlagAlliance : ai::kPlanFlagHorde;
    f.leadMoving = l.moving;
    f.leadCasting = l.casting;
    f.leadInWater = l.inWater;
    f.leadFalling = l.falling;
    f.leadResting = l.resting;
    f.leadMoveFailed = l.moveFailed;
    f.leadMoveFailReason = l.moveFailReason;
    ReadLeadGround(f, l.z, l.ground);
    for (int i = 0; i < 8; ++i)
        f.raidIcons[i] = l.icons[i];
    f.raidIconsRead = l.iconsRead;
    // The lead's role is a plain read, not the fight's: it is what the escort guard and follow key on while the party is
    // out of combat. The guard block below is a fight read (its stay and its own mob).
    f.leadIsTank = l.isTank;
    if (l.guardRead)
    {
        f.leadStaying = l.staying;
        f.leadStayKnown = l.stayKnown;
        f.leadStayX = l.stayX;
        f.leadStayY = l.stayY;
        f.leadStayZ = l.stayZ;
        f.leadHit = l.hit;
        f.leadHasAttacker = l.hasAttacker;
        if (l.hasAttacker)
            f.leadAttacker = l.attacker;
        f.leadReaching = l.reaching;
        f.reachAggro = l.reachAggro;
        f.leadPullRead = l.pullRead;
        f.leadPullActive = l.pullActive;
    }
}

// ---- the stand pull's shot (#942) ----
// The shortest ranged opening the stand pull takes as a shot: a melee-range opener (a paladin's 10 yd Judgement) would
// hold a stand-pull row until a patrol walked into the tank, so it reads as no ranged pull and the row pulls as before.
constexpr float kLeadShotMinYd = 20.0f;

// Facts::leadShotYd: the lead bot's ranged opening range (PullStrategy::GetRangedOpeningRange), read on an authored
// stand-pull step (DungeonRun::AuthoredStandStep: a pull or boss row with kPlanFlagStandPull and its stand). Every
// other row keeps 0, so the pull stand rule, the stand discipline and the hop rule (PullStandOn / PullStandRuleOn /
// HoldForShot) change nothing on a plain pull, whatever their keys say. 0 too under kLeadShotMinYd. The wait_clear
// step's returning-walker pull (DungeonRun::WaitWalkerToPull) reads the same shot into its own fact,
// Facts::waitWalkerShotYd, so those rules never see it.
inline float LeadShotYd(bool wanted, float openingRange)
{
    return wanted && openingRange >= kLeadShotMinYd ? openingRange : 0.0f;
}

// The firing-stand read (Run::shotStandFor) has no ForeverCore reader: the request is answered as read and not found
// (shotStandKnown false, nothing blocked), so HoldForShot takes its "no firing stand found" branch and the order goes
// out on the next tick, never the "reading a firing stand" hold every tick until the step pauses.
inline void AnswerShotStandUnread(Facts& f, std::uint64_t wanted)
{
    if (wanted && f.leadShotYd > DungeonRun::kShotMarginYd)
        f.shotStandGuid = wanted;
}

// What the stand pull reads about one unit of its row (#942): the creature resolved (`read`), the lead bot sees it
// (asked only when `wantLos`), and its patrol role (the same two reads as ObserveCreature: its own default movement is
// WAYPOINT, or it is a formation follower of a living WAYPOINT leader).
struct StandPullUnitObs
{
    bool read = false;
    bool los = false;
    bool losStandRead = false; // the sight from the stand's point was asked (a stand-pull row's unit within the shot)
    bool losStand = false;
    // The stand cannot see it: the first point on the way from the stand to the unit that sees it (stepOffRead: looked for;
    // stepOffKnown: found), on the ground and dry, within DungeonRun::kStandPullStepOffSearchYd of the stand.
    bool stepOffRead = false;
    bool stepOffKnown = false;
    float stepOffX = 0.0f, stepOffY = 0.0f, stepOffZ = 0.0f;
    bool ownWaypoint = false;
    bool followsWaypointLeader = false;
    // One full lap of the patrol it walks, read from its waypoint path (its own, or its formation leader's): see
    // DungeonRun::WaypointCycleMs. 0: no path read.
    std::uint32_t cycleMs = 0;
};
using StandPullUnitReadFn = std::function<void(std::uint64_t handle, bool wantLos, StandPullUnitObs& out)>;

// UnitFact::losLead and UnitFact::patrols of a stand-pull row's units, residue and patrollers (the lists
// PatrolStandPullGate and the boss stand pull judge), read only when the row has a shot (Facts::leadShotYd past the
// margin: fx::LeadShotYd sets it on an authored stand-pull step with a ranged pull alone), so every other row keeps the
// defaults and pays no sight query. The sight is asked only for a unit within the shot (a unit farther out is out of
// shot whatever it sees). A handle the world cannot resolve keeps the defaults. Returns the sight queries asked.
// UnitFact::cycleMs is the patrol's lap from its waypoint path (StandPullUnitObs::cycleMs, #1028): the gate then waits a
// full lap and a margin (PatrolCycleWaitMs). A lap the glue could not read stays 0: kPatrolPullCycleMs, as before.
// Nothing is read while the party fights (Facts::anyInCombat: both gates return at once then), and a unit listed twice
// (in two lists) is read once a tick, its first answer reused.
inline std::size_t FillStandPullUnits(Facts& f, StandPullUnitReadFn const& read)
{
    std::size_t asked = 0;
    if (f.leadShotYd <= DungeonRun::kShotMarginYd || f.anyInCombat || !read)
        return asked;
    std::vector<std::pair<std::uint64_t, StandPullUnitObs>> seen; // this tick's answers by handle
    // #1016: the read's nearest unit left (Facts::packNearestLeft, the stand pull's away-patrol re-pull) is asked for its sight from the stand too,
    // by its distance from the lead bot (the policy sets distLead when it pulls it): the sight pause covers that pull as well. Its other fields
    // (patrols, the tank's own sight) stay as the read left them.
    UnitFact* const nearestLeft = f.packNearestLeft.guid ? &f.packNearestLeft : nullptr;
    std::vector<UnitFact*> asks;
    for (std::vector<UnitFact>* const list : {&f.units, &f.packResidue, &f.patrollers})
        for (UnitFact& u : *list)
            asks.push_back(&u);
    if (nearestLeft)
        asks.push_back(nearestLeft);
    for (UnitFact* const unit : asks)
    {
        UnitFact& u = *unit;
        bool const left = nearestLeft && &u == nearestLeft;
        float const yd = left ? ai::PlanDistance(f.leadX, f.leadY, f.leadZ, u.x, u.y, u.z) : u.distLead;
        bool const wantLos = yd <= f.leadShotYd;
        StandPullUnitObs o;
        auto const it = std::find_if(seen.begin(), seen.end(),
            [&u](const std::pair<std::uint64_t, StandPullUnitObs>& e) { return e.first == u.guid; });
        if (it != seen.end())
            o = it->second;
        else
        {
            read(u.guid, wantLos, o);
            seen.emplace_back(u.guid, o);
            if (o.read && wantLos)
                ++asked;
        }
        if (!o.read)
            continue;
        if (!left)
            u.losLead = wantLos && o.los;
        u.losStandKnown = wantLos && o.losStandRead; // #1016: the sight from the stand's point, asked only with the tank's own
        u.losStand = u.losStandKnown && o.losStand;
        u.stepOffKnown = u.losStandKnown && !u.losStand && o.stepOffRead && o.stepOffKnown;
        u.stepOffX = u.stepOffKnown ? o.stepOffX : 0.0f;
        u.stepOffY = u.stepOffKnown ? o.stepOffY : 0.0f;
        u.stepOffZ = u.stepOffKnown ? o.stepOffZ : 0.0f;
        if (!left)
        {
            u.patrols = o.ownWaypoint || o.followsWaypointLeader;
            u.cycleMs = o.cycleMs;
        }
    }
    return asked;
}

// ---- the stand pull's other patrols (#943) ----
// Facts::standPatrols: the other patrols PatrolStandPullGate's clearance waits for (otherPatrol: another patrol within the
// clearance of the lead bot, or within kStandPullPathClearYd of the way the pull runs). Scholomance's first room: the
// lane patroller 10471 (another entry than the row's) walked 18 yd south of the stand, the list was never filled on
// ForeverCore, and the in-shot pull went out with it there: it joined the fight.
constexpr std::size_t kMaxStandPatrols = 16; // the nearest kept (the ones on a pull's way first); the gate wants the nearest one only

// A place a pull can run from to the lead bot: a unit the plain pull or the gate's release can send, at the position the
// read holds it. A patrol within kStandPullPathClearYd of the way from one of these is a blocker.
struct StandPullWay
{
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

// One creature of the glue's scan around the lead bot (a grid scan of unfriendly units, the hop and wait_clear search).
struct StandPatrolObs
{
    std::uint64_t handle = 0;
    std::uint32_t entry = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float distLead = 0.0f;
    bool hostile = false;               // the lead bot is hostile to it (Unit::IsHostileTo)
    bool alive = false;
    bool inCombat = false;
    bool ownWaypoint = false;           // its default movement is WAYPOINT ...
    bool followsWaypointLeader = false; // ... or it follows a living WAYPOINT formation leader (ObserveCreature's two reads)
    bool attackable = true;             // the party may attack it (PlayerbotAI's IsValidAttackTarget, as ReadStep reads it)
    std::uint64_t formation = 0;        // the formation it walks in (CreatureObs::formation; 0: not read)
};

// One full lap of a patrol's waypoint path by its handle (0: not read), asked by FillStandPatrols for the patrols it keeps.
using StandPatrolLapFn = std::function<std::uint32_t(std::uint64_t handle)>;

// Whether the glue scans for Facts::standPatrols this tick: a stand-pull PULL row (the gate's row; boss rows never read
// the list) with a shot (fx::LeadShotYd past the margin), the lead bot alive, nobody fighting (the gate returns at once).
inline bool StandPatrolsWanted(const Facts& f, const DungeonRun::Run& r)
{
    return f.leadAlive && !f.anyInCombat && f.leadShotYd > DungeonRun::kShotMarginYd && DungeonRun::StandPullPullRow(r);
}

// The scan's range: kStandPullClearMaxYd (the largest clearance a row may author), or the shot + kStandPullPathClearYd
// when that is farther (a patrol 30 yd off the way of a pull at the shot's edge).
inline float StandPatrolScanYd(const Facts& f, const DungeonRun::Run& r)
{
    // ... plus the step off the stand a tank the stand cannot see its pack from takes (StandPullNoLosCheck): the clearance is read
    // from that point too, so the list must reach it.
    float range = std::max(DungeonRun::kStandPullClearMaxYd, f.leadShotYd + DungeonRun::kStandPullPathClearYd) +
        DungeonRun::kStandPullStepOffYd;
    // And the plain pull's own targets: the gate's release pulls a unit out of shot where it stands, so the way to its
    // target runs from that unit all the way to the lead bot, and the patrol that stands on it (30 yd clear of it) can
    // stand that far out too (a 25 yd shot released a unit 58 yd off and pulled into a patrol 74 yd off the lead bot,
    // 16 yd off its way, that the shot-sized scan never listed).
    for (const std::vector<UnitFact>* list : {&f.units, &f.packResidue, &f.patrollers})
        for (const UnitFact& u : *list)
            if (u.guid && u.distLead + DungeonRun::kStandPullPathClearYd > range)
                range = u.distLead + DungeonRun::kStandPullPathClearYd;
    // The release's other targets are in none of those lists: the away formation's known unit (Facts::packNearestLeft,
    // StandPullAwayWait pulls it where it walks) and a survivor the step's fight record holds out of every scan
    // (Facts::stepFightUnits, StepFightHoldTick re-pulls it where it stands). Each way runs from its own place too, so a
    // patrol on it stands as far out as the target does: the survivor 80 yd off and the patrol 75 yd out on its way were
    // never listed by a scan sized from the empty unit lists alone.
    auto widen = [&range, &f](float x, float y, float z)
    {
        float const yd = Dist3(f.leadX, f.leadY, f.leadZ, x, y, z);
        if (yd + DungeonRun::kStandPullPathClearYd > range)
            range = yd + DungeonRun::kStandPullPathClearYd;
    };
    if (f.packNearestLeft.guid && f.packNearestLeft.formation)
        widen(f.packNearestLeft.x, f.packNearestLeft.y, f.packNearestLeft.z);
    for (const DungeonRun::OwnUnitFact& u : f.stepFightUnits)
        if (DungeonRun::StepFightUnitHolds(r, u) && !DungeonRun::StepFightUnitOutOfReach(r, f, u))
            widen(u.x, u.y, u.z);
    return range;
}

// Fills Facts::standPatrols from the scan (StandPatrolsWanted only; otherwise it stays empty): hostile, alive, out of
// combat, walking a patrol (StandPatrolObs::ownWaypoint / followsWaypointLeader), within StandPatrolScanYd of the lead bot,
// on the row's floor (z within kPackResidueZYd of the band between the lead bot's z, the pull row's `rowZ` and the rows of
// the units the pull runs from: the gate's own floor tests, the lead bot's floor and the way's, lie inside it), and none of
// the row's own units (units, residue, patrollers, any creature of their formations or of the pack's spawns' formations:
// the pack is not its own other patrol), attackable (a waypoint trigger or an unselectable NPC never holds a row). The
// kMaxStandPatrols kept: the ones standing on a way a pull can run (kStandPullPathClearYd of it) first, then the nearest.
// Returns how many.
inline std::size_t FillStandPatrols(Facts& f, const DungeonRun::Run& r, float rowZ, std::vector<StandPatrolObs> const& seen,
    StandPatrolLapFn const& lapOf = StandPatrolLapFn())
{
    f.standPatrols.clear();
    if (!StandPatrolsWanted(f, r))
        return 0;
    float const range = StandPatrolScanYd(f, r);
    // The ways the row can pull along: from every unit of the row's lists and from the release's own targets
    // (Facts::packNearestLeft, a survivor the fight record holds). A patrol standing on one is a blocker wherever it
    // stands from the lead bot, so it is ranked before the nearest-first cut.
    std::vector<StandPullWay> ways;
    auto addWay = [&ways](float x, float y, float z)
    {
        if (x != 0.0f || y != 0.0f)
            ways.push_back(StandPullWay{x, y, z});
    };
    for (const std::vector<UnitFact>* list : {&f.units, &f.packResidue, &f.patrollers})
        for (const UnitFact& u : *list)
            addWay(u.x, u.y, u.z);
    if (f.packNearestLeft.guid)
        addWay(f.packNearestLeft.x, f.packNearestLeft.y, f.packNearestLeft.z);
    for (const DungeonRun::OwnUnitFact& u : f.stepFightUnits)
        if (DungeonRun::StepFightUnitHolds(r, u) && !DungeonRun::StepFightUnitOutOfReach(r, f, u))
            addWay(u.x, u.y, u.z);
    // How far (2D) a patrol stands from the nearest way it is near, its floor read against the way's interpolated z (the
    // policy's own test, StandPullOtherPatrol): -1 for none.
    auto wayYd = [&f, &ways](float x, float y, float z) -> float
    {
        float best = -1.0f;
        for (StandPullWay const& w : ways)
        {
            float const dx = f.leadX - w.x, dy = f.leadY - w.y;
            float const len2 = dx * dx + dy * dy;
            float t = len2 > 0.0f ? ((x - w.x) * dx + (y - w.y) * dy) / len2 : 0.0f;
            t = std::max(0.0f, std::min(1.0f, t));
            float const wayZ = w.z + t * (f.leadZ - w.z);
            if (std::fabs(z - wayZ) > DungeonRun::kPackResidueZYd)
                continue;
            float const yd = std::hypot(x - (w.x + t * dx), y - (w.y + t * dy));
            if (yd <= DungeonRun::kStandPullPathClearYd && (best < 0.0f || yd < best))
                best = yd;
        }
        return best;
    };
    float lowZ = std::min(f.leadZ, rowZ) - DungeonRun::kPackResidueZYd;
    float highZ = std::max(f.leadZ, rowZ) + DungeonRun::kPackResidueZYd;
    // ... and the targets' own floors: a target above (or below) the stand puts the way and its blocker outside the
    // band the lead bot and the row alone read.
    for (StandPullWay const& w : ways)
    {
        lowZ = std::min(lowZ, w.z - DungeonRun::kPackResidueZYd);
        highZ = std::max(highZ, w.z + DungeonRun::kPackResidueZYd);
    }
    // The row's own: one of its units, or a creature walking in a formation of theirs or of the pack's spawns
    // (Facts::standPullOwnRead): an escort of another entry in the pick's formation comes with the pull, it is no other
    // patrol (a mixed-entry formation held its own row 180 s, a boss row 600 s and a pause).
    auto own = [&f](StandPatrolObs const& o)
    {
        for (const std::vector<UnitFact>* list : {&f.units, &f.packResidue, &f.patrollers})
            for (const UnitFact& u : *list)
                if (u.guid == o.handle || (o.formation && u.formation == o.formation))
                    return true;
        return o.formation &&
            std::find(f.standPullOwnRead.begin(), f.standPullOwnRead.end(), o.formation) != f.standPullOwnRead.end();
    };
    std::vector<StandPatrolObs const*> kept;
    for (StandPatrolObs const& o : seen)
        if (o.handle && o.hostile && o.attackable && o.alive && !o.inCombat && (o.ownWaypoint || o.followsWaypointLeader) &&
            o.distLead <= range && o.z >= lowZ && o.z <= highZ && !own(o))
            kept.push_back(&o);
    // A blocker is never dropped for a nearer patrol that stands off every way.
    struct RankedPatrol
    {
        StandPatrolObs const* obs;
        float wayYd;
    };
    std::vector<RankedPatrol> ranked;
    ranked.reserve(kept.size());
    for (StandPatrolObs const* o : kept)
        ranked.push_back(RankedPatrol{o, wayYd(o->x, o->y, o->z)});
    std::stable_sort(ranked.begin(), ranked.end(), [](RankedPatrol const& a, RankedPatrol const& b)
    {
        bool const aOnWay = a.wayYd >= 0.0f;
        bool const bOnWay = b.wayYd >= 0.0f;
        if (aOnWay != bOnWay)
            return aOnWay;
        return aOnWay ? a.wayYd < b.wayYd : a.obs->distLead < b.obs->distLead;
    });
    if (ranked.size() > kMaxStandPatrols)
        ranked.resize(kMaxStandPatrols);
    for (RankedPatrol const& entry : ranked)
    {
        StandPatrolObs const* o = entry.obs;
        UnitFact u;
        u.guid = o->handle;
        u.entry = o->entry;
        u.x = o->x;
        u.y = o->y;
        u.z = o->z;
        u.distLead = o->distLead;
        u.hostile = true;
        u.attackable = true;
        u.patrols = true;
        u.formation = o->formation;
        u.cycleMs = lapOf ? lapOf(o->handle) : 0; // asked of the kept patrols only: the read is not free (#1028)
        f.standPatrols.push_back(u);
    }
    return f.standPatrols.size();
}

// ---- a stand-pull pull row's own formations (#942) ----
// One DB spawn of a stand-pull pull row (its exactly matched spawns, and the spawns of its entries whose spawn point lies
// in its radius + kSpawnOwnTolYd), resolved on the map by spawn id: the formation its creature walks in (FormationOf) and
// whether that formation has a member alive. A spawn the map does not hold (its body gone) is not listed.
struct StandPullOwnObs
{
    std::uint64_t formation = 0;
    bool alive = false;
    // The spawn's own body (the map holds it): alive, carrying a stealth or invisibility aura (IsStealthed), in combat. A
    // formation of stealthed bodies is unpullable (Pullable), so StandPullStealthedPass passes the row instead of waiting.
    bool bodyAlive = false;
    float distPoint = -1.0f;
    bool stealthed = false;
    bool inCombat = false;
    // The whole formation, read by the host over every loaded member of the creature's group (not only the row's own
    // spawns): at least one alive, every alive one stealthed or invisible, none in combat. False is "not so, or not known":
    // an escort the row does not list that stands visible keeps the formation out of Facts::standPullOwnStealthed.
    bool formationStealthed = false;
    // An own spawn with no body on the map and no respawn pending (its grid is not loaded): not read. No formation of the
    // row is listed stealthed while one is, since its members may be visible (FillStandPullOwn).
    bool unread = false;
};

// One indexed spawn near a stand-pull pull row (SpawnsAroundOnMap): its id, entry and spawn point.
struct StandPullSpawnNear
{
    std::uint32_t spawnId = 0;
    std::uint32_t entry = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

// The spawn ids that are a stand-pull pull row's own (#942 r8), the read's authored-spawn rule (ClassifyPullRead):
// - its exactly matched spawns (`matched`, MatchedSpawnsOfStep), always;
// - a spawn of an entry the step's unit rows name (`authoredEntries`): only as one of those matched spawns. Another spawn
//   of that entry is never the row's (the read puts it in Left, so a hold on it would never end: ZG 0/41's later 10-pack);
// - a spawn of an entry the step names (entry/entries) with no unit row: its spawn point within the row's radius +
//   kSpawnOwnTolYd (3D), unless a later pull, boss or hold step owns it (OwnedByLaterStep at its spawn point).
// Sorted, each once.
inline std::vector<std::uint32_t> StandPullOwnSpawnIds(ai::PlanStep const& step, ai::DungeonPlan const* plan,
    std::size_t stepIndex, std::uint32_t team, std::vector<std::uint32_t> const& matched,
    std::unordered_set<std::uint32_t> const& authoredEntries, std::vector<StandPullSpawnNear> const& near)
{
    std::vector<std::uint32_t> ids = matched;
    float const reach = step.radius + DungeonRun::kSpawnOwnTolYd;
    for (StandPullSpawnNear const& s : near)
    {
        bool const ownEntry = s.entry == step.entry ||
            std::find(step.entries.begin(), step.entries.end(), s.entry) != step.entries.end();
        if (!ownEntry || authoredEntries.count(s.entry))
            continue;
        if (Dist3(s.x, s.y, s.z, step.x, step.y, step.z) > reach)
            continue;
        if (plan && ai::OwnedByLaterStep(*plan, stepIndex, s.entry, s.x, s.y, s.z, team))
            continue;
        ids.push_back(s.spawnId);
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

// Whether the glue reads the row's own formations this tick: a stand-pull PULL row that is the run's own step, the lead
// bot alive (the stand fills' terms).
inline bool StandPullOwnWanted(const DungeonRun::Run& r, ai::PlanStep const* step, bool leadAlive)
{
    return leadAlive && step && DungeonRun::StandPullPullRow(r) && DungeonRun::Current(r) == step;
}

// Whether the glue reads a stand-pull PULL row's creatures while its point is out of sight (#942 r10): the row is the
// run's own (StandPullOwnWanted) and the lead bot stands within kHoldReturnYd of its stand, where the policy's unseen-at-
// stand hold pulls a unit of the pack in shot (and StandPullAwayWait pulls the nearest one it knows).
inline bool UnseenStandPullRead(const DungeonRun::Run& r, ai::PlanStep const* step, bool leadAlive, float x, float y, float z)
{
    if (!StandPullOwnWanted(r, step, leadAlive))
        return false;
    ai::PlanStep const* const st = DungeonRun::StandPullStand(r, *step);
    return st && ai::PlanDistance(x, y, z, st->x, st->y, st->z) <= DungeonRun::kHoldReturnYd;
}

// Facts::standPullOwnRead (every formation of the row's spawns, alive or dead) and Facts::standPullOwnAlive (those with
// a member alive), each once; 0 (not read) is skipped. ScopeStandPullFacts keeps the pack's formations by the first, and
// StandPullAwayWait holds the row (never "pack cleared") while one of the second is alive out of the read. Facts::
// standPullOwnStealthed: the alive formations whose every alive body of the row's own spawns carries a stealth or
// invisibility aura and none is in combat, and so does every other alive member of its group (StandPullOwnObs::
// formationStealthed; a member the row does not list counts: unknown is not stealthed; nor does an own spawn with no body read, StandPullOwnObs::unread) (Dire Maul West's gallery Spectres, Greater Invisibility 16380): the row cannot
// pull them, and StandPullStealthedPass passes it. A formation with no alive body read is never in it.
inline void FillStandPullOwn(Facts& f, std::vector<StandPullOwnObs> const& seen)
{
    bool anyUnread = false;
    for (StandPullOwnObs const& o : seen)
        anyUnread = anyUnread || o.unread;
    f.standPullOwnUnread = f.standPullOwnUnread || anyUnread; // the stealth bait: no formation is dead on an unread own spawn
    for (StandPullOwnObs const& o : seen)
    {
        // The formation's own read (formationStealthed: every configured member accounted for, the living ones stealthed and out
        // of combat) is the evidence, whether the observed body lives, is a loaded corpse or stands in for a despawned one.
        if (anyUnread || !o.formation || !o.alive)
            continue;
        bool all = true;
        for (StandPullOwnObs const& m : seen)
            if (m.formation == o.formation && !m.formationStealthed)
                all = false;
        if (all && std::find(f.standPullOwnStealthed.begin(), f.standPullOwnStealthed.end(), o.formation) ==
                f.standPullOwnStealthed.end())
            f.standPullOwnStealthed.push_back(o.formation);
    }
    for (StandPullOwnObs const& o : seen)
    {
        if (o.alive && o.distPoint >= 0.0f &&
            (f.standPullOwnNearestYd < 0.0f || o.distPoint < f.standPullOwnNearestYd))
            f.standPullOwnNearestYd = o.distPoint;
        if (!o.formation)
            continue;
        if (std::find(f.standPullOwnRead.begin(), f.standPullOwnRead.end(), o.formation) == f.standPullOwnRead.end())
            f.standPullOwnRead.push_back(o.formation);
        if (o.alive &&
            std::find(f.standPullOwnAlive.begin(), f.standPullOwnAlive.end(), o.formation) == f.standPullOwnAlive.end())
            f.standPullOwnAlive.push_back(o.formation);
    }
}

// ---- who hurt the party lately (UnitFact::reachesTarget) ----
// A creature that damaged a party bot or pet within kHurtPartyWindowMs reaches its target, whatever the damage was: an instant cast
// (a creature's Shoot or Throw finishes inside one update and is never a current spell) or an auto-repeat shot reads as a hit here.
// The damage hook notes each hit's attacker (host/run/TbRunHurtLog.cpp, locked: the hook runs on map threads); the engaged read asks.
// The hook runs on every hit of the world, so it does nothing (no lock, no map) unless a dungeon run is watching the victim's
// instance: the run's facts read arms the instance (Watch) on every tick and the arm lapses after kHurtWatchMs. The log is keyed on
// (instance id, creature guid): creature guids are per map, so two copies of a dungeon share them.
constexpr std::uint32_t kHurtPartyWindowMs = 5000;
constexpr std::uint32_t kHurtWatchMs = 10000;
constexpr std::uint32_t kHurtPruneEveryMs = 1000;

// The configured-formation member index (TbRunFacts.cpp FormationMemberIndex) is a snapshot of the core's formation data, which a
// GM edit (`.npc add formation`) changes at run time and no counter announces. It is rebuilt when it is older than this, or when
// the spawn data changed size since it was built, so a visible escort added later is read within the bound.
constexpr std::uint64_t kFormationIndexMaxAgeMs = 15000;
inline bool FormationIndexStale(bool built, std::uint64_t nowMs, std::uint64_t builtMs, std::size_t nowSpawns, std::size_t builtSpawns)
{
    return !built || nowSpawns != builtSpawns || nowMs - builtMs >= kFormationIndexMaxAgeMs;
}
constexpr std::size_t kHurtLogKeep = 512;

// The hook's lock-free first gate: true while some instance is armed. A hit is noted only through a true Active (the hook does
// not take the log's lock otherwise), and only for a victim that is a player or a player's pet that is not the attacker itself and
// stands in a dungeon instance (an open-world hit stays off the lock even while a run watches).
inline bool HurtNoteWanted(bool anyWatched, bool victimIsPlayerOrPet, bool attackerIsOther, bool victimInInstance)
{
    return anyWatched && victimIsPlayerOrPet && attackerIsOther && victimInInstance;
}

// The lock-free gate itself: armed by the run's facts read (Arm), asked by the hook (Active) before anything else.
struct HurtGate
{
    std::atomic<std::uint32_t> until{0};     // 0: never armed
    void Arm(std::uint32_t nowMs) { until.store(nowMs + kHurtWatchMs, std::memory_order_relaxed); }
    bool Active(std::uint32_t nowMs) const
    {
        std::uint32_t const u = until.load(std::memory_order_relaxed);
        return u != 0 && static_cast<std::int32_t>(u - nowMs) > 0;
    }
};

struct HurtLog
{
    struct Hit
    {
        std::uint32_t instance;
        std::uint64_t attacker;
        std::uint32_t ms;
    };
    struct KeyHash
    {
        std::size_t operator()(std::pair<std::uint32_t, std::uint64_t> const& k) const
        {
            return std::hash<std::uint64_t>()(k.second ^ (static_cast<std::uint64_t>(k.first) * 0x9E3779B97F4A7C15ull));
        }
    };
    std::unordered_map<std::uint32_t, std::uint32_t> watched;                  // instance id -> arm expiry (game ms)
    std::list<Hit> order;                                                       // oldest hit first (every hit moves its attacker to the back)
    std::unordered_map<std::pair<std::uint32_t, std::uint64_t>, std::list<Hit>::iterator, KeyHash> index;   // (instance, attacker) -> its hit
    std::uint32_t lastPruneMs = 0;

    std::size_t Size() const { return index.size(); }
    void Watch(std::uint32_t instance, std::uint32_t nowMs) { watched[instance] = nowMs + kHurtWatchMs; }
    bool Watching(std::uint32_t instance, std::uint32_t nowMs) const
    {
        auto const it = watched.find(instance);
        return it != watched.end() && static_cast<std::int32_t>(it->second - nowMs) > 0;
    }
    // Drops the hits the window has passed (from the old end only) and the arms that lapsed.
    void Prune(std::uint32_t nowMs)
    {
        lastPruneMs = nowMs;
        while (!order.empty() && static_cast<std::uint32_t>(nowMs - order.front().ms) > kHurtPartyWindowMs)
        {
            index.erase({order.front().instance, order.front().attacker});
            order.pop_front();
        }
        for (auto it = watched.begin(); it != watched.end();)
            it = static_cast<std::int32_t>(it->second - nowMs) > 0 ? std::next(it) : watched.erase(it);
    }
    // Notes a hit in a watched instance; false when it did not (an unwatched instance). At the cap the OLDEST hit goes, so a new
    // attacker is never dropped; the prune of what the window passed runs on a timer (kHurtPruneEveryMs), never per note.
    bool Note(std::uint32_t instance, std::uint64_t attacker, std::uint32_t nowMs)
    {
        if (!Watching(instance, nowMs))
            return false;
        if (static_cast<std::uint32_t>(nowMs - lastPruneMs) >= kHurtPruneEveryMs)
            Prune(nowMs);
        auto const known = index.find({instance, attacker});
        if (known != index.end())
        {
            known->second->ms = nowMs;
            order.splice(order.end(), order, known->second);
            return true;
        }
        if (index.size() >= kHurtLogKeep)
        {
            index.erase({order.front().instance, order.front().attacker});
            order.pop_front();
        }
        order.push_back({instance, attacker, nowMs});
        index[{instance, attacker}] = std::prev(order.end());
        return true;
    }
    bool Within(std::uint32_t instance, std::uint64_t attacker, std::uint32_t nowMs) const
    {
        auto const it = index.find({instance, attacker});
        return it != index.end() && static_cast<std::uint32_t>(nowMs - it->second->ms) <= kHurtPartyWindowMs;
    }
};

// The rule: it can hurt a party bot or pet now. In melee reach of its victim, casting at a party member (a generic, channelled or
// auto-repeat current spell), or it hurt the party in the last kHurtPartyWindowMs (the instant casts and shots the first two miss).
inline bool UnitReachesTarget(bool inMeleeReachOfVictim, bool castsAtParty, bool hurtPartyRecently)
{
    return inMeleeReachOfVictim || castsAtParty || hurtPartyRecently;
}

// ---- the fight reads, shared shape ----
// A unit hostile to the party that is in a fight with it (the engaged read) as the world gave it; the reader turns it into a UnitFact.
struct EngagedObs
{
    std::uint64_t handle = 0;
    std::uint32_t entry = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float distLead = 0.0f;
    bool hostile = true;
    bool attackable = true;
    bool evading = false;
    bool cannotReach = false;       // Creature::CanNotReachTarget() (UnitFact::cannotReach)
    bool fleeing = false;           // UNIT_STATE_FLEEING or a flee / seek-assistance motion (UnitFact::fleeing)
    bool summon = false;            // a summoned creature (UnitFact::summon)
    std::uint32_t health = 0, maxHealth = 0;
    bool partyHits = false;         // a party bot or pet has it as its victim
    std::vector<std::uint64_t> partyHitters; // ... which ones (handles; UnitFact::partyHitters)
    bool hitsParty = false;         // its victim is a party bot or pet
    bool victimPet = false;         // ... and that victim is a pet (UnitFact::victimPet)
    std::string victimBot;          // ... and that victim is a bot: its name (UnitFact::victimBot)
    bool immobile = false;          // rooted or stunned (UnitFact::immobile)
    bool reachesTarget = false;     // it is within melee reach of that victim, or casts a spell at a party bot or pet (UnitFact::reachesTarget)
    bool caster = false;
    bool creature = false;          // a creature (not a player)
    std::uint32_t creatureType = 0;
    bool normalRank = false;
    std::uint32_t level = 0;
    bool polymorphed = false;       // G8: see CreatureObs
    std::uint32_t ccRemainMs = 0;
    std::uint32_t ccImmune = 0;
    std::uint32_t charmedByEntry = 0; // a party member under a damage-break charm: its charmer's entry
    std::string charmedAllyName;      // ... and the member's name (UnitFact::charmedAllyName)
};

inline UnitFact EngagedFact(EngagedObs const& e)
{
    UnitFact u;
    u.guid = e.handle;
    u.entry = e.entry;
    u.distLead = e.distLead;
    u.x = e.x;
    u.y = e.y;
    u.z = e.z;
    u.hostile = e.hostile;
    u.engaged = true;
    u.attackable = e.attackable;
    u.evading = e.evading;
    u.cannotReach = e.cannotReach;
    u.fleeing = e.fleeing;
    u.summon = e.summon;
    u.health = e.health;
    u.maxHealth = e.maxHealth;
    u.partyHits = e.partyHits;
    u.partyHitters = e.partyHitters;
    u.hitsParty = e.hitsParty;
    u.victimPet = e.victimPet;
    u.victimBot = e.victimBot;
    u.immobile = e.immobile;
    u.reachesTarget = e.reachesTarget;
    u.caster = e.caster;
    u.creatureType = e.creatureType;
    u.normalRank = e.normalRank;
    u.level = e.level;
    u.polymorphed = e.polymorphed;
    u.ccRemainMs = e.ccRemainMs;
    u.ccImmune = e.ccImmune;
    u.charmedByEntry = e.charmedByEntry;
    u.charmedAllyName = e.charmedAllyName;
    return u;
}

// A critter (creature type critter) or a one-hp ambient creature (a rat, a roach): no objective, cannot win a fight, and
// the bots' own combat AI leaves it alone. It is never an engaged unit, and a combat flag it holds alone is no fight: the
// flag would otherwise run the fight ceiling to its pause while nothing the party cares about is left alive.
inline bool AmbientUnit(EngagedObs const& e)
{
    return e.creature && (e.creatureType == DungeonRun::kCreatureCritter || e.maxHealth == 1);
}

// One bot's combat partners as the glue read them: whether the bot (or its pet) carries the combat flag, whether a partner
// was read at all, and whether every partner read is an ambient unit. `allAmbient` starts true: a read with no partner is
// answered by `read`.
struct CombatPartners
{
    bool inCombat = false;
    bool read = false;
    bool allAmbient = true;
};

// True when the party is in combat and every partner read on every in-combat bot is an ambient unit: the flag is the
// critter's, not the party's fight. An in-combat bot whose partners were not read keeps the fight (a cut or unread set may
// hide a real enemy), and a bot that is not in combat adds nothing.
inline bool CritterOnlyCombat(std::vector<CombatPartners> const& bots)
{
    bool any = false;
    for (CombatPartners const& b : bots)
    {
        if (!b.inCombat)
            continue;
        any = true;
        if (!b.read || !b.allAmbient)
            return false;
    }
    return any;
}

// The fight reads of one tick, as plain lists: the engaged units (one entry each), the fight's own units resolved by the glue and the plan's kill_first.
// A read is full only when the glue visited every candidate (CombatBudget: `complete`) and listed every unit it found (kMaxListed): a cut read may have
// missed an attackable enemy, and the rules that let a fight go (UnattackableOnlyFight, the member drops) require every engaged enemy read. A cut read
// therefore sets neither engagedRead nor the stale flag (`staleCombat` is what lets the run treat a fight as kept on by nothing); it keeps the units it
// did see for the notes. Ambient units (AmbientUnit) are dropped from every list: they are no engaged unit, and their place in the list cap is not
// theirs. `critterOnlyCombat` (CritterOnlyCombat, a full read) says every combat partner the party has is such a unit: the combat flags are cleared,
// and the run leaves the fight instead of running its ceiling to a pause over a critter.
inline void ReadFightFacts(Facts& f, ai::DungeonPlan const* plan, std::vector<EngagedObs> const& engaged,
    std::vector<DungeonRun::OwnUnitFact> const* ownFight, std::size_t* cut, bool complete = true,
    bool critterOnlyCombat = false)
{
    bool listedAll = true;
    for (EngagedObs const& e : engaged)
    {
        if (AmbientUnit(e))
            continue;
        if (f.engagedUnits.size() >= kMaxListed)
        {
            if (cut)
                ++*cut;
            listedAll = false;
            break;
        }
        f.engagedUnits.push_back(EngagedFact(e));
    }
    bool const full = complete && listedAll;
    f.engagedRead = full;
    f.staleCombat = full && f.engagedUnits.empty();
    if (critterOnlyCombat && full)
    {
        f.anyInCombat = false;
        f.leadInCombat = false;
        f.staleCombat = false;
        for (MemberFact& m : f.members)
            m.inCombat = false;
    }
    if (plan && !plan->killFirst.empty())
        for (EngagedObs const& e : engaged)
            if (!AmbientUnit(e) && plan->KillFirstRank(e.entry) >= 0)
            {
                UnitFact u = EngagedFact(e);
                u.hostile = true;
                f.killFirst.push_back(u);
            }
    if (ownFight)
    {
        f.ownFightUnits = *ownFight;
        f.ownFightRead = true;
    }
}

// ---- objects, waits, tasks (slice 9, package F9) ----
// A wait_object step's object (Commander.cpp:12674-12700): the plan's words for its state are 0 ready (closed), 1 active (open), 2 active_alt; -1 is "not found".
// The core's GOState numbers are the same three (GO_STATE_ACTIVE 0, GO_STATE_READY 1, GO_STATE_DESTROYED 2, SharedDefines.h:3279), but the plan's 0 is the
// core's READY: the map is by NAME, as the Turtle glue does it.
inline int PlanObjectState(std::uint32_t coreState)
{
    switch (coreState)
    {
        case 1: return 0;           // GO_STATE_READY: a closed door
        case 0: return 1;           // GO_STATE_ACTIVE: an open door, a pulled lever
        default: return 2;          // GO_STATE_DESTROYED and the rest
    }
}

struct ObjectObs
{
    bool found = false;             // a spawned object of the step's entry within the search radius of the step's point
    std::uint32_t coreState = 1;
    // The object's own type is GAMEOBJECT_TYPE_DOOR: only then does its active state mean a door already stands open.
    bool door = false;
    // "Not found" is authoritative only when the search could have found it: the lead alive, in the world on the plan's map, the step's point within
    // ReactDistance of it (the by-entry search covers only that) and the point's grid loaded. An unreadable read never counts as gone.
    bool readable = false;
};

// An open_proof row's proof (ai::kPlanKindOpenProof): a spawned game object of the row's one `entries` entry (a living creature with
// ai::kPlanFlagProofCreature) within the row's radius of its point. `read` is false when the search could not have found it (the lead dead, off the
// plan's map or too far, the grid not loaded): an unread proof is never a proof, and never reported as absent either.
struct ProofObs
{
    bool read = false;
    bool up = false;
};

// Sunken Temple's Secret Circle (map 109): the puzzle's instance data (CLASSIC_ST_TYPE_SECRET_CIRCLE = 4) goes DONE (EncounterState 3) once all
// six statues are lit. A right statue respawns the small light 148883 (GO_ST_ATALAI_LIGHT) next to itself; a reloaded instance restores the DONE
// state without spawning any small light (_restoreCircleState's HandleStatueEventDone spawns only the big lights and makes the statues
// unselectable), so the circle's own DONE state is the alternate proof of a statue row. The local light read stays the proof while the puzzle is
// in progress; only the circle's DONE state stands in for a light that a reload removed.
constexpr std::uint32_t kSunkenTempleMap = 109;
constexpr std::uint32_t kAtalaiLightEntry = 148883;
constexpr std::uint32_t kSecretCircleData = 4;
constexpr long long kEncounterDone = 3;

inline bool ProofDoneByInstance(std::uint32_t planMap, std::uint32_t proofEntry, bool dataKnown, long long data)
{
    return planMap == kSunkenTempleMap && proofEntry == kAtalaiLightEntry && dataKnown && data == kEncounterDone;
}

// The facts of an open_proof row: Facts::proofRead / proofUp, which the run's OpenProofStep and the already-up shortcut of TaskStep decide on.
inline void ReadOpenProof(Facts& f, ProofObs const& p)
{
    f.proofRead = p.read || p.up;
    f.proofUp = p.up;
}

inline void ReadWaitObject(Facts& f, ObjectObs const& o)
{
    f.objectReadable = o.readable;
    f.objectIsDoor = o.found && o.door;
    if (o.found)
        f.objectState = PlanObjectState(o.coreState);
}

// A hostile creature near the lead, for wait_clear: where it stands, whether it is engaged with the party, its entry
// and its own DB spawn (the spawn identity the row guards: a creature that walked off its spawn is still read). The
// movement facts are ObserveCreature's own WAYPOINT read: only a waypoint walk takes a creature away for good, so only
// that one gives up the spawn (a creature that wanders at random stays around its spawn, and so does an idle guard).
struct ClearObs
{
    float x = 0.0f, y = 0.0f, z = 0.0f;
    bool engaged = false;
    std::uint32_t entry = 0;
    bool hasSpawn = false;
    float spawnX = 0.0f, spawnY = 0.0f, spawnZ = 0.0f;
    bool ownWaypoint = false;           // its default movement type is WAYPOINT
    bool followsWaypointLeader = false; // formation member (not the leader), its living leader on WAYPOINT
};

// Commander.cpp:12651-12672: the living hostiles within the step's 2D radius of its point; the wait counts every one (WaitClearCount); the engaged flag and
// the z are for the timeout boundary only. A hostile whose own spawn lies in the radius is kept too, wherever the creature has walked: the row guards that
// spawn (the Gnomeregan wall's group 10 6232). A waypoint patroller is not kept by its spawn: its walk takes it out of the row.
inline void ReadWaitClear(Facts& f, ai::PlanStep const& step, std::vector<ClearObs> const& hostiles)
{
    for (ClearObs const& h : hostiles)
    {
        DungeonRun::HostileSpot spot;
        spot.x = h.x;
        spot.y = h.y;
        spot.z = h.z;
        spot.engaged = h.engaged;
        spot.entry = h.entry;
        spot.hasSpawn = h.hasSpawn;
        spot.spawnX = h.spawnX;
        spot.spawnY = h.spawnY;
        spot.spawnZ = h.spawnZ;
        spot.roams = h.ownWaypoint || h.followsWaypointLeader;
        float const dx = h.x - step.x, dy = h.y - step.y;
        if (std::sqrt(dx * dx + dy * dy) > step.radius && !DungeonRun::WaitClearSpotIsSpawnBound(step, spot))
            continue;
        if (f.clearUnits.size() >= kMaxListed)
            break;
        f.clearUnits.push_back(spot);
    }
}

// One party bot's bags, for a loot / open / use_item step (Commander.cpp RunTaskBags and the loot case, :9867, :12790-12836). `fact.held` lists the step's
// INPUT items (open: its item and `param`; use_item: the entry item and `param`) the bot carries; `hasStepItem` / `hasEntryItem` are the plain HasItemCount reads.
struct BagObs
{
    DungeonRun::BagFact fact;
    bool hasStepItem = false;
    bool hasEntryItem = false;
    // quest: the bot's status for the step's quest id (step.item) and how many of the vendor's item it carries.
    std::uint32_t questStatus = 0;
    std::uint32_t itemCount = 0;
    bool hostBot = false;           // a module bot, not a real player's character
};

// What a loot step reads from the remembered corpse after a refusal (no scan).
struct CorpseObs
{
    bool checked = false;           // the corpse (by handle) is in the map
    bool hasItem = false;           // ... and still holds the step's item, not looted
    std::string turn;               // the party bot whose round-robin turn it is ("" none)
};

struct TaskView
{
    std::vector<BagObs> bags;                       // every party bot, dead ones too (an unavailable one carries `fact.away`)
    std::vector<std::uint32_t> inputs;              // the step's input items
    std::uint64_t taskCarrierKey = 0;               // the task module's newest carrier (0 none)
    std::vector<std::uint64_t> busyKeys;            // bots a task runs for
    int reply = 0;                                  // the task module's answer since the order: 0 none, 1 ACK, 2 ERR
    std::string replyText;
    std::string taskOrder;                          // the raw order the newest task answer belongs to (empty: unknown)
    CorpseObs corpse;
    CorpseObs lootAheadCorpse;                      // the remembered loot-ahead corpse (whose turn it is, item still on it)
};

// The bot an open / use_item / loot goes to, and what is read about it (Commander.cpp:12777-12836). Returns true when the order the run has out must be
// RETIRED first (its bot left, died or is off the map: DungeonRun::RetireOrder, and the facts are not read from a bot the order did not go to).
inline bool ReadTaskFacts(Facts& f, DungeonRun::Run const& run, ai::PlanStep const& step, std::string const& leadName, TaskView const& v)
{
    using namespace DungeonRun;
    std::vector<BagFact> bags;
    for (BagObs const& b : v.bags)
        bags.push_back(b.fact);
    std::string name;
    bool const loot = step.kind == ai::PlanStepKind::Loot;
    if (loot)
    {
        // The lead bot, or the one a loot refusal moved the order to (Run::taskBot).
        name = leadName;
        if (!run.taskBot.empty())
            for (BagFact const& b : bags)
                if (b.name == run.taskBot)
                    name = b.name;
    }
    else
    {
        CarrierVerdict const verdict = OutstandingCarrierVerdict(run.orderSent, v.taskCarrierKey, bags, &name);
        if (verdict == CarrierVerdict::Retire)
            return true;
        if (verdict == CarrierVerdict::NoOrder)
        {
            std::string split;
            name = PickItemCarrier(bags, v.inputs, leadName, &split);
            f.itemsSplit = split;
        }
    }
    f.carrier = name;
    BagObs const* carrier = nullptr;
    for (BagObs const& b : v.bags)
        if (b.fact.name == name)
            carrier = &b;
    f.carrierHasItem = step.item && carrier && carrier->hasStepItem;
    f.carrierHasEntryItem = step.kind == ai::PlanStepKind::UseItem && carrier && carrier->hasEntryItem;
    if (carrier)
    {
        for (std::uint64_t key : v.busyKeys)
            f.carrierBusy = f.carrierBusy || key == carrier->fact.guid;
        // The answer belongs to the bot the newest task order went to, and never when that order is the loot-ahead's
        // (its answer is read into lootAheadReply by ReadLootAheadFacts): a waiting step must not take it as its own.
        bool const lootAheadOrder = !run.lootAhead.order.empty() && v.taskOrder == run.lootAhead.order;
        if (!lootAheadOrder && v.taskCarrierKey && v.taskCarrierKey == carrier->fact.guid)
        {
            f.taskReply = v.reply;
            f.taskText = v.replyText;
        }
    }
    if (loot && step.item)
    {
        // Any bot with the item counts for a loot step (a quest item is personal loot: its member took it, or the lead bot never can).
        for (BagObs const& b : v.bags)
            if (f.itemHolder.empty() && b.hasStepItem)
            {
                f.partyHasItem = true;
                f.itemHolder = b.fact.name;
            }
        // After a refusal, from the refused corpse (remembered boss corpse, ordered candidate, or transferred step
        // corpse): whose round-robin turn it is and whether any party view still holds the item.
        auto const corpse = run.corpses.find(step.entry);
        std::uint64_t const corpseGuid = corpse != run.corpses.end() ? corpse->second.guid
            : run.lootOrderCorpseGuid ? run.lootOrderCorpseGuid
            : (run.lootStepCorpse.step == run.step && run.lootStepCorpse.entry == step.entry ? run.lootStepCorpse.guid : 0);
        if (!run.lootRefusal.empty() && corpseGuid)
        {
            f.corpseChecked = v.corpse.checked;
            f.corpseHasItem = v.corpse.hasItem;
            f.lootTurn = v.corpse.turn;
            if (f.lootCandsRead)
                for (LootCandFact const& c : f.lootCands)
                    if (c.guid == corpseGuid)
                    {
                        f.corpseChecked = true;
                        f.corpseHasItem = f.corpseHasItem || (c.lootable && c.hasItem);
                        break;
                    }
        }
    }
    return false;
}

// The loot-ahead read (Run::LootAhead): the later loot row's item in the party's bags, the bot the order goes to,
// whose round-robin turn the corpse is, and the task answer of the loot-ahead order once it is out. Kept apart from
// the current step's task fields.
inline void ReadLootAheadFacts(Facts& f, DungeonRun::Run const& run, std::string const& leadName, TaskView const& v)
{
    f.lootAheadRead = true;
    std::string const carrierName = run.lootAhead.bot.empty() ? leadName : run.lootAhead.bot;
    f.lootAheadCarrier = carrierName;
    f.lootAheadTurn = v.lootAheadCorpse.turn;
    for (BagObs const& b : v.bags)
        if (b.hasStepItem && !f.lootAheadItemHeld)
        {
            f.lootAheadItemHeld = true;
            f.lootAheadHolder = b.fact.name;
        }
    if (!run.lootAhead.ordered)
        return;
    BagObs const* carrier = nullptr;
    for (BagObs const& b : v.bags)
        if (b.fact.name == carrierName)
            carrier = &b;
    bool const sameOrder = run.lootAhead.order.empty() || v.taskOrder.empty() || v.taskOrder == run.lootAhead.order;
    if (carrier && sameOrder && v.taskCarrierKey && v.taskCarrierKey == carrier->fact.guid)
    {
        f.lootAheadReply = v.reply;
        f.lootAheadText = v.replyText;
    }
    if (!carrier || !carrier->fact.away.empty())
    {
        f.lootAheadLost = true;
        return;
    }
    if (f.lootAheadReply != 0)
        return;
    bool const orderMatches = run.lootAhead.order.empty() || v.taskOrder == run.lootAhead.order;
    bool const carrierBusy = std::find(v.busyKeys.begin(), v.busyKeys.end(), carrier->fact.guid) != v.busyKeys.end();
    if (!v.taskCarrierKey || v.taskCarrierKey != carrier->fact.guid || !orderMatches || !carrierBusy)
        f.lootAheadLost = true;
}

// A gossip step's carrier and answer (WC: the Disciple of Naralex). The policy talks with the bot it reads in `carrier`; the lead bot unless an
// order went to another. True when the order has to be RETIRED (its bot left, died or is off the map: the answer would never come).
inline bool ReadGossipFacts(Facts& f, DungeonRun::Run const& run, std::string const& leadName, TaskView const& v)
{
    using namespace DungeonRun;
    std::vector<BagFact> bags;
    for (BagObs const& b : v.bags)
        bags.push_back(b.fact);
    std::string name = leadName;
    CarrierVerdict const verdict = OutstandingCarrierVerdict(run.orderSent, v.taskCarrierKey, bags, &name);
    if (verdict == CarrierVerdict::Retire)
        return true;
    if (verdict == CarrierVerdict::NoOrder)
    {
        // The lead bot, or the first available one when it is dead or off the lead's map.
        bool leadOk = false;
        for (BagFact const& b : bags)
            leadOk = leadOk || (b.name == leadName && b.away.empty());
        if (!leadOk)
            for (BagFact const& b : bags)
                if (b.away.empty())
                {
                    name = b.name;
                    break;
                }
    }
    f.carrier = name;
    for (BagObs const& b : v.bags)
        if (b.fact.name == name)
        {
            for (std::uint64_t key : v.busyKeys)
                f.carrierBusy = f.carrierBusy || key == b.fact.guid;
            bool const lootAheadOrder = !run.lootAhead.order.empty() && v.taskOrder == run.lootAhead.order;
            if (!lootAheadOrder && v.taskCarrierKey && v.taskCarrierKey == b.fact.guid)
            {
                f.taskReply = v.reply;
                f.taskText = v.replyText;
            }
        }
    return false;
}

// A quest step's carrier: the bot the buy or turn-in goes to. Without an order the lead bot first (the world lists it
// first) when it can still take or hand in the quest, else the member that can; a rewarded member is never picked. The
// order's bot is kept while its answer is outstanding, and the order is retired when that bot left, died or is off the map.
// True when the order has to be RETIRED.
inline bool ReadQuestFacts(Facts& f, DungeonRun::Run const& run, TaskView const& v)
{
    using namespace DungeonRun;
    constexpr std::uint32_t kStatusNone = 0, kStatusComplete = 1, kStatusIncomplete = 3, kStatusFailed = 5, kStatusRewarded = 6;
    // The hand-in comes first (a complete quest is one turn-in away), then the one already in the log, then taking it;
    // a failed copy is last but still taken (the core allows taking it again after the failure).
    auto const rank = [](std::uint32_t status) -> std::uint32_t
    {
        switch (status)
        {
            case kStatusComplete: return 0;
            case kStatusIncomplete: return 1;
            case kStatusNone: return 2;
            case kStatusFailed: return 3;
            default: return 99;
        }
    };
    f.questRead = !v.bags.empty();
    bool anyLive = false, allRewarded = true;
    for (BagObs const& b : v.bags)
    {
        if (!b.hostBot || !b.fact.away.empty())
            continue;
        anyLive = true;
        allRewarded = allRewarded && b.questStatus == kStatusRewarded;
    }
    f.questAllRewarded = anyLive && allRewarded;
    std::vector<BagFact> bags;
    for (BagObs const& b : v.bags)
        bags.push_back(b.fact);
    std::string name;
    if (run.orderSent && v.taskCarrierKey)
    {
        CarrierVerdict const verdict = OutstandingCarrierVerdict(true, v.taskCarrierKey, bags, &name);
        if (verdict == CarrierVerdict::Retire)
            return true;
    }
    BagObs const* chosen = nullptr;
    if (!name.empty())
        for (BagObs const& b : v.bags)
            if (b.fact.name == name)
                chosen = &b;
    if (!chosen)
    {
        std::uint32_t best = 100;
        for (BagObs const& b : v.bags)
        {
            if (!b.hostBot || !b.fact.away.empty() || b.questStatus == kStatusRewarded)
                continue;
            std::uint32_t const r = rank(b.questStatus);
            if (r < best)
            {
                best = r;
                chosen = &b;
            }
        }
    }
    if (!chosen)
        return false;
    f.carrier = chosen->fact.name;
    f.questStatus = chosen->questStatus;
    f.questItemCount = chosen->itemCount;
    for (std::uint64_t key : v.busyKeys)
        f.carrierBusy = f.carrierBusy || key == chosen->fact.guid;
    bool const lootAheadOrder = !run.lootAhead.order.empty() && v.taskOrder == run.lootAhead.order;
    if (!lootAheadOrder && v.taskCarrierKey && v.taskCarrierKey == chosen->fact.guid)
    {
        f.taskReply = v.reply;
        f.taskText = v.replyText;
    }
    return false;
}

// A units hold (a wave of the Naralex event): the living ones of the step's entries within its radius, the friendly, still dormant ones too
// (the policy's EventUnitCounts decides which count), and the dead ones counted in `eventDown` (EventProgress "2 of 4 down").
// An escort hold's party follows its NPC: a unit within the row's radius of him is the hold's too, wherever he walks (a
// wave chasing him past the point's radius still counts, and still holds the event open).
inline void ReadHoldUnits(Facts& f, ai::PlanStep const& step, std::vector<CreatureObs> const& creatures)
{
    using namespace DungeonRun;
    bool const npc = f.eventNpcGuid != 0 && f.eventNpcAlive;
    // A data hold with entries reads out to kHoldReadYd even with a smaller radius (HoldReadRadius): the policy fights and
    // idle-pulls inside the radius and sweeps the rest after the data stood still.
    float const readYd = HoldReadRadius(step);
    // The units on a crew-guard hold's key NPC are listed first: a crowded wave must not fill the list (kMaxListed) before them.
    std::vector<CreatureObs> ordered = creatures;
    if (f.keyNpcGuid != 0 && (step.flags & ai::kPlanFlagCrewGuard))
        std::stable_partition(ordered.begin(), ordered.end(),
            [&f](CreatureObs const& c) { return c.alive && c.victimCrew && c.victim == f.keyNpcGuid; });
    for (CreatureObs const& c : ordered)
    {
        bool const onNpc = npc && Dist3(c.x, c.y, c.z, f.eventNpcX, f.eventNpcY, f.eventNpcZ) <= step.radius;
        // A live attacker of the escort is the event's wherever it stands (a ranged one can hold its ground far from
        // both centers): it keeps the hold open, not just the row's units around the spot or of the NPC.
        bool const attacker = npc && c.victim == f.eventNpcGuid;
        // A crew-guard row reads out to radius + kCrewSweepOverYd (HoldReadRadius): its crew attackers are inside that, and nothing beyond it is read.
        if (Dist3(c.x, c.y, c.z, step.x, step.y, step.z) > readYd && !onNpc && !attacker)
            continue;
        if (!c.alive)
        {
            ++f.eventDown;
            continue;
        }
        bool known = false;
        for (UnitFact const& have : f.units)
            known = known || have.guid == c.handle;
        if (known || f.units.size() >= kMaxListed)
            continue;
        UnitFact u;
        u.guid = c.handle;
        u.entry = c.entry;
        u.formOf = c.formOf;
        u.distLead = c.distLead;
        u.x = c.x;              // the side the event comes from (HoldStands), and where the tank is sent
        u.y = c.y;
        u.z = c.z;
        u.hostile = c.hostile;
        u.stealthed = c.stealthed;
        u.evading = c.evading;
        u.fleeing = c.fleeing;
        // The step read gives a percentage (CreatureObs::healthPct), not hit points: 0-100 keeps the policy's own
        // percentage math exact, and -1 (not read) stays no health at all. A living creature's positive share reads at
        // least 1 % (LiveHealthPct): 0 is "not read", and a runner at 0.4 % read 0 and was pulled again.
        if (c.healthPct >= 0.0f)
        {
            u.health = DungeonRun::LiveHealthPct(c.healthPct);
            u.maxHealth = 100;
        }
        u.creatureType = c.creatureType;
        u.normalRank = c.normalRank;
        u.caster = c.caster;
        u.level = c.level;
        u.polymorphed = c.polymorphed;
        u.ccRemainMs = c.ccRemainMs;
        u.ccImmune = c.ccImmune;
        u.attackable = c.attackable;
        u.engaged = c.engaged;
        u.victimLead = c.victimLead;
        u.victimHealer = c.victimHealer;
        u.victimNpc = f.eventNpcGuid != 0 && c.victim == f.eventNpcGuid;
        u.victimCrew = c.victimCrew;
        u.victimKey = c.victimCrew && f.keyNpcGuid != 0 && c.victim == f.keyNpcGuid;
        u.crewX = c.crewX;
        u.crewY = c.crewY;
        u.crewZ = c.crewZ;
        f.units.push_back(u);
    }
}

// ---- the step read: the dispatch of ReadRunFacts (Commander.cpp:12170-12440 and :7367-7440) as ONE function over a small world interface ----
// The core implements StepWorld with its grid, path and line-of-sight calls (TbRunFacts.cpp); the unit test implements it with a scripted world. Which
// reads happen on which tick, in which order and with which radius is therefore the same code in both.
struct LeadView
{
    float x = 0.0f, y = 0.0f, z = 0.0f;
    bool alive = true;
    std::uint32_t mapId = 0;
    std::string name;               // S9: the carrier of a loot step is the lead bot unless a refusal moved the order
};

// A hostile creature near the lead, for the fight-forward read: its entry, place and the distance its aggro reaches (Creature::GetAttackDistance).
struct ForwardObs
{
    std::uint32_t entry = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float aggroReachYd = 0.0f;
};

class StepWorld
{
public:
    virtual ~StepWorld() = default;
    // One navmesh path from the lead to a point (a "valid=false" answer when no query can be made).
    virtual PathObs PathFromLead(float x, float y, float z) = 0;
    // Line of sight from the lead to a point.
    virtual bool LeadSees(float x, float y, float z) = 0;
    // The living and dead creatures of one entry within `range` of the lead (the grid search), each observed.
    virtual std::vector<CreatureObs> CreaturesOfEntry(std::uint32_t entry, float range) = 0;
    // The boss step's own spawn; false = not known (no unit row of the plan matched it).
    virtual bool OwnBoss(ai::PlanStep const& step, OwnBossObs& out) = 0;
    // The matched spawns of the boss entry on the map; false = none known.
    virtual bool BossSpawns(ai::PlanStep const& step, std::vector<BossSpawnObs>& out) = 0;
    // The loot step's candidate corpses (DungeonRun::LootCandFact): the corpses of the step's entry within kEntrySearchYd of its
    // point (planPoint), then the step's own unit read by its plan spawn when it lies dead anywhere (a trash unit that joined
    // another group's fight died away from its spawn), each with what the party's loot views say of it and the party members whose
    // own navmesh path (LootPathReaches) does not reach it (unreachableFor). Nearest-first, each corpse once. False = the world cannot read them (the plan check is
    // not loaded, the entry is no creature): the step's entry@point order stands.
    virtual bool LootCorpses(ai::PlanStep const& /*step*/, std::vector<DungeonRun::LootCandFact>& /*out*/) { return false; }
    // A spawned GAME OBJECT of the loot row's entry stands at its point (a chest sharing the entry number with a creature): the host's
    // by-entry search takes the object before any corpse, so the row's order stays the entry@point order and names no corpse.
    virtual bool LootObjectAtPoint(ai::PlanStep const& /*step*/) { return false; }
    // The boss step's own spawn patrol: one full round of its waypoint path, in ms; false = no path could be read.
    virtual bool BossPatrol(ai::PlanStep const& /*step*/, std::uint32_t& /*cycleMs*/) { NotKnown("bossPatrol"); return false; }
    // The current pull row's own spawns, exactly matched to its unit rows by the plan check, each resolved with its
    // creature (alive, hostile, attackable, role). False = not read. A spawn the map does not know (unloaded, no
    // respawn pending) is left out (unread, never dead); one whose body is gone with a respawn pending is listed dead.
    virtual bool PackSpawns(std::vector<DungeonRun::PackSpawnFact>& /*out*/) { return false; }
    // A stand-pull pull row's own spawns with the formation each walks in (StandPullOwnObs), their spawn ids (the row's
    // own creatures, the chase veto's exemption) and the spawn ids of the leaders of their formations (a member of one of
    // those formations is the row's too). False = not read; the out lists then hold nothing.
    virtual bool StandPullOwn(ai::PlanStep const& /*step*/, std::vector<StandPullOwnObs>& /*out*/,
        std::vector<std::uint32_t>& /*spawnIds*/, std::vector<std::uint32_t>& /*formationSpawnIds*/) { return false; }
    // Hostile creatures within `range` of the lead that may be hop-pulled around (cx,cy,cz): the world applies the budget (line of sight, at most
    // kMaxHopPaths path queries) and leaves `pathRead` false on the rest.
    virtual void HopCandidates(float range, float cx, float cy, float cz, std::vector<HopObs>& out) = 0;
    // The floor under a flier at its x,y.
    virtual bool GroundUnder(CreatureObs const& c, float stepZ, float& groundZ) = 0;
    // Living hostile creatures within `range` of the lead (not pets), for the fight-forward read.
    virtual void HostilesNear(float range, std::vector<ForwardObs>& out) = 0;
    // The living creatures not friendly to the lead within `range` of a point (any entry), each with its place: the fear
    // families' room (one scan, only with both crowd-control keys on). False = not read (no map, or an unloaded grid): the
    // room stays unread and no fear family is picked. A cut list is not read either (a missing creature could be the near
    // one); the world counts it in FactsReport::listsCut.
    virtual bool NearbyHostiles(float /*x*/, float /*y*/, float /*z*/, float /*range*/, std::vector<NearbyObs>& /*out*/) { return false; }
    // S9 (F9): the wait_object step's object, the wait_clear step's hostiles and the party's bags for a task step. A world that cannot answer says so
    // (NotKnown) and the facts keep the "nothing there" value.
    virtual ObjectObs ObjectAt(ai::PlanStep const& /*step*/) { NotKnown("objectState"); return ObjectObs(); }
    // An open_proof row's proof (the row's one `entries` entry within its radius of x,y,z). A world that cannot answer says so (NotKnown) and the proof
    // stays "not read": never a proof (#1035: the glue read none, so every open_proof row paused at its first use).
    virtual ProofObs ProofAt(ai::PlanStep const& /*step*/) { NotKnown("proof"); return ProofObs(); }
    // A gossip row's door: the nearest spawned game object of `entry` within `radius` yd of x,y,z (the door may stand
    // farther from the talk's point than a row's own object's 5 yd; Shadowfang Keep's courtyard). Same readability.
    virtual ObjectObs ObjectNear(std::uint32_t /*entry*/, float /*x*/, float /*y*/, float /*z*/, float /*radius*/)
    {
        NotKnown("objectState");
        return ObjectObs();
    }
    virtual void ClearHostiles(float /*range*/, std::vector<ClearObs>& /*out*/) { NotKnown("clearUnits"); }
    // The spawns a wait_clear row guards, read by spawn id (the way PackSpawns reads a pull row's): the preceding pull
    // row's exactly matched spawns plus the indexed spawns inside the row's radius, each resolved with its creature
    // (alive, hostile, attackable, role). A spawn on its own waypoint path is left out, a spawn the map does not know
    // is left out (unread, never dead), and one whose body is gone with a respawn pending is listed dead. False = not read.
    virtual bool WaitClearSpawns(ai::PlanStep const& /*step*/, std::vector<DungeonRun::PackSpawnFact>& /*out*/) { return false; }
    // The living creatures attacking one creature (by its handle): an escort NPC's own attackers, whatever their entry (the
    // wave rows list the wave's units, and any unit on him is his death). The default answers nothing: a world that does not
    // model it leaves only the rows' entries.
    virtual void CreatureAttackers(std::uint64_t /*handle*/, std::vector<CreatureObs>& /*out*/) {}
    // A creature template's name by entry (the escort NPC's, for the notes): "" when the entry is not known. No scan.
    virtual std::string EntryName(std::uint32_t /*entry*/) { return std::string(); }
    virtual bool TaskBags(ai::PlanStep const& /*step*/, TaskView& /*out*/) { NotKnown("carrier"); return false; }
    // WC: a hold step done by instance data (the row's `entry` is the data id: CWC_TYPE_DISCIPLE and the like).
    virtual bool BlackmawSpiritDone() { return false; }
    virtual bool InstanceData(std::uint32_t /*id*/, long long& /*out*/) { NotKnown("eventData"); return false; }
    // The task module's order for the retire (an order whose bot is gone): the world drops its task and its answer.
    virtual void RetireTask() {}
    // A fact the world could not answer this tick (the "do less" value stands).
    virtual void NotKnown(char const* /*field*/) {}
};

// An escort hold's start NPC (the gossip row before it): alive around the lead bot, or dead and gone. Read before the
// spot's visibility gate, because the hold follows him (HoldStep) and a follow may take the party past the point's window.
// True when he is alive within the read's own reach of the lead bot, or read dead at all: the hold's facts are read there
// though the point is out of sight; false with him alive and too far (the ordinary gate then holds).
inline bool ReadEscortNpc(Facts& f, DungeonRun::Run const& run, StepWorld& w, LeadView const& lead)
{
    std::size_t const start = DungeonRun::EventGossipStartStep(run);
    if (start == static_cast<std::size_t>(-1) || !run.plan || start >= run.plan->steps.size() ||
        run.plan->steps[start].kind != ai::PlanStepKind::Gossip || !run.plan->steps[start].entry)
        return false;
    bool alive = false;
    f.eventNpcCorpse = false;
    f.eventNpcHealthPct = -1.0f;
    for (CreatureObs const& c : w.CreaturesOfEntry(run.plan->steps[start].entry, DungeonRun::kEscortNpcRangeYd))
    {
        if (!c.alive)
            f.eventNpcCorpse = true;
        if (c.alive && !alive)
        {
            alive = true;
            f.eventNpcX = c.x;
            f.eventNpcY = c.y;
            f.eventNpcZ = c.z;
            f.eventNpcGuid = c.handle;
            f.eventNpcHealthPct = c.healthPct;
        }
    }
    f.eventNpcRead = true;
    f.eventNpcAlive = alive;
    // His name, from the gossip row's own entry: the death and gone notes name him, and a gone NPC has no creature to
    // read it from. Read only when he is not alive, which is when those notes are built.
    if (!alive)
        f.eventNpcName = w.EntryName(run.plan->steps[start].entry);
    // Dead or gone: read wherever the party stands, so the run's own tick names him there (a corpse far from the point
    // must not send the party walking back before the stop).
    return f.eventNpcRead && (!alive || (f.eventNpcGuid != 0 &&
        Dist3(lead.x, lead.y, lead.z, f.eventNpcX, f.eventNpcY, f.eventNpcZ) <= DungeonRun::kSeeYd));
}

// A kPlanFlagCrewGuard event's key NPC (the hold row's `item`, DungeonRun::CrewKeyEntry: from the hold to his gossip row): searched around
// the world once a tick, alive or a corpse of him read. Never a stop by itself: the run's KeyNpcTick decides on what it has seen.
inline void ReadKeyNpc(Facts& f, DungeonRun::Run const& run, StepWorld& w, LeadView const& lead)
{
    ai::PlanStep const* const hold = DungeonRun::CrewKeyHold(run);
    if (!hold)
        return;
    std::uint32_t const entry = hold->item;
    // Only with the lead bot alive, on the plan's map and within the scan's reach of the hold's spot: a wiped party's released lead stands
    // outside the instance and one revived at the entrance is far off, where he would read "gone" while he is alive.
    if (!lead.alive || !run.plan || lead.mapId != run.plan->map ||
        Dist3(lead.x, lead.y, lead.z, hold->x, hold->y, hold->z) > DungeonRun::kKeyNpcRangeYd)
        return;
    bool alive = false;
    bool corpse = false;
    f.keyNpcInCombat = false;
    for (CreatureObs const& c : w.CreaturesOfEntry(entry, DungeonRun::kKeyNpcRangeYd))
    {
        if (c.alive && !alive)
        {
            alive = true;
            f.keyNpcGuid = c.handle;
            f.keyNpcInCombat = c.inCombat;
        }
        // Only the corpse of the creature the run saw alive is his death: an old corpse of the entry is none.
        corpse = corpse || (!c.alive && run.keyNpcGuid != 0 && c.handle == run.keyNpcGuid);
    }
    f.keyNpcRead = true;
    f.keyNpcAlive = alive;
    f.keyNpcCorpse = corpse && !alive;
    if (!alive)
        f.keyNpcName = w.EntryName(entry);
}

// The living units on an escort event's NPC, whatever their entry and wherever they stand: the event's walk legs and the
// pull beside him read them apart from the step's own units (a pull's list is its pack's, never a stranger's), so the
// run's guard can send the party at the unit on him on every step of the event. One read a tick while the event is on.
inline void ReadEscortAttackers(Facts& f, StepWorld& w)
{
    f.escortAttackers.clear();
    if (f.eventNpcGuid == 0 || !f.eventNpcAlive)
        return;
    std::vector<CreatureObs> attackers;
    w.CreatureAttackers(f.eventNpcGuid, attackers);
    f.escortAttackersRead = true;
    for (CreatureObs const& c : attackers)
    {
        if (!c.alive || c.victim != f.eventNpcGuid || f.escortAttackers.size() >= kMaxListed)
            continue;
        bool known = false;
        for (UnitFact const& have : f.escortAttackers)
            known = known || have.guid == c.handle;
        if (known)
            continue;
        UnitFact u;
        u.guid = c.handle;
        u.entry = c.entry;
        u.formOf = c.formOf;
        u.distLead = c.distLead;
        u.x = c.x;
        u.y = c.y;
        u.z = c.z;
        u.hostile = c.hostile;
        u.stealthed = c.stealthed;
        u.evading = c.evading;
        u.creatureType = c.creatureType;
        u.normalRank = c.normalRank;
        u.caster = c.caster;
        u.level = c.level;
        u.polymorphed = c.polymorphed;
        u.ccRemainMs = c.ccRemainMs;
        u.ccImmune = c.ccImmune;
        u.attackable = c.attackable;
        u.engaged = c.engaged;
        u.victimLead = c.victimLead;
        u.victimHealer = c.victimHealer;
        u.victimNpc = true;
        f.escortAttackers.push_back(u);
    }
}

// A loot candidate's reading of one party member's navmesh path toward it: no path at all, or a partial path that ends more than
// kLootPathEndYd short of the body, is no way there (a corpse across a wall or on another floor). An unread path (the lead is
// not in the world) is no verdict: reachable. The host's own walk still answers `unreachable` for what a straight read misses.
constexpr float kLootPathEndYd = 8.0f;
inline bool LootPathReaches(PathObs const& p, float x, float y, float z)
{
    if (!p.valid)
        return true;
    if (p.noPath)
        return false;
    return !p.incomplete || ai::PlanDistance(p.endX, p.endY, p.endZ, x, y, z) <= kLootPathEndYd;
}

// One member's reach of a loot candidate: a member already within the loot task's own range of the body (tasks::kCorpseRangeYd) can
// loot it from where it stands whatever a path to the body's centre reads (a body just off the navmesh); otherwise the path toward
// the task's stand point (the point the task's walk is sent to, short of the body on the member's side) must read as a way there.
inline bool LootMemberReaches(bool withinRange, PathObs const& toStand, float standX, float standY, float standZ)
{
    return withinRange || LootPathReaches(toStand, standX, standY, standZ);
}

inline void ReadStepFacts(Facts& f, DungeonRun::Run const& run, LeadView const& lead, DungeonRun::MoveProbeCache& probe, StepWorld& w)
{
    using namespace DungeonRun;
    if (!run.plan)
        return;
    // The lead's way back to the run's anchor: one path, only on a tick after a gather asked (Commander.cpp:12079).
    if (run.anchorPathWanted && run.anchorKnown && lead.alive && lead.mapId == run.plan->map)
    {
        PathObs const path = w.PathFromLead(run.anchorX, run.anchorY, run.anchorZ);
        f.anchorPathRead = true;
        f.anchorPathYd = path.lengthYd;
        float const offset = Dist3(path.endX, path.endY, path.endZ, run.anchorX, run.anchorY, run.anchorZ);
        // RemoteCommander::kMaxMoveEndOffset is 3 yd; a path that could not be read is "not reachable".
        f.anchorReachable = path.valid && !path.noPath && (path.incomplete || offset <= 3.0f);
    }
    // A run holding in escort mode past its plan (DungeonRun::EscortWaitDue) has no step left to read: the event's NPC
    // and the units on him are its whole read (no step row to match, no approach to walk, no pack to find).
    if (run.escortWait)
    {
        ReadEscortNpc(f, run, w, lead);
        ReadEscortAttackers(f, w);
        return;
    }
    ai::PlanStep const* const step = FactStep(run);
    if (!step)
        return;
    float const toPoint = Dist3(lead.x, lead.y, lead.z, step->x, step->y, step->z);
    f.seen = toPoint <= kSeeYd;
    ReadKeyNpc(f, run, w, lead); // a crew-guard event's key NPC: every step from its hold to his gossip row
    // An escort event's NPC is read on every step of it, its walk legs too: his death stops the run on that tick (the
    // run's own check), a member far from him is walked back, and the units on him are the party's to take off him on
    // every step (a pull's fight beside him too, where the step's own list holds only its pack). One entry scan, only
    // while the event is on.
    if (EscortEventOn(run))
    {
        ReadEscortNpc(f, run, w, lead);
        ReadEscortAttackers(f, w);
    }
    bool const wantsApproach = !f.seen && run.phase != Phase::Walk && !run.regroup && lead.mapId == run.plan->map;
    f.approachRead = f.seen || wantsApproach;
    bool const ownStep = run.step < run.plan->steps.size() && step == &run.plan->steps[run.step];
    // The corpse can be gone. Only the instance can prove a previous kill.
    if (run.plan->map == 2974 && lead.mapId == 2974 && step->entry == 247231 &&
        (step->kind == ai::PlanStepKind::Boss ||
         (step->kind == ai::PlanStepKind::Hold && step->flags == ai::kPlanFlagDoneAttackable)) &&
        w.BlackmawSpiritDone())
    {
        if (step->kind == ai::PlanStepKind::Hold)
        {
            f.eventData = 3;
            return;
        }
        // The Spirit's death proves the boss, not the rest of the row: its Profane Totems are independent spawns the encounter
        // script does not despawn. The boss row's scan below still reads them, so FightStepEnd waits for any that stand.
        f.bossOwnDead = true;
        f.bossOwnDeadEntry = step->entry;
    }

    auto approach = [&](float x, float y, float z, bool way, bool incomplete)
    {
        f.approachKnown = ReadApproach(f, w.PathFromLead(x, y, z), lead.x, lead.y, lead.z, x, y, z, way, incomplete);
    };

    switch (step->kind)
    {
        case ai::PlanStepKind::Pull:
        case ai::PlanStepKind::Boss:
        {
            bool const boss = step->kind == ai::PlanStepKind::Boss;
            // The pull row's own spawns, read every tick of the row (a few map lookups): its pack is alive until the
            // map says the spawn is dead, so a row whose pack stands behind geometry is no empty row.
            if (!boss)
            {
                std::vector<DungeonRun::PackSpawnFact> spawns;
                if (w.PackSpawns(spawns))
                    f.stepPackSpawns = std::move(spawns);
            }
            // The current row's own creatures by spawn id (the chase veto's exemption, Run::standChaseOwnSpawns), for every
            // pull and boss row: the row's unit rows matched on the map, and the spawns of the entries it names in its
            // radius that no later step owns, with the formations they walk in (standChaseOwnFormations: a joiner of the
            // pack with no unit row of its own is the row's too). A stand-pull pull row also gets its own formations by those
            // spawns, wherever their loop is (the pack is known before any of it is in the read's range, and after the member
            // in the radius died).
            if (ownStep && lead.alive)
            {
                std::vector<StandPullOwnObs> own;
                std::vector<std::uint32_t> ownSpawns;
                std::vector<std::uint32_t> ownFormations;
                bool const read = w.StandPullOwn(*step, own, ownSpawns, ownFormations);
                f.standPullOwnSpawns = std::move(ownSpawns);
                f.standPullOwnFormations = std::move(ownFormations);
                if (read && StandPullOwnWanted(run, step, lead.alive))
                    FillStandPullOwn(f, own);
            }
            if (boss && ownStep && !run.bossPatrolRead && !run.bossSearchWanted)
            {
                std::uint32_t cycleMs = 0;
                w.BossPatrol(*step, cycleMs);
                f.bossPatrolRead = true;
                f.bossPatrolCycleMs = cycleMs;
            }
            if (boss && run.bossSearchWanted && ownStep)
            {
                std::vector<BossSpawnObs> list;
                // The host knows no spawn row of his at all (a script summons him): the instance was not searched for
                // him, and the run's note says so. The empty list reads as "nothing found", which the run handles as
                // absent (a plan row that must not be waived keeps it paused).
                if (!w.BossSpawns(*step, list))
                    f.bossSearchNoSpawn = true;
                ReadBossSearch(f, *step, list);
            }
            if (!f.seen)
            {
                if (wantsApproach)
                    approach(step->x, step->y, step->z, true, false);
                // A stand-pull pull row whose point is out of sight of its stand (DME seq 5/22: 73-80 yd) holds at the
                // stand and pulls a unit of its pack in shot from there (DungeonRunPolicy's unseen-at-stand hold, #942):
                // with the lead bot at the stand, the row's creatures are read as on a row in sight (units, patrollers,
                // residue, the nearest Left unit; the read's range is capped at 2 x kSeeYd). f.seen stays false.
                if (!UnseenStandPullRead(run, step, lead.alive, lead.x, lead.y, lead.z))
                    break;
            }
            std::vector<std::uint32_t> entries = step->entries;
            if (step->entry)
                entries.push_back(step->entry);
            float const range = std::min(toPoint + step->radius, 2.0f * kSeeYd);
            float const packSee = f.packClearMarginYd > 0.0f ? kSpawnPatrolSeeYd : kPatrolSeeYd;
            // kPullRowAliveYd (40) is no key's: a unit of the row's entry that close to the step point is read even with the
            // pack-clear band off.
            float const packRange = std::min(toPoint + std::max(step->radius + packSee, kPullRowAliveYd), 2.0f * kSeeYd);
            std::vector<CreatureObs> creatures;
            for (std::uint32_t entry : entries)
            {
                bool const bossRange = boss && entry == step->entry;
                float const reach = bossRange ? std::min(toPoint + step->radius + kSeeYd, 2.0f * kSeeYd) : !boss ? packRange : range;
                for (CreatureObs const& c : w.CreaturesOfEntry(entry, reach))
                {
                    bool dup = false;
                    for (CreatureObs const& have : creatures)
                        dup = dup || have.handle == c.handle;
                    if (!dup && creatures.size() < 4 * kMaxListed)
                        creatures.push_back(c);
                }
            }
            OwnBossObs own;
            if (boss && !w.OwnBoss(*step, own))
                w.NotKnown("bossOwnDead");
            GroundFn ground = [&](CreatureObs const& o, float& z) { return w.GroundUnder(o, step->z, z); };
            ReadStepCreatures(f, run, *step, toPoint, creatures, own, ground);
            // The fear families' room before the pull: one scan of every creature near the step point (any entry), so a
            // pack of another entry inside 35 yd of a unit closes the room while its own pack never does.
            if (step->kind == ai::PlanStepKind::Pull && f.autoCc && f.autoCcRisky && !f.units.empty())
            {
                std::vector<NearbyObs> nearby;
                bool const read = w.NearbyHostiles(step->x, step->y, step->z, step->radius + kRunCcFleeRoomYd + 1.0f, nearby);
                FillFleeRoomForPack(f, step->x, step->y, step->z, step->radius, nearby, read);
            }
            break;
        }
        case ai::PlanStepKind::Move:
        case ai::PlanStepKind::MoveDirect:
        {
            float cx = step->x, cy = step->y, cz = step->z;
            if (!f.seen)
            {
                if (wantsApproach)
                {
                    bool const direct = run.walkBack && run.walkBackDirect;
                    approach(step->x, step->y, step->z, step->kind == ai::PlanStepKind::Move, direct);
                    if (direct && f.approachKnown)
                        w.NotKnown("directPathCrossesPack");    // the cross-pack test needs the live pack list: false = not known
                }
                if (!run.walkBack)
                    break;
                if (f.approachKnown)
                {
                    cx = f.approachX;
                    cy = f.approachY;
                    cz = f.approachZ;
                }
                else if (run.phase == Phase::Walk)
                {
                    cx = run.walkX;
                    cy = run.walkY;
                    cz = run.walkZ;
                }
                else
                    break;
            }
            else if (step->kind == ai::PlanStepKind::Move && run.phase != Phase::Walk && !run.regroup && lead.alive &&
                lead.mapId == run.plan->map && toPoint > kArriveYd &&
                (run.walkBack || ForwardMoveProbeWanted(run, true, f.seen, f.anyInCombat, toPoint)))
            {
                bool const forward = !run.walkBack;
                if (forward && MoveProbeHit(probe, run.step, lead.x, lead.y, step->x, step->y, step->z, run.runMs))
                {
                    f.leadIsland = probe.island;
                    f.leadPathGood = probe.good;
                }
                else
                {
                    NoteLeadWay(f, w.PathFromLead(step->x, step->y, step->z), lead.x, lead.y, lead.z, step->x, step->y, step->z);
                    if (forward)
                        StoreMoveProbe(probe, run.step, lead.x, lead.y, step->x, step->y, step->z, run.runMs, f.leadIsland, f.leadPathGood);
                }
            }
            float const toCentre = Dist3(lead.x, lead.y, lead.z, cx, cy, cz);
            std::vector<HopObs> hops;
            float hopRange = std::min(toCentre + kHopPullYd, 2.0f * kSeeYd);
            if (run.walkBack)
                hopRange = std::max(hopRange, kWalkBackSeeYd);
            w.HopCandidates(hopRange, cx, cy, cz, hops);
            if (hops.size() > kMaxHopUnits)
                hops.resize(kMaxHopUnits);
            ReadHopUnits(f, run, cx, cy, cz, hops, lead.x, lead.y, lead.z);
            break;
        }
        case ai::PlanStepKind::WaitClear:
        {
            if (!f.seen)
            {
                if (wantsApproach)
                    approach(step->x, step->y, step->z, true, false);
                break;
            }
            std::vector<ClearObs> hostiles;
            // A row that guards a spawn keeps holding while that creature lives wherever it walked (ReadWaitClear's
            // spawn binding), so the scan reaches past the radius: a guard that walked out of a radius-sized scan was
            // lost and the row advanced on a living pack (the Gnomeregan wall's 6232).
            w.ClearHostiles(std::min(toPoint + step->radius + kSpawnPatrolSeeYd, 2.0f * kSeeYd), hostiles);
            ReadWaitClear(f, *step, hostiles);
            // The guard by spawn id: the scan above sees only what stands near the lead and reads a follower of a waypoint
            // leader as roaming (the Gnomeregan wall's 6232 was dropped as one), so the row also asks the map for each of
            // its own spawns.
            std::vector<DungeonRun::PackSpawnFact> guards;
            if (w.WaitClearSpawns(*step, guards))
                f.waitClearSpawns = std::move(guards);
            break;
        }
        case ai::PlanStepKind::WaitObject:
            ReadWaitObject(f, w.ObjectAt(*step));
            break;
        case ai::PlanStepKind::Loot:
        case ai::PlanStepKind::Open:
        case ai::PlanStepKind::UseItem:
        {
            // An open's object is its door: the run counts the step done when it reads open already.
            if (step->kind == ai::PlanStepKind::Open && !step->openProof)
                ReadWaitObject(f, w.ObjectAt(*step));
            // Read the proof before sending the order and again after the use answers.
            if (step->openProof)
                ReadOpenProof(f, w.ProofAt(*step));
            // The corpses this row can loot (the entry's at the plan's point, the row's own unit wherever it fell), read while no order
            // is out and never over a corpse the run already remembers for the entry. Each lists the members whose own path does not reach it.
            if (step->kind == ai::PlanStepKind::Loot && ownStep && !run.orderSent && !run.corpses.count(step->entry))
            {
                std::vector<LootCandFact> cands;
                if (!w.LootObjectAtPoint(*step) && w.LootCorpses(*step, cands))
                {
                    f.lootCandsRead = true;
                    f.lootCands = cands;
                }
                else if (!f.lootCandsRead && w.LootObjectAtPoint(*step))
                    f.lootObjectAtPoint = true;
            }
            TaskView view;
            if (!w.TaskBags(*step, view))
                break;
            // An order whose bot is gone is retired and the step is read again from a fresh pick (a policy that retires keeps no stale answer).
            if (ReadTaskFacts(f, run, *step, lead.name, view))
            {
                w.RetireTask();
                f.itemsSplit.clear();
                TaskView again;
                if (w.TaskBags(*step, again))
                    ReadTaskFacts(f, run, *step, lead.name, again);
            }
            break;
        }
        case ai::PlanStepKind::Ritual:
        {
            f.carrier = lead.name;
            TaskView view;
            if (w.TaskBags(*step, view))
            {
                f.carrierBusy = !view.busyKeys.empty();
                if (run.orderSent)
                {
                    f.taskReply = view.reply;
                    f.taskText = view.replyText;
                }
            }
            if (auto const* hold = DungeonRun::EventHoldAhead(run))
                if ((hold->flags & ai::kPlanFlagDoneData) && (hold->flags & ai::kPlanFlagEncounter))
                {
                    long long value = -1;
                    if (w.InstanceData(hold->entry, value)) f.eventData = value;
                    else w.NotKnown("eventData");
                }
            break;
        }
        case ai::PlanStepKind::Gossip:
        {
            // The door the talk opens: looked up by entry within kPlanDoorSearchYd of the row's point (it stands farther
            // from the NPC than a wait step's own object), once the lead is close enough that the door area is loaded.
            // The step is done when it reads open already.
            if (step->door && f.seen)
                ReadWaitObject(f, w.ObjectNear(step->door, step->x, step->y, step->z, ai::kPlanDoorSearchYd));
            TaskView view;
            if (!w.TaskBags(*step, view))
                break;
            if (ReadGossipFacts(f, run, lead.name, view))
            {
                w.RetireTask();
                f.carrier.clear();
                TaskView again;
                if (w.TaskBags(*step, again))
                    ReadGossipFacts(f, run, lead.name, again);
            }
            break;
        }
        case ai::PlanStepKind::Quest:
        {
            // The object the turn-ins open (the bar door): looked up by entry within kQuestDoorSearchYd of the row's point,
            // once the lead is close enough that its area is loaded. The row is done when it already reads the wanted state.
            if (step->door && f.seen)
                ReadWaitObject(f, w.ObjectNear(step->door, step->x, step->y, step->z, ai::kQuestDoorSearchYd));
            TaskView view;
            if (!w.TaskBags(*step, view))
                break;
            if (ReadQuestFacts(f, run, view))
            {
                w.RetireTask();
                f.carrier.clear();
                TaskView again;
                if (w.TaskBags(*step, again))
                    ReadQuestFacts(f, run, again);
            }
            break;
        }
        case ai::PlanStepKind::Hold:
        {
            // What ends the event: the instance's data (the row's `entry` is the data id), an object's state, or every unit of it dead.
            bool const byData = (step->flags & ai::kPlanFlagDoneData) != 0;
            bool const byObject = (step->flags & ai::kPlanFlagDoneObject) != 0;
            // An escort hold's NPC is read before the spot's visibility gate (with the whole event's, above): the hold
            // follows him (HoldStep), and a follow may take the lead bot past the point's window while he still walks.
            // `escortNear`: he is alive within the read's own reach of the lead bot, so his hold is read there though the
            // point is out of sight.
            bool const escortNear = (step->flags & ai::kPlanFlagEscortNpc) && f.eventNpcRead &&
                (!f.eventNpcAlive || Dist3(lead.x, lead.y, lead.z, f.eventNpcX, f.eventNpcY, f.eventNpcZ) <= kSeeYd);
            // The approach is read for every hold (data, object and units): a wipe or a resume with the lead far from the spot must not find
            // "no walkable path toward the event spot" while the data is all the hold needs.
            if (!f.seen && !escortNear)
            {
                // An escort NPC read alive but out of the lead bot's sight, the spot too (a fight pinned the party off
                // both): his attackers are still the event's, and the run sends the party at them. Only they are read;
                // the row's own units are not looked for here, so the list stays an unread one (holdUnitsRead).
                if ((step->flags & ai::kPlanFlagEscortNpc) && f.eventNpcGuid && run.eventStarted)
                {
                    std::vector<CreatureObs> attackers;
                    w.CreatureAttackers(f.eventNpcGuid, attackers);
                    ReadHoldUnits(f, *step, attackers);
                }
                if (wantsApproach)
                    approach(step->x, step->y, step->z, true, false);
                break;
            }
            if (byData)
            {
                long long value = -1;
                if (w.InstanceData(step->entry, value))
                    f.eventData = value;
                else
                    w.NotKnown("eventData");
            }
            if (step->flags & ai::kPlanFlagDoneAttackable)
            {
                // Separate from the wave list. An empty scan or a dead target is never success.
                for (CreatureObs const& c : w.CreaturesOfEntry(step->entry, toPoint + step->radius + 1.0f))
                    if (c.handle && c.entry == step->entry && c.alive && c.hostile && c.attackable && c.selectable &&
                        !c.evading && c.protectionCleared && Dist3(c.x, c.y, c.z, step->x, step->y, step->z) <= step->radius)
                    {
                        f.eventData = 1;
                        break;
                    }
            }
            if (byObject)
                ReadWaitObject(f, w.ObjectAt(*step));
            // Completion and combat observation are independent: the tank's hold engage needs
            // awake event units even when instance data decides when the hold ends.
            if (byObject || (byData && step->entries.empty()))
                break;
            float const holdReadYd = DungeonRun::HoldReadRadius(*step);
            float range = std::min(toPoint + holdReadYd + kPatrolSeeYd, 2.0f * kSeeYd);
            // An escort hold's units count around the spot OR around the NPC (ReadHoldUnits): the one scan centered on
            // the lead bot has to reach both, or a wave unit left at the spot (a pet pull) is out of the scan once the
            // party followed him away, and an empty list would end the hold as if the wave were dead.
            if ((step->flags & ai::kPlanFlagEscortNpc) && f.eventNpcGuid && f.eventNpcAlive)
            {
                float const npcYd = Dist3(lead.x, lead.y, lead.z, f.eventNpcX, f.eventNpcY, f.eventNpcZ);
                range = std::min(std::max(range, std::max(toPoint, npcYd) + step->radius + kPatrolSeeYd),
                    kEscortNpcRangeYd);
            }
            std::vector<CreatureObs> creatures;
            // A crew-guard hold: whatever attacks its key NPC, whatever its entry (the rows list the wave's own units). Read first, so a
            // crowded wave scan cannot fill the buffer (4 * kMaxListed) before them.
            if (f.keyNpcGuid && (step->flags & ai::kPlanFlagCrewGuard))
                w.CreatureAttackers(f.keyNpcGuid, creatures);
            for (std::uint32_t entry : step->entries)
                for (CreatureObs const& c : w.CreaturesOfEntry(entry, range))
                {
                    bool dup = false;
                    for (CreatureObs const& have : creatures)
                        dup = dup || have.handle == c.handle;
                    if (!dup && creatures.size() < 4 * kMaxListed)
                        creatures.push_back(c);
                }
            // Whatever attacks the escort NPC, whatever its entry: the rows list the wave's own units, and any unit on him is
            // his death. Only once the event is on: before the wave comes, a stray attacker must not pass for its start (the
            // rows' own units decide that).
            if (f.eventNpcGuid && run.eventStarted)
                w.CreatureAttackers(f.eventNpcGuid, creatures);
            ReadHoldUnits(f, *step, creatures);
            // An escort's units are the row's around his road, and the entry scan is centered on the lead bot: with the
            // NPC far he may be outside it (a fight keeps the party at the spot while he walks on), so units near him
            // were never looked for. The list is no full one then: an empty one must not end the hold (a wave unit that
            // switched to a pet and stayed there is alive and out of the scan).
            float const npcReach = (step->flags & ai::kPlanFlagEscortNpc) && f.eventNpcGuid && f.eventNpcAlive
                ? Dist3(lead.x, lead.y, lead.z, f.eventNpcX, f.eventNpcY, f.eventNpcZ) + step->radius
                : 0.0f;
            f.holdUnitsRead = range + 0.01f >= npcReach && range + 0.01f >= toPoint + holdReadYd;
            break;
        }
        default:
            // use_on is not read here; unsupported kinds remain unknown rather than claiming success.
            w.NotKnown("stepKind");
            break;
    }
    if ((run.lootAhead.pending || run.lootAhead.active) && run.lootAhead.step < run.plan->steps.size())
    {
        TaskView view;
        if (w.TaskBags(run.plan->steps[run.lootAhead.step], view))
            ReadLootAheadFacts(f, run, lead.name, view);
    }
    // The evidence of an event unit's wait or pause (DungeonRun::HeldProbeTick asked): the hold's units wherever they stand
    // within 250 yd, the instance's event data and, on Scarlet Monastery (map 189), the chapel's doors (#959).
    if (run.heldProbeDue && lead.alive)
    {
        f.heldProbe.read = true;
        if (ai::PlanStep const* hold = DungeonRun::HeldProbeHold(run))
            for (std::uint32_t entry : hold->entries)
            {
                DungeonRun::HeldProbeUnit u;
                u.entry = entry;
                for (CreatureObs const& c : w.CreaturesOfEntry(entry, 250.0f))
                {
                    if (u.found && !c.alive)
                        continue;
                    u.found = true;
                    u.alive = c.alive;
                    u.evading = c.evading;
                    u.attackable = c.attackable;
                    u.x = c.x;
                    u.y = c.y;
                    u.z = c.z;
                    u.distLead = c.distLead;
                    u.healthPct = c.healthPct;
                }
                f.heldProbe.units.push_back(u);
            }
        if (run.plan && run.plan->map == 189)
        {
            f.heldProbe.dataId = 1; // CLASSIC_SM_TYPE_MOGRAINE_AND_WHITE: 0 not started, 1 in progress, 2 died once, 3 revived, 4 done
            long long value = -1;
            f.heldProbe.dataRead = w.InstanceData(1, value);
            f.heldProbe.data = value;
            struct DoorAt { std::uint32_t entry; float x, y, z; };
            for (DoorAt const& d : {DoorAt{104600, 1173.01f, 1398.91f, 31.97f}, DoorAt{104591, 1069.95f, 1399.14f, 30.80f}})
            {
                ObjectObs const o = w.ObjectNear(d.entry, d.x, d.y, d.z, 10.0f);
                f.heldProbe.doors.push_back(DungeonRun::HeldProbeDoor{d.entry, o.found, o.coreState});
            }
        }
    }
    // The way-reads the policy asked for last tick (fight forward, replay shortcut): one path each (Commander.cpp:7367).
    std::size_t const npos = static_cast<std::size_t>(-1);
    if (run.fightForwardWanted != npos && run.fightForwardWanted < run.plan->steps.size() && lead.alive)
    {
        ai::PlanStep const& pull = run.plan->steps[run.fightForwardWanted];
        PathObs const way = w.PathFromLead(pull.x, pull.y, pull.z);
        f.forwardRead = true;
        f.forwardFor = run.fightForwardWanted;
        f.forwardPathOk = DirectNav(way, lead.x, lead.y, lead.z, pull.x, pull.y, pull.z);
        f.forwardLos = w.LeadSees(pull.x, pull.y, pull.z + 1.0f);
        std::vector<ForwardObs> around;
        w.HostilesNear(kFightForwardYd + 40.0f, around);
        for (ForwardObs const& u : around)
        {
            bool own = false;
            for (std::uint32_t entry : pull.entries)
                own = own || (u.entry == entry && Dist3(u.x, u.y, u.z, pull.x, pull.y, pull.z) <= pull.radius);
            own = own || (pull.entry && u.entry == pull.entry);
            if (!own && way.points.size() >= 2)
                for (std::size_t i = 1; i < way.points.size() && !f.forwardHostileNear; ++i)
                    f.forwardHostileNear = SegmentDistance(way.points[i - 1], way.points[i], u.x, u.y, u.z) <= u.aggroReachYd + kForwardAggroMarginYd;
            for (std::size_t k = run.step; k < run.fightForwardWanted && !f.forwardHopAlive; ++k)
            {
                ai::PlanStep const& p = run.plan->steps[k];
                f.forwardHopAlive = !own && Dist3(u.x, u.y, u.z, p.x, p.y, p.z) <= kHopPullYd;
            }
        }
    }
    if (run.shortcutWanted != npos && run.shortcutWanted < run.plan->steps.size() && lead.alive)
    {
        ai::PlanStep const& p = run.plan->steps[run.shortcutWanted];
        f.shortcutRead = true;
        f.shortcutFor = run.shortcutWanted;
        f.shortcutOk = DirectNav(w.PathFromLead(p.x, p.y, p.z), lead.x, lead.y, lead.z, p.x, p.y, p.z);
    }
    // The fight's fear room: the creatures near the lead bot (the fight's attackers stand within kGuardYd of it) that the
    // fight does not already hold. One scan, only with both crowd-control keys on.
    if (f.autoCc && f.autoCcRisky && f.anyInCombat && !f.partyAttackers.empty() && lead.alive && lead.mapId == run.plan->map)
    {
        // The scan must cover 35 yd around the farthest attacker (an attacker can stand well beyond kGuardYd of the lead:
        // that bound is its victim's). Past 120 yd the scan stops growing and those candidates keep -1 (not read).
        float farthest = 0.0f;
        for (UnitFact const& u : f.partyAttackers)
            farthest = std::max(farthest, Dist3(u.x, u.y, u.z, lead.x, lead.y, lead.z));
        float const scanRadius = std::min(farthest, 120.0f) + kRunCcFleeRoomYd + 1.0f;
        std::vector<NearbyObs> nearby;
        bool const read = w.NearbyHostiles(lead.x, lead.y, lead.z, scanRadius, nearby);
        FillFleeRoomForFight(f, lead.x, lead.y, lead.z, scanRadius, nearby, read);
    }
}

}
}
}
