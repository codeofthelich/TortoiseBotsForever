// Slice 6, package F6 (facts): the run leader's view of the world on ForeverCore (forever/docs/RUN-S6-F-NOTES.md; spec FOREVER-RUN-S5S6-SPEC.md 5.1, 5.3).
//
// `ReadFacts` fills the Turtle run leader's `DungeonRun::Facts` (runtime/DungeonRunPolicy.h:1561) for ONE run, on the world thread, from the core's
// public API. It is the ForeverCore counterpart of `ReadRunFacts` (commands/Commander.cpp:11690) for the fields a Ragefire Chasm run reads
// (forever/docs/RUN-S5-FACTS-RFC.md): the others keep the `Facts()` default or the explicit "do less" value of RUN-S6-F-FIELDS.tsv.
//
// Light on purpose (no policy header, no core header beyond Define/ObjectGuid): C6's tick includes it. Compiled with TORTOISEBOTS_SLICE1 only.
//
// Threading: world thread only (the run tick in OnBeforeMapsUpdate, World.cpp:2527, while every map is idle). No Player, Unit or Map pointer is kept
// between calls: a run's state here is guid handles, a path-probe cache and counters.
#pragma once

#include "TbItemPointProof.h"
#include "Define.h"
#include "ObjectGuid.h"

#include <string>
#include <vector>

class Player;
class Unit;

namespace ai
{
struct DungeonPlan;
}

