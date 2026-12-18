#pragma once

// Dungeon plans for the opt-in run leader (docs/play/dungeon-run-leader.md).
//
// The rows live in the world tables `ai_dungeon_plan`, `ai_dungeon_leg` and
// `ai_dungeon_step` and are read at startup into DungeonPlanTable (loader:
// ai/playerbot/DungeonPlanMgr.cpp), and again into a NEW table by a GM's
// `.bot run reloadplans` (DungeonPlanReloadPolicy.h decides whether it replaces
// the old one; a sealed table is never changed). Lookups never touch the database. The data
// comes from turtle-agent's plan v1 files through its exporter: one source for
// the agent's own driver and for the run leader.
//
// No core includes, so the row rules are tested on their own
// (tools/test_dungeon_plan_policy.cpp). Same lifecycle as BossTacticTable: one
// loading thread adds, calls Seal() once, readers see nothing before the seal.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "BossTacticsPolicy.h"

namespace ai
{
    enum class PlanStepKind : std::uint8_t
    {
        None = 0,
        Move,        // walk (navmesh) to x,y,z; `entry` (0 = none): the area trigger it walks into, armed from here until fired (DungeonRun::ArmReachedTriggers)
        MoveDirect,  // straight walk to x,y,z (a gap the navmesh does not bridge); `entry` as for Move
        Pull,        // pull and kill the pack of `entries` within `radius` of x,y,z
        Boss,        // kill `entries` in order, then `entry`, near x,y,z
        Loot,        // loot chest or corpse `entry` near x,y,z; `item` must end in the bags
        Open,        // use game object `entry` near x,y,z; `item` is what its lock needs
        UseItem,     // use item `entry` from the bags; `item` is what it must make
        WaitObject,  // wait until object `entry` near x,y,z is in state `param`
        WaitClear,   // wait until no living hostile stands within `radius` of x,y,z
        Rest,        // a rest gate even when nobody is low
        Ritual,      // a summoning ritual object several bots use together (`param` bots; 0 = 3): an event's start
        Hold,        // a scripted event: stand at x,y,z, fight what comes, until its done condition (flags)
        Gossip,      // talk to creature `entry` (searched within kGossipSearchYd of x,y,z) and pick option `param` (1-15)
        UseOn,       // use item `item` ON game object `entry` at x,y,z (a key item whose spell opens the object's lock)
        Quest,       // accept quest `item` from creature `entry` and turn it in `param` times, buying `vendor_item` from
                     // `vendor` (`vendor_count` total, shared over the repeats) first; then wait for object `door` to read `object_state`
        Portal,      // click a nearby portal as a party and verify the same-map landing at x,y,z
    };

    inline PlanStepKind ParsePlanStepKind(const std::string& text)
    {
        static const struct { const char* name; PlanStepKind kind; } kinds[] = {
            {"move", PlanStepKind::Move}, {"move_direct", PlanStepKind::MoveDirect},
            {"pull", PlanStepKind::Pull}, {"boss", PlanStepKind::Boss},
            {"loot", PlanStepKind::Loot}, {"open", PlanStepKind::Open},
            {"use_item", PlanStepKind::UseItem}, {"wait_object", PlanStepKind::WaitObject},
            {"wait_clear", PlanStepKind::WaitClear}, {"rest", PlanStepKind::Rest},
            {"ritual", PlanStepKind::Ritual}, {"hold", PlanStepKind::Hold},
            {"gossip", PlanStepKind::Gossip}, {"use_on", PlanStepKind::UseOn},
            {"quest", PlanStepKind::Quest}, {"portal", PlanStepKind::Portal},
        };
        for (const auto& k : kinds)
            if (text == k.name)
                return k.kind;
        return PlanStepKind::None;
    }

    // The kind text of a direct step launched from an exact waypoint (the move
    // with kPlanFlagExact right before it). It is a move_direct in every way
    // (PlanStepKind::MoveDirect, PlanStep::exactLaunch set), under a kind name
    // of its own: a module without exact waypoints does not know the kind and
    // skips the row (UnknownKind), so it sends no direct order for the hop. The
    // rows and this module are deployed and rolled back together; what such an
    // old module does with the row after the hop is not guarded here
    // (docs/play/dungeon-run-leader.md "Exact waypoints").
    constexpr const char* kPlanKindMoveHopExact = "move_hop_exact";
    // The kind text of an open done by a PROOF: the object `entry` is used as by `open`, and the step is done once a
    // spawned game object (flag kPlanFlagProofCreature: a living creature) of the one entry in `entries` stands within
    // `radius` of x,y,z after the use's task answered (runtime/DungeonRunPolicy.h OpenProofStep). It is PlanStepKind::Open
    // with PlanStep::openProof set. A module without it does not know the kind and refuses the row (UnknownKind).
    // Sunken Temple's Atal'ai statues 148830-148835 change no state when used; the right one respawns the light 148883.
    constexpr const char* kPlanKindOpenProof = "open_proof";

    constexpr const char* kPlanKindUseItemAt = "use_item_at";

    // A row's kind text into the step: its kind, exactLaunch for
    // "move_hop_exact", and openProof for "open_proof" or "use_item_at". An unknown text leaves the kind None.
    inline void ParsePlanStepRowKind(const std::string& text, PlanStepKind& kind, bool& exactLaunch, bool& openProof)
    {
        exactLaunch = text == kPlanKindMoveHopExact;
        openProof = text == kPlanKindOpenProof || text == kPlanKindUseItemAt;
        kind = text == kPlanKindUseItemAt ? PlanStepKind::UseItem :
            exactLaunch ? PlanStepKind::MoveDirect : openProof ? PlanStepKind::Open : ParsePlanStepKind(text);
    }

    inline const char* PlanStepKindName(PlanStepKind kind)
    {
        switch (kind)
        {
            case PlanStepKind::Move: return "move";
            case PlanStepKind::MoveDirect: return "move_direct";
            case PlanStepKind::Pull: return "pull";
            case PlanStepKind::Boss: return "boss";
            case PlanStepKind::Loot: return "loot";
            case PlanStepKind::Open: return "open";
            case PlanStepKind::UseItem: return "use_item";
            case PlanStepKind::WaitObject: return "wait_object";
            case PlanStepKind::WaitClear: return "wait_clear";
            case PlanStepKind::Rest: return "rest";
            case PlanStepKind::Ritual: return "ritual";
            case PlanStepKind::Hold: return "hold";
            case PlanStepKind::Gossip: return "gossip";
            case PlanStepKind::UseOn: return "use_on";
            case PlanStepKind::Quest: return "quest";
            case PlanStepKind::Portal: return "portal";
            default: return "none";
        }
    }

