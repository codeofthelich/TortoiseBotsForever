// Slice 6, package O6: the host's order queue as a CALL, for the run executor (run/TbRunOrders.cpp). `.tb order` (TbOrders.cpp) answers a command; the run
// leader's executor needs the same queue without a command line: it judges an order, asks every bot's pre-flight, queues, and later reads the bots' results
// (h3::LastOrder, TbH3.h). Defined in TbOrders.cpp with TORTOISEBOTS_SLICE1 only. World thread only.
#pragma once

#include "Define.h"
#include "ObjectGuid.h"

#include <cstddef>
#include <string>

class Player;

namespace TortoiseBots
{
namespace h3
{
// One queued order. Verbs: follow stay come attack pull endpull release (the `.tb order` verbs) and the run verbs
//   move-direct   x y z map [instance]: a straight MovePoint(generatePath=false) to the point, the stay position written there (the lead of a direct step);
//                 the executor refuses it when the bot is no longer in that Map instance. A direct step's follower (directJoin != DirectJoinNone) walks
//                 the lead bot's line instead: to the lead bot's spot first (Path on the navmesh, Straight straight there), then the straight line on to
//                 the point, or its own straight line (Own); it follows the lead bot again after the crossing
//   pullback      unit: `pullback my target`, the party hold, the tank's stay position written at its own spot (the pull anchor)
//   focus         unit: the skull on the unit for the whole fight, every bot attacks its skull target
//   rest          (none): drink / eat until full, out of combat
// `come` takes x y z map (an explicit spot). `fromRun`: the order is the run leader's, so its owner is the bot itself and the anchors of a pull hold are the
// tank's own spot, never the bound commander's (the commander may stand outside the instance).

// How a direct step's follower takes the lead bot's line (RemoteCommander::DirectJoin, kept as plain numbers here: this header stays light). Path and
// Straight walk to the launch (the lead bot's spot) first, then the straight line to the point; Own walks its own straight line to the point.
enum DirectFollowerJoin : uint8
{
    DirectJoinNone = 0,
    DirectJoinPath = 1,
    DirectJoinStraight = 2,
    DirectJoinOwn = 3,
};

struct OrderSpec
{
    std::string verb;
    std::string arg;
    ObjectGuid unit;
    ObjectGuid who;             // assist: the member whose victim the bot takes (the `.tb order assist` form)
    float x = 0, y = 0, z = 0;
    uint32 map = 0;
    uint32 instance = 0;        // move-direct: the Map instance the point was made in (0 = not recorded); two copies of a dungeon share the map id
    // move-direct: a direct step's follower crossing (see DirectFollowerJoin), and the launch it walks to first: the lead bot's spot on the navmesh.
    uint8 directJoin = DirectJoinNone;
    float launchX = 0, launchY = 0, launchZ = 0;
    bool placeMaintenance = false; // automatic walk-back or release, not a new player command
    bool fromRun = false;
    bool precisePoint = false; // come: the item circle is smaller than the stay arrival range
    bool disengage = false;     // come: a fall back. Stops the swing, the cast and the pet's attack, and holds the bot passive on the way.
    bool placed = false;        // come: a placement's own order (`.tb cmd place`). Only this one keeps the combat-time behaviour: no Reset mid-fight and no `stay` in the combat state.
    bool keepCombatStay = false; // come: keep `stay` in the combat state too (a combat-time walk that still needs the stay trigger, e.g. the fight-back member retreat)
    uint32 retreatRunId = 0;     // come: the fight-back member retreat's run id, step and pull generation (0: not a retreat)
    size_t retreatStep = size_t(-1);
    uint32 retreatGen = 0;       // DungeonRun::StandFightBackRetreatToken
    uint32 passiveToken = 0;    // come: a walk back carries its row's passive owner; it adds `passive` only while that token still owns the record (0: the fall back's own come)
    // come: the run's stand-pull tank walk back (DungeonRun::StandHoldWalkToken, #1016). At execution the order is dropped (`fail:cancelled`) when its hold is no
    // longer the run's live one, and the Reset it makes keeps the tank's pull handoff (current target, attack target, selection). 0: any other come.
    uint32 standHoldToken = 0;
    // come: the run's member recall walk (DungeonRun::StandHoldRecallToken). While that recall is live the member's hold keeps its combat
    // movement through the fight (TbOrders.cpp LiftRunHoldInFight); 0: any other come.
    uint32 recallToken = 0;
    uint32 standReturnToken = 0; // come/follow: the firing-stand return move's token (DungeonRun::StandReturnMoveToken); 0 = any other order
    // come: the tighter stay range this walk's order asked for (DungeonRun::WithStayRange; 0 = the follow range). The bot's stay walk judges arrival
    // by it for this order's stay point only (TortoiseBots::StayWalkSetRange).
    float stayRangeYd = 0.0f;
    uint32 losSerial = 0;       // the line-of-sight pull's move number (DungeonRun::Run::losMoveSerial): the hold this order places carries it
};

// Everything the queue could refuse later, asked now and changing nothing: engine present, the legacy actions the verb needs registered, queue not full,
// and for a unit verb the unit still valid (same map, alive, attackable, in pull reach). False with a refusal code and a reason (the `.tb order` codes:
// no-engine, queue-full, action-not-registered, no-party, no-pull-strategy, target-not-found, target-dead, not-attackable, too-far, no-entrance ...).
bool PreflightOrder(Player* bot, OrderSpec const& spec, std::string& code, std::string& detail);

// Preflight, then queue (the bot's engine runs it at its next tick). `seq` is the order's number for `h3::LastOrder`.
bool QueueOrder(Player* bot, OrderSpec const& spec, std::string& code, std::string& detail, uint32& seq);

// The line-of-sight pull ended: the holds its own move placed (the lead bot's and its stragglers', on that step, by that move's number) go with it —
// in a fight the stay goes now and the movement returns when the fight ends (SightHoldExit::PullEnd). A newer hold is left alone. The run that placed
// them names them, so only its own bots are touched and a repeated call after the release costs one lookup.
void ReleaseLosPullHold(uint32 runId);

// The line-of-sight pull's straggler hold (DoMove), applied there and then, never queued: every bot drains its own order queue, and a bot surfacing for
// breath holds all its orders back, so a queued hold could still be waiting while the tank walked toward the cover. The move asks Ready for every
// straggler before it applies any hold, so a refusal over one participant leaves no hold behind; Apply then places it. False, with the reason (the
// caller's own text), when the bot cannot take it now.
bool LosStragglerHoldReady(Player* bot, uint32 losSerial, std::string& why);
bool ApplyLosStragglerHold(Player* bot, uint32 losSerial, std::string& why);
// A hold this move placed goes back when the move is refused after it (a later placement, the batch's own): at once, in a fight too.
void ReleaseLosStragglerHold(Player* bot);
// A member leaving the run's party: the sight-pull hold that run placed on it goes with the binding, before the roster drops it (the run's own release
// could no longer find it afterwards, and the bot would stay parked where the pull put it). Only that run's sight hold, by its number; the movement it
// replaced comes back at once.
void ReleaseLosStragglerHoldOfRun(Player* bot, uint32 runId);
// The bot died: the sight hold does not outlive it, so a resurrected bot is not walked to a stay the pull left behind.
void ReleaseLosStragglerHoldOnDeath(Player* bot);

// What `.tb order` does right after it queues a verb (HandleOrder's own rule, TBF-B2): the Onyxia ground watch survives only the bot's own pull
// at its ground boss; any other queued order drops it (`onyxia::ForgetGround`), so a later pull is not still watched as the old one. A caller that
// queues the `.tb order` verbs without a command line (the ForeverLua provider) calls this at the same point the console does. World thread only.
void AfterOrderQueued(Player* bot, std::string const& verb, ObjectGuid unit);

// TBF-B2 (SPEC-forever-lua-bot-api.md section 7, item 4): the newest result word of an order by its sequence number, from the bounded
// per-order outcome ring TbOrders.cpp writes at every site that sets an order's result (`queued`, `ok`, `fail:<code>`,
// `pending:interrupt`, `fail:cancelled`). False when the ring holds no entry for it (0 = a synchronous verb has no sequence; a seq
// older than the ring's 4096 orders was dropped, and its ticket reads `fail:evicted` instead). The ForeverLua provider's outcomes()
// answers from it; world thread only.
bool OrderOutcome(uint32 seq, std::string& result);

// TBF-B2: a number from the queue's own counter for an order that answers in more than one step without being queued (a run stop that waits
// for the fight to end keeps its ticket open under it). A later PublishOrderOutcome gives it its terminal word; world thread only.
uint32 ReserveOrderSeq();

// The newest number the queue's counter has handed out (0 before the first order); reads only, never reserves one. The place command's
// cursor request compares a bot's last order against it (#383 review: a newer order wins over a late ping). World thread only.
uint32 LatestOrderSeq();

// TBF-B2: the terminal word of a sequence ReserveOrderSeq handed out, written to the same bounded ring OrderOutcome reads (and to the bot's
// transition ring when it still has one, exactly as a queued order's result is). World thread only.
void PublishOrderOutcome(ObjectGuid bot, uint32 seq, std::string const& verb, std::string const& result);

// TBF-B1 (review finding 7): the bot's per-bot order state goes with it at logout: the order record and its transition ring, and the
// accept and role-check wait clocks (the three maps the review found growing with every bot guid). Before the record goes, every sequence
// it still owed ends with one terminal word (`fail:logged-out`, or the errand's own finished word) through the same helper normal
// cancellation uses: the queued orders, the pending interrupt and the multi-tick errand. Called from BotMgr::OnPlayerLogout (while the
// bot's errands still exist).
void ForgetBotRecords(Player* bot);

// A bound bot's kit follows its binding (the commanded threat back-off, AiFactory.cpp:633-642): queues the `rekit` order,
// which a running engine rebuilds at its next tick. False with `code` when the bot has no running engine or its queue is
// full (a bot without an engine keeps the kit it has). World thread only.
bool QueueRekit(Player* bot, std::string& code, uint32* seq = nullptr);

// The two role calls the dungeon finder's fill needs, the same ones `.tb role` makes. `BotNaturalRoles` is the bot's own spec mask
// (ai::BotRoles from AiFactory::GetPlayerRoles; 0 for no bot). `SetBotRole` commits a role now: the stored role, the role map, the
// strategy snapshots and the kit rebuild, then `follow` of its master; a tank order on a class this slice gives no tank kit is
// refused (empty string = done, else the refusal code and detail, as `.tb role`). Its role is one held for a while: the bot's
// lasting role (the talent build's) is left as it is. World thread only.
uint8 BotNaturalRoles(Player* bot);
bool SetBotRole(Player* bot, uint8 role, std::string& code, std::string& detail);

// One role and/or spec write, the same one `.tb role` and `.tb spec` make. `roleSet` false leaves the stored role and the role map
// alone (a spec-only change); `specTab` -2 leaves the forced spec tab alone, -1 clears it, 0..2 forces that tab. A tank role is
// refused (`no-tank-kit`) for a class this slice gives no tank kit, and a tank bit already on the bot is cleared, as `.tb role` does.
// A bot with a running engine takes the change now: the strategy snapshots are invalidated, the kit is rebuilt from the new role and
// tab (the movement mode kept), and a changed forced tab refits the gear mode the bot was last geared in. A bot without an engine
// keeps the stored values for its first engine tick. A real player's character only stores the values (there is no bot kit to rebuild).
// `lasting` marks the bot's own role (a `.bot role` or `.tb role` order) and writes it to the lasting role as well
// (PlayerbotAIStorage::SetPlayerLastingRole), the one the talent build reads; a role a run, the dungeon finder or a group fill sets
// for a while (SetBotRole, RestoreBotRole) leaves it false. A role order and a protection-tab
// spec order settle each other, so the one written last wins (slice::spec::SettleRoleSpecOrder): a `.tb spec` of the protection tree is a
// tank order, the bot's own dps or healer role order drops a stored protection tab the same write does not name, and a spec order onto
// another tree writes that tree's role. Empty code = done, else the refusal code and detail.
// World thread only.
struct RoleSpecWrite
{
    bool roleSet = false;
    uint8 role = 0;
    int8 specTab = -2;
    bool lasting = false;
};
bool ApplyRoleSpec(Player* bot, RoleSpecWrite const& write, bool& engineNow, std::string& code, std::string& detail);

// #1029: whether a dungeon run, a group fill, the dungeon finder or a server-formed crew holds this bot's role right now. World thread only.
bool RoleHeldByFeature(Player* bot);

// Issue #331: puts a role a run start set back, also when the bot is offline or has no engine. A bot in the world with an engine takes
// the role now (SetBotRole: the stored role, the role map, the kit, `follow`), `how` = "engine"; without one the stored role and the role
// map are written by guid and the kit follows at the bot's next engine tick (the BeforeEngineTick rule), `how` = "stored". No DB access.
// World thread only.
bool RestoreBotRole(ObjectGuid guid, uint8 role, std::string& how);

// R6 (review item 1): the run's cancel. `CancelRunOrders` removes the orders the run's executor queued for this bot (OrderSpec::fromRun) and have not run yet
// (a hand-typed `.tb order` stays); the bot's last result becomes `fail:cancelled`. Returns how many. `EndRunPull` ends a pull the run started on this bot: the
// pull strategy's "end pull" (tank) and the bot's own pull join window / hold (every member), so no pull hold or pullback return outlives the run.
// Both are safe on a bot with no queue, no engine or no pull. World thread only.
uint32 CancelRunOrders(ObjectGuid bot);
void EndRunPull(Player* bot);

// Automatic placement movement must not undo a successful guard. World thread only.
uint32 CancelPlaceWalkBackOrders(ObjectGuid bot);
// Unlike LastOrder, automatic walk-backs/releases cannot hide a newer explicit order.
uint32 LastCommandSeq(ObjectGuid bot);

// Issue #15: clears the stay a `place`/`fall back` `come` order wrote, but only while that order (by `seq`) is still the bot's last one and it was a
// `come`, and only while the stay on the bot is still the row's own point on its own map (`x,y,z,map`): a bot whose commander changed is left to its
// new master, a newer stay is left alone, and no order is ever queued. Safe with no engine.
bool ReleasePlaceStay(Player* bot, uint32 seq, float x, float y, float z, uint32 map);

// Issue #15: a fall back's `come` holds the bot passive so it stops fighting on the way. Releases that passivity (and the combat-state stay) once
// the bot reaches its fall-back spot, but only while the fall-back order (by `seq`) is still its last one. Safe with no engine.
bool ReleasePlaceDisengage(Player* bot, uint32 seq);

// Issue #15 F1: drops the emergency `passive` of the fall back's own `come` (by `seq`), whatever order owns the bot now, and only while no newer
// order that sets `passive` itself is the bot's last one: `hold`, `flee` and an owner's `+passive` keep their own, so a fleeing bot never starts
// fighting again. A passive the fall back did not set (the owner's, a hold's, a flee's) is never touched; the row's own walk-back `come` carries
// the record. Returns true when the row has no passive record left to serve (released, or never the row's), i.e. the row may stop disengaging;
// false only with no engine (a bot that is away). Safe with no engine.
bool ReleasePlacePassive(Player* bot, uint32 seq);

// Issue #15: an `attack`/`pull`/`pullback`/`resume` ended a fall back. Drops the emergency `passive` and `stay` ONLY while the stay position still
// is the row's spot (the placement's own), so a movement order that wrote its own stay is never touched. Never queues an order. Safe with no engine.
bool ReleasePlaceHold(Player* bot, float x, float y, float z);

// R6 (review item 5): registers (on) or drops (off) a run's leader: while registered, the bot's engine hook keeps it from following its commander when it is out of
// combat with no pull under way (it holds on `stay` where it stands). The run calls it at start and at its end.
void HoldRunLead(ObjectGuid bot, bool on);
}
}