namespace TortoiseBots
{
namespace DungeonRun
{
struct Facts;
}
namespace run
{
struct RunRec;
ItemPointProof ReadItemPointProof(Player* lead, RunRec const& rec);

// What one read cost and what it could not read. Filled when the caller passes one.
struct FactsReport
{
    bool leadReadable = false;      // the lead is a player in the world: false = nothing was read (Facts is the default plus leadAlive=false)
    uint32 costUs = 0;              // wall clock of the whole read, microseconds
    uint32 members = 0;             // group slots read
    uint32 membersAbsent = 0;       // slots with no player in the world (counted dead and far)
    uint32 pathQueries = 0;         // PathGenerator::CalculatePath calls this read made
    uint32 losQueries = 0;          // line-of-sight tests
    uint32 gridScans = 0;           // creature / unit grid searches
    uint32 heightQueries = 0;       // map height reads
    uint32 creaturesSeen = 0;       // creatures looked at by the step reads
    uint32 listsCut = 0;            // a list that hit its cap (facts::kMaxListed ...)
    uint32 handlesIssued = 0;       // handles in this run's table after the read
    std::string stepKind;           // the kind of the step the read was for ("" when there is none)
    std::vector<std::string> notKnown;   // facts this read had to answer with the "do less" value because the core could not tell (see the field table)
};

// Reads the facts of `rec`'s run into `out` (reset first). `nowMs` is the run tick's clock (GameTime::GetGameTimeMS). Returns false when the leader is
// not a player in the world: `out` is then `Facts()` with leadAlive=false and the caller pauses the run (spec: "Lead off map").
bool ReadFacts(RunRec& rec, uint32 nowMs, DungeonRun::Facts& out, FactsReport* report = nullptr);

// The lead bot's live floor read for the paused off-floor check: its z, the floor under it, the off-floor judgement and
// whether the floor could be read. `inWorld` false when the lead is not a player in the world (nothing to judge).
struct LeadFloorNow
{
    bool inWorld = false;
    bool alive = false;
    float z = 0.0f;
    float floorZ = 0.0f;
    bool offFloor = false;
    bool floorUnread = true;
};
LeadFloorNow ReadLeadFloorNow(Player* lead);

// Guid handles (P keys units by uint64, an ObjectGuid has 128 bits). `HandleFor` issues or finds the handle of a guid; `ResolveHandle` turns a handle
// the facts carried back into the guid (false: unknown or dropped). Both are per run (the leader's guid).
uint64 HandleFor(ObjectGuid leader, ObjectGuid guid, uint32 nowMs);
bool ResolveHandle(ObjectGuid leader, uint64 handle, ObjectGuid& out);

// The current row's own units (Run::stepOwnFought, the units its fight took, and Run::joinerPack, the pack its pull took) as
// full guids for the map threads' chase veto (RunRec::chaseRowOwn): both records keep the read's handles, which a map thread
// cannot resolve. Recorded handles only, every one of them: no unit state read and no lookup budget decides what the row's
// own is. Written on the world thread by the facts read and again by C6's tick after the policy updated the records (the units
// a fight or a pull takes during the tick); read by the map threads while every map is idle.
void PublishChaseRowOwn(RunRec& rec);

// Drops a run's reader state (handle table, probe cache). C6 calls it when the run is removed.
void ForgetRun(ObjectGuid leader);

// How many members of the plan step the S5 unit rows matched on the run's map (-1: not known: no unit rows, or the map is not the plan's). A pull step
// with 0 is "not cleared" (spec 5.3 "Pack lookup"): the caller (C6) skips it, the facts never guess a pack.
int StepMatchedMembers(RunRec const& rec, size_t stepIndex);

// Totals since boot, for `.tb run status` / perf notes.
struct FactsTotals
{
    uint64 reads = 0;
    uint64 totalUs = 0;
    uint32 maxUs = 0;
    uint64 pathQueries = 0;
    uint64 gridScans = 0;
    uint64 unreadable = 0;          // reads where the lead was not in the world
};
FactsTotals const& Totals();

// A member's run-tank read. `PlayerbotAI::IsTank` answers from the forced role bit first, so a bit left on a class whose kit cannot tank
// (a restoration shaman: slice/SliceHybridPolicy.h) must not make it a tank: every run and party read of a member's tank-ness uses this.
bool IsTankMember(Player* bot);

// One live creature around a runner (the flee chase's read): its guid key, entry, position and the aggro reach it holds
// the runner within (Creature::GetAttackDistance).
struct RunnerPackFact
{
    uint64 guid = 0;
    uint32 entry = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float reachYd = 0.0f;
    bool inert = false; // already in combat or with a victim, passive, or not attackable: no idle pack (#954)
};

// The living, hostile creatures within DungeonRun::kFleeScanYd of a point, the runner (`skip`, itself) left out (the
// same read the run's flee scan uses). False when the map is gone, a grid around the point is not loaded, or the list
// was cut: no read, never a guess.
// The execution-time vetting of a wait's walker pull (`pullback <guid> stand`, TbOrders.cpp): the queued order's exact walker is still the one
// the policy approved (WaitWalkerToPull): alive, hostile, not in combat, not evading or fleeing, in the lead bot's sight, past the opener's
// dead zone and inside its shot, within the walker pull's reach, with its neighbor scan read (loaded grids) and no other living hostile beside
// it. False: the order is dropped (`fail:invalid-target`), never fired at another target.
bool WaitWalkerStillVetted(Player* lead, Unit* walker);

bool ReadRunnerPacks(Player* lead, ObjectGuid skip, float x, float y, float z, std::vector<RunnerPackFact>& out);

// The nearest living, not evading, hostile creature within DungeonRun::kRescueScanYd of a point and able to hold it
// (the hold's storey rule: another floor's unit only while it is inside its 2D reach), with the aggro reach it holds
// the point within: one line of the wipe-return refusal note (TbRun.cpp). False when there is none, or when the point
// was not read (`read` says which). `loneTrashGate` drops a lone unlisted non-elite unit, as the resume gate's own read
// does (ReadRescueFacts); the note leaves it off, because a wipe-return landing counts every aggressive unit.
struct PointHostileFact
{
    uint32 entry = 0;
    uint64 guidLow = 0;
    uint32 hpPct = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float distanceYd = 0.0f;
    float reachYd = 0.0f;
};
bool NearestPointHostile(Player* lead, float x, float y, float z, PointHostileFact& out, bool* read = nullptr,
    ai::DungeonPlan const* plan = nullptr, bool loneTrashGate = false);
}
}