    // Step flags (column `flags`).
    constexpr std::uint32_t kPlanFlagAmbush = 1;    // pull: the pack is stealthed; walk through, fight what shows
    constexpr std::uint32_t kPlanFlagAlliance = 2;  // only for an Alliance party (pull/boss, and the door and object rows: gossip, open, use_item, use_on, wait_object)
    constexpr std::uint32_t kPlanFlagHorde = 4;     // only for a Horde party (the same kinds)
    // hold: what ends the event (at most one of the two; neither: every unit of
    // `entries` within `radius` is dead, after one was seen awake).
    constexpr std::uint32_t kPlanFlagDoneData = 8;     // the instance's data `entry` reads `param`
    constexpr std::uint32_t kPlanFlagDoneObject = 16;  // object `entry` near x,y,z is in state `param` (0-2)
    // hold with kPlanFlagDoneData: that data is one of the core's encounter
    // states (EncounterState: 0 not started, 1 in progress, 2 fail, 3 done,
    // 4 special). The event has failed when it reads 2, or 0 again after it was
    // seen started, and when it does not start soon after the hold begins.
    constexpr std::uint32_t kPlanFlagEncounter = 32;
    // move only: an EXACT waypoint (plan v1's Waypoint.exact, the point a direct
    // step after it is launched from). The run leader counts the step done only
    // once the lead bot stands within kExactArriveYd of the point and has stood
    // still there for 2 s (runtime/DungeonRunPolicy.h ExactWalkTo); never by the
    // plain move's 3 yd arrival or its stalled 6 yd arrival, and no stand-in
    // point (detour) is taken for it. Any other kind with this flag is refused
    // (BadParam).
    constexpr std::uint32_t kPlanFlagExact = 64;
    // loot or open only: the object being GONE (nothing of `entry` spawned near the point, or it despawned on the
    // way: an opened chest that stays gone, a grave opened before a wipe) counts as done, with the note "object gone:
    // counted as done", instead of pausing the run on a refused order. Read only on a row with no item (item 0).
    // wait_object too: the step is done when the object is in the wanted state, or when it is not found after the
    // run saw it at least once and the not-found is authoritative for 3 s (the lead bot alive on the map within reach of the point, its grid loaded; it despawned: Shadowfang Keep's Courtyard Door 18895 is set active by Deathstalker
    // Adamant's escort and removed a few waypoints later). Never seen, the step still waits out its timeout and pauses.
    // Any other kind with this flag is refused (BadParam).
    constexpr std::uint32_t kPlanFlagGoneIsDone = 256;
    // gossip only: the NPC being DEAD counts as done. The order refused with the dead-NPC wording (the module's no-npc text
    // with "lies dead", GossipNpcDeadNote) or the task failed with it ends the step with the note "<name> lies dead, nothing
    // to talk to: the step is counted done" instead of pausing the run. Zul'Farrak's Sergeant Bly: his crew dies in the pyramid
    // event's troll waves in some runs. A gossip row without it pauses as before (Weegli: the End Door stays shut without him).
    // Any other kind with this flag is refused (BadParam), and a gossip row with any other flag.
    constexpr std::uint32_t kPlanFlagDeadNpcIsDone = 512;
    // pull only: never deferred. A pack the run leader finds not reachable from the floor the party stands on is
    // otherwise deferred when nothing later in the plan needs it gone (runtime/DungeonRunPolicy.h PullMayBeDeferred,
    // DeferUnreachablePack); with this flag it pauses the run as before. Any other kind with this flag is refused (BadParam).
    constexpr std::uint32_t kPlanFlagNoDefer = 1024;
    // open_proof only: the proof entry is a creature (alive). Taken: 128 kPlanFlagStandPullPathParam, 4194304 kPlanFlagWaitForNpc, 8388608 kPlanFlagQuestOnlyOk, 16777216 kPlanFlagStandPullNoWalk (open PRs), 33554432 kPlanFlagCrewGuard, 67108864 kPlanFlagStandPullFightBack, 134217728 kPlanFlagLandingOnly, 268435456 kPlanFlagPartyBring, 1073741824 kPlanFlagDoneAttackable, 2147483648 kPlanFlagStealthBait; the next free bit: 536870912 (2097152 is kPlanFlagDoneDataAtLeast; 8192 is kPlanFlagStandPull, a boss or a
    // pull; 16384 is kPlanFlagResetToGossip and 32768 kPlanFlagDeadGossipOk, both a units hold; 65536 kPlanFlagEscortNpc;
    // 524288 kPlanFlagSwimOk; 1048576 kPlanFlagRestFull).
    constexpr std::uint32_t kPlanFlagProofCreature = 2048;
    // boss only: the boss may stand out of the party's reach by design (Stormwrought Ruins' Eldermaw 62661 swims a
    // pool whose bed is the only navmesh, cut off from the shore; specs/sw-eldermaw.md). Where the step would pause on
    // him ALIVE (the instance search finds him away from his spot, or he stands by his spot and the pulls drew no
    // fight), it ends "not cleared" with a note instead. Any other kind with this flag is refused (BadParam).
    // gossip too: an NPC that is gone or dead and whose `door` reads closed ends the step skipped with a note
    // instead of pausing on it (the other team's door row is skipped by its team flag before the order, not here).
    constexpr std::uint32_t kPlanFlagSkipUnreachable = 4096;
    // boss or pull: pulled from the stand, the move row right before it, once in the tank's shot; no firing stand search;
    // specs/sw-eldermaw.md Spec B. On a pull row (a patrolling pack) also only while no other patrol stands within
    // `param` yd of the lead bot (0: the run leader's default, at most kPlanMaxStandPullClear), and its patrollers are
    // seen farther out (runtime/DungeonRunPolicy.h PatrolStandPullGate).
    constexpr std::uint32_t kPlanFlagStandPull = 8192;
    // pull only, together with kPlanFlagStandPull (#1028): the row never falls back to a plain pull by itself. Where the stand
    // pull cannot shoot the unit from the stand (the tank has no ranged opener, a patroller never came into shot, a unit
    // stands out of the shot or out of sight, another patrol never left) the run pauses once naming the unit and why, and
    // `.bot run resume` pulls it as a plain pull; a stall that would end the row "skipped, not cleared" or deferred pauses
    // too. Any other kind with this flag, and a pull without kPlanFlagStandPull, is
    // refused (BadParam).
    constexpr std::uint32_t kPlanFlagStandPullNoWalk = 16777216;
    // pull only, together with kPlanFlagStandPull: the row still shoots from its stand (the move row right before it: the
    // same gate, line of sight, firing stand and kPlanFlagStandPullNoWalk), but the fight the pull opens is at the row
    // right before the stand (the same leg, a move or rest): a stand that must see a ledge does not hold the fight
    // inside another lap's aggro reach. Without such a row the flag acts as off (one run event line, no pause).
    // Any other kind with this flag, and a pull without kPlanFlagStandPull, is refused (BadParam).
    constexpr std::uint32_t kPlanFlagStandPullFightBack = 67108864;
    // pull only, together with kPlanFlagStandPull: a stand pull with `param > 0` uses min(param, kStandPullPathClearYd) as
    // the way clearance (runtime/DungeonRunPolicy.h StandPullPathClearYdOf) instead of the constant 30 yd. Any other kind,
    // and a pull without kPlanFlagStandPull, is refused (BadParam).
    constexpr std::uint32_t kPlanFlagStandPullPathParam = 128;
    // pull only, together with kPlanFlagStandPull and timeout_s in 60..600: where the stand pull would pass a stealthed
    // own formation, the run walks the party to the row's point and holds out of combat for it to walk in and aggro.
    // Any other kind, a pull without kPlanFlagStandPull, or timeout_s outside 60..600 is refused (BadParam).
    constexpr std::uint32_t kPlanFlagStealthBait = 2147483648;
    // hold only, a units hold (no done flag): the script can reset the event, and the hold then goes back to the
    // gossip step that started it (runtime/DungeonRunPolicy.h UnitsHoldResetSeen) instead of waiting out its timeout.
    // Only a hold whose event the script resets on a wipe or an evade sets it (Zul'Farrak's Farraki Arena). Without
    // it a hold never reads a reset, so a crew that turns friendly again (Bly's, the Sunken Temple and Stratholme
    // holds, whose first entry counts while still friendly) is not mistaken for one. Any other kind, and a hold with
    // a done flag, is refused (BadParam).
    constexpr std::uint32_t kPlanFlagResetToGossip = 16384;
    // hold only, a units hold (no done flag, not kPlanFlagResetToGossip): the gossip row before it counted its starting NPC as
    // DEAD (kPlanFlagDeadNpcIsDone on that row), so the script's own update that turns the hold's units hostile can never run
    // and they cannot be pulled. The run leader then ends the hold as soon as no unit of it is hostile: at once when all lie
    // dead, with a note when only friendly survivors are left (Zul'Farrak's Bly, whose crew dies in the pyramid event's troll
    // waves in some runs). Only the run's own tick of that gossip sets the latch (DungeonRunPolicy.h GossipDeadIsDone,
    // Run::startNpcDeadStep); a run resumed at the hold itself waits for a hostile unit as before. Any other kind, a hold with
    // a done flag, and a hold with kPlanFlagResetToGossip are refused (BadParam).
    constexpr std::uint32_t kPlanFlagDeadGossipOk = 32768;
    // hold only, a units hold (no done flag): the hold's event has a start NPC (the gossip step before it, e.g. the Disciple of Naralex) that must stay
    // alive for the escort to finish. The run reads that NPC around the lead bot; dead or gone for 10 s it stops the event with a named reason and goes
    // back to the gossip once (DungeonRunPolicy.h kEscortNpcGoneMs, EventFailed), so a respawned NPC can start it again. Any other kind is refused.
    constexpr std::uint32_t kPlanFlagEscortNpc = 65536;
    // move, pull or boss only: the hop to this row's own point may wade SHALLOW water. The liquid rule of the run judge (forever/src/host/run/TbRunLiquid.h)
    // lets a row's own hop cross a liquid only when every sample of it is wading depth (the core's IsSwimmable radius, 1.5 yd) and none is swimming
    // (UNDER_WATER); deep water, lava and a hop that is not this row's own point (an approach hop, a stand, a walk back) keep the rule as it was.
    // The generator sets it only on a row whose own hop a probe found wet (Wailing Caverns' rivers); a row without it pauses on liquid exactly as before.
    constexpr std::uint32_t kPlanFlagWadeOk = 131072;
    // boss only: never waived. By default a boss still alive elsewhere, or not in the instance at all, after his away
    // wait ends the step "skipped, not cleared" and the run goes on; a boss whose death gates a door or an event must
    // not be left alive, so its row sets this and pauses as before. The loader sets it too on a boss whose own leg
    // reaches a door or object step before its next fight step (MarkGatedBosses: the plan's order says the door opens on
    // his death). kPlanFlagSkipUnreachable is the old explicit skip and keeps that meaning on the rows that carry it;
    // both on one row is refused (BadParam). Any other kind with this flag is refused (BadParam).
    constexpr std::uint32_t kPlanFlagNoSkip = 262144;
    // move, pull or boss only: the row's own point may lie in deep water; the run swims it at the surface (DungeonRunSwim). Plan data
    // only, the swim counterpart of kPlanFlagWadeOk: the engine infers the water from the liquid read, and the bit gates nothing.
    // Any other kind with this flag is refused (BadParam).
    constexpr std::uint32_t kPlanFlagSwimOk = 524288;
    // rest only: the rest gate holds until every member is at 95 % health and 95 % mana (the healer's mana and the
    // other mana users' too), or kRestCapMs runs out. Without it a `rest` row starts the ordinary gate, which can end
    // at once when the party is already over its ordinary end lines (health 90 %, healer 80 %, other mana 60 %);
    // Gnomeregan's wall needs the party actually full after the healer reached it at 2-15 % mana in live runs.
    // Any other kind with this flag is refused (BadParam); a rest row with any other flag is refused too.
    constexpr std::uint32_t kPlanFlagRestFull = 1048576;
    // hold with kPlanFlagDoneData, no kPlanFlagEncounter: the data's own value only ever rises through the script's phases
    // (Zul'Farrak's pyramid event, data 1: 3 wave 1 ... 7 wave 3, 8 all trolls dead), so the hold is done when the data reads
    // `param` OR MORE, not only exactly `param`. Without it a hold that is entered after the event already passed its phase
    // (a wipe in wave 3 sends the run back to the wave 1 hold while the data reads 7) waits for a value that never returns
    // and pauses "event not done". Any other kind, a hold without kPlanFlagDoneData and a hold with kPlanFlagEncounter
    // (its data is a state, not a phase) are refused (BadParam).
    constexpr std::uint32_t kPlanFlagDoneDataAtLeast = 2097152;
    // gossip only (#1008, zf-13 step 263): an order refused "no-npc" without the dead-NPC wording (none alive within 40 yd of the
    // bot, a dead one not found nearby) is sent again every few seconds for the row's timeout, then pauses as before. For an NPC
    // the script walks to the row's point (Zul'Farrak's Weegli Blastfuse 7607 walks from the stairs' foot to the End Door when the
    // pyramid phase reads 8, a walk at walking speed that starts the moment the run's hold ends). Any other kind with this flag is
    // refused (BadParam), and so is the flag together with kPlanFlagSkipUnreachable.
    constexpr std::uint32_t kPlanFlagWaitForNpc = 4194304;
    // loot only (#1008 round 5): the plan attests that this chest holds quest items only, so a bot with no use for them being refused
    // "not-for-quest" is no reason to pause: the step is offered to each living party bot in turn and counts as looted when every one
    // answered so. The module's refusal says only that the object is quest-flagged and this bot lacks the quest, not that no ordinary item
    // lies in it, so a row without this flag pauses on that answer as before. A loot row with an item (item != 0) and any other kind
    // with this flag are refused (BadParam).
    constexpr std::uint32_t kPlanFlagQuestOnlyOk = 8388608;
    // hold only: the event has friendly NPCs the party defends (Zul'Farrak's pyramid: Sergeant Bly's freed crew) and one KEY NPC whose
    // death ends the event for good: the row's `item` is the key NPC's creature entry (Weegli Blastfuse 7607: only he opens the End
    // Door, and the script gives him no second life for hours). While such a hold runs, a hostile unit whose victim is a friendly NPC of
    // the world (not a party bot or pet) that stands within radius + kCrewNpcOverYd (4 yd) of the spot, and that stands within kCrewGuardYd
    // of that NPC, is the hold's to fight even outside its radius (DungeonRunPolicy.h CrewGuardUnit, HoldStep), and the fight leash lets the
    // tank stand beside such an NPC up to radius + 10 yd from the spot (HoldLeashTick). The hold's read and its sweep tiers stay within
    // radius + 10 yd (HoldReadRadius), and its sweep fights keep the leash on. The key
    // NPC is read from the first such hold on until the plan's gossip row for the same entry: read alive and then dead, or gone for
    // kKeyNpcGoneMs, the run pauses at once with the reason (KeyNpcTick) instead of finding him missing minutes later; he is read only while the lead bot is alive on the plan's map within 300 yd of the spot. A row with this
    // flag and no `item`, no unit entries or no data done condition (flag 8), the escort flag (its reads reach beyond the crew guard's cap), and any other kind with it, is refused (BadParam).
    constexpr std::uint32_t kPlanFlagCrewGuard = 33554432;
    constexpr std::uint32_t kPlanEncounterNotStarted = 0;
    constexpr std::uint32_t kPlanEncounterFail = 2;
    constexpr std::uint32_t kPlanEncounterMax = 4;

