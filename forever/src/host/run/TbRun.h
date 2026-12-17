// Slice 5, host package H5: the run header (forever/docs/RUN-S5-H-NOTES.md; spec FOREVER-RUN-S5S6-SPEC.md section 4.5).
//
// One RunRec per run, keyed by the leader's guid: who leads, which plan, how far it is (the Turtle `DungeonRun::Run`, runtime/DungeonRunPolicy.h, is the
// progress), the counters and a ring of the last 1024 events. In S5 NOTHING creates or ticks a run but the selftest: the S6 glue (`.tb run start`, the 1 Hz
// tick) does, and writes the same records this file builds (`run`, `event`). Compiled with TORTOISEBOTS_SLICE1 only.
//
// Threading: world thread only (a command, or the engine tick in OnBeforeMapsUpdate): plain data, no lock.
#pragma once

#include "host/TbH3.h"
#include "host/run/TbRunGatherPure.h"
#include "host/run/TbRunRecoverPure.h"
#include "host/run/TbRunStopPure.h"
#include "host/run/TbRunHooks.h"
#include "ai/playerbot/policy/dungeon/TankStillPolicy.h"
#include "ai/playerbot/policy/dungeon/ReviveWaterPolicy.h"
#include "runtime/DungeonRunTypes.h"
#include "runtime/PlayerLedTypes.h"

#include "ObjectGuid.h"

#include <deque>
#include <map>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

namespace TortoiseBots
{
namespace run
{
constexpr size_t kEventRing = 1024;   // a 63-minute run overflowed 200 events; `events since=` names the oldest seq kept

// One entry of a run's event ring (`.tb run events`): kind = start | step | pull | cc | cc-clear | gather-wait | fight-end | hold | rest | death | wipe | revive | pause | resume | done | stop | self-recover | self-recover-stop | off-map | interrupt | skip-refused | too-far-leg | wipe-return-refused | bag-clear | replan | event-hp, and since
// slice 9 (package C9) open | object | loot | item | clear (a task or a wait step of the plan ended: `unit` = the object's or boss's entry, `why` = what it saw).
// `step`, `leg` and `unit` are -1 when the event has none (the record then omits the key: an unknown number is never written as a number).
struct RunEvent
{
    uint32 seq = 0;             // 1, 2, 3 ... per run
    uint32 tMs = 0;             // milliseconds since the run started
    std::string kind;
    int32 step = -1;
    int32 leg = -1;
    int32 unit = -1;            // a creature entry
    std::string why;            // empty when there is none
};

// #805 (owner decision, option b): a `.tb run stop` ends the RUN at once, also in a fight (state stopped, no new order). Only the party release (the `stay`
// orders, the lead's hold, the roles and bindings, the run's pull and cc cleanup) waits for the fight to end, at most this long (R6 item 6: a stuck combat flag
// must not keep the bots held for good); the fight itself is never interrupted. TbRunStopPure.h carries the policy and its test.
constexpr uint32 kReleasePendingMaxMs = stoppolicy::kReleaseMaxMs;

// One place the run summary reports besides counts: milliseconds since the run started, the position, and the role
// ("" when it was not known). At most kMaxSummarySpots of each list are kept.
struct RunSpot
{
    uint32 tMs = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    std::string role;
};
constexpr size_t kMaxSummarySpots = 200;

struct RunRec
{
    // #1045: the dead members the policy's far-body rescue owns after this tick (DungeonRun::FarRescueOwned on the tick's own facts):
    // the glue's `revive party` leaves exactly these bodies down (DoReviveParty), so one rule decides both. Set every tick.
    std::vector<std::string> farRescueOwned;
    // The dead whose bodies a live, unpulled pack holds (Run::rezBodyHeld: the policy's read of the bodies this tick): the glue's
    // `revive party` leaves them down and a resurrection offered to one of them is declined (TbOrders.cpp BeforeEngineTick), so no
    // revive raises a member into the pack that would kill it again. Set every tick.
    std::vector<std::string> rezBodyHeld;
    ObjectGuid leader;
    std::string leaderName;
    std::string planName;
    // Issue #139 (opt-in, `.tb run start <tank> <plan> lead=player`): a non-empty `commander` is the player who leads the party and walks; `leader` above
    // is then the tank bot (the run's pulls and facts read it), every other bot keeps the player as its commander and follows him, and `pl` is the
    // Turtle player-led state (runtime/PlayerLedPolicy.h). Empty: the default, a bot-led run (decision D1).
    ObjectGuid commander;
    std::string commanderName;
    PlayerLed::State pl;
    // #351: a raid run (AiPlayerbot.DungeonRunRaid at its start, a raid group on a raid map). Read once, at the start: a group the core
    // turned back into a party mid-run reads the party rules again (the facts test the group, not this flag alone).
    bool raid = false;
    DungeonRun::Run run;        // the Turtle run: state Running|Paused|Done, phase Begin..Hold, the step index, the note
    // The current row's own units as full guids: the units its fight took (DungeonRun::Run::stepOwnFought) and the pack its
    // pull took (Run::joinerPack), published on the world thread by every facts read and again after each policy tick
    // (TortoiseBots::run::PublishChaseRowOwn). The map threads' chase veto compares a live target's guid against it, since both
    // records keep the read's handles, which a map thread cannot resolve. The records alone, no unit state read and no lookup
    // budget: empty between steps and out of the row's records.
    std::unordered_set<ObjectGuid> chaseRowOwn;
    uint32 startedMs = 0;       // GameTime::GetGameTimeMS() at the start
    uint32 runId = 0;           // TBF-B1 review finding 3: a monotonic id per record (Create assigns it). The provider's run cursor
                                // keys on it: the start clock is cached per world tick, so a stop + restart in one tick kept the
                                // same clock and the new run's events looked old.
    uint32 endedMs = 0;         // the same clock when the run stopped or finished; 0 while it goes on (elapsed= stops there)
    uint32 pauses = 0, deaths = 0, wipes = 0;
    uint32 eventSeq = 0;        // the seq of the newest event (0: none yet)
    bool stopped = false;       // `.tb run stop` took effect (the run's own state stays what it was)
    std::string stopReason;
    std::deque<RunEvent> events;                    // capped at kEventRing, oldest dropped
    // The state of each plan boss the run KNOWS: entry -> dead. Only the S6 glue sets an entry (from the boss creature it read), so an entry that was
    // never read is not in the map and the `boss=` list does not name it: a boss is never reported alive by default.
    std::map<uint32, bool> bossDead;
    // When each boss was first read dead, in ms since the run started (the summary's killed_at_s), and where the
    // party fell (the summary's wipe and death spots).
    std::map<uint32, uint32> bossKilledMs;
    std::vector<RunSpot> wipeSpots, deathSpots;

    // ---- S6 (package C6): what the tick keeps between its 1 Hz runs. Plain data and guids only: no Player, Unit or Map pointer is kept across ticks. ----
    // A member's host master and whether it was commanded (`.tb master`) before the run bound it to the tank (decision D1); `.tb run stop` and the end of the
    // run put it back. Only members of the leader's party are in it (the leader itself is never rebound).
    struct Binding
    {
        ObjectGuid master;              // BotMgr's host master before the run (empty: none)
        bool commanded = false;         // h3::CommanderGuid was set (then it named `master`)
    };
    std::map<ObjectGuid, Binding> bound;
    std::map<ObjectGuid, uint32> orderSeen;     // member (and the leader) -> the `.tb order` seq the run last saw: a newer seq is an order from outside
    uint32 lastTickMs = 0;                       // GameTime::GetGameTimeMS() of the last tick (the dt the policy is given)
    uint32 ticks = 0;
    bool releasePending = false;                 // #805: the run has ended in a fight, its party release (stay, hold, roles, bindings, cleanup) waits for the fight to end
    uint32 releasePendingSinceMs = 0;            // the clock of that stop; kReleasePendingMaxMs later the release runs whatever the fight does
    uint8 stopDropPasses = stoppolicy::kStopDropPasses;   // #879: the combat-drop passes since the run ended (kStopDropPasses: none pending); a deferred stop starts it at 0
    uint32 stopDropNextMs = 0;                   // #879: the clock of that next pass (the stop's own runs at once, then kStopDropRecheckMs on)
    stoppolicy::LeadWatch leadWatch;             // #805: how long the lead bot could not be read / has been dead (TbRunStopPure.h)
    uint32 instanceId = 0;                       // R6 (review item 4): the leader's instance of the plan's map at the start; the lead in another instance ends the run
    std::string pauseCode;                       // the machine word of the next pause event's `why=` (outside-order, player-in-group, lead-off-map, command, bags-full, loot-method); empty: the run's own note
    bool pausedForPlayer = false;                // the system run's join flag (SystemRun::JoinFlagAfterScan)
    ObjectGuid bindingPlayer;                    // a bot-led run started on a player's binding: that player (the lead bot's commander at the start)
    bool bindingPlayerInParty = false;           // he was a member of the party when it was last read (TbRunPartyPlayersPure.h BindingEnded)
    // What the last tick saw, to name the events (start .. stop) of the next one.
    bool seenInit = false;
    DungeonRun::State seenState = DungeonRun::State::Running;
    DungeonRun::Phase seenPhase = DungeonRun::Phase::Begin;
    size_t seenStep = 0;
    std::string seenHold;                        // the step hold the last `hold` event named (DungeonRun::StepHoldText); empty: none
    size_t seenHoldStep = 0;                     // ... and the step it held
    bool seenCombat = false;
    DungeonRun::Run::FightShape observedFight; // bounded host fallback if regroup preempts the policy fight end
    bool clawbertEatCast = false;
    bool clawbertEatLogged = false;
    // A fight-end event the kill grace still holds: its line goes out when the grace ends, so a kill that lands a
    // second after the fight is in it (Run::fightGraceOn).
    bool fightEndPending = false;
    std::string fightEndWhy;
    bool seenWipe = false;
    std::set<std::string> seenDead;             // #809: the members whose current death is counted; an absent member keeps its mark
    std::set<std::string> seenAbsent;           // #809: the members really out of the world, the connected only between maps left out (a 'left' event is written once per absence)
    gather::Extension gatherExt;                 // G8: the regroup gather's bounded extensions at the current step (TbRunGatherPure.h)
    recover::State recover;                     // proof-1 B: the self-recover after "regroups did not hold" pauses, per step and per run (TbRunRecoverPure.h)
    // The stand-hold stall a tank's reach queued between ticks (NoteStandPullHold): the run's own tick reads it after the policy
    // refreshed the leash's clocks with that tick's damage and engaged units, so the report is decided on current evidence and
    // never on the read that queued it.
    struct StandHoldStallReport
    {
        bool read = false;
        ObjectGuid tank;
        ObjectGuid target;
        ObjectGuid blocker; // the idle unit the walk was held by: read again on the tick, since a patrol walks off the unit's spot
        size_t step = size_t(-1);
        uint32 stepPass = 0;
    };
    StandHoldStallReport standHoldStall;
    ai::stall::TankStillWatch tankStill;        // [tank_still]: where the tank stopped and when it last said why (TankStillPolicy.h)
    // G8 (review): the bots the run's own `cc` orders marked, name -> mark. Run::ccHolds does not survive a step advance, a resume or a regroup
    // (DungeonRun::ResetStep clears it) and the bots' `rti cc` / `run cc family` do: this is what ClearRunCc resets at the run's end, moving an entry it
    // could not settle to the pending retry (DropPendingCc/RetryPendingCc).
    std::map<std::string, std::string> ccOwned;
    size_t pullChecked = size_t(-1);             // the pull step whose unit rows were counted (StepMatchedMembers), and the pass it was counted on
    uint32 pullCheckedPass = 0;
    // #313 (c): the members last seen alive off the plan's map (one `off-map` event per sighting): the datum a live run needs
    // to explain bots leaving the instance.
    std::set<std::string> offPlanSeen;
    size_t wadeLoggedStep = size_t(-1);          // the step whose wet wade hop was logged (one line per wet hop, not per order)
    size_t swimLoggedStep = size_t(-1);          // the step whose swum route or refusal named the liquid it read (one line per step)
    // A revived member still walking back that is stuck on its way (in water or not): its distance to the lead when the stall window opened and
    // since when (ReviveWaterPolicy.h), so the run can put it beside the lead instead of waiting for the regroup's gather pause.
    std::map<ObjectGuid, ai::revwater::Watch> reviveStuck;
    // Revived members the run put beside the lead because their run-back walk was refused `unreachable`, and when: the gather
    // does not pause on one while its teleport is in flight (bounded by kReviveTeleportPendingMs).
    std::map<ObjectGuid, uint32> revivePending;
    // The last "run-back refused, teleport held back" note per member (ai::revwater::kBlockedNoteMs apart), so a refusal with no
    // teleport says which condition held it without a line per refused order.
    std::map<ObjectGuid, uint32> reviveRefusedNoteMs;
    // The last hold note a pending revive teleport wrote (gather::kHoldNoteMs): the gather's hold is a record, not a per-tick line.
    uint32 reviveHoldNoteMs = 0;
    // The run clock (Run::runMs) of the last `event-hp` event: an escort event's NPC health is logged every
    // kEscortHpEventMs, so a live run shows its damage curve. 0 = none logged yet.
    uint32 escortHpNoteMs = 0;
    // The game time of the last `combat-drop` event (a held unit's combat dropped): one line per kCombatDropRepeatMs
    // while the same fight is dropped, so a live run says which unit the drop was for.
    uint32 combatDropNoteMs = 0;
    // The game time of the last refused loot-method restore log: one line per kLootRestoreRefusedLogMs while a
    // paused run retries the restore every observation.
    uint32 lootRestoreRefusedLogMs = 0;