    // Hold until a living enemy (entry) can be attacked and its protection aura (param, if set) is absent.
    // The entries column lists only wave creatures to fight while waiting.
    constexpr std::uint32_t kPlanFlagDoneAttackable = 1073741824;

    // A portal with no scripted use. Pause until the same party proves arrival, never order a move or click.
    constexpr std::uint32_t kPlanFlagLandingOnly = 134217728;
    // No caller-provided teleport destination. Both policy and host require the verified route.
    constexpr std::uint32_t kPlanFlagPartyBring = 268435456;

    // Defaults and bounds the loader applies.
    constexpr float kPlanDefaultPackRadius = 15.0f;
    constexpr float kPlanDefaultBossRadius = 30.0f;
    constexpr float kPlanDefaultHoldRadius = 30.0f;
    constexpr std::uint32_t kPlanDefaultRitualBots = 3;
    constexpr float kPlanMaxRadius = 100.0f;
    constexpr float kPlanMaxProofRadius = 20.0f;
    constexpr std::uint32_t kPlanDefaultTimeoutS = 60;
    constexpr std::uint32_t kPlanMaxTimeoutS = 600;
    // A hold row's own ceiling (turtle-agent dungeon.MaxHoldTimeoutS): an event can outlast any single wait, AQ20's
    // Rajaxx runs seven army waves in about 1500 s. Every other kind keeps kPlanMaxTimeoutS.
    constexpr std::uint32_t kPlanMaxHoldTimeoutS = 1800;
    constexpr std::size_t kPlanMaxEntries = 16;
    // A stand-pull pull row's clearance (`param` in yd): past this the row is refused (BadParam).
    constexpr std::uint32_t kPlanMaxStandPullClear = 60;
    // A pull row's `item` column is the aggro estimate's bodies ceiling (the plan export's
    // max_bodies, the target included: AiPlayerbot.DungeonRunAggroWalkRing). Past this a row
    // is refused (BadParam); a row without one keeps the config ceiling.
    constexpr std::uint32_t kPlanMaxPullBodies = 80;
    // A step row's comment as the dashboard shows it: the row's `comment`, clipped at this many bytes.
    constexpr std::size_t kPlanMaxLabel = 80;
    // gossip: `param` is the option the way `.bot cmd gossip` takes it, counted from 1 at the top of the NPC's
    // menu (runtime/GossipOrderPolicy.h kMaxIndex: a 1.12 menu holds 15 options). The NPC is searched within
    // kGossipSearchYd of x,y,z (GossipOrder::kSearchYards).
    constexpr std::uint32_t kPlanMaxGossipOption = 15;
    constexpr float kGossipSearchYd = 40.0f;
    // gossip `door`: the game object the talk opens is looked up by entry within this many yards of the row's point, not
    // the 5 yd of a row's own object: Shadowfang Keep's Courtyard Door 18895 stands about 46 yd from Deathstalker
    // Adamant (3849) and Ashcrombe (3850), and the door may already be open when the row runs.
    constexpr float kPlanDoorSearchYd = 60.0f;
    // quest: `param` is how many turn-ins the row does (1-10). Each turn-in uses one party bot that has not been
    // rewarded the quest yet (the lead bot first); a party with every member rewarded pauses the row. The vendor
    // (`vendor`, searched by entry within kGossipSearchYd of the row's point) sells `vendor_item`, and `vendor_count`
    // is the total the row needs, shared over the repeats. The object `door` is looked up by entry within
    // kQuestDoorSearchYd of the row's point (a bar door can stand farther from the NPC than a wait row's own object allows).
    constexpr std::uint32_t kPlanMaxQuestRepeat = 10;
    constexpr float kQuestDoorSearchYd = 60.0f;

    // A row's `comment` as a step label: a UTF-8-safe clip at kPlanMaxLabel (never cut inside a multi-byte sequence).
    inline std::string PlanStepLabel(const std::string& comment)
    {
        if (comment.size() <= kPlanMaxLabel)
            return comment;
        std::size_t cut = kPlanMaxLabel;
        while (cut > 0 && (static_cast<unsigned char>(comment[cut]) & 0xC0) == 0x80)
            --cut;
        return comment.substr(0, cut);
    }

    struct PlanStep
    {
        std::uint8_t leg = 0;
        std::uint16_t seq = 0;
        PlanStepKind kind = PlanStepKind::None;
        std::uint32_t entry = 0;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        float radius = 0.0f;
        std::uint32_t item = 0;
        std::uint32_t param = 0;
        // gossip: the game object the talk opens (looked up by entry within kPlanDoorSearchYd of the row's point),
        // or 0 none. The step is done when it reads open already, and an NPC that is gone or dead with it closed pauses
        // naming it (kPlanFlagSkipUnreachable ends the step skipped instead).
        // quest: the object the turn-ins open, read within kQuestDoorSearchYd of the row's point and waited for in
        // `objectState` after the last turn-in (0 none).
        std::uint32_t door = 0;
        // quest only: the vendor creature entry, the item it sells and the total the row needs (shared over the repeats,
        // the remainder on the first turn-ins). 0 on every other kind, and on a quest row without a vendor.
        std::uint32_t vendor = 0;
        std::uint32_t vendorItem = 0;
        std::uint32_t vendorCount = 0;
        // quest only: the state `door` must read after the last turn-in (0 ready/closed, 1 active/open, 2 active_alt).
        std::uint32_t objectState = 0;
        std::uint32_t flags = 0;
        std::uint32_t timeoutS = 0;
        // NormalizePlanStep replaced a timeout_s of 0 by kPlanDefaultTimeoutS: the row set no timeout of its own. A wait
        // that is only capped by a timeout the row authored (a stand pull's patrol wait, #1028) reads this.
        bool timeoutDefaulted = false;
        std::vector<std::uint32_t> entries;
        // The row's kind was "move_hop_exact" (kPlanKindMoveHopExact):
        // a MoveDirect whose launch point is the exact move right before it.
        bool exactLaunch = false;
        // Both open_proof and use_item_at require a separate proof near the point.
        bool openProof = false;
        // The row's `comment`, clipped to kPlanMaxLabel bytes: the dashboard's short name of the step.
        std::string label;
        // boss only, filled at load (DungeonPlanTable::JoinBossTactics): the creatures the `ai_boss_tactic` rows of the
        // plan's map keyed on the step's boss (or one of its entries) are about (TacticSubjectEntry: kill_first targets,
        // interrupt casters, the boss itself), so the run leader never leaves such a creature alive in an earlier pack
        // (runtime/DungeonRunPolicy.h PullMayBeDeferred).
        std::vector<std::uint32_t> tacticEntries;
    };

    // The kind text of a step's row: "move_hop_exact" for an exact launch, "open_proof" for an open by proof,
    // else PlanStepKindName.
    inline const char* PlanStepRowKindName(const PlanStep& step)
    {
        if (step.exactLaunch && step.kind == PlanStepKind::MoveDirect)
            return kPlanKindMoveHopExact;
        if (step.openProof && step.kind == PlanStepKind::Open)
            return kPlanKindOpenProof;
        if (step.openProof && step.kind == PlanStepKind::UseItem)
            return kPlanKindUseItemAt;
        return PlanStepKindName(step.kind);
    }

    // A leg need row (ai_dungeon_leg_need): what a run needs for one leg of a plan.
    // mode: 1 optional (the leg is skipped when nobody carries the item),
    // 2 door (a key door into the leg the bots hold at with a player present),
    // 3 blocking (an item the run must use). pick: the Lockpicking skill that
    // opens the door instead (door only, 0 none, at most 300). object: the key
    // door's gameobject entry (door only). name/how: the item's name, and where
    // a player gets a door key (short, for the notes).
    enum class LegNeedMode : std::uint8_t
    {
        None = 0,
        Optional = 1,
        Door = 2,
        Blocking = 3,
    };

    struct PlanLegNeed
    {
        std::uint8_t leg = 0;
        std::uint32_t item = 0;
        LegNeedMode mode = LegNeedMode::None;
        std::uint16_t pick = 0;
        std::uint32_t object = 0;
        std::string name;
        std::string how;
    };

    // Why a leg need row was refused (the loader counts them).
    enum class PlanNeedRefusal : std::uint8_t
    {
        None = 0,
        Sealed,
        UnknownPlan,
        NoSuchLeg,
        MissingItem,
        BadMode,
        BadPick,
        BadObject,
        Duplicate,
    };

    inline const char* PlanNeedRefusalName(PlanNeedRefusal refusal)
    {
        switch (refusal)
        {
            case PlanNeedRefusal::None: return "none";
            case PlanNeedRefusal::Sealed: return "Sealed";
            case PlanNeedRefusal::UnknownPlan: return "UnknownPlan";
            case PlanNeedRefusal::NoSuchLeg: return "NoSuchLeg";
            case PlanNeedRefusal::MissingItem: return "MissingItem";
            case PlanNeedRefusal::BadMode: return "BadMode";
            case PlanNeedRefusal::BadPick: return "BadPick";
            case PlanNeedRefusal::BadObject: return "BadObject";
            case PlanNeedRefusal::Duplicate: return "Duplicate";
        }
        return "unknown";
    }

    struct PlanLeg
    {
        std::uint8_t leg = 0;
        std::string name;
    };

    // TBF #1032: the maps whose plan has carried a swim-flagged row since the process started. A `.tb plan reload` that drops the
    // last flag must not switch the swim mode off under a run that still follows its old (retained) wet route, so the mark is never
    // cleared before a restart. Published whole by DungeonPlanTable::PublishSwimMaps for an accepted table (the startup load, a
    // committed reload) on the world thread; the map threads (the breath watch, the movement checks) read the snapshot through an
    // atomic handle and never the plan table itself, so a reload cannot race them.
    struct SwimPlanMaps
    {
        std::vector<std::uint32_t> ids;   // sorted, unique
    };
    inline std::shared_ptr<const SwimPlanMaps>& SwimPlanMapsHandle()
    {
        static std::shared_ptr<const SwimPlanMaps> handle = std::make_shared<const SwimPlanMaps>();
        return handle;
    }
    inline std::shared_ptr<const SwimPlanMaps> PublishedSwimPlanMaps()
    {
        return std::atomic_load_explicit(&SwimPlanMapsHandle(), std::memory_order_acquire);
    }
    inline bool SwimPlanMapNoted(std::uint32_t map)
    {
        std::shared_ptr<const SwimPlanMaps> const maps = PublishedSwimPlanMaps();
        return std::binary_search(maps->ids.begin(), maps->ids.end(), map);
    }
    inline void NoteSwimPlanMap(std::uint32_t map)
    {
        if (SwimPlanMapNoted(map))
            return;
        std::shared_ptr<const SwimPlanMaps> const current = PublishedSwimPlanMaps();
        std::shared_ptr<SwimPlanMaps> next = std::make_shared<SwimPlanMaps>(*current);
        next->ids.insert(std::lower_bound(next->ids.begin(), next->ids.end(), map), map);
        std::atomic_store_explicit(&SwimPlanMapsHandle(), std::shared_ptr<const SwimPlanMaps>(std::move(next)),
            std::memory_order_release);
    }
    // The map threads' swim mode (ai::DungeonRunSwimOn): the knob, or a map an accepted plan table marked. It never reads a
    // plan table, so a reload on the world thread cannot race a breath or movement check.
    inline bool PublishedSwimModeOn(bool knob, std::uint32_t map)
    {
        return knob || SwimPlanMapNoted(map);
    }

    struct DungeonPlan
    {
        std::string name;
        std::uint32_t map = 0;
        std::vector<PlanLeg> legs;
        std::vector<PlanLegNeed> needs;  // (leg, item) order after the seal
        std::vector<PlanStep> steps;  // (leg, seq) order after the seal
        // Plan-wide unit lists (ai_dungeon_plan columns, plan v1's fields of the
        // same names; creature entries, best first):
        std::vector<std::uint32_t> ccPriority; // what the run leader's crowd control takes in a pack
        std::vector<std::uint32_t> ccAlways;   // ... taken first whenever one is in the pack (ahead of ccPriority)
        std::vector<std::uint32_t> killFirst;  // killed first in a fight (the run leader focuses them)
        // Entries the automatic crowd control never marks, whatever else it would pick
        // (AiPlayerbot.DungeonRunAutoCc; a trivial unit needs no list: its NORMAL rank excludes it).
        std::vector<std::uint32_t> ccNever;
        // Spell ids the party must kick during the run (the trash casts that
        // matter: a pack healer's heal, a fear, a polymorph, a big AoE). Read
        // only with AiPlayerbot.DungeonRunInterruptOrder; a hand-authored
        // ai_boss_tactic interrupt row for the caster wins over this list.
        std::vector<std::uint32_t> interruptSpells;

        // An entry's crowd-control rank (0 best), or -1 when it is not to be
        // crowd-controlled: cc_always entries first, in their order (one of
        // them is crowd-controlled whenever it is in the pack, whatever
        // cc_priority unit stands beside it), then the cc_priority entries
        // cc_always does not list. The run leader holds one Polymorph at a
        // time (one mage), so the best-ranked unit present gets it.
        int CcRank(std::uint32_t entry) const
        {
            for (std::size_t i = 0; i < ccAlways.size(); ++i)
                if (ccAlways[i] == entry)
                    return static_cast<int>(i);
            int rank = static_cast<int>(ccAlways.size());
            for (std::uint32_t e : ccPriority)
            {
                if (std::find(ccAlways.begin(), ccAlways.end(), e) != ccAlways.end())
                    continue;
                if (e == entry)
                    return rank;
                ++rank;
            }
            return -1;
        }

        // An entry's kill-first rank (0 first), or -1.
        int KillFirstRank(std::uint32_t entry) const
        {
            for (std::size_t i = 0; i < killFirst.size(); ++i)
                if (killFirst[i] == entry)
                    return static_cast<int>(i);
            return -1;
        }

        // Whether the automatic crowd control must leave the entry alone (cc_never).
        bool CcNever(std::uint32_t entry) const
        {
            return std::find(ccNever.begin(), ccNever.end(), entry) != ccNever.end();
        }
        // The leg's name, or "" when it has no ai_dungeon_leg row.
        const std::string& LegName(std::uint8_t leg) const
        {
            static const std::string none;
            for (const PlanLeg& l : legs)
                if (l.leg == leg)
                    return l.name;
            return none;
        }

        // The leg's needs, in (leg, item) order. Empty before the seal.
        std::vector<const PlanLegNeed*> NeedsOfLeg(std::uint8_t leg) const
        {
            std::vector<const PlanLegNeed*> out;
            for (const PlanLegNeed& need : needs)
                if (need.leg == leg)
                    out.push_back(&need);
            return out;
        }
    };

    // A step the route cannot pass before it is done: a door or object step. A boss whose own leg reaches one of these
    // before its next fight step is read as gating it (the exported plan puts the door right behind the boss whose death
    // opens it; a door a key or a script opens without him is not read as his).
    inline bool PlanStepIsRouteGate(PlanStepKind kind)
    {
        return kind == PlanStepKind::Open || kind == PlanStepKind::WaitObject || kind == PlanStepKind::UseOn;
    }

    // Sets kPlanFlagNoSkip on every boss row a later route gate of its own leg depends on. The plan's own order is the
    // data: the gate stands after the boss and before the leg's next pull or boss. A legacy kPlanFlagSkipUnreachable is
    // cleared (both flags on one row is refused, and the gate must pause, not skip).
    inline void MarkGatedBosses(std::vector<PlanStep>& steps)
    {
        for (std::size_t i = 0; i < steps.size(); ++i)
        {
            if (steps[i].kind != PlanStepKind::Boss)
                continue;
            for (std::size_t j = i + 1; j < steps.size() && steps[j].leg == steps[i].leg; ++j)
            {
                if (steps[j].kind == PlanStepKind::Pull || steps[j].kind == PlanStepKind::Boss)
                    break;
                if (!PlanStepIsRouteGate(steps[j].kind))
                    continue;
                steps[i].flags |= kPlanFlagNoSkip;
                steps[i].flags &= ~kPlanFlagSkipUnreachable;
                break;
            }
        }
    }