    // ---- S9 (package C9): what the run keys and the step-end events read. Plain data from the last tick's facts: the facts the policy decided on. ----
    std::string carrier;                         // the bot a loot / open / use_item step goes to (empty on any other step)
    std::string itemKey;                         // the step's item and whether the carrier holds it ("5397:held" | "5397:missing"; empty: the step has no item)
    std::string objKey;                          // the object the step waits on or opens: "<entry>:<ready|active|active_alt|none>" (empty on any other step)
    size_t preStep = size_t(-1);                 // the step the next fields were read for (the tick that ends a step read them before it decided)
    int preObjState = -1;                        // wait_object: Facts::objectState (-1 not found)
    uint32 preClearNear = 0;                     // wait_clear: hostiles within the radius
    bool preHasItem = false;                    // loot: the carrier, or a party bot, holds the step's item
    std::string preHolder;                       // ... the first bot that does

    // ---- item-leg skip (AiPlayerbot.DungeonRunGiveItems): the item instances the run created for its bots, taken back at the end,
    // when a bot leaves the party and when a real player joins. `giveRun`: the run hands items out (a bot-only party at the start,
    // or AiPlayerbot.DungeonRunBotKeysForPlayers = 1). One entry per bot: the entry and the exact instance the run created.
    struct GivenItem
    {
        uint32 item = 0;
        uint32 itemGuid = 0;
    };
    std::map<ObjectGuid, std::vector<GivenItem>> given;
    bool giveRun = false;
    std::set<ObjectGuid> bagsFullLogged;        // a bot whose bags refused a needed item: one note per run