    // "4851,4852 ,7175" -> {4851, 4852, 7175}. False for an empty token, a
    // non-number, a zero, or more than kPlanMaxEntries entries.
    inline bool ParsePlanEntries(const std::string& text, std::vector<std::uint32_t>& out)
    {
        out.clear();
        std::size_t pos = 0;
        while (pos <= text.size())
        {
            std::size_t comma = text.find(',', pos);
            std::string token = text.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
            std::size_t first = token.find_first_not_of(" \t");
            std::size_t last = token.find_last_not_of(" \t");
            if (first == std::string::npos)
                return text.find_first_not_of(" \t") == std::string::npos && out.empty();
            token = token.substr(first, last - first + 1);
            if (token.size() > 9 || token.find_first_not_of("0123456789") != std::string::npos)
                return false;
            std::uint32_t value = static_cast<std::uint32_t>(std::stoul(token));
            if (value == 0 || out.size() >= kPlanMaxEntries)
                return false;
            out.push_back(value);
            if (comma == std::string::npos)
                break;
            pos = comma + 1;
        }
        return true;
    }
    // One plan-wide unit list (cc_priority, cc_always, kill_first, cc_never):
    // `text` into `out`, keeping it when it parses. A list longer than
    // kPlanMaxEntries keeps its first entries (they are in priority order);
    // anything else unparseable drops that list alone. Returns "" when the
    // list was kept as written, else why it was cut or dropped, naming the plan and the list.
    inline std::string ParsePlanUnitList(const std::string& plan, const char* list, const std::string& text,
        std::vector<std::uint32_t>& out, const char* what = "creature entries")
    {
        std::vector<std::uint32_t> parsed;
        if (ParsePlanEntries(text, parsed))
        {
            out = std::move(parsed);
            return std::string();
        }
        parsed.clear();
        std::size_t pos = 0;
        std::size_t count = 0;
        while (pos <= text.size())
        {
            std::size_t comma = text.find(',', pos);
            std::string token = text.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
            std::size_t first = token.find_first_not_of(" \t");
            std::size_t last = token.find_last_not_of(" \t");
            if (first == std::string::npos)
                return "plan '" + plan + "': " + list + " is not a list of " + what + ", dropped";
            ++count;
            token = token.substr(first, last - first + 1);
            if (count <= kPlanMaxEntries)
            {
                if (token.size() > 9 || token.find_first_not_of("0123456789") != std::string::npos)
                    return "plan '" + plan + "': " + list + " is not a list of " + what + ", dropped";
                std::uint32_t value = 0;
                try
                {
                    value = static_cast<std::uint32_t>(std::stoul(token));
                }
                catch (...)
                {
                    return "plan '" + plan + "': " + list + " is not a list of " + what + ", dropped";
                }
                if (value == 0)
                    return "plan '" + plan + "': " + list + " is not a list of " + what + ", dropped";
                parsed.push_back(value);
            }
            if (comma == std::string::npos)
                break;
            pos = comma + 1;
        }
        if (count <= kPlanMaxEntries)
            return "plan '" + plan + "': " + list + " is not a list of " + what + ", dropped";
        out = std::move(parsed);
        return "plan '" + plan + "': " + list + " has " + std::to_string(count) + " entries, kept the first " +
            std::to_string(kPlanMaxEntries);
    }

    // Why a step row was refused (the loader counts them).
    enum class PlanStepRefusal : std::uint8_t
    {
        None = 0,
        Sealed,
        UnknownPlan,
        UnknownKind,
        Duplicate,
        MissingEntry,     // pull without entries; boss/loot/open/use_item/wait_object/ritual/gossip/use_on/quest without entry;
                          // use_on without item; open_proof without proof entries; quest without a quest id;
                          // hold done by object without entry, by its units without entries
        BadRadius,        // negative, over kPlanMaxRadius (over kPlanMaxProofRadius on an open_proof), or a wait_clear without one
        BadTimeout,       // over kPlanMaxTimeoutS (a hold: kPlanMaxHoldTimeoutS); any timeout_s on an open_proof (the proof wait is kOpenProofWaitMs)
        BadParam,         // wait_object state other than 0-2; hold with both done flags, an encounter
                          // flag without the data flag or a state above 4, an object state above 2;
                          // the exact flag on a step that is not a move; gossip with an option
                          // outside 1-15, a flag but 512/4096/2/4, or a door on another kind; use_on with a flag
                          // but 2/4 or a param; quest with a repeat outside 1-10, a flag but 2/4, a vendor without its
                          // item and count (or the reverse), an object state above 2 or without a door, or vendor and
                          // object columns on another kind; a stand_pull pull with param above kPlanMaxStandPullClear;
                          // a boss with both the old skip flag and the never-skip flag;
                          // the data-at-least flag on a row that is not a data hold, or on an encounter hold;
                          // the never-skip flag on a kind other than boss;
                          // the wade flag on a kind other than move, pull or boss;
                          // a pull row whose item (the bodies ceiling) is above kPlanMaxPullBodies;
                          // an open_proof whose proof equals its entry (no 2048), with param, a flag but
                          // 2048/2/4, or 2048 on any row that is not open_proof
        BadPoint,         // not a finite point; a use_on or an open_proof without a point (0,0,0)
        BadEntries,       // `entries` is not a comma list of non-zero creature entries; an open_proof names exactly one
    };

    inline const char* PlanStepRefusalName(PlanStepRefusal refusal)
    {
        switch (refusal)
        {
            case PlanStepRefusal::None: return "none";
            case PlanStepRefusal::Sealed: return "Sealed";
            case PlanStepRefusal::UnknownPlan: return "UnknownPlan";
            case PlanStepRefusal::UnknownKind: return "UnknownKind";
            case PlanStepRefusal::Duplicate: return "Duplicate";
            case PlanStepRefusal::MissingEntry: return "MissingEntry";
            case PlanStepRefusal::BadRadius: return "BadRadius";
            case PlanStepRefusal::BadTimeout: return "BadTimeout";
            case PlanStepRefusal::BadParam: return "BadParam";
            case PlanStepRefusal::BadPoint: return "BadPoint";
            case PlanStepRefusal::BadEntries: return "BadEntries";
        }
        return "unknown";
    }

    // Fills the defaults of a step and checks it. The step is changed only when
    // it is accepted.
    inline PlanStepRefusal NormalizePlanStep(PlanStep& step)
    {
        if (step.kind == PlanStepKind::None)
            return PlanStepRefusal::UnknownKind;
        if (!std::isfinite(step.x) || !std::isfinite(step.y) || !std::isfinite(step.z) || !std::isfinite(step.radius))
            return PlanStepRefusal::BadPoint;
        if (step.radius < 0.0f || step.radius > kPlanMaxRadius)
            return PlanStepRefusal::BadRadius;
        if ((step.flags & kPlanFlagStealthBait) &&
            (step.kind != PlanStepKind::Pull || !(step.flags & kPlanFlagStandPull) ||
             step.timeoutS < kPlanDefaultTimeoutS || step.timeoutS > kPlanMaxTimeoutS))
            return PlanStepRefusal::BadParam;
        if (step.timeoutS > (step.kind == PlanStepKind::Hold ? kPlanMaxHoldTimeoutS : kPlanMaxTimeoutS))
            return PlanStepRefusal::BadTimeout;
        if ((step.flags & kPlanFlagExact) && step.kind != PlanStepKind::Move)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagGoneIsDone) && step.kind != PlanStepKind::Loot && step.kind != PlanStepKind::Open &&
            step.kind != PlanStepKind::WaitObject)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagDeadNpcIsDone) && step.kind != PlanStepKind::Gossip)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagNoDefer) && step.kind != PlanStepKind::Pull)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagSkipUnreachable) && step.kind != PlanStepKind::Boss &&
            step.kind != PlanStepKind::Gossip)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagWaitForNpc) && step.kind != PlanStepKind::Gossip)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagQuestOnlyOk) && (step.kind != PlanStepKind::Loot || step.item != 0))
            return PlanStepRefusal::BadParam;
        // The wait pauses when its timeout runs out, before a door row's own skip could end the step: the two do not combine.
        if ((step.flags & kPlanFlagWaitForNpc) && (step.flags & kPlanFlagSkipUnreachable))
            return PlanStepRefusal::BadParam;
        if (step.door && step.kind != PlanStepKind::Gossip && step.kind != PlanStepKind::Quest)
            return PlanStepRefusal::BadParam;
        // The quest step's own columns are not read by any other kind.
        if (step.kind != PlanStepKind::Quest &&
            (step.vendor || step.vendorItem || step.vendorCount || step.objectState))
            return PlanStepRefusal::BadParam;
        if ((step.flags & (kPlanFlagLandingOnly | kPlanFlagPartyBring)) &&
            (step.kind != PlanStepKind::Portal || step.entry ||
             (step.flags != kPlanFlagLandingOnly && step.flags != kPlanFlagPartyBring)))
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagDoneAttackable) &&
            (step.kind != PlanStepKind::Hold || step.flags != kPlanFlagDoneAttackable || !step.entry || step.item ||
             std::find(step.entries.begin(), step.entries.end(), step.entry) != step.entries.end()))
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagNoSkip) && step.kind != PlanStepKind::Boss)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagNoSkip) && (step.flags & kPlanFlagSkipUnreachable))
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagStandPull) && step.kind != PlanStepKind::Boss && step.kind != PlanStepKind::Pull)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagStandPull) && step.kind == PlanStepKind::Pull && step.param > kPlanMaxStandPullClear)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagStandPullNoWalk) &&
            (step.kind != PlanStepKind::Pull || !(step.flags & kPlanFlagStandPull)))
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagStandPullFightBack) &&
            (step.kind != PlanStepKind::Pull || !(step.flags & kPlanFlagStandPull)))
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagStandPullPathParam) &&
            (step.kind != PlanStepKind::Pull || !(step.flags & kPlanFlagStandPull)))
            return PlanStepRefusal::BadParam;
        // A pull row's `item` is the estimate's bodies ceiling (max_bodies), not a use_item item.
        if (step.kind == PlanStepKind::Pull && step.item > kPlanMaxPullBodies)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagResetToGossip) && step.kind != PlanStepKind::Hold)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagDeadGossipOk) && step.kind != PlanStepKind::Hold)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagEscortNpc) && step.kind != PlanStepKind::Hold)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagCrewGuard) &&
            (step.kind != PlanStepKind::Hold || step.item == 0 || !(step.flags & kPlanFlagDoneData) || step.entries.empty() ||
             (step.flags & kPlanFlagEscortNpc)))
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagWadeOk) && step.kind != PlanStepKind::Move && step.kind != PlanStepKind::Pull &&
            step.kind != PlanStepKind::Boss)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagSwimOk) && step.kind != PlanStepKind::Move && step.kind != PlanStepKind::Pull &&
            step.kind != PlanStepKind::Boss)
            return PlanStepRefusal::BadParam;
        if (step.exactLaunch && step.kind != PlanStepKind::MoveDirect)
            return PlanStepRefusal::BadParam;
        if (step.openProof && step.kind != PlanStepKind::Open && step.kind != PlanStepKind::UseItem)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagProofCreature) && !step.openProof)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagRestFull) && step.kind != PlanStepKind::Rest)
            return PlanStepRefusal::BadParam;
        if ((step.flags & kPlanFlagDoneDataAtLeast) &&
            (step.kind != PlanStepKind::Hold || !(step.flags & kPlanFlagDoneData) || (step.flags & kPlanFlagEncounter)))
            return PlanStepRefusal::BadParam;
        if (step.kind == PlanStepKind::Rest && (step.flags & ~kPlanFlagRestFull) != 0)
            return PlanStepRefusal::BadParam;
        switch (step.kind)
        {
            case PlanStepKind::Portal:
                if (!step.entry && !(step.flags & (kPlanFlagLandingOnly | kPlanFlagPartyBring)))
                    return PlanStepRefusal::MissingEntry;
                if (step.radius <= 0 || step.radius > kPlanMaxProofRadius)
                    return PlanStepRefusal::BadRadius;
                if (step.x == 0 && step.y == 0 && step.z == 0)
                    return PlanStepRefusal::BadPoint;
                if (!step.entries.empty() || (step.flags & ~(kPlanFlagLandingOnly | kPlanFlagPartyBring)) || step.param || step.item || step.timeoutS)
                    return PlanStepRefusal::BadParam;
                break;
            case PlanStepKind::Pull:
                if (step.entries.empty())
                    return PlanStepRefusal::MissingEntry;
                break;
            case PlanStepKind::Boss:
            case PlanStepKind::Loot:
            case PlanStepKind::Ritual:
                if (step.entry == 0)
                    return PlanStepRefusal::MissingEntry;
                break;
            case PlanStepKind::UseItem:
            case PlanStepKind::Open:
                if (step.entry == 0)
                    return PlanStepRefusal::MissingEntry;
                if (step.openProof)
                {
                    if (step.kind == PlanStepKind::UseItem && (step.item || !(step.flags & kPlanFlagProofCreature)))
                        return PlanStepRefusal::BadParam;
                    if (step.entries.empty() || !step.entries.front())
                        return PlanStepRefusal::MissingEntry;
                    if (step.entries.size() != 1)
                        return PlanStepRefusal::BadEntries;
                    if (!(step.radius > 0.0f) || step.radius > kPlanMaxProofRadius)
                        return PlanStepRefusal::BadRadius;
                    if (step.x == 0.0f && step.y == 0.0f && step.z == 0.0f)
                        return PlanStepRefusal::BadPoint;
                    if (step.param != 0 || (step.flags & ~(kPlanFlagProofCreature | kPlanFlagAlliance | kPlanFlagHorde)) != 0)
                        return PlanStepRefusal::BadParam;
                    if (!(step.flags & kPlanFlagProofCreature) && step.entries.front() == step.entry)
                        return PlanStepRefusal::BadParam;
                    if (step.timeoutS != 0)
                        return PlanStepRefusal::BadTimeout;
                }
                break;
            case PlanStepKind::Gossip:
                if (step.entry == 0)
                    return PlanStepRefusal::MissingEntry;
                // A gossip reads the dead-is-done, skip-unreachable and wait-for-npc flags (a door row per team carries 2 or 4): any
                // other set one is refused, not ignored.
                if (step.param < 1 || step.param > kPlanMaxGossipOption ||
                    (step.flags & ~(kPlanFlagDeadNpcIsDone | kPlanFlagSkipUnreachable | kPlanFlagWaitForNpc | kPlanFlagAlliance | kPlanFlagHorde)) != 0)
                    return PlanStepRefusal::BadParam;
                break;
            case PlanStepKind::Quest:
                // The NPC and the quest id, the repeat count, and a vendor whose three columns stand together. Only the
                // team flags are read: any other set flag is refused, not ignored.
                if (step.entry == 0 || step.item == 0)
                    return PlanStepRefusal::MissingEntry;
                if (step.param < 1 || step.param > kPlanMaxQuestRepeat)
                    return PlanStepRefusal::BadParam;
                if ((step.flags & ~(kPlanFlagAlliance | kPlanFlagHorde)) != 0)
                    return PlanStepRefusal::BadParam;
                if ((step.vendor == 0) != (step.vendorItem == 0) || (step.vendorItem == 0) != (step.vendorCount == 0))
                    return PlanStepRefusal::BadParam;
                if (step.vendor && step.vendorCount == 0)
                    return PlanStepRefusal::BadParam;
                if (step.objectState > 2 || (!step.door && step.objectState != 0))
                    return PlanStepRefusal::BadParam;
                break;
            case PlanStepKind::UseOn:
                // The object and the item used on it; the point names the object (the commander's entry:<id>@x,y,z).
                // Only the team flags are read: any other set flag or a param is refused, not ignored.
                if (step.entry == 0 || step.item == 0)
                    return PlanStepRefusal::MissingEntry;
                if (step.x == 0.0f && step.y == 0.0f && step.z == 0.0f)
                    return PlanStepRefusal::BadPoint;
                if ((step.flags & ~(kPlanFlagAlliance | kPlanFlagHorde)) != 0 || step.param != 0)
                    return PlanStepRefusal::BadParam;
                break;
            case PlanStepKind::WaitObject:
                if (step.entry == 0)
                    return PlanStepRefusal::MissingEntry;
                if (step.param > 2)
                    return PlanStepRefusal::BadParam;
                break;
            case PlanStepKind::WaitClear:
                if (!(step.radius > 0.0f))
                    return PlanStepRefusal::BadRadius;
                break;
            case PlanStepKind::Hold:
            {
                bool const byData = (step.flags & kPlanFlagDoneData) != 0;
                bool const byObject = (step.flags & kPlanFlagDoneObject) != 0;
                bool const encounter = (step.flags & kPlanFlagEncounter) != 0;
                bool const resetToGossip = (step.flags & kPlanFlagResetToGossip) != 0;
                bool const deadGossipOk = (step.flags & kPlanFlagDeadGossipOk) != 0;
                if ((byData && byObject) || (encounter && !byData))
                    return PlanStepRefusal::BadParam;
                if (resetToGossip && (byData || byObject))
                    return PlanStepRefusal::BadParam;
                if (deadGossipOk && (byData || byObject || resetToGossip))
                    return PlanStepRefusal::BadParam;
                if (encounter && step.param > kPlanEncounterMax)
                    return PlanStepRefusal::BadParam;
                if (byObject && step.entry == 0)
                    return PlanStepRefusal::MissingEntry;
                if (byObject && step.param > 2)
                    return PlanStepRefusal::BadParam;
                if (!byData && !byObject && step.entries.empty())
                    return PlanStepRefusal::MissingEntry;
                break;
            }
            default:
                break;
        }
        if (step.kind == PlanStepKind::Pull && step.radius == 0.0f)
            step.radius = kPlanDefaultPackRadius;
        if (step.kind == PlanStepKind::Boss && step.radius == 0.0f)
            step.radius = kPlanDefaultBossRadius;
        if (step.kind == PlanStepKind::Hold && step.radius == 0.0f)
            step.radius = kPlanDefaultHoldRadius;
        if (step.kind == PlanStepKind::Ritual && step.param == 0)
            step.param = kPlanDefaultRitualBots;
        if (step.timeoutS == 0)
        {
            step.timeoutS = kPlanDefaultTimeoutS;
            step.timeoutDefaulted = true;
        }
        step.label = PlanStepLabel(step.label);
        return PlanStepRefusal::None;
    }

    // Count of plan tables destroyed so far. A destroyed table's plan objects give their addresses to the next table's,
    // so the decision capture's address-keyed plan hash cache drops its entries when this moves (DungeonPlanTable's
    // destructor).
    inline std::atomic<std::uint64_t>& DungeonPlanTableGeneration()
    {
        static std::atomic<std::uint64_t> generation{0};
        return generation;
    }

    class DungeonPlanTable
    {
    public:
        ~DungeonPlanTable() { DungeonPlanTableGeneration().fetch_add(1, std::memory_order_acq_rel); }

        // Loading only. False after the seal or for a plan name already there
        // (the first row wins, as under the primary key).
        bool AddPlan(const std::string& name, std::uint32_t map)
        {
            if (Sealed() || name.empty() || map == 0)
                return false;
            if (plans_.count(name))
                return false;
            DungeonPlan plan;
            plan.name = name;
            plan.map = map;
            plans_.emplace(name, std::move(plan));
            return true;
        }

        // Loading only: the plan's unit lists (comma lists as in `entries`;
        // empty is none). False after the seal or for an unknown plan. Each
        // list is parsed on its own: one that is longer than kPlanMaxEntries
        // keeps its first entries, any other unparseable one is dropped by
        // itself (empty), and the rest are kept. `error` names every cut or
        // dropped list; the return is false after the seal, for an unknown
        // plan, or when `error` is not empty.
        bool SetUnits(const std::string& planName, const std::string& ccPriority, const std::string& ccAlways,
            const std::string& killFirst, const std::string& ccNever)
        {
            std::string dropped;
            return SetUnits(planName, ccPriority, ccAlways, killFirst, ccNever, dropped);
        }

        bool SetUnits(const std::string& planName, const std::string& ccPriority, const std::string& ccAlways,
            const std::string& killFirst, const std::string& ccNever, std::string& error)
        {
            if (Sealed())
                return false;
            auto it = plans_.find(planName);
            if (it == plans_.end())
                return false;
            std::vector<std::uint32_t> prio, always, kill, never;
            std::string failed;
            std::string bad = ParsePlanUnitList(planName, "cc_priority", ccPriority, prio);
            if (!bad.empty())
                failed += (failed.empty() ? "" : "; ") + bad;
            bad = ParsePlanUnitList(planName, "cc_always", ccAlways, always);
            if (!bad.empty())
                failed += (failed.empty() ? "" : "; ") + bad;
            bad = ParsePlanUnitList(planName, "kill_first", killFirst, kill);
            if (!bad.empty())
                failed += (failed.empty() ? "" : "; ") + bad;
            bad = ParsePlanUnitList(planName, "cc_never", ccNever, never);
            if (!bad.empty())
                failed += (failed.empty() ? "" : "; ") + bad;
            it->second.ccPriority = std::move(prio);
            it->second.ccAlways = std::move(always);
            it->second.killFirst = std::move(kill);
            it->second.ccNever = std::move(never);
            error = failed;
            return failed.empty();
        }

        // Loading only: the plan's must-interrupt spell ids (`interrupt_spells`,
        // a comma list as in `entries`; '' none). False after the seal or for an
        // unknown plan. An unparseable list is dropped by itself, empty.
        bool SetInterruptSpells(const std::string& planName, const std::string& text, std::string& error)
        {
            if (Sealed())
                return false;
            auto it = plans_.find(planName);
            if (it == plans_.end())
                return false;
            std::vector<std::uint32_t> parsed;
            error = ParsePlanUnitList(planName, "interrupt_spells", text, parsed, "spell ids");
            it->second.interruptSpells = std::move(parsed);
            return error.empty();
        }

        bool AddLeg(const std::string& planName, std::uint8_t leg, const std::string& name)
        {
            if (Sealed())
                return false;
            auto it = plans_.find(planName);
            if (it == plans_.end())
                return false;
            for (const PlanLeg& have : it->second.legs)
                if (have.leg == leg)
                    return false;
            it->second.legs.push_back(PlanLeg{leg, name});
            return true;
        }

        PlanStepRefusal AddStep(const std::string& planName, PlanStep step)
        {
            if (Sealed())
                return PlanStepRefusal::Sealed;
            auto it = plans_.find(planName);
            if (it == plans_.end())
                return PlanStepRefusal::UnknownPlan;
            PlanStepRefusal refusal = NormalizePlanStep(step);
            if (refusal != PlanStepRefusal::None)
                return refusal;
            // (plan, leg, seq) is the table's primary key; a set keeps the check O(1).
            if (!stepKeys_[planName].insert((static_cast<std::uint32_t>(step.leg) << 16) | step.seq).second)
                return PlanStepRefusal::Duplicate;
            it->second.steps.push_back(std::move(step));
            ++steps_;
            return PlanStepRefusal::None;
        }

        // Loading only: the never-skip flag on the boss steps of `entry` in the plan (a required boss whose gate stands
        // outside its own leg, or whose absence means the instance's own completion event failed). The row key is the
        // plan and the entry, so a plan re-export that renumbers the step keeps the flag. False before the seal, for an
        // unknown plan or entry, and when no boss step matches (a plan this world does not have).
        bool MarkBossEntryNoSkip(const std::string& planName, std::uint32_t entry)
        {
            if (Sealed() || !entry)
                return false;
            auto it = plans_.find(planName);
            if (it == plans_.end())
                return false;
            bool marked = false;
            for (PlanStep& step : it->second.steps)
                if (step.kind == PlanStepKind::Boss && step.entry == entry)
                {
                    step.flags |= kPlanFlagNoSkip;
                    step.flags &= ~kPlanFlagSkipUnreachable;
                    marked = true;
                }
            return marked;
        }

         // Loading only (the loader reads needs after steps): one ai_dungeon_leg_need row.
        // At most one row per (plan, leg, item); Door rows carry the key door
        // (pick at most 300, object required), other modes carry neither.
        PlanNeedRefusal AddLegNeed(const std::string& planName, PlanLegNeed need)
        {
            if (Sealed())
                return PlanNeedRefusal::Sealed;
            auto it = plans_.find(planName);
            if (it == plans_.end())
                return PlanNeedRefusal::UnknownPlan;
            if (need.item == 0)
                return PlanNeedRefusal::MissingItem;
            if (need.mode != LegNeedMode::Optional && need.mode != LegNeedMode::Door &&
                need.mode != LegNeedMode::Blocking)
                return PlanNeedRefusal::BadMode;
            if ((need.pick > 0 && need.mode != LegNeedMode::Door) || need.pick > 300)
                return PlanNeedRefusal::BadPick;
            if ((need.object > 0 && need.mode != LegNeedMode::Door) ||
                (need.mode == LegNeedMode::Door && need.object == 0))
                return PlanNeedRefusal::BadObject;
            bool legSeen = false;
            for (const PlanStep& step : it->second.steps)
                if (step.leg == need.leg)
                {
                    legSeen = true;
                    break;
                }
            if (!legSeen)
                return PlanNeedRefusal::NoSuchLeg;
            for (const PlanLegNeed& have : it->second.needs)
                if (have.leg == need.leg && have.item == need.item)
                    return PlanNeedRefusal::Duplicate;
            it->second.needs.push_back(std::move(need));
            return PlanNeedRefusal::None;
        }

        // Loading only (before the seal; `tactics` sealed): each boss step gets the subjects of the tactic rows keyed on
        // (the plan's map, the step's boss entry or one of its entries), once each (PlanStep::tacticEntries). Returns the
        // entries joined; nothing after the seal or with an unsealed tactic table.
        std::size_t JoinBossTactics(const BossTacticTable& tactics)
        {
            std::size_t joined = 0;
            if (Sealed() || !tactics.Sealed())
                return joined;
            for (auto& entry : plans_)
                for (PlanStep& step : entry.second.steps)
                {
                    if (step.kind != PlanStepKind::Boss)
                        continue;
                    std::vector<std::uint32_t> keys = step.entries;
                    keys.push_back(step.entry);
                    for (std::uint32_t boss : keys)
                    {
                        const std::vector<BossTacticRow>* rows = boss ? tactics.Rows(entry.second.map, boss) : nullptr;
                        if (!rows)
                            continue;
                        for (const BossTacticRow& row : *rows)
                        {
                            std::uint32_t const subject = TacticSubjectEntry(row);
                            if (subject && std::find(step.tacticEntries.begin(), step.tacticEntries.end(), subject) ==
                                    step.tacticEntries.end())
                            {
                                step.tacticEntries.push_back(subject);
                                ++joined;
                            }
                        }
                    }
                    // In entry order: a reload that reads the same rows in another order is no change (SamePlanStep).
                    std::sort(step.tacticEntries.begin(), step.tacticEntries.end());
                }
            return joined;
        }

        // Sorts every plan's steps into run order and opens the table to readers.
        void Seal()
        {
            if (Sealed())
                return;
            for (auto& entry : plans_)
            {
                std::vector<PlanStep>& steps = entry.second.steps;
                std::sort(steps.begin(), steps.end(), [](const PlanStep& a, const PlanStep& b)
                {
                    return a.leg != b.leg ? a.leg < b.leg : a.seq < b.seq;
                });
                // After the sort: a boss whose leg reaches a door or object step before its next fight step is never
                // waived (a reload reads the same rows into the same flags, so it is no change).
                MarkGatedBosses(steps);
                std::sort(entry.second.legs.begin(), entry.second.legs.end(),
                    [](const PlanLeg& a, const PlanLeg& b) { return a.leg < b.leg; });
                std::sort(entry.second.needs.begin(), entry.second.needs.end(),
                    [](const PlanLegNeed& a, const PlanLegNeed& b)
                    {
                        return a.leg != b.leg ? a.leg < b.leg : a.item < b.item;
                    });
                for (const PlanStep& step : steps)
                    if (step.kind == PlanStepKind::Boss && step.entry)
                        bossEntries_.insert(BossKey(entry.second.map, step.entry));
                // TBF #1032: a map whose plan flags a row as deep water (kPlanFlagSwimOk) is a map the swim mode serves.
                for (const PlanStep& step : steps)
                    if ((step.flags & kPlanFlagSwimOk) != 0)
                    {
                        swimMaps_.insert(entry.second.map);
                        break;
                    }
            }
            // Steps were sorted in place: a plan hash cached before the seal (unsorted) must not be served after it.
            DungeonPlanTableGeneration().fetch_add(1, std::memory_order_acq_rel);
            sealed_.store(true, std::memory_order_release);
        }

        bool Sealed() const { return sealed_.load(std::memory_order_acquire); }
        std::size_t PlanCount() const { return plans_.size(); }
        std::size_t StepCount() const { return steps_; }

        // The plan of that name (case-sensitive, as the names are lower case),
        // or null. Null before the seal.
        const DungeonPlan* Find(const std::string& name) const
        {
            if (!Sealed())
                return nullptr;
            auto it = plans_.find(name);
            return it == plans_.end() ? nullptr : &it->second;
        }

        // Loading only: every plan, sorted by name, for the data check that runs before the seal. Empty after the seal.
        std::vector<const DungeonPlan*> UnsealedPlans() const
        {
            std::vector<const DungeonPlan*> out;
            if (Sealed())
                return out;
            for (const auto& entry : plans_)
                out.push_back(&entry.second);
            std::sort(out.begin(), out.end(), [](const DungeonPlan* a, const DungeonPlan* b) { return a->name < b->name; });
            return out;
        }

        // Loading only: drop a plan the data check refused, with its step keys (the plan table the run never sees).
        // False after the seal or for an unknown name.
        bool RemovePlan(const std::string& name)
        {
            if (Sealed())
                return false;
            auto it = plans_.find(name);
            if (it == plans_.end())
                return false;
            steps_ -= it->second.steps.size();
            plans_.erase(it);
            stepKeys_.erase(name);
            return true;
        }

        // Every plan, sorted by name. Empty before the seal.
        std::vector<const DungeonPlan*> All() const
        {
            std::vector<const DungeonPlan*> out;
            if (!Sealed())
                return out;
            for (const auto& entry : plans_)
                out.push_back(&entry.second);
            std::sort(out.begin(), out.end(), [](const DungeonPlan* a, const DungeonPlan* b) { return a->name < b->name; });
            return out;
        }

        // Whether `plan` points into this table (a run's plan pointer after a
        // `.bot run reloadplans`: the reload keeps a replaced table alive while
        // a run still holds one of its plans, DungeonPlanReloadPolicy.h).
        bool Owns(const DungeonPlan* plan) const
        {
            if (!plan)
                return false;
            for (const auto& entry : plans_)
                if (&entry.second == plan)
                    return true;
            return false;
        }

        // TBF #1032: whether a plan on `map` carries a row with the deep-water flag (kPlanFlagSwimOk). False before the seal.
        // The swim mode (DungeonRun::SwimModeOn) is on for such a map whatever AiPlayerbot.DungeonRunSwim says: a flagged
        // row must never meet the dry liquid rule, and the breath watch that keeps the party alive in that water is part
        // of the same mode.
        bool MapHasSwimRows(std::uint32_t map) const
        {
            return Sealed() && swimMaps_.count(map) != 0;
        }

        // Called only for a table the world accepted (the startup load, a reload that committed), on the world thread: publishes
        // its swim maps for good (NoteSwimPlanMap: a new immutable snapshot carrying the earlier marks). A candidate table a
        // reload then refuses never marks a map.
        void PublishSwimMaps() const
        {
            if (!Sealed())
                return;
            for (std::uint32_t map : swimMaps_)
                NoteSwimPlanMap(map);
        }

        // The names of the plans on one map, sorted. Empty before the seal.
        std::vector<std::string> PlansOnMap(std::uint32_t map) const
        {
            std::vector<std::string> out;
            if (!Sealed())
                return out;
            for (const auto& entry : plans_)
                if (entry.second.map == map && !entry.second.steps.empty())
                    out.push_back(entry.first);
            std::sort(out.begin(), out.end());
            return out;
        }

        // Loading only: an `ai_dungeon_boss` row, a boss no boss step has to
        // name (one the plan skips, or the end of a scripted event). False after
        // the seal, for a zero map or entry, or for a (map, entry) already added
        // (the first row wins, as under the primary key).
        bool AddBoss(std::uint32_t map, std::uint32_t entry)
        {
            if (Sealed() || map == 0 || entry == 0)
                return false;
            return bossEntries_.insert(BossKey(map, entry)).second;
        }

        // The (map, entry) keys of the bosses: the rows plus, after the seal,
        // the boss steps' entries.
        std::size_t BossCount() const { return bossEntries_.size(); }

        // Whether a creature of `entry` on `map` is a boss: an `ai_dungeon_boss`
        // row, or the boss of a plan's boss step (its `entry`, not the adds of
        // its `entries`). The steps join at the seal; false before it.
        bool IsBossEntry(std::uint32_t map, std::uint32_t entry) const
        {
            if (!Sealed() || !entry)
                return false;
            return bossEntries_.count(BossKey(map, entry)) != 0;
        }

    private:
        static std::uint64_t BossKey(std::uint32_t map, std::uint32_t entry)
        {
            return (static_cast<std::uint64_t>(map) << 32) | entry;
        }

        std::unordered_set<std::uint64_t> bossEntries_;
        std::unordered_set<std::uint32_t> swimMaps_;   // maps with a swim-flagged row, set by the seal
        std::unordered_map<std::string, DungeonPlan> plans_;
        std::unordered_map<std::string, std::unordered_set<std::uint32_t>> stepKeys_;
        std::size_t steps_ = 0;
        std::atomic<bool> sealed_{false};
    };

    // The swim mode of a map (TBF #1032): AiPlayerbot.DungeonRunSwim, or a map whose plan flags a row as deep water (this table's,
    // or one an earlier accepted table had: SwimPlanMapNoted). Blackfathom Deeps' live run of 12-07 ran with the key at its
    // default 0: its flagged move at step 17 met the dry liquid rule ("crosses or ends in liquid") and the breath watch of the mode
    // was off, so a rogue drowned on each resume. A flagged row therefore turns the whole mode on for its map (move, legs, route
    // lowering, breath watch, revive rescue); a map with no flagged row follows the key alone, so the key off stays a no-op there.
    // The table form is for the loader and the tests; the map threads call PublishedSwimModeOn (no table read).
    inline bool SwimModeOn(bool knob, std::uint32_t map, const DungeonPlanTable& table)
    {
        return knob || SwimPlanMapNoted(map) || table.MapHasSwimRows(map);
    }

    // Distance in 3D.
    inline float PlanDistance(float ax, float ay, float az, float bx, float by, float bz)
    {
        float dx = ax - bx, dy = ay - by, dz = az - bz;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    // Whether a step is meant for a party of `team` (kPlanFlagAlliance or kPlanFlagHorde; 0 = unknown, everything is).
    // A pull or boss row is fought only for its team, and a gossip, open, use_item, use_on or wait_object row (a door
    // per team) is skipped for the other one. A step with neither team flag is for both.
    inline bool StepForTeam(const PlanStep& step, std::uint32_t team)
    {
        std::uint32_t const teams = step.flags & (kPlanFlagAlliance | kPlanFlagHorde);
        return teams == 0 || team == 0 || (teams & team) != 0;
    }

    // Whether a pull, boss or hold step owns a unit of `entry` standing at x,y,z: the step lists the entry (a hold's
    // `entry` is its done condition, instance data or object, not a unit) and the point lies in its radius.
    inline bool StepOwnsUnit(const PlanStep& step, std::uint32_t entry, float x, float y, float z)
    {
        if (step.kind != PlanStepKind::Pull && step.kind != PlanStepKind::Boss && step.kind != PlanStepKind::Hold)
            return false;
        bool listed = (step.kind != PlanStepKind::Hold && step.entry == entry) ||
            std::find(step.entries.begin(), step.entries.end(), entry) != step.entries.end();
        return listed && PlanDistance(x, y, z, step.x, step.y, step.z) <= step.radius;
    }

    // Whether a unit of `entry` standing at x,y,z belongs to a pull, boss or
    // hold step AFTER step index `from` (the run leader never pulls what a later
    // step owns: the plan's order says when it is fought; a hold owns its
    // event's units). A later step for the other team (StepForTeam) owns nothing.
    inline bool OwnedByLaterStep(const DungeonPlan& plan, std::size_t from, std::uint32_t entry,
        float x, float y, float z, std::uint32_t team = 0)
    {
        for (std::size_t i = from + 1; i < plan.steps.size(); ++i)
        {
            const PlanStep& step = plan.steps[i];
            if (!StepForTeam(step, team))
                continue;
            if (StepOwnsUnit(step, entry, x, y, z))
                return true;
        }
        return false;
    }

    // Whether a unit of `entry` standing at x,y,z belongs to any pull, boss or hold step of the plan other than step
    // index `self`, earlier or later (the pack-cleared gate leaves a residue unit where another step fights it).
    inline bool OwnedByOtherStep(const DungeonPlan& plan, std::size_t self, std::uint32_t entry,
        float x, float y, float z, std::uint32_t team = 0)
    {
        for (std::size_t i = 0; i < plan.steps.size(); ++i)
        {
            if (i == self)
                continue;
            const PlanStep& step = plan.steps[i];
            if (!StepForTeam(step, team))
                continue;
            if (StepOwnsUnit(step, entry, x, y, z))
                return true;
        }
        return false;
    }
    // Whether any gossip or quest step of the plan names `entry` (r36 shadowfang_keep
    // slotI: the walk back replayed step 1 and pulled Deathstalker Adamant
    // 3849, the friendly prisoner whose gossip opens the courtyard door; he
    // died and step 130's gossip could not be done, respawn 4 h 36 min). Only
    // gossip and quest steps: their entry is a creature entry (a quest's vendor too), while open/use_on name a
    // game object, use_item an item and ritual encounter data (other id
    // namespaces: a hostile creature sharing such a number must still be
    // pulled). The run leader never pulls such a unit as a hop unit: it is
    // a unit the plan talks to, not a pack unit.
    inline bool PlanNamesEventUnit(const DungeonPlan& plan, std::uint32_t entry)
    {
        for (const PlanStep& step : plan.steps)
        {
            if (step.kind == PlanStepKind::Quest)
            {
                if (step.entry == entry || step.vendor == entry)
                    return true;
                continue;
            }
            if (step.kind != PlanStepKind::Gossip)
                continue;
            if (step.entry == entry)
                return true;
        }
        return false;
    }

    // Moves that are more than maxYd from the move before them: a hop that long
    // can pass packs the plan does not name. The loader logs them (the exporter
    // should cut such a leg into via points).
    inline std::size_t CountLongHops(const DungeonPlan& plan, float maxYd)
    {
        std::size_t count = 0;
        const PlanStep* last = nullptr;
        for (const PlanStep& step : plan.steps)
        {
            if (step.kind != PlanStepKind::Move && step.kind != PlanStepKind::MoveDirect)
                continue;
            if (last && PlanDistance(last->x, last->y, last->z, step.x, step.y, step.z) > maxYd)
                ++count;
            last = &step;
        }
        return count;
    }
}