    // #331: the roles this run's start set (named tank -> tank, other automatic tanks -> dps), put back at the run's end.
    struct RoleChange { ObjectGuid guid; std::string name; uint8 previous = 0; uint8 set = 0; };
    std::vector<RoleChange> roleChanges;
    // #351: each member's last known raid role, by guid, kept while its slot is in the roster: a member out of the world has no Player to ask, and an
    // absent healer must still count into the raid's core-down test. Rebuilt each raid tick from the members in the world (a role changed mid-run is
    // picked up there).
    struct RaidRole { bool tank = false; bool healer = false; };
    std::map<ObjectGuid, RaidRole> raidRoles;
};

inline bool IsPlayerLed(RunRec const& rec) { return !rec.commander.IsEmpty(); }

// The run table. `Create` fails (null) when the leader already has a run; the Turtle run is started on the plan at step 0.
// `captureTicks` begins the decision capture for this run (#307). A player-led run passes false: its driver is the
// player's walk, the capture records the policy's ticks, and an empty capture folder would only be a read path that
// answers with no rows.
RunRec* Find(ObjectGuid leader);
// A leader or bound member of a run whose live read let its whole fight go (DungeonRun::CombatLetGo): the setup
// teleport and summon paths read its combat flag as quiet.
bool CombatLetGoFor(ObjectGuid bot);
RunRec* Create(ObjectGuid leader, std::string const& leaderName, ai::DungeonPlan const* plan, uint32 nowMs, size_t fromStep = 0,
    bool captureTicks = true);
bool Remove(ObjectGuid leader);
std::vector<RunRec*> All();                         // by leader name

// TBF-B2: the loaded plan `typed` names, with the lookup `.tb run start` makes (the exact name, then lower case). Null when the name
// is no plan of the table. The ForeverLua provider's `startrun` order uses it before run::StartRun.
ai::DungeonPlan const* FindPlan(ai::DungeonPlanTable const& table, std::string const& typed);

// One listener for a run that ends (Finish is its only writer of endedMs): the dashboard feed copies what it needs while the record is
// whole, because a later `.tb run start` removes it before the next world tick. Null when nothing is installed; a refused start calls it
// never. The listener must not keep the record or a Player pointer.
using EndListener = void (*)(RunRec const&);
void SetEndListener(EndListener listener);

// TBF-B1 review finding 3: one listener for a record that is about to be REMOVED (a restart replaced it before the next tick, or its
// leader left the world). Remove calls it while the record is whole, so the provider can take the events nobody read yet: a stop and
// a restart in the same tick lose nothing. It must not keep the record either.
using FlushListener = void (*)(RunRec const&);
void SetFlushListener(FlushListener listener);

// Appends an event (the ring drops the oldest past kEventRing) and returns its seq. `tMs` is taken from `nowMs` and the run's start.
uint32 AddEvent(RunRec& rec, uint32 nowMs, std::string kind, int32 step = -1, int32 leg = -1, int32 unit = -1, std::string why = {});

// S9 (C9): a task or wait step of the run ended; an event of `kind` (open | object | loot | item | clear) with the entry it was about and what was seen. It
// is written into the ring and the server log like every run event, on the run's current step.
void NoteTaskEvent(RunRec& rec, uint32 nowMs, char const* kind, int32 unit, std::string const& why);

// `.tb run replan`: the one `replan` event of a run restarted on reloaded plan rows, written on the NEW record at the step it restarted at (its
// `why` names the change count and the step).
void NoteReplan(RunRec& rec, uint32 nowMs, int32 step, std::string const& why);

// running | paused | done (the Turtle run's state), or stopped when `stopped` is set.
std::string StateName(RunRec const& rec);

// ---- S6 (package C6): the tick, the binding and the commands' logic (the `.tb run` handlers in TbRunCommands.cpp only parse and write replies) ----
// `Update` is called once per world tick from OnBeforeMapsUpdate (TbRunHooks.h); it retries the cc teardown an ended run left pending and runs every live run
// once per second. Cost of one run tick: one `ReadFacts` (F6: at most a few path queries and grid scans, 2-3 us in the pure half), one `DungeonRun::Tick`,
// at most ONE order through the executor, and a handful of map lookups; `TickTotals` says what it measured.
struct TickTotals
{
    uint64 ticks = 0;           // run ticks since boot
    uint64 totalUs = 0;         // wall clock of all of them
    uint32 maxUs = 0;           // the worst one
};
TickTotals const& TickCost();

bool Ended(RunRec const& rec);                          // the run is done or stopped (it stays in the table for `status` and `events` until a new start or its leader's logout)

// Issue #313 (c): the bot is the leader or a bound member of a run that has not ended. The host's lease answer reads it: a run's
// member keeps the Dungeon lease the abandoned-instance sweep exempts, even while its commander entry is missing.
bool LiveRunMember(ObjectGuid bot);

// G8 (review): a run's cc mark that its teardown could not take back (the bot out of the world, no engine, a read-back that did not take) is retried every
// world tick until it settles. A newer accepted `cc` / `cc clear` for the bot drops its pending entry first (that order takes the bot over).
void DropPendingCc(std::string const& botName);

struct StartOutcome
{
    std::string code;           // empty = started; else not-bot not-leader group-raid group-bg group-too-large raid-map mixed-faction player-in-group player-away not-tank no-engine wrong-map too-far already-running not-commanded bind-failed no-plan bags loot-method requirement
    std::string detail;
    std::string warn;           // item-leg skip: what the run needs and the party does not carry (empty: nothing)
    RunRec* rec = nullptr;
};
// Checks the party and starts the run (binds every other member to the leader). Nothing changes when a code is returned.
// `fromStep` (`.tb run start <leader> <plan> from step N|leg L`): a placed start; the run begins at that plan index and a walk back never goes before it.
// `untilStep`/`untilText` (`.tb run start ... until boss|step N|leg L`, resolved by PreflightStart): the step the run stops before.
StartOutcome StartRun(Player* leader, ai::DungeonPlan const* plan, uint32 nowMs, size_t fromStep = 0, size_t untilStep = size_t(-1),
    std::string const& untilText = {});

// Issue #139: the opt-in player-led start. `commander` is the player who typed `lead=player` (he leads the party), `tank` the bot named on the command.
// Nothing is bound (every bot of the party is commanded by the player already, `not-commanded` otherwise); nothing changes when a code is returned.
// Codes: those of StartRun, plus disabled commander-is-bot not-grouped raid not-leader group-bound no-bots group-too-large not-controllable not-live
// bot-bound tank-not-in-party tank-not-bot no-tank not-commanded.
StartOutcome StartPlayerLedRun(Player* commander, Player* tank, ai::DungeonPlan const* plan, uint32 nowMs);

struct StopOutcome
{
    std::string code;           // empty = accepted; else not-running
    std::string detail;
    bool pending = false;       // a fight is going on: the stop takes effect when it ends
    uint32 stayed = 0;          // members the executor accepted a `stay` for (0 while the run is pending)
};
StopOutcome StopRun(RunRec& rec, uint32 nowMs, std::string const& reason);

struct StateOutcome
{
    std::string code;           // empty = done; else not-running | not-paused | stopping | player-in-group | refused
    std::string detail;
};
StateOutcome PauseRun(RunRec& rec, uint32 nowMs);
StateOutcome ResumeRun(RunRec& rec, uint32 nowMs);

// `.tb run skip` / `.bot run skip` (the Turtle `Skip`): leaves the current step out and goes on from a pause too. A player-led run
// with no step picked leaves out the open pack or boss nearest `commander` (PlayerLed::SkipNearest); with one picked, and for every
// bot-led run, the run's own current step is skipped. Empty code = skipped; else done | state | stopping.
struct SkipOutcome
{
    std::string code;
    std::string detail;
};
SkipOutcome SkipRun(RunRec& rec, uint32 nowMs, Player* commander = nullptr);

// The one preflight of `.tb run start` and of the ForeverLua provider's `startrun`. A script acts with the server console's authority:
// it passes a null handler (no sender), so every player-only rule below passes exactly as it does for the console, while every check
// the console still makes is made here once and answers the console's code. `leader` is resolved by the caller (the command by name,
// the provider by guid, both in the world), so an absent or non-bot leader is the same `not-bot` refusal for both. Nothing changes when
// a code is returned; on success the plan and the placed start step are filled in.
struct StartPreflight
{
    std::string code;   // empty = may start; else not-bot not-loaded no-plan no-step, or the access rule's own code (foreign-bot, foreign-lead, ...)
    std::string detail;
    ai::DungeonPlan const* plan = nullptr;
    size_t fromStep = 0;
    size_t untilStep = size_t(-1);   // the step the run stops before (`.tb run start ... until`), size_t(-1) = none
    std::string untilText;           // the clause as typed ("until boss")
};
StartPreflight PreflightStart(ChatHandler* handler, Player* leader, std::string const& leaderLabel, std::string const& planName,
                              DungeonRun::StartFrom from, std::string const& fromValue,
                              DungeonRun::UntilArgs const& until = DungeonRun::UntilArgs());

// The one preflight of `.tb run stop|pause|resume` and of the provider's `stoprun`/`pauserun`/`resumerun`: the run (`rec` null = no-run;
// the command looks it up by the leader's name, the provider by the leader's guid) and the access rule `.tb run` applies to its leader.
// Null handler = the console, or a script: the player-only rule passes. `code` empty = the verb may act on `rec`.
bool PreflightRunControl(ChatHandler* handler, RunRec* rec, std::string const& leaderLabel, std::string& code, std::string& detail);

// `.tb run replan` after PreflightRunControl: the run's own reasons not to swap its plan rows and restart it (TbRunReplanPure.h holds the order
// and the codes: no-run player-led in-combat plan-shared). Empty `code` = may. Nothing is read of the world but the party's fight flags.
struct ReplanPreflight
{
    std::string code;
    std::string detail;
    // The leader of another live run (`.tb plan reload`'s unit table is shared): the swap must install the rows already in place, or that run's
    // packs and wait guards change under it. Empty = no other run is live.
    std::string unitKeeper;
};
ReplanPreflight PreflightReplan(RunRec* rec);

// The `run` record of `.tb run status` (S6) and of the selftest, and the `event` record of `.tb run events`.
h3::Rec RunRecord(RunRec const& rec, uint32 nowMs);
h3::Rec EventRecord(RunEvent const& event);

// Ticket #307: the decision capture's key for a run (the leader's one-64-bit
// guid key, the same one Begin/BeforeTick/AfterTick/End use), so
// `.tb run decisions` reads the capture the run's tick writes.
std::uint64_t CaptureKey(ObjectGuid leader);
}
}
