// Slice 3, host package H3: the orders (`.tb order`, `.tb role`, `.tb master`) and the engine hooks behind them.
// Design: forever/docs/SLICE3-H-NOTES.md; the reply grammar: forever/docs/TB-COMMANDS.md.
//
// An order is validated and QUEUED by the command (which answers at once), and run by BeforeEngineTick, which engine::Tick
// (TbEngineBrain.cpp) calls right before the bot's UpdateAI: the legacy ACTION is called by its key through
// PlayerbotAI::DoSpecificAction (PlayerbotAI.h:466), never PlayerbotAI::HandleCommand (spec D1). Both the command and the tick run on the
// world thread (TbH3.h), so the queue is plain data. The outcome of an order is kept per bot and shown by `.tb state` (ord=<seq>:<result>).
#include "host/TbCoreGlue.h"
#include "host/TbH3.h"
#include "host/TbHostAuction.h"
#include "host/TbHostProfession.h"
#include "host/TbHostTaxi.h"
#include "host/TbHostTown.h"
#include "host/TbHostTransport.h"
#include "host/TbGuidKey.h"  // #1116 f2: the guarded-walk table's key for a bot's guid
#include "host/TbIgnore.h"   // I13: explicit orders take a listed mob off the commander's ignore list
#include "host/TbHostDowntime.h"     // an accepted order ends a downtime errand window
#include "host/TbHostRitualFill.h"   // #14: an explicit movement order ends a named-use hold
#include "host/TbHostLfgFill.h"      // #1029: the fill's claims hold a bot's role (FillHoldsBot)
#include "host/TbHostGroupFinder.h"  // #1029: a live bot-led listing holds its members' role (ListingHoldsBot)
#include "host/TbHostBotLfg.h"       // #1029: the server-formed crews hold their members' role (IsCrewMember)
#include "playerbot/MovementModePolicy.h"   // kMovementModeStrategies: the movement mode a sight pull's straggler hold replaces
#include "playerbot/policy/combat/MealSleepPolicy.h"
#include "playerbot/policy/profession/ProfessionPickPolicy.h"
#include "host/TbOnyxiaGround.h"
#include "MiscPackets.h"
#include "TbBotMgr.h"
#include "host/TbEngineBrain.h"
#include "host/TbAutogear.h"
#include "host/TbAutoFood.h"
#include "host/TbAutoFoodPure.h"
#include "host/TbTalents.h"   // #927: a spec word re-spends the talents (talents::RespecForSpec)
#include "host/TbOrdersApi.h"
#include "host/TbLuaBotsOrdersPure.h"
#include "host/TbOrderQueuePure.h"
#include "host/TbOrderRingPure.h"
#include "host/TbOrderOutcomePure.h"
#include "host/TbOrderFailTextPure.h"   // #1300: the player is told why an order failed
#include "host/TbAddonChannel.h"
#include "Chat.h"
#include "host/TbPullJoinPure.h"
#include "host/TbTactics.h"
#include "host/TbTacticsPure.h"
#include "host/cmd/TbCmdBinding.h"
#include "host/cmd/TbMasterBindPure.h"
#include "host/cmd/TbPlace.h"
#include "host/cmd/TbTestTargetPure.h"
#include "host/run/TbRunLiquid.h"
#include "host/run/TbRunFacts.h"
#include "host/run/TbRunHoldPure.h"
#include "host/run/TbRunPlan.h"
#include "host/run/TbRunOrdersPure.h"
#include "host/run/TbRunRolesPure.h"   // RoleAfterTemporary: a temporary role's release goes back to the bot's own role
#include "host/run/TbRun.h"               // #846: the run record a remembered hold belongs to (RunOf, run::Find)
#include "runtime/DungeonRunPolicy.h"     // #313: the pull healer's hold rule (PullHoldHealer, PullHoldHealerStillHeld)
#include "slice/SliceHybridPolicy.h"
#include "slice/SliceSpecPolicy.h"
#include "slice/SliceDbStore.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1


#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <list>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>
#include "Group.h"
#include "MotionMaster.h"
#include "ObjectAccessor.h"
#include "Pet.h"
#include "Player.h"
#include "Unit.h"

#include "playerbot/AiFactory.h"
#include "playerbot/PlayerbotAI.h"
#include "playerbot/FightTetherGlue.h"
#include "playerbot/policy/combat/FightTetherPolicy.h"   // #1116 f2: PlanGuardedWalkRecheck
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/PlayerbotDbStore.h"
#include "playerbot/PullStartPolicy.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/generic/PullStrategy.h"
#include "playerbot/strategy/values/AttackersValue.h"
#include "playerbot/strategy/values/PossibleTargetsValue.h"   // #1088 r3: the keep-out ring read of a leash walk's end point
#include "playerbot/strategy/values/TargetValue.h"
#include "playerbot/strategy/Value.h"
#include "playerbot/strategy/values/LastMovementValue.h"
#include "playerbot/strategy/actions/MovementActions.h"
#include "playerbot/strategy/values/PositionValue.h"
#include "playerbot/strategy/actions/PullActions.h"
#include "playerbot/strategy/values/RtiTargetValue.h"
#include "PlayerbotAIStorage.h"
#include "runtime/BotManager.h"

// #945 r5: ReachTargetActions.cpp (the stand-pull leash's per-tick supervision, SuperviseStandLeash below).
namespace ai { bool StandPullLeashSupervise(PlayerbotAI* ai, Player* bot, float& wx, float& wy, float& wz); }
// dmn-r10: the one stand-leash policy's per-tick supervision (ReachTargetActions.cpp, GenericActions.cpp).
namespace ai { bool StandLeashEndRinged(PlayerbotAI* ai, float x, float y, float z); bool StandLeashEndKeepout(PlayerbotAI* ai, float x, float y, float z); bool StandLeashRingStepOut(PlayerbotAI* ai, Player* bot, float& wx, float& wy, float& wz); void StandLeashRouteSupervise(PlayerbotAI* ai, Player* bot); void StandLeashPetSupervise(PlayerbotAI* ai, Player* bot);
              bool StandLeashWalkBackVetoed(PlayerbotAI* ai, Player* bot, float x, float y, float z); bool StandLeashWalkBackRemember(PlayerbotAI* ai, Player* bot); }
// #1088 r4: ReachTargetActions.cpp (the party walks' live-mine-ring check, asked by PartyWalkAllowed below).
namespace ai { bool StandPullWalkEntersMineRing(Player* bot, float x, float y, float z); }
// ReachTargetActions.cpp: the lead ranking's read-only ask of the active hold or stand-pull leash (no chase end, no throttle).
namespace ai { bool StandPullLeashHoldsTarget(PlayerbotAI* ai, Player* bot, Unit* target, float reachYd, bool standLeash,
              StandPullLeash const& leash, bool tankFighting, uint64_t tankTarget); }

namespace TortoiseBots
{
namespace h3
{
void TellOrderFailure(Player* bot, ObjectGuid owner, std::string const& verb, std::string const& result);   // #1300
namespace
{
constexpr uint32 OrderMaxAgeMs = 15000;     // an order the engine could not run within this long (no tick: the bot is teleporting, away) expires
constexpr size_t OrderQueueMax = 16;
constexpr uint32 kPullApproachWindowSeconds = 15; // L2: how long the hold lasts when the pull never lands (AiPlayerbot.PullBackMaxReturnTime's default)

// The held party's join delay: the order's own [seconds], else the configured
// delay for the verb (AiPlayerbot.PullDpsJoinDelay / PullBackDpsJoinDelay).
uint32 PullJoinDelay(bool pullback, ai::PullOrderOption const& option)
{
    return PullJoinSeconds(pullback, { sPlayerbotAIConfig.pullDpsJoinDelay, sPlayerbotAIConfig.pullBackDpsJoinDelay }, option);
}

uint32 NowMs()
{
    return uint32(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

struct Order
{
    uint32 seq = 0;
    std::string verb;
    std::string arg;            // follow: member name or "none"; co/nc: the strategy change; role: the role number
    ObjectGuid owner;           // the Event's owner: the commander when in the world, else the bot itself
    ObjectGuid unit;            // attack / pull: the unit
    ObjectGuid who;             // assist: the member whose victim is taken
    float x = 0, y = 0, z = 0;  // come
    uint32 map = 0;
    uint32 instance = 0;        // move-direct: the Map instance the point was made in (Codex review fix)
    uint8 directJoin = 0;       // move-direct: a direct step's follower crossing (DirectFollowerJoin), 0 for the lead's own straight walk
    float launchX = 0, launchY = 0, launchZ = 0;
    uint32 queuedAt = 0;
    bool placeMaintenance = false; // automatic walk-back or release, not a new player command
    bool precisePoint = false;
    bool fromRun = false;       // O6: the run leader's order (QueueOrder): owner is the bot itself, a pull hold anchors on the tank's own spot
    uint32 losSerial = 0;       // the line-of-sight pull's move number: the hold this order places carries it (LosPullHoldIs)
    bool disengage = false;     // come: the fall back (stop the attack/cast/pet and hold passive on the way)
    bool placed = false;        // come: the placement's own order (only it keeps the combat-time behaviour)
    bool keepCombatStay = false; // come: keep `stay` in the combat state (a combat-time walk that still needs the stay trigger)
    uint32 retreatRunId = 0;     // come: the fight-back member retreat's run id, step and pull generation
    size_t retreatStep = size_t(-1);
    uint32 retreatGen = 0;
    uint32 passiveToken = 0;    // come: the row's passive owner a walk back carries; 0 = the fall back's own come
    uint32 standHoldToken = 0;  // come: the run's stand-pull tank walk back (DungeonRun::StandHoldWalkToken); 0 = any other come
    uint32 recallToken = 0;     // come: the run's member recall walk (DungeonRun::StandHoldRecallToken); 0 = any other come
    uint32 standReturnToken = 0; // come/follow: the firing-stand return move token (DungeonRun::StandReturnMoveToken); 0 = none
    float stayRangeYd = 0.0f;   // come: a tighter stay range than the follow range for this order's point (the fight-back stand return and retreat); 0 = none
};

struct BotRec
{
    std::deque<Order> queue;
    // TBF-B1 review finding 2: every transition of every order (queued, ok, fail:<code>), read one per snapshot by the provider
    // through the ring's own cursor. The `seq/verb/result` slot below stays the record's newest word for `.tb state`; an order a
    // newer one overwrote still reaches the engine as its own transition, and the ring is erased with the record at logout.
    OrderTransitionRing ring;
    uint32 commandSeq = 0;      // newest order excluding placement maintenance
    uint32 seq = 0;             // the last order that finished or is queued
    std::string verb = "none";
    std::string result = "none";   // ok | fail:<code> | queued
    place::PassiveBook placePassive;   // F1: the fall back's emergency passive - who owns it, and the last order that set `passive` itself
};

std::map<ObjectGuid, BotRec>& Recs()
{
    static std::map<ObjectGuid, BotRec> recs;
    return recs;
}

// R6 (review item 5): the leaders of the live runs (HoldRunLead): BeforeEngineTick keeps them from following their commander.
std::set<ObjectGuid>& RunLeads()
{
    static std::set<ObjectGuid> leads;
    return leads;
}

std::map<ObjectGuid, uint8>& Roles()
{
    static std::map<ObjectGuid, uint8> roles;
    return roles;
}

// TBF-B1 review finding 7: the two wait clocks of the engine hooks below. They are per-bot state like the order record, so they are
// erased with it at logout instead of growing with every bot guid that ever ticked.
std::map<ObjectGuid, uint32>& LastAcceptMs()
{
    static std::map<ObjectGuid, uint32> last;
    return last;
}

std::map<ObjectGuid, uint32>& LastRoleCheckMs()
{
    static std::map<ObjectGuid, uint32> last;
    return last;
}

uint32& SeqCounter()
{
    static uint32 seq = 0;
    return seq;
}

// TBF-B2: every order's newest result word by seq, for the ForeverLua provider's outcomes() (TbOrderOutcomePure.h). Bounded at 4096
// orders; the oldest seqs are dropped, and a ticket whose word was dropped ends `lost` engine-side.
OrderOutcomeRing& Outcomes()
{
    static OrderOutcomeRing ring;
    return ring;
}

// One order's result word, to its own ticket (the outcome ring, by its sequence) and to the bot's transition ring (the one `.tb order events`
// drains). The ticket word is published whatever the bot's newest order is: a later order keeps the newer record slot, never this sequence's
// outcome. A bot whose record is gone (a logout) still gets its ticket word.
void PushOrderOutcome(ObjectGuid bot, uint32 seq, std::string const& verb, std::string const& result)
{
    Outcomes().Push(seq, result);
    if (auto rec = Recs().find(bot); rec != Recs().end())
        rec->second.ring.Push(seq, verb, result);
}

constexpr uint8 RoleTank = 1, RoleHealer = 2, RoleDps = 4;      // ChatHelper.h BOT_ROLE_*

bool IsVerb(std::string const& word)
{
    static char const* const verbs[] = { "follow", "stay", "come", "attack", "pull", "endpull", "end", "hold", "free", "assist", "co", "nc", "release", "sell", "buy", "repair", "train", "mail", "learn-prof", "gather", "craft", "taxi-learn", "fly", "ride", "ah", "tame",
        "stop", "flee", "guard", "freemove", "stance", "engage", "rebuff", "interrupt", "aoe", "autocc", "sap", "loot", "corpserun" };
    for (char const* verb : verbs)
        if (word == verb)
            return true;
    return false;
}

bool ActionRegistered(PlayerbotAI* ai, char const* key)
{
    // The context's own lookup; it caches what it finds (and a miss), so asking never leaks and never creates a second object.
    return ai->GetAiObjectContext() && ai->GetAiObjectContext()->GetAction(key) != nullptr;
}

PlayerbotAI* AiOf(Player* bot)
{
    return PlayerbotAIStorage::Instance().GetAI(bot);
}

char const* const MarkWords[8] = { "star", "circle", "diamond", "triangle", "moon", "square", "cross", "skull" };

// One of the eight raid marks by its word, -1 if the word is none of them.
int MarkIndex(std::string const& word)
{
    for (int i = 0; i < 8; ++i)
        if (word == MarkWords[i])
            return i;
    return -1;
}

// The unit an `attack` / `pull` argument names, for this bot: `my` (the sender's selection, read when the command runs), a raid mark of the
// bot's group (`skull`, `mark`, `mark:<word>`), `spawn:<db spawn id>` (a creature of the bot's map) or the 32-hex guid text of `.tb state`.
bool ResolveTarget(Player* bot, Player* sender, std::string const& argument, ObjectGuid& out, std::string& code, std::string& detail)
{
    std::string const arg = Lower(argument);
    ObjectGuid guid;
    if (arg == "my")
    {
        if (!sender)
        {
            code = "needs-player-sender";
            detail = "`my` is the selection of the player who sent the command; from the console name a guid, a mark or spawn:<id>";
            return false;
        }
        guid = sender->GetTarget();
        if (guid.IsEmpty())
        {
            code = "no-selection";
            detail = "the sender has no target selected";
            return false;
        }
    }
    else if (arg == "mark" || arg.rfind("mark:", 0) == 0 || MarkIndex(arg) >= 0)
    {
        std::string const word = arg == "mark" ? "skull" : (arg.rfind("mark:", 0) == 0 ? arg.substr(5) : arg);
        int const index = MarkIndex(word);
        Group* group = bot->GetGroup();
        if (index < 0)
        {
            code = "bad-target";
            detail = "unknown raid mark " + word;
            return false;
        }
        if (!group)
        {
            code = "no-party";
            detail = "the bot is in no party, so it sees no raid mark";
            return false;
        }
        guid = group->GetTargetIcon(uint8(index));
        if (guid.IsEmpty())
        {
            code = "mark-empty";
            detail = "the " + word + " mark is on nothing";
            return false;
        }
    }
    else if (arg.rfind("spawn:", 0) == 0)
    {
        char* end = nullptr;
        unsigned long long const id = std::strtoull(arg.c_str() + 6, &end, 10);
        Creature* creature = (end && *end == '\0' && id) ? bot->GetMap()->GetCreatureBySpawnId(ObjectGuid::LowType(id)) : nullptr;
        if (!creature)
        {
            code = "no-such-spawn";
            detail = "no creature with that spawn id on the bot's map (it is not loaded or not spawned)";
            return false;
        }
        guid = creature->GetGUID();
    }
    else if (!ParseGuidText(arg, guid))
    {
        code = "bad-target";
        detail = "a target is `my`, a raid mark, spawn:<id> or the 32 hex digits of a guid";
        return false;
    }

    Unit* unit = ObjectAccessor::GetUnit(*bot, guid);
    if (!unit)
    {
        code = "target-not-found";
        detail = "no such unit on the bot's map";
        return false;
    }
    if (!unit->IsAlive())
    {
        code = "target-dead";
        detail = "the target is dead";
        return false;
    }
    if (!bot->IsValidAttackTarget(unit))
    {
        code = "not-attackable";
        detail = "the core says this bot may not attack that unit";
        return false;
    }
    out = guid;
    return true;
}

// The eight raid marks of a group as the engine's mark-based attack reads them: set the mark, run the action, put every mark back. The marks
// are the group's own state and the group (a GM's client) sees them change, so the order leaves nothing of itself behind.
bool AttackThroughMark(Player* bot, PlayerbotAI* ai, Player* owner, ObjectGuid unit, char const* action)
{
    Group* group = bot->GetGroup();
    if (!group)
        return false;
    ObjectGuid saved[8];
    for (uint8 i = 0; i < 8; ++i)
        saved[i] = group->GetTargetIcon(i);

    std::string rti = "skull";
    if (ai::Value<std::string>* value = ai->GetAiObjectContext()->GetValue<std::string>("rti"))
        rti = value->Get();
    int index = MarkIndex(rti);
    if (index < 0)
        index = 7;

    group->SetTargetIcon(uint8(index), unit, owner->GetGUID());
    // "rti target" is a cached value: ask again.
    if (ai::Value<Unit*>* value = ai->GetAiObjectContext()->GetValue<Unit*>("rti target"))
        value->Reset();
    bool const ok = ai->DoSpecificAction(action, Event("tb order", unit, owner), true);

    for (int pass = 0; pass < 2; ++pass)
        for (uint8 i = 0; i < 8; ++i)
            if (group->GetTargetIcon(i) != saved[i])
                group->SetTargetIcon(i, saved[i], owner->GetGUID());
    return ok;
}

// The run's `attack` order path: an explicit target over stale movement and stay/follow, then the engine's mark-based action. The lead's
// own out-of-fight engagement goes through it too, but as autonomous defence: it must not erase a same-tick player movement order, the
// commander's ignore list (IgnoredMobAttacksParty already lets the defence pick through), or the active run's default movement.
bool RunAttackTarget(Player* bot, PlayerbotAI* ai, Player* owner, ObjectGuid unit, bool fromRun, bool autonomous = false)
{
    if (!bot || !ai || !bot->GetGroup())
        return false;
    if (!autonomous)
    {
        TortoiseBots::i13::NoteExplicitTarget(bot, unit);
        ai->DropQueuedMovementOrders();
        ai->EndStayForOrder();
    }
    // The next event wave may be awake before the tank enters combat.
    // Restoring follow here would let the run leader park again that tick.
    if (!autonomous && fromRun && RunLeads().count(bot->GetGUID()))
    {
        ai->ChangeStrategy("-follow", BotState::BOT_STATE_NON_COMBAT);
        ai->ChangeStrategy("-follow", BotState::BOT_STATE_REACTION);
    }
    return AttackThroughMark(bot, ai, owner ? owner : bot, unit, "attack rti target");
}

// A run-issued attack or focus order marks its target as the run's own, after the command commit cleared the mark (AttackAction).
// A player's or a GM's order leaves it cleared, so the stand-pull leash can tell the run's order from the player's and
// exempt only the player's.
void MarkRunAttackTarget(PlayerbotAI* ai, bool runIssued, ObjectGuid unit)
{
    if (!runIssued || !ai || unit.IsEmpty())
        return;
    if (ai::Value<ObjectGuid>* mark = ai->GetAiObjectContext()->GetValue<ObjectGuid>("automated attack target"))
        mark->Set(unit);
}

// O6: the stay position written the way `come` writes it (below): the entry "stay" of the position value. The facts' leadStayKnown reads this entry.
void WriteStay(PlayerbotAI* ai, float x, float y, float z, uint32 map)
{
    ai::PositionMap& positions = ai->GetAiObjectContext()->GetValue<ai::PositionMap&>("position")->Get();
    ai::PositionEntry stay = positions["stay"];
    stay.Set(x, y, z, map);
    positions["stay"] = stay;
}

// #313 (b): a run's own pull keeps each healer where it stands. The fault it removes is the healer FOLLOWING the tank in: at Ragefire Chasm leg 8
// step 76 it stood 11.6 yd behind the tank when the pull went out and 5.2 yd behind it at the pack, then a neighbouring cultist it woke killed it
// (the healer's six deaths were its solo walk back, not this pull). ai::PausePartyPullHold starts every member's pull window (heals only) and puts
// the damage bots on the tank's anchor, but a healer gets no stay; this holds it on its OWN spot, the stand the review's truth allows, under the same
// "pull hold" marker and window release. A healer farther than the pull healer's reach (kPullHealerMaxYd) or without sight of the tank is not held,
// and one held is let go early by SuperviseRunPullHealer once the pull has landed (an attacker within the tank's melee range) and either fails (a
// healer left farther away cannot heal from there); while the tank is still walking in to the pack, or has only tagged it at range, the healer stays
// on its spot (#947: it trailed the tank off the stand).
// AiPlayerbot.DungeonRunPullHoldHealer = 0: the old free healer.
std::map<ObjectGuid, ObjectGuid>& RunPullHolds()
{
    static std::map<ObjectGuid, ObjectGuid> holds;   // healer -> the run's tank holding it
    return holds;
}

bool TankInHealerSight(Player* tank, Player* healer)
{
    if (!tank || !healer || !tank->GetMap() || tank->GetMap() != healer->GetMap())
        return false;
    float const h = 2.0f;   // eye height, the stand checks' own line
    return IsInLineOfSightCompat(tank->GetMap(), healer->GetPositionX(), healer->GetPositionY(), healer->GetPositionZ() + h,
        tank->GetPositionX(), tank->GetPositionY(), tank->GetPositionZ() + h);
}

void HoldRunPullHealers(Player* tank)
{
    if (!tank || !tank->IsInWorld() || !sPlayerbotAIConfig.dungeonRunPullHoldHealer)
        return;
    Group* group = tank->GetGroup();
    if (!group)
        return;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        Player* healer = ObjectAccessor::FindPlayer(slot.guid);
        if (!healer || healer == tank || !healer->IsAlive() || !healer->IsInWorld() || healer->GetMap() != tank->GetMap())
            continue;
        PlayerbotAI* healerAi = AiOf(healer);
        if (!healerAi || !healerAi->GetAiObjectContext() || !PlayerbotAI::IsHeal(healer, true))
            continue;
        float const yd = ai::PlanDistance(tank->GetPositionX(), tank->GetPositionY(), tank->GetPositionZ(),
            healer->GetPositionX(), healer->GetPositionY(), healer->GetPositionZ());
        DungeonRun::PullHoldSpot const spot = DungeonRun::PullHoldHealer(true, yd, TankInHealerSight(tank, healer),
            healer->GetPositionX(), healer->GetPositionY(), healer->GetPositionZ());
        if (!spot.held)
            continue;
        healerAi->SetMovementStrategy("stay");
        // The pull's healer hold owns this stay, not the run's own hold (#846).
        healerAi->SetRunHoldActive(false);
        ai::PositionMap& positions = healerAi->GetAiObjectContext()->GetValue<ai::PositionMap&>("position")->Get();
        ai::PositionEntry stay = positions["stay"];
        stay.Set(spot.x, spot.y, spot.z, healer->GetMapId());
        positions["stay"] = stay;
        // An explicit order is a fresh stay walk, even to the same spot (StayWalkOrdered).
        TortoiseBots::StayWalkOrdered(healerAi->GetAiObjectContext()->GetValue<ai::LastMovement&>("last movement")->Get().stayWalk);
        // The marker the pull's end releases (PlayerbotAI::ReleasePullHold): the stay is the hold's, never the player's.
        ai::PositionEntry hold = positions["pull hold"];
        hold.Set(spot.x, spot.y, spot.z, healer->GetMapId());
        positions["pull hold"] = hold;
        RunPullHolds()[healer->GetGUID()] = tank->GetGUID();
    }
}

// Every engine tick of a held healer: once the pull has LANDED (a living attacker of the tank within its melee range) let it go
// the moment the tank is beyond the pull healer's reach or out of its sight, so a healer never stands on an anchor the fight has walked away from.
// Before the pull lands (the tank walking in, or tagging the pack at range) the healer stays on its spot (#947: it trailed the tank off the stand).
// The hit, the party-add and the window's expiry release it as for every member. The release is the window's own (EndPullWindow: the "pull hold", the wait-for-attack gates and the pet
// stance all go back), the same one every pull member gets when its pull ends.
void SuperviseRunPullHealer(Player* bot, PlayerbotAI* ai)
{
    auto const held = RunPullHolds().find(bot->GetGUID());
    if (held == RunPullHolds().end())
        return;
    Player* tank = ObjectAccessor::FindPlayer(held->second);
    bool keep = ai && ai->GetAiObjectContext() && ai->HasPullWindow() && bot->IsAlive() && tank && tank->IsInWorld() &&
        tank->IsAlive() && tank->GetMap() == bot->GetMap() &&
        ai->GetAiObjectContext()->GetValue<ai::PositionMap&>("position")->Get()["pull hold"].isSet();
    if (keep)
    {
        float const yd = ai::PlanDistance(tank->GetPositionX(), tank->GetPositionY(), tank->GetPositionZ(),
            bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
        bool const sight = TankInHealerSight(tank, bot);
        // The pull has landed when a living attacker of the tank is within the tank's melee range (the core's predicate, as the pull window's
        // own trigger reads it): the tank in combat is not enough, it is in combat from the first tag at the farthest point (#947).
        bool pullLanded = false;
        for (Unit* attacker : tank->getAttackers())
            if (attacker && attacker->IsAlive() && tank->IsWithinMeleeRange(attacker))
            {
                pullLanded = true;
                break;
            }
        keep = DungeonRun::PullHoldHealerKeep(yd, sight, pullLanded);
        if (!keep)
            sLog.outString("TortoiseBots: the run's pull lets healer %s go (%.1f yd from tank %s, sight %s)", bot->GetName().c_str(), yd,
                tank->GetName().c_str(), sight ? "yes" : "no");
    }
    if (!keep)
    {
        if (ai)
            ai->EndPullWindow("healer-out-of-reach");
        RunPullHolds().erase(held);
    }
}

// O6: a run's pull hold anchors on the TANK's own spot. ai::PausePartyPullHold anchors on the tank's master (the bound commander), which may stand outside
// the instance; the run's tank is its own anchor. Written for the same members and the same two entries the hold writes (every member that is neither
// a tank nor a healer: PullActions.cpp:106-141), after the hold ran. The healers have their own hold instead (HoldRunPullHealers, #313).
void AnchorPullHoldOnTank(Player* tank)
{
    Group* group = tank ? tank->GetGroup() : nullptr;
    if (!group)
        return;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        Player* member = ObjectAccessor::FindPlayer(slot.guid);
        if (!member || member == tank || !member->IsInWorld() || member->GetMapId() != tank->GetMapId())
            continue;
        PlayerbotAI* memberAi = AiOf(member);
        if (!memberAi || !memberAi->GetAiObjectContext() || run::IsTankMember(member) || PlayerbotAI::IsHeal(member, true))
            continue;
        ai::PositionMap& positions = memberAi->GetAiObjectContext()->GetValue<ai::PositionMap&>("position")->Get();
        for (char const* key : { "stay", "pull hold" })
        {
            ai::PositionEntry entry = positions[key];
            entry.Set(tank->GetPositionX(), tank->GetPositionY(), tank->GetPositionZ(), tank->GetMapId());
            positions[key] = entry;
        }
    }
}

// N6: what the legacy pull order does once the request is accepted (commands/Action.cpp:930-960, Party.cpp:1152): the tank may break its stay
// (RelaxTacticalMovement = DropQueuedMovementOrders + EndStayForOrder), its action clock is cleared so the pull does not wait out whatever it was doing, and a
// casting or seated tank is made ready (PullStartPolicy.h ReadyTankForPull: "reach pull" does not move a casting or sitting bot). Without this the run's
// `come` (the stand the policy put the tank on) left the stay strategy on, its "return to stay position" trigger walked the tank back every tick, and a pack
// more than about 30 yd from the stand was never reached (M6 live test: steps 16 and 17, `tgt=` empty, position unchanged for minutes, 175 `pull-release
// reason=expired`). The legacy order also runs one quiet decision tick (ExecuteQuietNextAction); the engines tick every world update here, so the cleared clock is enough.
void RelaxTankForPull(Player* tank, PlayerbotAI* ai, bool fromRun)
{
    ai->DropQueuedMovementOrders();
    ai->EndStayForOrder();
    // R6 (review item 5): EndStayForOrder hands a bot with no movement mode its default, `follow` of its commander; a run never rebinds its leader, so for a run
    // order that follow comes off again (the tank holds where it is if the pull does not land). The pull's own end may add it back: the run-lead hold below (BeforeEngineTick) puts it on stay.
    if (fromRun)
    {
        ai->ChangeStrategy("-follow", BotState::BOT_STATE_NON_COMBAT);
        ai->ChangeStrategy("-follow", BotState::BOT_STATE_REACTION);
    }
    ai->ClearActionClock();
    ai::PullReadyFacts facts;
    facts.casting = tank->IsNonMeleeSpellCast(true, false, true);
    facts.seated = tank->GetStandState() != UNIT_STAND_STATE_STAND;
    ai::PullReadySteps const steps = ai::ReadyTankForPull(facts);
    if (steps.interrupt)
        tank->InterruptNonMeleeSpells(false);
    if (steps.stand)
        tank->SetStandState(UNIT_STAND_STATE_STAND);
}

// Role: the forced role of the AI, then a rebuild of the kit from it (the slice's AiFactory reads it), then the movement mode back as it was.
void ApplyKit(PlayerbotAI* ai, uint8 role, bool setRole)
{
    bool const freeMove = ai->HasStrategy("free", BotState::BOT_STATE_NON_COMBAT);
    bool const stay = ai->HasStrategy("stay", BotState::BOT_STATE_NON_COMBAT);
    bool const guard = ai->HasStrategy("guard", BotState::BOT_STATE_NON_COMBAT);
    if (setRole)
        ai->SetForcedRole(role);
    // A new role or spec tab re-targets every gear pass; the usages cached
    // under the old one must not survive into the next equip or vendor pass.
    ai->ClearCachedItemUsage();
    ai->ResetStrategies();
    ai->SetMovementStrategy(freeMove ? "free" : (stay ? "stay" : (guard ? "guard" : "follow")));
}

// #846: whether a live, in-combat hostile of this bot's fight has a live party member of its group as victim. The attackers
// value holds the mobs in combat with the bot or its group, so this is the party's fight, not only the bot's own.
bool MobsOnPartyMember(Player* bot, PlayerbotAI* ai)
{
    Group* group = bot->GetGroup();
    if (!group || !ai || !ai->GetAiObjectContext())
        return false;
    for (ObjectGuid const& guid : ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("attackers")->Get())
    {
        Unit* unit = ai->GetUnit(guid);
        if (!unit || !unit->IsAlive() || !unit->IsInCombat())
            continue;
        Player* victim = dynamic_cast<Player*>(unit->GetVictim());
        if (!victim || !victim->IsAlive() || !victim->IsInWorld() || victim->GetMapId() != bot->GetMapId() ||
            victim->GetGroup() != group)
            continue;
        return true;
    }
    return false;
}

// A group member the lead's fight scans can act on: the same Map object (a second copy of the dungeon shares the map id) and
// instance as the bot, alive and in the world.
bool SameMapInstance(Player* bot, Player* member)
{
    return bot && member && run::PartyMemberOnSameInstance(member->IsAlive(), member->IsInWorld(),
        bot->GetMap() && member->GetMap() == bot->GetMap(), member->GetInstanceId() == bot->GetInstanceId());
}

// Whether any living member of the bot's group on its map is in a fight. Cheap enough to sit before the run lookup on every tick
// of a held bot out of combat; nothing else is scanned until a member's combat flag says there is a fight.
bool GroupMemberInCombat(Player* bot)
{
    Group* group = bot ? bot->GetGroup() : nullptr;
    if (!group)
        return false;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        Player* member = ObjectAccessor::FindPlayer(slot.guid);
        if (member && SameMapInstance(bot, member) && member->IsInCombat())
            return true;
    }
    return false;
}

bool PartyAttackerOnMember(Player* bot, Player* member, Unit* attacker)
{
    return bot && member && attacker && attacker->IsAlive() && attacker->IsInCombat() && attacker->GetVictim() == member &&
        bot->IsHostileTo(attacker) && attacker->GetMap() == member->GetMap();
}

// Out of the fight a run lead is not on the pack's threat list, so its own attackers value is empty. The fight is the party's: a
// member on the lead's map in combat names its core attackers, and a live in-combat hostile whose victim is that member is the mob.
bool MobsOnPartyMemberOf(Player* bot)
{
    Group* group = bot ? bot->GetGroup() : nullptr;
    if (!group)
        return false;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        Player* member = ObjectAccessor::FindPlayer(slot.guid);
        if (!member || !SameMapInstance(bot, member) || !member->IsInCombat())
            continue;
        for (Unit* attacker : member->getAttackers())
            if (PartyAttackerOnMember(bot, member, attacker))
                return true;
    }
    return false;
}

struct PartyAttacker
{
    Unit* unit = nullptr;
    Player* victim = nullptr;
    bool healer = false;
    float yd = 0.0f;
};

// The policy's live unit shape for the held lead's target bounds (DungeonRun::LeadEngageTargetAllowed): entry, place, distance
// to the lead, and whether the unit hits its victim from range (the rest guard's caster read).
DungeonRun::UnitFact LeadEngageUnitFact(Player* bot, Player* victim, Unit* unit)
{
    DungeonRun::UnitFact u;
    u.entry = unit->GetEntry();
    u.x = unit->GetPositionX();
    u.y = unit->GetPositionY();
    u.z = unit->GetPositionZ();
    u.distLead = bot->GetDistance(unit);
    u.hostile = bot->IsHostileTo(unit);
    bool const melee = victim && unit->IsWithinMeleeRange(victim);
    u.hitting = melee || (!IsMovingCompat(unit) && unit->IsNonMeleeSpellCast(false));
    u.castingAtRange = u.hitting && !melee;
    if (victim)
        u.victimBot = victim->GetName();
    return u;
}

// The party's attackers and engaged victims as the policy's Facts read them, so the unpulled-row guard sees every pack whose
// units are already fighting the party. Only asked on the rare out-of-fight lead lift/retry path.
void FillLeadEngageFacts(Player* bot, DungeonRun::Facts& facts)
{
    facts.leadAlive = bot && bot->IsAlive();
    if (!bot)
        return;
    facts.leadX = bot->GetPositionX();
    facts.leadY = bot->GetPositionY();
    facts.leadZ = bot->GetPositionZ();
    Group* group = bot->GetGroup();
    if (!group)
        return;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        Player* member = ObjectAccessor::FindPlayer(slot.guid);
        if (!member || !SameMapInstance(bot, member))
            continue;
        DungeonRun::MemberFact mf;
        mf.name = member->GetName();
        mf.yd = bot->GetDistance(member);
        facts.members.push_back(mf);
        if (member->IsInCombat())
            for (Unit* attacker : member->getAttackers())
                if (PartyAttackerOnMember(bot, member, attacker))
                {
                    DungeonRun::UnitFact const u = LeadEngageUnitFact(bot, member, attacker);
                    facts.partyAttackers.push_back(u);
                    if (member == bot)
                    {
                        facts.leadHasAttacker = true;
                        facts.leadAttacker = u;
                    }
                }
        Unit* const victim = member->GetVictim();
        if (victim && victim->IsAlive() && victim->IsInWorld() && victim->GetMap() == bot->GetMap() && bot->IsHostileTo(victim))
            facts.engagedUnits.push_back(LeadEngageUnitFact(bot, nullptr, victim));
    }
}

// The attack path's own target gates (RtiTargetValue::CalculateMark and AttackAction::IsTargetValid) asked before an
// attacker is ranked: a healer's attacker behind a wall must not hide an accessible one.
bool LeadAttackerEligible(Player* bot, PlayerbotAI* ai, Unit* attacker)
{
    if (!bot || !ai || !attacker || !attacker->IsAlive() || !attacker->IsInWorld() || !bot->GetMap() || attacker->GetMap() != bot->GetMap())
        return false;
    if (attacker->IsCreature() && static_cast<Creature*>(attacker)->IsInEvadeMode())
        return false;
    if (ai::AttackersValue::CharmedAllyOffLimits(attacker, bot))
        return false;
    // A held crowd-control mark stays untouched while other enemies fight; committing it as the explicit attack target would
    // exempt it from InvalidTargetValue's own held-mark check.
    ai::CcGuard ccGuard(ai);
    if (ccGuard.IsHeldCcMark(attacker))
        return false;
    if (TortoiseBots::i13::IsIgnored(bot, attacker->GetGUID()) &&
        !ai::PossibleAttackTargetsValue::IgnoredMobAttacksParty(attacker, bot))
        return false;
    if (!ai::PossibleAttackTargetsValue::IsPossibleTarget(attacker, bot, sPlayerbotAIConfig.sightDistance, false))
        return false;
    return bot->IsWithinLOSInMap(attacker);
}

// Whether the lead would have to walk to an attacker the active hold or stand-pull leash refuses to walk toward: arming the
// attack still succeeds when the reach refuses to move, so a leash-held pick must not consume the engagement.
bool LeadAttackerReachBlocked(Player* bot, PlayerbotAI* ai, Unit* attacker)
{
    if (!bot || !ai || !attacker)
        return false;
    bool const rangedKit = ai->HasStrategy("ranged", BotState::BOT_STATE_COMBAT) &&
        !ai->HasStrategy("close", BotState::BOT_STATE_COMBAT);
    float const reachYd = rangedKit ? ai->GetRange("spell") : sPlayerbotAIConfig.meleeDistance;
    bool const inReach = rangedKit ? bot->GetDistance(attacker) <= reachYd : bot->IsWithinMeleeRange(attacker);
    if (inReach)
        return false;
    ai::StandPullLeash leash;
    bool tankFighting = false;
    uint64_t tankTarget = 0;
    bool const standLeash = run::StandLeashOfMember(bot, leash, tankFighting, tankTarget);
    return ai::StandPullLeashHoldsTarget(ai, bot, attacker, reachYd, standLeash, leash, tankFighting, tankTarget);
}

// The lead's eligible targets out of the fight: an attacker of a healer first, else the attacker nearest to the lead, inside
// the run's pull radius of the lead and clear of every unpulled plan pack (the current pull's own camp included).
std::vector<PartyAttacker> PickPartyAttackersForLead(Player* bot, PlayerbotAI* ai, run::RunRec const* runRec)
{
    std::vector<PartyAttacker> picks;
    Group* group = bot ? bot->GetGroup() : nullptr;
    if (!group || !runRec)
        return picks;
    DungeonRun::Facts leadFacts;
    FillLeadEngageFacts(bot, leadFacts);
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        Player* member = ObjectAccessor::FindPlayer(slot.guid);
        if (!member || !SameMapInstance(bot, member) || !member->IsInCombat())
            continue;
        bool const healer = PlayerbotAI::IsHeal(member, true);
        for (Unit* attacker : member->getAttackers())
        {
            if (!PartyAttackerOnMember(bot, member, attacker) || !LeadAttackerEligible(bot, ai, attacker) ||
                LeadAttackerReachBlocked(bot, ai, attacker) ||
                !DungeonRun::LeadEngageTargetAllowed(runRec->run, leadFacts, LeadEngageUnitFact(bot, member, attacker)))
                continue;
            picks.push_back({ attacker, member, healer, bot->GetDistance(attacker) });
        }
    }
    std::sort(picks.begin(), picks.end(), [](PartyAttacker const& a, PartyAttacker const& b)
    {
        if (a.healer != b.healer)
            return a.healer;
        return a.yd < b.yd;
    });
    return picks;
}

// One engagement attempt across the ranked eligible attackers: a refused pick falls through to the next instead of leaving the
// lead idle for the whole fight.
bool EngagePartyAttackerForLead(Player* bot, PlayerbotAI* ai, std::vector<PartyAttacker> const& picks)
{
    if (!bot || run::CombatLetGoFor(bot->GetGUID()))
        return false;
    for (PartyAttacker const& pick : picks)
    {
        bool const engaged = RunAttackTarget(bot, ai, bot, pick.unit->GetGUID(), true, true);
        sLog.outString("TortoiseBots: %s engages %s (entry %u) on %s%s", bot->GetName().c_str(), pick.unit->GetName().c_str(),
            pick.unit->GetEntry(), pick.victim->GetName().c_str(), engaged ? "" : " (refused)");
        if (engaged)
        {
            // An autonomous lead engagement is a run-issued attack like an ordered one: mark it so the combat
            // logic treats the target as the run's, not as a player's explicit order.
            MarkRunAttackTarget(ai, true, pick.unit->GetGUID());
            return true;
        }
    }
    return false;
}

// #846: the run record that holds this bot: the run's leader itself or one of its bound members. A dance over the table (a
// handful of records), read when a run hold is placed and when a fight lifts one.
// #1130: a live run's record wins over an ended one the bot is still listed in
run::RunRec* RunOf(Player* bot)
{
    if (!bot)
        return nullptr;
    run::RunRec* fallback = nullptr;
    for (run::RunRec* rec : run::All())
    {
        if (!rec || (rec->leader != bot->GetGUID() && rec->bound.count(bot->GetGUID()) == 0))
            continue;
        if (!run::Ended(*rec))
            return rec;
        if (!fallback)
            fallback = rec;
    }
    return fallback;
}

// #945 r5: the stand-pull leash (StandPullLeashPolicy.h) walks a member that stands past its edge back inside it, every engine
// tick of the fight the row's pullback from the stand opened. The reach actions alone left a member whose target was in range
// where it stood (DME 12-08 seq 25: priest, mage, rogue and hunter 13-17 yd from the stand for 35 s). The tank is never walked
// (it picks up what hits the party; only a chase of a unit past the chase edge that is on nobody else ends), and a member that
// must go out to reach a unit is left to its own reach.
// #1049: the one "walk allowed" check point of the party's leash walks: the stand-pull leash and the fight tether both ask it before they move
// a member, so a walk one refuses the other does not make (a step out of a ring and a walk back into it would ping-pong).
// #1088 r3 (Maraudon orange step 285): the leash gives way to the creature keep-out rings now: a walk whose end point lies in an active ring
// (AiPlayerbot.AvoidCreatureAuras) is refused, so the member's own keep-out step decides. Refused walks are asked again on the caller's own
// throttle (no clock here), and a member whose every walk is refused stays free.
// #1088 r4 (with #1083): the same point checks a live proximity mine's ring (StandPullWalkEntersMineRing), so a walk the leash re-picked by
// its own sight fallback after its check, or a tether walk, never leads a member into a mine the avoid-aoe step just walked it out of.
bool PartyWalkAllowed(PlayerbotAI* ai, float wx, float wy, float wz)
{
    Player* const bot = ai ? ai->GetBot() : nullptr;
    if (!bot || !sPlayerbotAIConfig.avoidCreatureAuras)
        return true;
    // The wider clear radius (keep-out + kStandLeashRingClearYd) is the stand pull's: the fight tether and every other party walk keep
    // the row's own radius.
    bool const leashed = ai::StandLeashHoldsMember(ai, bot);
    return !(leashed ? ai::StandLeashEndRinged(ai, wx, wy, wz) : ai::StandLeashEndKeepout(ai, wx, wy, wz)) &&
        !ai::StandPullWalkEntersMineRing(bot, wx, wy, wz);
}

// #1116 f2: the send-time ring check above is not enough. The leash and the tether send a pathfinding point move, and nothing looked
// at it again while it ran: a mine an agent drops on the remaining route, or a re-path the core makes after a root or a speed change,
// walked the member into the ring. The point each walk was sent to is remembered here, and a walk still running (the same point move,
// its flat destination gone no farther than kGuardedWalkDestYd) is asked again every kGuardedWalkRecheckMs; a ring that appeared on it
// stops the walk. A walk the core pauses for a root keeps its record, so the route it re-paths is asked before it is walked.
// The leash and the tether send again on their own throttles, and their send-time check decides the next walk.
struct GuardedWalk
{
    float x = 0.0f, y = 0.0f, z = 0.0f;
    uint32 checkMs = 0;
};

std::unordered_map<uint64, GuardedWalk>& GuardedWalks()
{
    static thread_local std::unordered_map<uint64, GuardedWalk> walks;
    return walks;
}

void RecordGuardedPartyWalk(Player* bot, float wx, float wy, float wz)
{
    if (!bot)
        return;
    auto& walks = GuardedWalks();
    if (walks.size() > 4096)
        walks.clear();   // the leash tables' own rule (ReachTargetActions.cpp): a table grown by bots that left is dropped whole
    GuardedWalk& rec = walks[TortoiseBots::guid::Key(bot->GetGUID())];
    rec.x = wx;
    rec.y = wy;
    rec.z = wz;
    rec.checkMs = NowMs();
}

void RecheckGuardedPartyWalk(Player* bot, PlayerbotAI* ai)
{
    if (!bot || !ai)
        return;
    auto& walks = GuardedWalks();
    auto const it = walks.find(TortoiseBots::guid::Key(bot->GetGUID()));
    if (it == walks.end())
        return;
    GuardedWalk& rec = it->second;
    MotionMaster& mm = *bot->GetMotionMaster();
    bool const pointMove = mm.GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE;
    float dx = 0.0f, dy = 0.0f, dz = 0.0f;
    bool const hasDest = mm.GetDestination(dx, dy, dz);
    uint32 const now = NowMs();
    switch (ai::PlanGuardedWalkRecheck(pointMove, hasDest, ai::GuardedWalkFlatOffYd(dx, dy, rec.x, rec.y), now - rec.checkMs))
    {
        case ai::GuardedWalkRecheck::Forget:
            walks.erase(it);
            return;
        case ai::GuardedWalkRecheck::Hold:
            // A root or a cast makes the core StopMoving during the point move and GetDestination return false; when it ends the
            // core re-paths on its own, with no walk gate on that route. Keeping the record and making the check due means the
            // first tick after the root ends asks the gate, before that route is walked far.
            rec.checkMs = now - ai::kGuardedWalkRecheckMs;
            return;
        case ai::GuardedWalkRecheck::Wait:
            return;
        case ai::GuardedWalkRecheck::Check:
            break;
    }
    rec.checkMs = now;
    if (PartyWalkAllowed(ai, rec.x, rec.y, rec.z))
        return;
    float const gx = rec.x, gy = rec.y, gz = rec.z;
    mm.Clear();
    mm.Clear(MOTION_SLOT_DEFAULT);
    mm.MoveIdle();
    walks.erase(it);
    sLog.outString("TortoiseBots: a live mine or keep-out ring now lies on %s's walk back (%.1f %.1f %.1f): the walk is stopped",
        bot->GetName().c_str(), gx, gy, gz);
}

// Returns whether it walked the member this tick (the fight tether below does not walk it again: one owner per member per tick).
bool SuperviseStandLeash(Player* bot, PlayerbotAI* ai)
{
    float wx = 0.0f, wy = 0.0f, wz = 0.0f;
    if (!bot || !ai)
        return false;
    // Nobody is walked mid-cast (a walk cancels it): a caster is moved in the gap between two casts.
    if (bot->IsNonMeleeSpellCast(false, false, true))
        return false;
    // Maraudon 286: a leashed member inside a ringed unit's clear radius (keep-out + 2 yd) steps out first, healer included (a ring's
    // damage outweighs the heal-reach walk below), through the same walk checks as the walk back.
    if (ai::StandLeashRingStepOut(ai, bot, wx, wy, wz))
    {
        if (!PartyWalkAllowed(ai, wx, wy, wz) || ai::StandLeashWalkBackVetoed(ai, bot, wx, wy, wz))
            return false;
        MovePointCompat(*bot->GetMotionMaster(), 0, wx, wy, wz, MOVE_PATHFINDING);
        if (!ai::StandLeashWalkBackRemember(ai, bot)) // Codex r18: the core's launched route is read first; a failing one is stopped (hold in place)
            return false;
        RecordGuardedPartyWalk(bot, wx, wy, wz);
        sLog.outString("TortoiseBots: the stand-pull leash steps %s out of a keep-out ring (%.1f %.1f %.1f)", bot->GetName().c_str(), wx, wy, wz);
        return true;
    }
    if (!ai::StandPullLeashSupervise(ai, bot, wx, wy, wz))
        return false;
    // A healer is not sent where it could not reach or see the tank (the heal reach walks it to the tank; a walk back and a
    // walk in every three seconds would be no healing at all).
    if (PlayerbotAI::IsHeal(bot, true))
    {
        run::RunRec* const runRec = RunOf(bot);
        Player* const tank = runRec ? ObjectAccessor::FindPlayer(runRec->leader) : nullptr;
        if (tank && tank->IsInWorld() && tank->IsAlive() && tank->GetMap() == bot->GetMap())
        {
            float const h = 2.0f;   // eye height, the stand checks' own line
            float const dx = wx - tank->GetPositionX(), dy = wy - tank->GetPositionY(), dz = wz - tank->GetPositionZ();
            if (std::sqrt(dx * dx + dy * dy + dz * dz) > ai->GetRange("spell") - 2.0f ||
                !IsInLineOfSightCompat(tank->GetMap(), wx, wy, wz + h, tank->GetPositionX(), tank->GetPositionY(), tank->GetPositionZ() + h))
                return false;
        }
    }
    if (!PartyWalkAllowed(ai, wx, wy, wz))
        return false;
    // Codex r15: the walk back takes the idle-pack route guard like every other walk of a member under the leash.
    if (ai::StandLeashWalkBackVetoed(ai, bot, wx, wy, wz))
        return false;
    MovePointCompat(*bot->GetMotionMaster(), 0, wx, wy, wz, MOVE_PATHFINDING);
    if (!ai::StandLeashWalkBackRemember(ai, bot))
        return false;
    RecordGuardedPartyWalk(bot, wx, wy, wz);
    sLog.outString("TortoiseBots: the stand-pull leash walks %s back inside the stand's edge (%.1f %.1f %.1f)", bot->GetName().c_str(), wx, wy, wz);
    return true;
}

// #1049: the fight tether (FightTetherPolicy.h): a member past the bound of the tank (the stand during a stand pull) stops chasing or kiting and is
// walked back inside it, every time (one walk per member per kFightTetherWalkBackMs, no count). The stand-pull leash is tighter and goes first: a
// member it walked this tick is not walked again (`leashWalked`), and a member inside the leash's edge is inside the bound.
void SuperviseFightTether(Player* bot, PlayerbotAI* ai, bool leashWalked)
{
    float wx = 0.0f, wy = 0.0f, wz = 0.0f;
    if (leashWalked || !bot || !ai || !ai::FightTetherSupervise(ai, bot, wx, wy, wz))
        return;
    if (!PartyWalkAllowed(ai, wx, wy, wz))
        return;
    if (ai::StandLeashWalkBackVetoed(ai, bot, wx, wy, wz)) // Codex r15: the same idle-pack route guard
        return;
    MovePointCompat(*bot->GetMotionMaster(), 0, wx, wy, wz, MOVE_PATHFINDING);
    if (!ai::StandLeashWalkBackRemember(ai, bot))
        return;
    RecordGuardedPartyWalk(bot, wx, wy, wz);
    sLog.outString("TortoiseBots: the fight tether walks %s back inside the bound (%.1f %.1f %.1f)", bot->GetName().c_str(), wx, wy, wz);
}

constexpr uint32 kLeadEngageRetryMs = 1000;   // a refused or unseen party attacker is looked for again once a second
constexpr uint8 kLeadEngageMaxTries = 60;     // ... bounded, while the lead stays idle and the party fights

// A run hold a fight lifted, kept until the bot leaves the fight: the order that placed it (re-issued on the same run step), and
// the run id and step it belonged to. One per bot, bounded with the bot's order record.
struct LiftedRunHold
{
    h3::OrderSpec spec;                 // stay | come | move-direct, as the run issued it; placeMaintenance for the re-issue
    uint32 runId = 0;
    size_t step = size_t(-1);           // the run's step when the hold was placed
    uint32 engageRunId = 0;             // the run id of the out-of-fight lift's engagement (its step may have advanced since the hold)
    size_t engageStep = size_t(-1);     // the run's step when the out-of-fight lead lifted
    uint32 losSerial = 0;               // the sight pull's move number that placed it (0: no sight-pull hold)
    uint32 standReturnToken = 0;        // the firing-stand return move token that placed it (0: none)
    bool lifted = false;                // a fight lifted it; ResumeLiftedRunHold puts it back or drops it
    bool leadOutOfFight = false;        // the lift came from the run lead out of the fight; Resume waits for the party's fight too
    bool leadEngageDone = true;         // the out-of-fight lead's engagement landed or was not needed
    uint8 leadEngageTries = 0;          // bounded retries while the lead stays idle in the party fight
    uint32 leadEngageNextMs = 0;
    uint32 epoch = 0;                   // the bot's movement epoch right after the lift (PlayerbotAI::MovementEpoch): a newer movement edit changes it
};

std::map<ObjectGuid, LiftedRunHold>& RunHolds()
{
    static std::map<ObjectGuid, LiftedRunHold> holds;
    return holds;
}

// The sight-pull holds by the run that placed them: the pull's end releases that run's bots only, never by scanning every run hold (with a run lookup
// per bot) on each update - a completed pull leaves losMoveSet set, so its release gate stays open for the rest of the step. An entry lives until that
// release: a hold released earlier (a refused move, a departing member, a newer order) is skipped by the record's own checks.
std::map<uint32, std::set<ObjectGuid>>& RunSightHolds()
{
    static std::map<uint32, std::set<ObjectGuid>> holds;
    return holds;
}

// The movement the sight hold took away (the placement's "+stay,-follow,-wander,-passive"): the hold still stands when its stay is in the engine and
// none of those modes came back. A mode the hold never took (guard, free) is the bot's own and says nothing about the hold.
bool SightHoldStands(PlayerbotAI* ai)
{
    if (!ai || !ai->HasStrategy("stay", BotState::BOT_STATE_NON_COMBAT))
        return false;
    for (char const* mode : { "follow", "wander", "passive" })
        if (ai->HasStrategy(mode, BotState::BOT_STATE_NON_COMBAT) || ai->HasStrategy(mode, BotState::BOT_STATE_REACTION))
            return false;
    return true;
}

// A sight hold's run entry: the pull's end releases its own run's bots only (RunSightHolds).
void EraseSightHoldEntry(uint32 runId, ObjectGuid guid)
{
    auto const run = RunSightHolds().find(runId);
    if (run == RunSightHolds().end())
        return;
    run->second.erase(guid);
    if (run->second.empty())
        RunSightHolds().erase(run);
}

// The sight pull's ONE release (DungeonRun::SightHoldExit), for the tank's hold and a straggler's alike. A straggler's hold is an overlay owned by
// its bot (PlayerbotAI::InstallSightHold / ReleaseSightHold): this release strips it whatever the host's record says (a record that is gone or was
// overwritten never leaves the stay behind) and the exit's rule decides the movement: a refused move, a departing member and a death give the replaced
// mode back at once, a fight or not; a pull or run end in a fight drops the stay now and owes the movement to the fight's end (BeforeEngineTick);
// a newer movement order owns the bot, so the hold's replaced mode never goes back over it. Nothing here stops a motion generator: a chase is the
// combat engine's and survives the release. The tank's hold is the run's own stay (the record and the run flag), released the same way.
void ReleaseSightHold(Player* bot, PlayerbotAI* ai, DungeonRun::SightHoldExit exit)
{
    if (!bot)
        return;
    auto const found = RunHolds().find(bot->GetGUID());
    bool const sightRecord = found != RunHolds().end() && found->second.losSerial != 0;
    bool const overlay = ai && ai->SightHoldActive();
    if (!sightRecord && !overlay)
        return;
    if (overlay)
    {
        bool const inCombat = bot->IsInCombat();
        bool const defers = (exit == DungeonRun::SightHoldExit::PullEnd || exit == DungeonRun::SightHoldExit::RunEnded) && inCombat;
        if (sightRecord)
        {
            EraseSightHoldEntry(found->second.runId, bot->GetGUID());
            RunHolds().erase(found);
        }
        if (defers)
            ai->ReleaseSightHold(false);
        else if (DungeonRun::SightHoldExitRestoresMovement(exit, inCombat))
            ai->ReleaseSightHold(true);
        else
            ai->DropSightHold();
        sLog.outString("TortoiseBots: %s's sight hold is released (%s)%s", bot->GetName().c_str(), DungeonRun::SightHoldExitName(exit),
            defers ? "; its movement comes back when the fight ends" : "");
        return;
    }
    LiftedRunHold const hold = found->second;
    EraseSightHoldEntry(hold.runId, bot->GetGUID());
    if (!ai)
    {
        RunHolds().erase(found);
        return;
    }
    // The record is still the run's: its claim is live, or this release already deferred it in a fight (the deferral's lift drops the claim; the
    // record is what carries the movement owed). A record a newer order took has neither.
    // A lifted record is the run's only while nothing newer set the bot's movement since the lift (the generation, not the mode): a stay the player gave
    // the tank in between is the player's, and this cleanup neither strips it nor restores a default over it.
    bool const owned = ai->RunHoldActive() || (hold.lifted && hold.epoch == ai->MovementEpoch());
    bool const inCombat = bot->IsInCombat();
    if (!owned || !DungeonRun::SightHoldExitRestoresMovement(exit, inCombat))
    {
        if (owned && (exit == DungeonRun::SightHoldExit::PullEnd || exit == DungeonRun::SightHoldExit::RunEnded))
        {
            // The pull ended in a fight: the stay goes now, the movement when the fight ends (ResumeLiftedRunHold, CombatEnd).
            found->second.lifted = true;
            ai->LiftRunHold(false);
            found->second.epoch = ai->MovementEpoch();
        }
        else
            RunHolds().erase(found);
        sLog.outString("TortoiseBots: %s's sight hold is released (%s)%s", bot->GetName().c_str(), DungeonRun::SightHoldExitName(exit),
            owned ? "" : "; a newer order owns its movement");
        return;
    }
    RunHolds().erase(found);
    ai->LiftRunHold(true);
    sLog.outString("TortoiseBots: %s's sight hold is released (%s; the bot's own movement comes back)", bot->GetName().c_str(), DungeonRun::SightHoldExitName(exit));
}

// The overlay's own check, every tick of a bot that carries one (a bot without one pays a flag read): an owed movement goes back out of the fight, and an
// installed stay that nothing of the live pull still keeps - its record gone or overwritten, its run ended, stopped, restarted or paused, its pull over
// or its move number replaced - is released here, whichever release path missed it.
void SuperviseSightHold(Player* bot, PlayerbotAI* ai)
{
    if (!bot || !ai || !ai->SightHoldActive())
        return;
    if (ai->SightHoldOwed())
    {
        if (ai->ResolveOwedSightHold())
            sLog.outString("TortoiseBots: %s's sight hold's movement comes back (the fight ended)", bot->GetName().c_str());
        return;
    }
    auto const found = RunHolds().find(bot->GetGUID());
    run::RunRec* const runRec = RunOf(bot);
    bool const runLive = runRec && !runRec->stopped && runRec->run.state == DungeonRun::State::Running && found != RunHolds().end() &&
        found->second.losSerial != 0 && found->second.runId == runRec->runId;
    if (!runLive)
        ReleaseSightHold(bot, ai, DungeonRun::SightHoldExit::RunEnded);
    else if (!DungeonRun::LosHoldKeptWithPull(found->second.runId, runRec->runId, DungeonRun::LosPullKeepsHold(runRec->run),
                 DungeonRun::LosPullHoldIs(runRec->run, found->second.step, found->second.losSerial)))
        ReleaseSightHold(bot, ai, DungeonRun::SightHoldExit::PullEnd);
}

// #846: remembers the hold the order just placed as the run's latest one, with the run step it was placed on. A later hold (a
// step's stay, a walk back, the lead's stand) replaces it: one per bot.
void RememberRunHold(Player* bot, Order const& o)
{
    if (!bot)
        return;
    LiftedRunHold hold;
    hold.spec.verb = o.verb;
    hold.spec.arg = o.arg;
    hold.spec.unit = o.unit;
    hold.spec.who = o.who;
    hold.spec.x = o.x;
    hold.spec.y = o.y;
    hold.spec.z = o.z;
    hold.spec.map = o.map;
    hold.spec.instance = o.instance;
    hold.spec.directJoin = o.directJoin;
    hold.spec.launchX = o.launchX;
    hold.spec.launchY = o.launchY;
    hold.spec.launchZ = o.launchZ;
    hold.spec.fromRun = true;
    hold.spec.placeMaintenance = true;
    hold.spec.keepCombatStay = o.keepCombatStay;
    hold.spec.retreatRunId = o.retreatRunId;
    hold.spec.retreatStep = o.retreatStep;
    hold.spec.retreatGen = o.retreatGen;
    hold.spec.recallToken = o.recallToken;
    hold.losSerial = o.losSerial;
    hold.standReturnToken = o.standReturnToken;
    if (run::RunRec* runRec = RunOf(bot))
    {
        hold.runId = runRec->runId;
        hold.step = runRec->run.step;
    }
    if (hold.losSerial != 0 && hold.runId != 0)
        RunSightHolds()[hold.runId].insert(bot->GetGUID());
    RunHolds()[bot->GetGUID()] = hold;
}

// The lead's stand between pulls, which is no order: the same record, from the spot it stands on (the stand is re-applied there).
void RememberLeadStand(Player* bot)
{
    if (!bot)
        return;
    Order order;
    order.verb = "stay";
    order.x = bot->GetPositionX();
    order.y = bot->GetPositionY();
    order.z = bot->GetPositionZ();
    order.map = bot->GetMapId();
    RememberRunHold(bot, order);
}

bool FightBackRetreatLiveFor(Player* bot, uint32 runId, size_t step, uint32 gen)
{
    run::RunRec* const rec = bot ? RunOf(bot) : nullptr;
    if (!rec || rec->stopped || rec->run.state == DungeonRun::State::Done ||
        rec->leader == bot->GetGUID() || rec->runId != runId)
        return false;
    return DungeonRun::StandFightBackRetreatLive(rec->run, step, gen);
}

bool StandReturnMoveLiveFor(Player* bot, uint32 token)
{
    run::RunRec* const rec = bot ? RunOf(bot) : nullptr;
    if (!rec || rec->stopped || rec->run.state != DungeonRun::State::Running)
        return false;
    return DungeonRun::StandReturnMoveLive(rec->run, token);
}

void SuperviseStandReturnHold(Player* bot, PlayerbotAI* ai)
{
    if (!bot || !ai || !bot->IsAlive() || bot->IsBeingTeleported())
        return;
    auto const found = RunHolds().find(bot->GetGUID());
    if (found == RunHolds().end() || found->second.lifted || found->second.standReturnToken == 0)
        return;
    if (StandReturnMoveLiveFor(bot, found->second.standReturnToken))
        return;
    found->second.standReturnToken = 0;
    if (!ai->RunHoldActive())
        return;
    ai->StopMoving();
    if (MotionMaster* mm = bot->GetMotionMaster())
        mm->Clear();
    WriteStay(ai, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetMapId());
    ai->SetMovementStrategy("stay");
    ai->SetRunHoldActive(true);
    RememberLeadStand(bot);
    sLog.outString("TortoiseBots: %s's firing-stand return movement is stopped (the stand is no longer clear)",
        bot->GetName().c_str());
}

void SuperviseFightBackRetreatHold(Player* bot, PlayerbotAI* ai)
{
    if (!bot || !ai || !bot->IsAlive() || bot->IsBeingTeleported())
        return;
    auto const found = RunHolds().find(bot->GetGUID());
    if (found == RunHolds().end() || found->second.lifted)
        return;
    LiftedRunHold& hold = found->second;
    bool const isRetreat = run::RunHoldRetreatExcluded(hold.spec.keepCombatStay, hold.spec.retreatGen);
    if (!isRetreat)
        return;
    run::RunRec* const runRec = RunOf(bot);
    bool const runLive = runRec && !run::Ended(*runRec) && !runRec->stopped &&
        runRec->run.state != DungeonRun::State::Done;
    bool const retreatLive = runLive && runRec->leader != bot->GetGUID() &&
        runRec->runId == hold.spec.retreatRunId &&
        DungeonRun::StandFightBackRetreatLive(runRec->run, hold.spec.retreatStep, hold.spec.retreatGen);
    switch (run::SuperviseRetreatHold(true, hold.lifted, isRetreat, retreatLive, ai->RunHoldActive(), runLive,
        bot->IsInCombat()))
    {
        case run::RetreatHoldFate::Ignore:
            return;
        case run::RetreatHoldFate::DropRecord:
            RunHolds().erase(found);
            return;
        case run::RetreatHoldFate::ReleaseNow:
            RunHolds().erase(found);
            ai->LiftRunHold(true);
            sLog.outString("TortoiseBots: %s's fight-back retreat hold is released (its pull ended)",
                bot->GetName().c_str());
            return;
        case run::RetreatHoldFate::DeferToCombatEnd:
            hold.lifted = true;
            ai->LiftRunHold(false);
            hold.epoch = ai->MovementEpoch();
            sLog.outString("TortoiseBots: %s's fight-back retreat hold is lifted in combat (its pull ended)",
                bot->GetName().c_str());
            return;
    }
}

// #846: the run's own hold never roots a bot in a fight. While the bot fights a mob on a party member the hold is lifted -
// the tank has to move and taunt - and the run puts its hold back once the bot is out of the fight. A `stay` a player gave
// the bot was never marked, so it is not lifted here.
void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)
{
    if (!bot || !ai || !ai->RunHoldActive())
        return;
    bool const leadInCombat = bot->IsInCombat();
    bool const memberInCombat = GroupMemberInCombat(bot);
    bool const anyInCombat = leadInCombat || memberInCombat;
    // The run lookup and the party attacker read wait for a fight: a run lead stands held out of combat for most of a run.
    run::RunRec* runRec = anyInCombat ? RunOf(bot) : nullptr;
    bool const isRunLead = runRec && runRec->leader == bot->GetGUID();
    // A stopped or finished record stays for status and events; it owns no new out-of-fight lead engagement.
    bool const runLive = runRec && !run::Ended(*runRec) && !runRec->stopped && runRec->run.state != DungeonRun::State::Done;
    bool const leadOutOfFight = !leadInCombat && isRunLead && runLive;
    bool const mobOnPartyMember = leadInCombat ? MobsOnPartyMember(bot, ai) : leadOutOfFight && MobsOnPartyMemberOf(bot);
    // #858: a fight the party lets go (units it cannot attack only) is no reason to move the held bot; it holds until the flags drop.
    // The lead out of the fight is held by the same rule: a let-go fight must not send it at units the party cannot attack.
    bool const combatLetGo = (leadInCombat || leadOutOfFight) && run::CombatLetGoFor(bot->GetGUID());
    if (!run::RunHoldLiftedForLead(true, isRunLead, runLive, leadInCombat, mobOnPartyMember) || combatLetGo)
        return;
    if (run::RunHoldKeptForRetreat(leadOutOfFight, runRec && runRec->run.retreatOn))
        return;
    // The sight pull's move and hold (AiPlayerbot.DungeonRunLosPull): the tank stays at the point it hid at until the run's own release
    // (a shooter in, a unit on the tank, the time), else this lift would let it walk back into their sight. Asked only once the lift is
    // due (in a fight with a mob on a party member), never on the ticks of a held bot out of combat.
    // #1016: the stand-pull row's tank hold (AiPlayerbot.DungeonRunStandPullLeash): the walk back to the stand placed this hold, and the fight
    // it is for has a mob on a party member by definition, so the lift would send the tank off the stand again. Kept until the run's own
    // release (the tank hurt, a member hit or hurt, a healer hit out of range, the fight's timeout), the lead bot's only. Asked only here, once
    // the fight and the mob on a member are known (the run lookup is not paid on every tick of every held bot).
    auto const runHold = RunHolds().find(bot->GetGUID());
    bool const retreatKept = runHold != RunHolds().end() && runHold->second.spec.keepCombatStay && runRec &&
        runRec->leader != bot->GetGUID() &&
        (runHold->second.spec.retreatGen == 0 ||
            (runRec->runId == runHold->second.spec.retreatRunId &&
                DungeonRun::StandFightBackRetreatLive(runRec->run, runHold->second.spec.retreatStep,
                    runHold->second.spec.retreatGen))) &&
        DungeonRun::StandFightBackRetreatKeepsHold(runRec->run, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
    // The member recall walk (DungeonRun::StandHoldRecallLive) calls a hit member off the stand back while the fight goes on: its hold keeps
    // the stay that executes that walk for as long as the recall is live. The lead's own hold is the tank's (StandTankHoldKeeps above).
    bool const recallKept = runHold != RunHolds().end() && runHold->second.spec.recallToken != 0 && runRec &&
        runRec->leader != bot->GetGUID() && DungeonRun::StandHoldRecallLive(runRec->run, runHold->second.spec.recallToken);
    if (!run::RunHoldLiftedInFightForLead(true, isRunLead, runLive, leadInCombat, mobOnPartyMember,
            (isRunLead && DungeonRun::StandTankHoldKeeps(runRec->run)) || retreatKept || recallKept))
        return;
    if (isRunLead && runRec->run.state == DungeonRun::State::Running && DungeonRun::LosPullKeepsHold(runRec->run))
        return;
    // A straggler's hold from the same live pull is kept too: it is the bot's ground, not a movement order for the fight to lift, and the stay it
    // wrote lives in the non-combat and reaction engines, so the combat engine's chase is untouched. Same run, that step, that move number.
    auto const sightHold = RunHolds().find(bot->GetGUID());
    if (runRec && runRec->run.state == DungeonRun::State::Running && sightHold != RunHolds().end() && sightHold->second.losSerial != 0 &&
        DungeonRun::LosHoldKeptWithPull(sightHold->second.runId, runRec->runId, DungeonRun::LosPullKeepsHold(runRec->run),
            DungeonRun::LosPullHoldIs(runRec->run, sightHold->second.step, sightHold->second.losSerial)))
        return;
    // A straggler's sight hold the live pull no longer keeps is the overlay's own to release: its stay goes now and its movement comes back when the
    // fight ends, through the one owner (never the generic lift below, which would hand the follow back mid-fight or lose what is owed).
    if (ai->SightHoldInstalled())
    {
        ReleaseSightHold(bot, ai, DungeonRun::SightHoldExit::PullEnd);
        return;
    }
    // #1265: out of the fight the lead lifts only for a target inside its pull radius of the lead and clear of unpulled plan packs;
    // with none it keeps its hold and the members fight the mob where they are.
    std::vector<PartyAttacker> picks;
    if (leadOutOfFight)
    {
        picks = PickPartyAttackersForLead(bot, ai, runRec);
        if (picks.empty())
            return;
    }
    bool const runActive = runLive;
    // A run that is still active keeps the bot off its default movement: `follow` lives in the reaction engine, which runs in a
    // fight, and would walk the lead toward its commander mid-pull. Out of the fight ResumeLiftedRunHold puts the run's hold back.
    // A run that has ended (its final stay) hands the bot back to its own movement at once, as the release always has. A lead out of
    // the fight in a party fight is still in that run's fight: it keeps the default off too.
    bool const restoreDefault = run::RunHoldRestoresDefault(runActive, leadInCombat || leadOutOfFight);
    if (auto hold = RunHolds().find(bot->GetGUID()); hold != RunHolds().end())
    {
        hold->second.lifted = true;
        hold->second.leadOutOfFight = leadOutOfFight;
        if (leadOutOfFight && runRec)
        {
            hold->second.engageRunId = runRec->runId;
            hold->second.engageStep = runRec->run.step;
        }
        hold->second.leadEngageDone = !leadOutOfFight;
        hold->second.leadEngageTries = 0;
        hold->second.leadEngageNextMs = 0;
    }
    else if (!restoreDefault)
    {
        // A hold with no order behind it (a rescue before its queued stay ran): remember the lift itself, so the bot gets a
        // movement mode back once the fight is over.
        LiftedRunHold none;
        none.lifted = true;
        none.leadOutOfFight = leadOutOfFight;
        none.leadEngageDone = !leadOutOfFight;
        if (runRec)
        {
            none.runId = runRec->runId;
            none.step = runRec->run.step;
            if (leadOutOfFight)
            {
                none.engageRunId = runRec->runId;
                none.engageStep = runRec->run.step;
            }
        }
        RunHolds()[bot->GetGUID()] = none;
    }
    ai->LiftRunHold(restoreDefault);
    if (leadOutOfFight)
        sLog.outString("TortoiseBots: %s's run hold lifts (a mob is on a party member; the lead was out of the fight)", bot->GetName().c_str());
    else
        sLog.outString("TortoiseBots: %s's run hold lifts (a mob is on a party member)", bot->GetName().c_str());
    if (leadOutOfFight)
    {
        bool const hadVictim = bot->GetVictim() != nullptr;
        bool const engaged = !hadVictim && EngagePartyAttackerForLead(bot, ai, picks);
        if (auto hold = RunHolds().find(bot->GetGUID()); hold != RunHolds().end())
        {
            hold->second.leadEngageDone = engaged || hadVictim;
            hold->second.leadEngageTries = hold->second.leadEngageDone ? kLeadEngageMaxTries : 1;
            hold->second.leadEngageNextMs = NowMs() + kLeadEngageRetryMs;
        }
    }
    // The generation the lift left, after every engagement edit this tick: only a newer movement edit takes the hold away.
    if (auto hold = RunHolds().find(bot->GetGUID()); hold != RunHolds().end())
        hold->second.epoch = ai->MovementEpoch();
}

// A refused or unseen pick must not leave the out-of-fight lead idle for the whole party fight: retry the ranked eligible
// attackers once a second, bounded, while the lead stays idle and the live run's party still fights. A newer movement order
// or the run's end/replacement stops it; ResumeLiftedRunHold then puts the hold back or drops it.
void RetryLiftedLeadEngagement(Player* bot, PlayerbotAI* ai)
{
    if (!bot || !ai || !bot->IsAlive() || bot->IsBeingTeleported())
        return;
    auto const found = RunHolds().find(bot->GetGUID());
    if (found == RunHolds().end())
        return;
    LiftedRunHold& hold = found->second;
    if (!hold.lifted || hold.leadEngageDone)
        return;
    uint32 const now = NowMs();
    if (hold.leadEngageNextMs && now < hold.leadEngageNextMs)
        return;
    bool const leadInCombat = bot->IsInCombat();
    bool const anyInCombat = leadInCombat || GroupMemberInCombat(bot);
    bool const leadIdle = !bot->GetVictim();
    bool const takenOver = ai->HasActiveMovementStrategy() || hold.epoch != ai->MovementEpoch();
    run::RunRec* const runRec = (hold.leadOutOfFight && anyInCombat) ? RunOf(bot) : nullptr;
    bool const runLive = runRec && !run::Ended(*runRec) && !runRec->stopped && runRec->run.state != DungeonRun::State::Done &&
        runRec->leader == bot->GetGUID() &&
        run::RunLeadEngageLiftMatches(hold.engageRunId, runRec->runId, hold.engageStep, runRec->run.step);
    bool const retreatOn = runRec && runRec->run.retreatOn;
    bool const combatLetGo = hold.leadOutOfFight && anyInCombat && run::CombatLetGoFor(bot->GetGUID());
    if (!run::RunLeadEngageRetryAllowed(hold.leadOutOfFight, leadInCombat, anyInCombat, leadIdle, runLive, retreatOn,
            combatLetGo, takenOver, hold.leadEngageTries, kLeadEngageMaxTries))
        return;
    hold.leadEngageNextMs = now + kLeadEngageRetryMs;
    ++hold.leadEngageTries;
    std::vector<PartyAttacker> const picks = PickPartyAttackersForLead(bot, ai, runRec);
    if (!picks.empty() && EngagePartyAttackerForLead(bot, ai, picks))
        hold.leadEngageDone = true;
}

// #846: the other half of the lift. Out of the fight the run's own order goes back when the run still wants it: the same run (not
// restarted), still running, on the step the hold was placed on. A hold whose run ended, was restarted, paused or stopped, moved on
// another step, or was taken over by another movement order is dropped with a note instead of replaying a stale order.
void ResumeLiftedRunHold(Player* bot, PlayerbotAI* ai)
{
    if (!bot || !ai)
        return;
    auto const found = RunHolds().find(bot->GetGUID());
    if (found == RunHolds().end())
        return;
    // The fight decides when the hold comes back; a dead or teleporting bot gets it when it is back.
    if (!bot->IsAlive() || bot->IsBeingTeleported() || bot->IsInCombat())
        return;
    // A lead lifted out of the fight waits for its party's fight too: re-issuing the hold while LiftRunHoldInFight's own
    // GroupMemberInCombat gate still holds would lift and resume it every tick.
    if (found->second.lifted && found->second.leadOutOfFight && GroupMemberInCombat(bot))
        return;
    if (!found->second.lifted)
    {
        // The hold a sight pull's move placed that no fight ever lifted (the last shooter died, or the pack evaded, while the tank was held
        // at the point): the pull is over, so the hold goes with it and the tank gets its movement mode back. Only the hold of this run, on
        // that step, at that point: a newer order or hold of the run is left alone.
        run::RunRec* const losRun = RunOf(bot);
        if (losRun && losRun->leader == bot->GetGUID() && losRun->runId == found->second.runId && !DungeonRun::LosPullKeepsHold(losRun->run) &&
            DungeonRun::LosPullHoldIs(losRun->run, found->second.step, found->second.losSerial))
            // Out of the fight, the owner releases it now and gives the movement mode back (SightHoldExit::CombatEnd):
            // a newer order that owns the bot keeps its movement.
            ReleaseSightHold(bot, ai, DungeonRun::SightHoldExit::CombatEnd);
        return;
    }
    if (found->second.losSerial != 0)
    {
        // The deferred pull end: the stay went when the fight was still on, so the owner gives the movement the hold replaced back now, and the
        // straggler that was following its lead follows it again (never its configured wander default).
        ReleaseSightHold(bot, ai, DungeonRun::SightHoldExit::CombatEnd);
        return;
    }
    LiftedRunHold hold = found->second;
    RunHolds().erase(found);

    run::RunRec* runRec = RunOf(bot);
    bool const sameRun = runRec != nullptr;
    // A movement mode the bot gained meanwhile is someone else's order (a chat `follow`, a pull hold, a kit rebuild): the run does
    // not talk over it.
    run::HoldFate const fate = (ai->HasActiveMovementStrategy() || hold.epoch != ai->MovementEpoch())
        ? run::HoldFate::TakenOver
        : run::RunHoldFate(sameRun, hold.runId, sameRun ? runRec->runId : 0,
              sameRun && !runRec->stopped && runRec->run.state == DungeonRun::State::Running,
              hold.step, sameRun ? runRec->run.step : size_t(-1));
    bool const hasOrder = !hold.spec.verb.empty();
    if (fate != run::HoldFate::PutBack || !hasOrder)
    {
        sLog.outString("TortoiseBots: %s's lifted run hold is dropped (%s)", bot->GetName().c_str(),
            hasOrder ? run::HoldFateNote(fate) : "no order to put back");
        // Out of the fight the bot's own movement mode is safe. A bot left without one would stand where the fight ended
        // until the next order (or, for a masterless one, forever).
        ai->RestoreRunHoldMovement(std::string());
        return;
    }
    if (run::RunHoldRetreatExcluded(hold.spec.keepCombatStay, hold.spec.retreatGen))
    {
        sLog.outString("TortoiseBots: %s's lifted run hold is dropped (the fight-back member retreat ended)",
            bot->GetName().c_str());
        ai->RestoreRunHoldMovement(std::string());
        return;
    }
    std::string code, detail;
    uint32 seq = 0;
    if (!h3::QueueOrder(bot, hold.spec, code, detail, seq))
    {
        sLog.outString("TortoiseBots: %s's lifted run hold cannot go back (%s: %s)", bot->GetName().c_str(), code.c_str(), detail.c_str());
        ai->RestoreRunHoldMovement(std::string());
        return;
    }
    // The re-issue is the run's own order: its new seq must not read as an order from outside (the run pauses over one) or as
    // the player's (a player-led run's order). The run takes the new baseline past it.
    if (runRec)
        runRec->orderSeen[bot->GetGUID()] = seq;
}

// The provenance of the hold the order just placed: the run's own (fromRun) or not. A run hold is remembered (so it can go back after
// a fight) and lifted at once when the bot is already fighting (the order and the fight can start in either order). Never a guess:
// only the executor's flag marks a hold as the run's.
void NoteRunHold(Player* bot, PlayerbotAI* ai, Order const& o)
{
    if (!ai)
        return;
    ai->SetRunHoldActive(o.fromRun);
    if (!o.fromRun)
        return;
    RememberRunHold(bot, o);
    LiftRunHoldInFight(bot, ai);
}

// Whether a sight-pull move may still run: its own pull is live, on the order's step and number. The hold phase counts too: the policy may
// enter it before the engine ran the queued move (the tank was already within the arrival yards), and that move's stay is what keeps the
// tank in cover. A move that outlived its pull (the pull ended between the queue and this tick, a guard ended it, or a newer point was
// picked) moves nobody and places no hold; the queue asks this before its own side effects, so a discarded move cancels nothing either.
bool LosPullMoveLive(Player* bot, Order const& o)
{
    run::RunRec* const rec = bot ? RunOf(bot) : nullptr;
    // An ended record is no run to belong to (a former leader's record stays for status and events, and RunOf may return it first).
    if (!rec || rec->stopped || rec->run.state == DungeonRun::State::Done)
        return false;
    return (rec->run.losPhase == DungeonRun::LosPullPhase::Go || rec->run.losPhase == DungeonRun::LosPullPhase::Hold) &&
        DungeonRun::LosPullHoldIs(rec->run, rec->run.step, o.losSerial);
}

// Whether the run's stand-pull walk back may still run: the bot leads the run and its hold is the live one the order's token names
// (StandHoldWalkLive). The walk the host runs later may find the hold released, cleared, on another step or superseded by a newer walk:
// it runs nothing then, and the queue treats it as a benign drop (#1108: it must not cancel the tank's pending interrupt or an errand).
bool StandHoldWalkLiveFor(Player* bot, Order const& o)
{
    run::RunRec* const holdRec = RunOf(bot);
    return holdRec && holdRec->leader == bot->GetGUID() &&
        DungeonRun::StandHoldWalkLive(holdRec->run, o.standHoldToken);
}

// Whether a queued fight-back member retreat may still run: its run is still active, not led by this bot, on the same
// step, and the pull generation the order carried is still live.
bool FightBackRetreatLiveFor(Player* bot, Order const& o)
{
    return FightBackRetreatLiveFor(bot, o.retreatRunId, o.retreatStep, o.retreatGen);
}

// The bot's current motion in the policy's terms: a straggler hold stops a follow walk and the formation slot walk the follow strategy sent (the station's
// own point move, told by where its spline ends), never a chase or a point move something else placed.
DungeonRun::LosHoldMotion LosHoldMotionOf(Player* bot, PlayerbotAI* ai)
{
    if (!bot || !bot->GetMotionMaster())
        return DungeonRun::LosHoldMotion::Other;
    if (ai && ai->GetAiObjectContext() && bot->movespline && !bot->movespline->Finalized())
    {
        G3D::Vector3 const end = bot->movespline->FinalDestination();
        if (ai::FormationWalkInFlight(ai->GetAiObjectContext()->GetValue<ai::LastMovement&>("last movement")->Get().formationStation, true, end.x, end.y))
            return DungeonRun::LosHoldMotion::FormationWalk;
    }
    switch (bot->GetMotionMaster()->GetCurrentMovementGeneratorType())
    {
        case IDLE_MOTION_TYPE: return DungeonRun::LosHoldMotion::Idle;
        case FOLLOW_MOTION_TYPE: return DungeonRun::LosHoldMotion::Follow;
        case CHASE_MOTION_TYPE: return DungeonRun::LosHoldMotion::Chase;
        default: return DungeonRun::LosHoldMotion::Other;
    }
}

// The sight pull's own stay on a straggler: it stops following the tank's walk to the cover on the ground it stands on, but never through the chat
// shortcut's PlayerbotAI::Reset, which would drop the target, attack target and chase of a bot that is already fighting (#1248). The stay is an overlay
// the bot owns (PlayerbotAI::InstallSightHold: written without the stop-on-add hook, never saved with its AI settings, released by every edit that names
// a movement mode); the host's record only names the pull that placed it (its serial), so the pull's end releases it (ReleaseLosPullHold) and the tick
// checks it (SuperviseSightHold). False: the engines would not take the stay.
bool PlaceLosStragglerHold(Player* bot, PlayerbotAI* ai, Order const& o)
{
    // A hold this pull already placed is refreshed, never placed twice: the stay stands, its record moves to the newer step and move number, and the
    // mode it replaced stays the one it took. A hold of another run moves its run entry with it.
    run::RunRec* const runRec = RunOf(bot);
    auto const live = RunHolds().find(bot->GetGUID());
    if (ai->SightHoldInstalled() && live != RunHolds().end() && live->second.losSerial != 0)
    {
        if (runRec && live->second.runId != runRec->runId)
            EraseSightHoldEntry(live->second.runId, bot->GetGUID());
        live->second.runId = runRec ? runRec->runId : live->second.runId;
        live->second.step = runRec ? runRec->run.step : live->second.step;
        live->second.losSerial = o.losSerial;
        if (live->second.runId != 0)
            RunSightHolds()[live->second.runId].insert(bot->GetGUID());
        return true;
    }
    // The modes this hold takes the bot out of (the follow it was walking on) are the overlay's to remember and give back, engine by engine. Its
    // anchor is the overlay's own point: the bot's stay point (a position entry that is saved with its settings) is never written.
    // A pull's anchor marker is superseded, as an explicit movement order does, so its release cannot drop this stay.
    ai->GetAiObjectContext()->GetValue<ai::PositionMap&>("position")->Get().erase("pull hold");
    // The motion is read before the install: it is the walk the bot was on when the hold took the follow away.
    DungeonRun::LosHoldMotion const motion = LosHoldMotionOf(bot, ai);
    if (!ai->InstallSightHold(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetMapId()))
    {
        if (live != RunHolds().end() && live->second.losSerial != 0)
        {
            EraseSightHoldEntry(live->second.runId, bot->GetGUID());
            RunHolds().erase(live);
        }
        return false;
    }
    // Only the follow walk is stopped here; a chase and a point move keep their motion generator.
    if (DungeonRun::LosStragglerHoldStopsMotion(motion))
        ai->StopMoving();
    TortoiseBots::StayWalkOrdered(ai->GetAiObjectContext()->GetValue<ai::LastMovement&>("last movement")->Get().stayWalk);
    NoteRunHold(bot, ai, o);
    return true;
}

std::string RunVerb(Player* bot, PlayerbotAI* ai, Order const& o)
{
    Player* owner = ObjectAccessor::FindPlayer(o.owner);
    if (!owner || !owner->IsInWorld())
        owner = bot;
    auto const act = [&](char const* key, Event event) { return ai->DoSpecificAction(key, event, true); };

    // A sight pull's move that outlived its pull: reported as carried out (a late refusal would pause the run over an order only the sight
    // pull itself dropped), and it changes nothing.
    if (o.losSerial != 0 && !LosPullMoveLive(bot, o))
    {
        sLog.outString("TortoiseBots: %s's sight-pull move is dropped (the pull it belonged to ended)", bot->GetName().c_str());
        return "ok";
    }

    // #846: only a stay, come or direct step places a hold (the claim's other side is the Run wrapper below: an order that does not take the
    // movement leaves a live sight hold exactly where it is).

    if (o.verb == "follow")
    {
        if (!o.arg.empty() && !act("follow target", Event("tb order", o.arg, owner)))
            return "fail:follow-target";
        // The run withdrawing its wait's walker pull (`stand`) at the wait's deadline: the pull still queued or active on the
        // tank ends here, so its opener cannot fire after the run paused. Orders reach the bot in sequence, so this one
        // follows the pullback it withdraws.
        if (ai::PullStrategy* standPull = ai::PullStrategy::Get(ai))
            if (standPull->IsCommandStationary())
                standPull->CancelStationaryPull();
        return act("follow chat shortcut", Event("tb order", std::string(), owner)) ? "ok" : "fail:follow";
    }
    if (o.verb == "stay")
    {
        // The sight pull's own stay on a straggler (PlaceLosStragglerHold), the pull's hold by its serial, released with it (ReleaseLosPullHold).
        if (o.losSerial != 0)
            return PlaceLosStragglerHold(bot, ai, o) ? "ok" : "fail:strategy-not-registered:stay";
        // A bot-led run withdraws its wait's walker pull on the tank with `stay` (the run's `follow` of the lead is a `stay` there,
        // TbRunOrders.cpp): the stand pull still queued or active ends here, as it does on `follow`.
        if (ai::PullStrategy* standPull = ai::PullStrategy::Get(ai))
            if (standPull->IsCommandStationary())
                standPull->CancelStationaryPull();
        bool const stayed = act("stay chat shortcut", Event("tb order", std::string(), owner));
        if (stayed)
            NoteRunHold(bot, ai, o);
        return stayed ? "ok" : "fail:stay";
    }
    if (o.verb == "come" && o.standHoldToken)
    {
        // #1016: the run's stand-pull tank walk back runs only while its hold is still the run's live one (released, cleared, a new step or a
        // newer walk of the hold since it was queued: dropped, so a delayed `come` never resets the tank after the run let go of the stand).
        if (!StandHoldWalkLiveFor(bot, o))
            return "fail:cancelled";
    }
    if (o.verb == "come" && (o.retreatGen != 0 || o.keepCombatStay) && !FightBackRetreatLiveFor(bot, o))
    {
        sLog.outString("TortoiseBots: %s's fight-back retreat is dropped (the pull it belonged to ended)", bot->GetName().c_str());
        return "ok";
    }
    if ((o.verb == "come" || o.verb == "follow") && o.standReturnToken != 0 && !StandReturnMoveLiveFor(bot, o.standReturnToken))
    {
        sLog.outString("TortoiseBots: %s's firing-stand return move is dropped (the stand is no longer clear)", bot->GetName().c_str());
        return "ok";
    }
    if (o.verb == "come")
    {
        // The stay position is the spot (PullActions.cpp:128-133 writes it the same way); the stay strategy's own trigger
        // ("return to stay position", StayStrategy.cpp:25-30) walks the bot there. An explicit order is a fresh walk (StayWalkOrdered).
        //
        // Only a placement changes the combat-time behaviour (PlanCome): it keeps its target in a fight, and `stay` is kept out of the
        // combat state so reach/LOS micro-movement still works. Every other `come` (a run's walk, a rally, a plain order) resets first,
        // exactly as it always has: a run's pull depends on "return to stay position" answering. A fall back additionally disengages: the
        // swing, the cast and the pet's attack stop, and the bot is held passive on the way, so it leaves instead of re-engaging.
        place::ComePlan const come = place::PlanCome(o.placed, o.disengage, bot->IsInCombat(), o.keepCombatStay);
        if (come.stopFight)
        {
            bot->AttackStop();
            bot->InterruptNonMeleeSpells(false);
            if (Pet* pet = bot->GetPet())
                pet->AttackStop();
        }
        // The stand hold's walk back (#1016) keeps the tank's pull handoff across the reset: PullEndAction handed the mob to the tank's rotation as
        // its current target, attack target and selection, and the reset clears all three (the tank then has to reacquire the pack in the fight).
        bool const keepHandoff = come.reset && o.standHoldToken && bot->IsInCombat();
        Unit* handoffTarget = nullptr;
        ObjectGuid handoffAttack, handoffSelection;
        if (keepHandoff)
        {
            handoffTarget = ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get();
            handoffAttack = ai->GetAiObjectContext()->GetValue<ObjectGuid>("attack target")->Get();
            handoffSelection = bot->GetTarget();
        }
        if (come.reset)
            ai->Reset();
        if (keepHandoff && handoffTarget && handoffTarget->IsAlive() && bot->IsValidAttackTarget(handoffTarget))
        {
            ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Set(handoffTarget);
            ai->GetAiObjectContext()->GetValue<ObjectGuid>("attack target")->Set(handoffAttack);
            bot->SetSelection(handoffSelection);
        }
        ai::PositionMap& positions = ai->GetAiObjectContext()->GetValue<ai::PositionMap&>("position")->Get();
        ai::PositionEntry stay = positions["stay"];
        stay.Set(o.x, o.y, o.z, o.map);
        positions["stay"] = stay;
        ai->SetMovementStrategy("stay");
        if (come.passive)
        {
            // F1: the row owns the passive it adds, so its exit never strips one an owner order set (`hold`, `flee`, `.bot co +passive`).
            // The read of "already passive" happens inside ApplyComePassive, before any `+passive`: a bot that was already passive keeps that
            // passive, and the same row's walk-back `come` keeps the row's token, never its new number. That token also gates the add: a walk
            // back whose row the 10 s cap already ended (the order may live 15 s) moves the bot and adds nothing, instead of turning it passive
            // with no owner left to release it.
            struct Engine
            {
                PlayerbotAI* ai;
                bool PassiveOn() const
                {
                    return ai->HasStrategy("passive", BotState::BOT_STATE_REACTION) ||
                        ai->HasStrategy("passive", BotState::BOT_STATE_NON_COMBAT) ||
                        ai->HasStrategy("passive", BotState::BOT_STATE_COMBAT);
                }
                void AddPassive() const
                {
                    ai->ChangeStrategy("+passive", BotState::BOT_STATE_REACTION);
                    ai->ChangeStrategy("+passive", BotState::BOT_STATE_NON_COMBAT);
                    ai->ChangeStrategy("+passive", BotState::BOT_STATE_COMBAT);
                }
            };
            place::PassiveBook* book = nullptr;
            if (auto rec = Recs().find(bot->GetGUID()); rec != Recs().end())
                book = &rec->second.placePassive;
            Engine engine{ ai };
            place::ApplyComePassive(engine, book, o.seq, o.passiveToken);
        }
        if (come.keepCombatStayOut)
            ai->ChangeStrategy("-stay", BotState::BOT_STATE_COMBAT);
        TortoiseBots::StayWalkOrdered(ai->GetAiObjectContext()->GetValue<ai::LastMovement&>("last movement")->Get().stayWalk);
        // The fight-back stand return and retreat ask for a tighter arrival than the follow range, for this stay point only.
        TortoiseBots::StayWalkSetRange(ai->GetAiObjectContext()->GetValue<ai::LastMovement&>("last movement")->Get().stayWalk, o.x, o.y, o.z,
            o.map, o.stayRangeYd);
        bool const staying = ai->HasStrategy("stay", BotState::BOT_STATE_NON_COMBAT);
        if (staying)
            NoteRunHold(bot, ai, o);
        // A normal stay walk may finish four yards short. Keep the hold,
        // but path to the point itself, including from inside that deadband.
        if (staying && o.fromRun && o.precisePoint && !bot->IsInCombat() && bot->GetMapId() == o.map)
            MovePointCompat(*bot->GetMotionMaster(), 0, o.x, o.y, o.z, MOVE_PATHFINDING);
        return staying ? "ok" : "fail:strategy-not-registered:stay";
    }
    if (o.verb == "attack" || o.verb == "assist")
    {
        ObjectGuid unit = o.unit;
        if (o.verb == "assist")
        {
            Player* who = ObjectAccessor::FindPlayer(o.who);
            Unit* victim = who ? who->GetVictim() : nullptr;
            if (!victim && who)
                victim = ObjectAccessor::GetUnit(*bot, who->GetTarget());
            if (!victim || !victim->IsAlive() || !bot->IsValidAttackTarget(victim))
                return "fail:nothing-to-assist";
            unit = victim->GetGUID();
        }
        if (!bot->GetGroup())
            return "fail:no-party";
        // I13: an explicit order wins over `.tb ignore`: the mob leaves the commander's list before the attack runs.
        if (!RunAttackTarget(bot, ai, owner, unit, o.fromRun))
            return "fail:attack";
        MarkRunAttackTarget(ai, o.fromRun, unit);
        return "ok";
    }
    if (o.verb == "pull")
    {
        // D14: the order's own option text (`[seconds][ ranged|body]`, TbRunOrdersPure.h PullOptionText). A `ranged` or `body` request is
        // recorded on the PullStrategy for this pull only (BeginCommand), exactly as the pullback branch does, and rolled back when the
        // request refuses.
        ai::PullOrderOption option;
        ai::ParsePullOrderOption(o.arg, option);
        // `stand` is a pullback's word: a plain pull walks in, so it is refused here and never inherits a stand command.
        if (option.stationary)
            return "fail:pull-stand-needs-pullback";
        uint32 const delay = PullJoinDelay(false, option);
        bool const command = option.ranged || option.body;
        ai::PullStrategy* const pullStrategy = ai::PullStrategy::Get(ai);
        // A plain pull (no BeginCommand) must not inherit the stand flag of a pullback command still active.
        if (!command && pullStrategy)
            pullStrategy->SetCommandStationary(false);
        // A plain pull order is not a pullback: the tank attacks at the pack even when its kit carries "pull back" for
        // automatic pulls. Recorded for this request only; the pull end clears it.
        if (!command && pullStrategy)
            pullStrategy->SuppressReturn();
        ai::PullStrategy::CommandState commandBefore;
        bool hasCommandBefore = false;
        if (command)
        {
            bool const hadPullBack = ai->HasStrategy("pull back", BotState::BOT_STATE_COMBAT) || ai->HasStrategy("pull back", BotState::BOT_STATE_NON_COMBAT);
            if (ai::PullStrategy* probe = ai::PullStrategy::Get(ai))
            {
                commandBefore = probe->SaveCommand();
                hasCommandBefore = true;
            }
            if (ai::PullStrategy* strategy = ai::PullStrategy::Get(ai))
                strategy->BeginCommand(false, hadPullBack, delay, option.ranged, option.body);
        }
        // I13: an explicit order wins over `.tb ignore`, as for attack above.
        TortoiseBots::i13::NoteExplicitTarget(bot, o.unit);
        if (!act("pull my target", Event("tb order", o.unit, owner)))
        {
            if (!command && pullStrategy)
                pullStrategy->ClearReturnSuppression();
            if (command)
                if (ai::PullStrategy* strategy = ai::PullStrategy::Get(ai))
                {
                    if (hasCommandBefore)
                        strategy->RestoreCommand(commandBefore);
                    else
                        strategy->OnPullEnded();
                }
            return "fail:pull";
        }
        // M2 live evidence (batch 3, C5): a `ranged` order whose tank walked in and meleed left no trace of why. The strategy wants the ranged opening for an
        // explicit order (DecidePullOpening) and falls back to the body pull when the weapon cannot fire (GetRangedBlocker: no weapon, untrained, no spell,
        // no ammo, or the mob inside the shot's dead zone). Say which one in the log so a fallback is read, not guessed.
        if (option.ranged)
            if (ai::PullStrategy* strategy = ai::PullStrategy::Get(ai))
                if (Unit* mob = ObjectAccessor::GetUnit(*bot, o.unit))
                {
                    ai::PullRangedBlocker const blocker = strategy->GetRangedBlocker(bot->GetDistance(mob));
                    if (blocker != ai::PullRangedBlocker::None)
                        sLog.outString("TortoiseBots order: %s seq %u (pull ranged) opens as a body pull: %s", bot->GetName().c_str(), o.seq, ai::PullRangedBlockerName(blocker));
                }
        // L2 (package L): `pull my target` places no hold (only the chat `pullback` and the command layer's PausePartyDpsForPull do), so the damage
        // bots and the healer's damage spells opened on a mob the tank had not reached (M package, observation d). The same party hold as the
        // legacy chat pull, lead-keyed: damage warriors stay on the commander's anchor, every member's window opens only after the pull LANDED
        // (PullActions.cpp RestampPullParty) and ends when the whole pack is on the tank (the order's seconds, AiPlayerbot.PullDpsJoinDelay by
        // default, and the lead cap at the latest), at once when a mob hits a held bot or the tank is under 60 %, and at the latest 15 s after the
        // order if the pull never lands.
        RelaxTankForPull(bot, ai, o.fromRun);
        ai::PausePartyPullHold(bot, delay, true, kPullApproachWindowSeconds);
        if (o.fromRun)
        {
            AnchorPullHoldOnTank(bot);
            HoldRunPullHealers(bot);
        }
        return "ok";
    }
    if (o.verb == "endpull")
        return act("end pull", Event("tb order", std::string(), owner)) ? "ok" : "fail:end-pull";
    // H4: the order verb `release` (ChatActionContext "release"): the dead bot releases its spirit now. Inside a dungeon the core revives it at the
    // instance's entrance (D2). The action's own result is the order's result; a bot that is not dead has nothing to release (`fail:release`).
    if (o.verb == "release")
        return act("release", Event("tb order", std::string(), owner)) ? "ok" : "fail:release";
    if (o.verb == "tame")
    {
        std::string arg = o.arg;
        if (!arg.empty())
        {
            std::istringstream iss(arg);
            std::string first;
            iss >> first;
            std::string firstLower = first;
            for (char& c : firstLower)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (firstLower != "abandon" && firstLower != "rename" && firstLower != "target" &&
                firstLower != "name" && firstLower != "id" && firstLower != "family" && firstLower != "guid")
            {
                ObjectGuid resolved;
                std::string code, detail;
                if (ResolveTarget(bot, owner, arg, resolved, code, detail))
                    arg = "guid " + std::to_string(resolved.GetCounter());
            }
        }
        return act("tame", Event("tb order", arg, owner)) ? "ok" : "fail:tame";
    }
    if (o.verb == "sell")
        return act("sell", Event("tb order", o.arg.empty() ? std::string("gray") : o.arg, owner)) ? "ok" : "fail:sell";
    if (o.verb == "buy")
        return act("buy", Event("tb order", o.arg.empty() ? std::string("vendor") : o.arg, owner)) ? "ok" : "fail:buy";
    if (o.verb == "repair")
        return act("repair", Event("tb order", std::string(), owner)) ? "ok" : "fail:repair";
    if (o.verb == "train")
        return act("trainer", Event("tb order", o.arg.empty() ? std::string("learn") : o.arg, owner)) ? "ok" : "fail:train";
    if (o.verb == "mail")
    {
        if (!tbhost::town::FindNearestMailbox(bot))
            return "fail:no-mailbox";
        std::string const arg = o.arg.empty() ? std::string("take") : o.arg;
        if (act("mail", Event("tb order", arg, owner)))
            return "ok";
        return arg.rfind("take", 0) == 0 ? "fail:mail-none-taken" : "fail:mail";
    }
    if (o.verb == "learn-prof")
    {
        uint32 const skillId = TortoiseBots::prof::SkillIdFromName(o.arg);
        std::string code, detail;
        return tbhost::prof::LearnProfession(bot, skillId, code, detail) ? "ok" : ("fail:" + code);
    }
    if (o.verb == "gather")
    {
        std::string stateOut, detail;
        return tbhost::prof::StartGatherNearest(bot, 150.0f, o.seq, stateOut, detail) ? stateOut : ("fail:" + stateOut);
    }
    if (o.verb == "craft")
    {
        uint32 spellId = 0;
        uint32 count = 1;
        std::istringstream iss(o.arg);
        iss >> spellId >> count;
        if (count == 0)
            count = 1;
        std::string stateOut, detail;
        return tbhost::prof::StartCraft(bot, spellId, count, o.seq, stateOut, detail) ? stateOut : ("fail:" + stateOut);
    }
    if (o.verb == "taxi-learn")
    {
        Creature* npc = tbhost::taxi::NearestFlightMaster(bot, 30.0f);
        if (!npc)
            return "fail:no-flightmaster";
        return tbhost::taxi::Learn(bot, npc) ? "ok" : "fail:taxi-learn";
    }
    if (o.verb == "fly")
    {
        Creature* npc = tbhost::taxi::NearestFlightMaster(bot, 30.0f);
        if (!npc)
            return "fail:no-flightmaster";
        uint32_t const toNode = tbhost::taxi::ResolveNodeArg(bot, o.arg);
        if (!toNode)
            return "fail:no-node";
        std::string failCode;
        return tbhost::taxi::Fly(bot, npc, toNode, &failCode) ? "ok" : ("fail:" + (failCode.empty() ? std::string("fly") : failCode));
    }
    if (o.verb == "ride")
    {
        uint32_t const entry = static_cast<uint32_t>(std::strtoul(o.arg.c_str(), nullptr, 10));
        if (!entry)
            return "fail:bad-entry";
        std::string stateOut;
        return tbhost::ride::StartRide(bot, entry, &stateOut, o.seq) ? stateOut : ("fail:" + (stateOut.empty() ? std::string("ride") : stateOut));
    }
    if (o.verb == "ah")
    {
        if (!tbhost::ah::IsWorldAuctionEnabled())
            return "fail:auction-disabled";
        auto ahResult = [&](bool ok, char const* fallback) -> std::string
        {
            if (ok)
                return "ok";
            std::string const code = tbhost::ah::TakeLastFailCode(bot);
            return "fail:" + (code.empty() ? std::string(fallback) : code);
        };
        std::string const sub = Lower(o.arg);
        if (sub == "list")
            return ahResult(act("ah", Event("tb order", std::string("list"), owner)), "ah-list");
        if (sub == "sell" || sub.rfind("sell ", 0) == 0)
        {
            std::string const param = (sub == "sell") ? std::string("vendor") : o.arg.substr(5);
            return ahResult(act("ah", Event("tb order", param, owner)), "ah-sell");
        }
        if (sub.rfind("buy ", 0) == 0)
            return ahResult(act("ah bid", Event("tb order", o.arg.substr(4), owner)), "ah-buy");
        if (sub == "cancel" || sub.rfind("cancel ", 0) == 0)
        {
            std::string const param = (sub == "cancel") ? std::string("all") : o.arg.substr(7);
            return ahResult(act("ah cancel", Event("tb order", param, owner)), "ah-cancel");
        }
        return "fail:ah-arg";
    }
    if (o.verb == "hold")
    {
        ai->ChangeStrategy("+passive", BotState::BOT_STATE_COMBAT);
        ai->ChangeStrategy("+passive", BotState::BOT_STATE_NON_COMBAT);
        return ai->HasStrategy("passive", BotState::BOT_STATE_COMBAT) ? "ok" : "fail:strategy-not-registered:passive";
    }
    if (o.verb == "free")
    {
        // Drop every order: the factory kit again (it ends a running pull window too), the movement mode follow as engine::Create sets it, and the
        // explicit attack target the attack orders keep.
        ApplyKit(ai, ai->GetForcedRole(), false);
        ai->SetMovementStrategy("follow");
        if (ai::Value<ObjectGuid>* value = ai->GetAiObjectContext()->GetValue<ObjectGuid>("explicit attack target"))
            value->Set(ObjectGuid());
        // The free target is the bot's newest order: a placement's row and its stay go, exactly as on the chat shortcut.
        place::NoteBotOrdered(bot, "free");
        return "ok";
    }
    if (o.verb == "co" || o.verb == "nc")
    {
        ai->ChangeStrategy(o.arg, o.verb == "co" ? BotState::BOT_STATE_COMBAT : BotState::BOT_STATE_NON_COMBAT);
        if (!sPlayerbotAIConfig.bExplicitDbStoreSave)
            sPlayerbotDbStore.Save(ai);
        return "ok";
    }
    if (o.verb == "role")
    {
        // N4a: the role is committed HERE, when the queued order runs (the kit rebuild reads the stored role first), never when the command
        // is typed: a refused or expired order must not change a role.
        RoleSpecWrite write;
        write.roleSet = true;
        write.role = uint8(std::atoi(o.arg.c_str()));
        write.lasting = true;   // only `.tb role` queues a role order: the bot's own role
        bool engineNow = false;
        std::string code, detail;
        return ApplyRoleSpec(bot, write, engineNow, code, detail) ? std::string("ok") : ("fail:" + code);
    }
    if (o.verb == "rekit")
    {
        ApplyKit(ai, ai->GetForcedRole(), false);
        return "ok";
    }
    if (o.verb == "spec")
    {
        RoleSpecWrite write;
        write.specTab = int8(std::atoi(o.arg.c_str()));
        bool engineNow = false;
        std::string code, detail;
        return ApplyRoleSpec(bot, write, engineNow, code, detail) ? std::string("ok") : ("fail:" + code);
    }
    // ---- O6: the verbs the run leader needs (run/TbRunOrders.cpp), reached through QueueOrder only ----
    if (o.verb == "move-direct")
    {
        // CommanderMoveDirect for the lead (Commander.cpp:3810): a straight walk (no path) to the point; the AI would re-plan it on the navmesh at its next
        // step (the stay spot is ahead), so it sleeps for the walk, at most 4 s (RemoteCommander::kDirectMaxSleepMs), and not in a fight. The point's z is
        // the floor the judge read under it.
        // R6 (review item 7, round 2): the straight line is read again where it is walked (the judge read it when the order was made; the bot may have moved since),
        // with the same move rule as the judge (TbRunLiquid.h): wet samples only as the contiguous prefix that holds the bot's own spot, the end dry.
        // Review fix 4: the order was queued up to 15 s ago for a bot on map `o.map`. A bot that is teleporting (GetMap() asserts with no map) or stands on another
        // map by now must not walk this point's coordinates on that map: the order fails, the run hears it as a late failure.
        // Codex review fix: the map id is equal for two copies of a dungeon, so the instance recorded at queueing must match too (PointOnBotMap; 0 = not recorded).
        Map* const map = bot->FindMap();
        if (!map || bot->IsBeingTeleported() || !PointOnBotMap(o.map, o.instance, bot->GetMapId(), bot->GetInstanceId()))
            return "fail:wrong-map";
        if (o.directJoin != DirectJoinNone)
        {
            // A direct step's follower (CommanderMoveDirect's own route, TortoiseBots commit 562459f15): to the lead bot's spot on the navmesh first, then its
            // straight line across the hole, in one spline because a follower runs one queued movement a tick. The join the judge admitted is read again
            // here from where the bot stands now: a path that no longer reaches the launch, or a straight approach that is no longer beside it on its floor
            // in its sight, fails the order instead of walking through a wall. The straight leg to the point is the lead bot's line, read where it is walked.
            G3D::Vector3 const from(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
            G3D::Vector3 const landing(o.x, o.y, o.z);
            G3D::Vector3 const launch(o.launchX, o.launchY, o.launchZ);
            bool const toLaunch = o.directJoin == DirectJoinPath || o.directJoin == DirectJoinStraight;
            G3D::Vector3 const& lineFrom = toLaunch ? launch : from;
            if (run::liquid::SegmentPrefixRefusedOnMap(map, lineFrom.x, lineFrom.y, lineFrom.z, landing.x, landing.y, landing.z))
                return "fail:liquid";
            Movement::PointsArray route;
            if (o.directJoin == DirectJoinPath)
            {
                PathGenerator path(bot);
                bool const calculated = PathCalculateCompat(path, from, launch, false);
                uint32 const type = PathTypeCompat(path);
                G3D::Vector3 const end = PathActualEndCompat(path);
                bool const complete = calculated && (type & PATHFIND_NORMAL) && !(type & (PATHFIND_INCOMPLETE | PATHFIND_NOPATH | PATHFIND_SHORTCUT)) &&
                    (end - launch).length() <= 2.0f && PathPointsCompat(path).size() >= 2 &&
                    PathLengthCompat(path) <= RemoteCommander::kDirectMaxGatherPath;
                if (!complete)
                    return "fail:too-far";
                route = PathPointsCompat(path);
            }
            else if (o.directJoin == DirectJoinStraight)
            {
                float const h = RemoteCommander::kDirectLosHeight;
                float const horizontal = std::sqrt((from.x - launch.x) * (from.x - launch.x) + (from.y - launch.y) * (from.y - launch.y));
                bool const near = horizontal <= RemoteCommander::kDirectNearLead &&
                    std::fabs(from.z - launch.z) <= RemoteCommander::kDirectNearLeadVertical;
                if (!near || !IsInLineOfSightCompat(map, from.x, from.y, from.z + h, launch.x, launch.y, launch.z + h))
                    return "fail:too-far";
                route.push_back(from);
            }
            else
            {
                float const h = RemoteCommander::kDirectLosHeight;
                if (!IsInLineOfSightCompat(map, from.x, from.y, from.z + h, landing.x, landing.y, landing.z + h))
                    return "fail:too-far";
                route.push_back(from);
            }
            auto const append = [&route](G3D::Vector3 const& point)
            {
                if (route.empty() || (route.back() - point).length() > 0.3f)
                    route.push_back(point);
            };
            if (toLaunch)
                append(launch);
            append(landing);
            if (route.size() < 2)
                route.push_back(landing);
            ai->DropQueuedMovementOrders();
            // The party follows the lead bot again after the crossing, as after a plain move (FormUpOnLead: the follow shortcut, then the spline).
            (void)act("follow chat shortcut", Event("tb order", std::string(), owner));
            bot->GetMotionMaster()->Clear();
            MoveSplineInitCompat init(*bot, "move-direct");
            init.MovebyPath(route);
            init.SetWalk(false);
            init.Launch();
            if (!bot->IsInCombat())
            {
                float length = 0.0f;
                for (std::size_t i = 1; i < route.size(); ++i)
                    length += (route[i] - route[i - 1]).length();
                float const speed = bot->GetSpeed(MOVE_RUN) > 1.0f ? bot->GetSpeed(MOVE_RUN) : 7.0f;
                ai->SetActionDuration(std::min<uint32>(uint32(length / speed * 1000.0f) + sPlayerbotAIConfig.reactDelay,
                    RemoteCommander::kDirectMaxSleepMs));
            }
            // A follower crossing ends on the follow shortcut: that is not a hold.
            ai->SetRunHoldActive(false);
            return "ok";
        }
        if (run::liquid::SegmentPrefixRefusedOnMap(map, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), o.x, o.y, o.z))
            return "fail:liquid";
        ai->DropQueuedMovementOrders();
        ai->Reset();
        ai->SetMovementStrategy("stay");
        WriteStay(ai, o.x, o.y, o.z, o.map);
        TortoiseBots::StayWalkOrdered(ai->GetAiObjectContext()->GetValue<ai::LastMovement&>("last movement")->Get().stayWalk);
        bot->GetMotionMaster()->Clear();
        bot->GetMotionMaster()->MovePoint(0, o.x, o.y, o.z, false);
        if (!bot->IsInCombat())
        {
            float const dx = o.x - bot->GetPositionX(), dy = o.y - bot->GetPositionY(), dz = o.z - bot->GetPositionZ();
            float const length = std::sqrt(dx * dx + dy * dy + dz * dz);
            float const speed = bot->GetSpeed(MOVE_RUN) > 1.0f ? bot->GetSpeed(MOVE_RUN) : 7.0f;
            ai->SetActionDuration(std::min<uint32>(uint32(length / speed * 1000.0f) + sPlayerbotAIConfig.reactDelay, 4000u));
        }
        bool const staying = ai->HasStrategy("stay", BotState::BOT_STATE_NON_COMBAT);
        if (staying)
            NoteRunHold(bot, ai, o);
        return staying ? "ok" : "fail:strategy-not-registered:stay";
    }
    if (o.verb == "pullback")
    {
        // A wait's walker pull (`stand`) fires at its exact queued unit or not at all: the walker may have unloaded, moved, joined a
        // fight or gained a neighbor since the run vetted it, and `pull my target` would fall back to the requester's selection. Dropped
        // as an invalid target, which the run reads as "read the walker again", never as a pause.
        {
            ai::PullOrderOption standOption;
            ai::ParsePullOrderOption(o.arg, standOption);
            if (standOption.stationary && !run::WaitWalkerStillVetted(bot, ObjectAccessor::GetUnit(*bot, o.unit)))
                return "fail:invalid-target";
        }
        // The chat action `pullback my target` (PullbackMyTargetAction, PullActions.cpp:278) is not in the slice's action context, so its steps are done here
        // with the same public calls: the tank's "pull back" strategy on for this pull, the per-command mode recorded on the PullStrategy (the return leg and
        // the ranged opening read it), then `pull my target` (the same request action), and everything rolled back when the request refuses. The pull
        // anchor is the tank's own spot: it is where the party hold stands and where the tank returns to after the shot (the event's owner is the tank itself
        // for a run order, so the request's "pull" position is the same spot). The stay position is written there, the way `come` writes it, before the
        // request runs (the facts' leadStayKnown, and the walk back after a pick-up).
        WriteStay(ai, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetMapId());
        ai::PullOrderOption option;
        ai::ParsePullOrderOption(o.arg, option);
        uint32 const delay = PullJoinDelay(true, option);
        bool const hadPullBack = ai->HasStrategy("pull back", BotState::BOT_STATE_COMBAT) || ai->HasStrategy("pull back", BotState::BOT_STATE_NON_COMBAT);
        ai::PullStrategy::CommandState commandBefore;
        bool hasCommandBefore = false;
        if (ai::PullStrategy* probe = ai::PullStrategy::Get(ai))
        {
            commandBefore = probe->SaveCommand();
            hasCommandBefore = true;
        }
        ai->ChangeStrategy("+pull back", BotState::BOT_STATE_ALL);
        if (ai::PullStrategy* strategy = ai::PullStrategy::Get(ai))
        {
            strategy->BeginCommand(true, hadPullBack, delay, option.ranged, option.body);
            strategy->SetCommandStationary(option.stationary); // `stand`: the shot from this spot, never a walk to a firing position
        }
        if (!act("pull my target", Event("tb order", o.unit, owner)))
        {
            if (ai::PullStrategy* strategy = ai::PullStrategy::Get(ai))
            {
                if (hasCommandBefore)
                    strategy->RestoreCommand(commandBefore);
                else
                    strategy->OnPullEnded();
            }
            if (!hadPullBack)
                ai->ChangeStrategy("-pull back", BotState::BOT_STATE_ALL);
            return "fail:pullback";
        }
        RelaxTankForPull(bot, ai, o.fromRun);
        ai::PausePartyPullHold(bot, delay, true, kPullApproachWindowSeconds);   // L2: the same lead-keyed hold as `pull`, from the order's seconds or AiPlayerbot.PullBackDpsJoinDelay
        if (o.fromRun)
        {
            AnchorPullHoldOnTank(bot);
            HoldRunPullHealers(bot);
        }
        return "ok";
    }
    if (o.verb == "focus")
    {
        // CommanderFocus (Commander.cpp:3322) for the plain target: the skull on the unit in the bot's group, which STAYS for the fight (the engine's
        // "rti target" reads it every tick; no other order of the run puts it back), the bot off its stay, its "rti" on skull, then the attack on it.
        Group* group = bot->GetGroup();
        if (!group)
            return "fail:no-party";
        // I13: a focus is an explicit order too: it takes the mob off the commander's ignore list before the mark goes on.
        TortoiseBots::i13::NoteExplicitTarget(bot, o.unit);
        group->SetTargetIcon(uint8(MarkIndex("skull")), o.unit, owner->GetGUID());
        ai->DropQueuedMovementOrders();
        ai->EndStayForOrder();
        // The legacy `rti` action only sets the value of that name (RtiAction.cpp:31) and tells the player; the action is not in the slice's context.
        if (ai::Value<std::string>* rti = ai->GetAiObjectContext()->GetValue<std::string>("rti"))
            rti->Set("skull");
        else
            return "fail:focus-rti";
        if (ai::Value<Unit*>* value = ai->GetAiObjectContext()->GetValue<Unit*>("rti target"))
            value->Reset();
        if (act("attack rti target", Event("focus skull", std::string(), owner)))
        {
            MarkRunAttackTarget(ai, o.fromRun, o.unit);
            return "ok";
        }
        // N6: "attack rti target" refuses when the marked unit is not in the bot's sight yet: the value `rti target` (RtiTargetValue.h CalculateMark) needs the unit
        // within AiPlayerbot.SightDistance AND in line of sight, and a pack is marked before the pull, usually out of both. The order is the MARK, and it is
        // set (group icon + `rti` value above): the tank's and the damage bots' own target picks read it every tick (CalculateFocus) as soon as the unit is
        // seen. So when the value says "not visible yet" the order did what it can do now and the answer is ok; any other refusal (the unit is visible and the
        // attack is still refused: evading, dead, charmed, out of the order range) stays fail:focus.
        // R6 (review item 8): ok ONLY when the marked unit exists, is alive, stands on the bot's map and the value is empty for the reason this comment names
        // (not in sight / out of range yet). An empty value over a dead, despawned or foreign-map unit is a failed order, not a mark that waits.
        ai::Value<Unit*>* seen = ai->GetAiObjectContext()->GetValue<Unit*>("rti target");
        Unit* marked = ObjectAccessor::GetUnit(*bot, o.unit);
        if (seen && !seen->Get() && FocusMarkWaits(marked != nullptr, marked && marked->IsInWorld(), marked && marked->IsAlive(),
                marked && marked->GetMapId() == bot->GetMapId()))
            return "ok";
        return "fail:focus";
    }
    if (o.verb == "rest")
    {
        // OrderRest (commands/BotCommandContext.cpp:124): drink when the mana is short, eat when the health is, "rest to full" so the resume triggers go on
        // to 100 %, and the bot sits out the meal (30 s). Nothing short = nothing to do = ok. The actions refuse in a fight (isUseful): fail:rest-in-combat:<condition>.
        bool const needMana = bot->GetPowerType() == POWER_MANA && bot->GetPower(POWER_MANA) < bot->GetMaxPower(POWER_MANA);
        bool const needHealth = bot->GetHealth() < bot->GetMaxHealth();
        if (!needMana && !needHealth)
            return "ok";
        if (!bot->IsAlive())
            return "fail:rest-dead";
        // maro-restcap-1209: a run member is stocked from the vendor ration ladder (food, and water for mana users) when it runs low,
        // so the run's rest drinks instead of regenerating (TortoiseBots.AutoFood; the pool, free and hire paths are unchanged).
        // Only while the run is live: an ended record stays in the table for `status` and `events`, and a manual rest after it is
        // no run rest.
        run::RunRec* const restRec = RunOf(bot);
        bool const inActiveRun = restRec && !run::Ended(*restRec);
        if (autofood::RunRestStocksRations(autofood::Enabled(), inActiveRun, needMana, needHealth))
        {
            autofood::RunRestRations const rations = autofood::RunRestWants(needMana, needHealth);
            autofood::StockRations(bot, true, "dungeon-run rest", rations.food, rations.drink, false);
        }
        ai::Value<bool>* restToFull = ai->GetAiObjectContext()->GetValue<bool>("rest to full");
        if (restToFull)
            restToFull->Set(true);
        bool rested = false;
        if (needMana && act("drink", Event("tb order", std::string(), owner)))
            rested = true;
        if (needHealth && act("food", Event("tb order", std::string(), owner)))
            rested = true;
        if (rested)
        {
            ai->SetActionDuration(30000);
            return "ok";
        }
        if (restToFull)
            restToFull->Set(false);
        // N6: no meal was started. In a fight that is a real refusal (the actions refuse in combat). Out of combat the bot has nothing to eat or drink (no item,
        // or below the bot's own "should drink/eat" floors): it rests by regeneration, which the engine does for a bot that stands out of combat, and the order
        // is "ok" (it ends by the policy's own health and mana floors or its rest cap, not by an action). Before N6 this was a bare fail:rest and the run logged a
        // late failure for every rest of a bot without food.
        // Named (#947, mara-9): the policy sends the rest again within seconds (the combat flags linger after the last enemy dies) instead of
        // after its full 20 s resend. The suffix says which condition fired (the run note quotes it); "rest-in-combat" stays the policy's match.
        if (bot->IsInCombat())
            return "fail:rest-in-combat:self";
        if (ai->IsGroupMemberNearInCombat())
            return "fail:rest-in-combat:member";
        if (ai->GetAiObjectContext()->GetValue<bool>("has attackers")->Get())
            return "fail:rest-in-combat:attackers";
        return "ok";
    }
    if (tactics::IsTacticalVerb(o.verb))
        return tactics::Run(bot, ai, o.verb, o.arg, o.unit, owner, o.seq);
    return "fail:unknown-verb";
}

// The order's one way in, and the sight pull's hold ownership around it. #846: only a stay, come or direct step places a hold; every other order
// ends an ordinary hold's claim, so a later lift never touches a stay the run did not place and a remembered hold is not put back over a newer
// order. A live sight hold is not touched before the order runs: an unrelated order (a repair, a sell, a tactic) leaves the movement alone and the
// hold stays the pull's - dropping its record there would orphan the stay it installed, and the pull's end could never give the follow back. An
// order that does take the movement releases it as SightHoldExit::NewerMovementOrder: its own mode owns the bot from then on.
std::string Run(Player* bot, PlayerbotAI* ai, Order const& o)
{
    auto const sightHeld = RunHolds().find(bot->GetGUID());
    // A deferred hold (a pull that ended in a fight: its stay is off, its movement owed at the fight's end) still belongs to the pull.
    bool const sightOwned = sightHeld != RunHolds().end() && sightHeld->second.losSerial != 0 &&
        (ai->RunHoldActive() || ai->SightHoldActive() || sightHeld->second.lifted);
    uint32 sightSerial = 0;
    if (sightOwned)
        sightSerial = sightHeld->second.losSerial;
    bool const holdOrder = o.verb == "stay" || o.verb == "come" || o.verb == "move-direct";
    if (!holdOrder && !sightOwned)
    {
        ai->SetRunHoldActive(false);
        RunHolds().erase(bot->GetGUID());
    }
    std::string const result = RunVerb(bot, ai, o);
    // A player's order always wins: the AI may sleep on downtime (a meal, a failed cast's back-off), the order acts now.
    // Standing ends a meal; the calm orders let it go on.
    if (ai::OrderWakesBot(o.verb) && (result == "ok" || result.compare(0, 7, "pending") == 0))
    {
        if (ai::OrderStandsBot(o.verb) && bot->IsSitState() && !bot->IsInCombat())
            bot->SetStandState(UNIT_STAND_STATE_STAND);
        ai->ClearActionClock();
    }
    // A hold order installed its own hold (or refreshed this one): the record is its own now, never a stale sight claim. Any other order that took
    // the movement (its stay is gone, a mode the hold had taken came back, or the flag changed hands) ends the hold here, before a later pull end
    // could give the hold's follow back over the order. An unrelated order leaves both the stay and the record with the pull.
    if (sightOwned && !holdOrder)
    {
        auto const after = RunHolds().find(bot->GetGUID());
        bool const stillOurs = after != RunHolds().end() && after->second.losSerial == sightSerial;
        // An installed hold is untouched while its stay stands and none of its modes came back; a deferred one (its stay already off, its movement
        // owed at the fight's end) while no mode has appeared. Anything else is the order's movement now.
        // A straggler's overlay answers for itself: any edit of a movement mode released it (PlayerbotAI::ChangeStrategy).
        bool const untouched = stillOurs && (ai->SightHoldActive() ? true : after->second.lifted ? (!ai->HasActiveMovementStrategy() && after->second.epoch == ai->MovementEpoch()) : SightHoldStands(ai));
        if (!untouched)
            ReleaseSightHold(bot, ai, DungeonRun::SightHoldExit::NewerMovementOrder);
    }
    return result;
}

// Queues one order for one bot. Empty string = queued (seq in `seq`), else the refusal code and detail in `code`/`detail`.
bool Enqueue(Player* bot, Order order, std::string& code, std::string& detail, uint32& seq)
{
    PlayerbotAI* ai = AiOf(bot);
    if (!ai || !ai->GetAiObjectContext())
    {
        code = "no-engine";
        detail = "the bot has no running engine (`.tb engine <bot> on`)";
        return false;
    }
    BotRec& rec = Recs()[bot->GetGUID()];
    if (rec.queue.size() >= OrderQueueMax)
    {
        code = "queue-full";
        detail = "the bot's engine is not ticking: " + std::to_string(rec.queue.size()) + " orders wait";
        return false;
    }
    order.seq = ++SeqCounter();
    order.queuedAt = NowMs();
    seq = order.seq;
    if (!order.placeMaintenance)
        rec.commandSeq = order.seq;
    rec.seq = order.seq;
    rec.verb = order.verb;
    rec.result = "queued";
    rec.ring.Push(order.seq, order.verb, "queued");
    Outcomes().Push(order.seq, "queued");
    rec.queue.push_back(std::move(order));
    return true;
}

std::string JoinFrom(std::vector<std::string> const& words, size_t from)
{
    std::string out;
    for (size_t i = from; i < words.size(); ++i)
        out += (out.empty() ? "" : " ") + words[i];
    return out;
}

}

// #1029 follow-up #5: whether a dungeon run, a group fill, the dungeon finder or a server-formed crew holds this bot's role right now.
// The temporary-role check of ApplyRoleSpec read the stored roles only, so a run leader whose lasting role is already tank (active ==
// lasting) passed it, and a `.tb spec <tank> <dps tree>` dropped Righteous Fury mid-run. The holders are asked directly instead.
bool RoleHeldByFeature(Player* bot)
{
    if (!bot)
        return false;
    ObjectGuid const guid = bot->GetGUID();
    return run::LiveRunMember(guid) || TortoiseBots::lfg::FillHoldsBot(guid) || TortoiseBots::groupfinder::ListingHoldsBot(guid) ||
        TortoiseBots::botlfg::IsCrewMember(guid);
}

bool QueueRekit(Player* bot, std::string& code, uint32* seq)
{
    if (!AiOf(bot))
    {
        code = "no-engine";
        return false;
    }
    Order order;
    order.verb = "rekit";
    order.owner = bot->GetGUID();
    std::string detail;
    uint32 number = 0;
    if (!Enqueue(bot, std::move(order), code, detail, number))
        return false;
    if (seq)
        *seq = number;
    return true;
}

void ApplyMaster(Player* commander, std::vector<Player*> const& bots, Player* leader, std::vector<MasterRow>& rows)
{
    bool const release = commander == nullptr;
    // BG2 live row 5 (review F2): the KIND is per bot, read from the core's own instance and team facts for that bot, with the
    // commander's instance beside it.
    uint32 const commanderInstance = (!release && commander) ? commander->GetBattlegroundId() : 0;
    if (rows.size() < bots.size())
        rows.resize(bots.size());
    std::vector<Player*> boundBots;   // what really bound or released: h3's table, after the host's answer
    std::vector<cmd::life::Kind> boundKinds;   // one per boundBots entry
    for (size_t i = 0; i < bots.size(); ++i)
    {
        Player* bot = bots[i];
        MasterRow& row = rows[i];
        row.bot = bot;
        if (!bot || row.refused)
            continue;
        ObjectGuid const guid = bot->GetGUID();
        cmd::life::Kind kind = cmd::life::Kind::Normal;
        if (release)
        {
            // N4b: the host's answer is checked; on a failure nothing changes (the binding table is written only after the host accepted it).
            if (!TortoiseBots::BotManager::Instance().ClearBotMaster(guid))
            {
                row.refused = true;
                row.code = "release-failed";
                row.detail = "the host could not release the master of this bot (it is not a logged-in host bot)";
                continue;
            }
            SetCommander(guid, ObjectGuid::Empty);
        }
        else
        {
            // What the engine's own hire flow does with a master (BotManager::BindBotMaster: the host's master guid and the engine's pointer), and the
            // binding `IsInCommandedGroup` answers from. The party is not touched: the commander stays outside it (spec D2).
            if (!TortoiseBots::BotManager::Instance().BindBotMaster(guid, commander->GetGUID()))
            {
                row.refused = true;
                row.code = "bind-failed";
                row.detail = "the host refused to bind this bot to that commander (it is not a logged-in host bot)";
                continue;
            }
            SetCommander(guid, commander->GetGUID());
            // The kind THIS bot gets, decided where the binding check will read it: both in one match instance and on one team.
            cmd::master_bind::Facts bgFacts;
            bgFacts.botInstance = bot->GetBattlegroundId();
            bgFacts.commanderInstance = commanderInstance;
            bgFacts.sameTeam = bot->GetBGTeam() == commander->GetBGTeam();
            kind = cmd::master_bind::IsBgBind(bgFacts) ? cmd::life::Kind::Bg : cmd::life::Kind::Normal;
            Group* group = bot->GetGroup();
            row.commanderName = commander->GetName();
            row.commanderInParty = group && group->IsMember(commander->GetGUID());
        }
        row.bound = true;
        boundBots.push_back(bot);
        boundKinds.push_back(kind);
        // The kit depends on the binding (the commanded threat back-off, AiFactory.cpp:633-642): a running engine rebuilds it at its next tick.
        if (AiOf(bot))
        {
            std::string code;
            row.seq = 0;
            row.queued = QueueRekit(bot, code, &row.seq);
            if (!row.queued)
            {
                row.rekitRefused = true;
                row.rekitCode = code;
            }
        }
    }
    cmd::NoteMaster(boundBots, boundKinds, leader, commander, commanderInstance);   // P1: the commander record (lead, boundAt) beside h3's table — only what really bound (or was released), each with its own kind
}

// ---- the engine hooks ----

// H4 (slice 4, spec section 2): who offered the dead bot a resurrection, when that is a member of its party or its commander (a stranger's offer is
// DECLINED: the bot does nothing, the offer lapses by itself; the legacy action would accept any). The core keeps the pending offer on the Player
// (Player::SetResurrectRequestData, Player.cpp:26007); `IsResurrectRequestedBy` is the public question. Reading the Player's own state replaces a capture
// of SMSG_RESURRECT_REQUEST in the session: the same fact, on the world thread, with no packet to parse.
Player* ResurrectOffererOf(Player* bot)
{
    if (!bot || bot->IsAlive() || !bot->IsResurrectRequested())
        return nullptr;
    if (Group* group = bot->GetGroup())
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            if (slot.guid != bot->GetGUID() && bot->IsResurrectRequestedBy(slot.guid))
                if (Player* member = ObjectAccessor::FindPlayer(slot.guid); member && member->IsInWorld())
                    return member;
    if (Player* commander = CommanderOf(bot); commander && bot->IsResurrectRequestedBy(commander->GetGUID()))
        return commander;
    return nullptr;
}

// F1: an order that just ran, for the fall back's passive record (TbPlacePlan.h). A `come` keeps the row's owner token; `hold`, `flee` and an
// owner's `+passive` take the record over. A plain come/attack/follow leaves the record alone, so the row still releases its own passive on
// every exit path.
void NoteRanOrderPassive(BotRec& rec, Order const& order)
{
    place::NoteRanPassive(rec.placePassive, order.verb, order.arg, order.disengage, order.seq);
}

void BeforeEngineTick(Player* bot, PlayerbotAI* ai)
{
    if (!bot || !ai)
        return;
    ObjectGuid const guid = bot->GetGUID();

    // The sight pull's hold does not outlive its bot (SightHoldExit::Death): a dead straggler's record and stay go now, so the corpse run and the
    // resurrected bot are not walked by a stay nobody owns. A bot without one pays a map lookup.
    if (!bot->IsAlive())
        ReleaseLosStragglerHoldOnDeath(bot);

    // The sight hold's overlay never outlives what placed it (SuperviseSightHold): a missed release path leaves nothing parked.
    SuperviseSightHold(bot, ai);

    // M3 (D7): re-enforce the per-bot toggle settings every tick, so a ResetStrategies or a `co`/`nc` change of the same
    // strategy does not win over the host table.
    tactics::BeforeTick(bot, ai);

    // #846: a run-issued hold never roots a bot in a fight. The moment the bot fights a mob on a party member it is
    // lifted (the tank has to move and taunt); out of the fight the run's own order goes back, or is dropped when the run
    // no longer wants it.
    SuperviseStandReturnHold(bot, ai);
    SuperviseFightBackRetreatHold(bot, ai);
    LiftRunHoldInFight(bot, ai);
    RetryLiftedLeadEngagement(bot, ai);
    ResumeLiftedRunHold(bot, ai);

    // #313 (b): a healer the run's pull holds on its own spot is let go the moment the tank leaves its reach or its sight.
    SuperviseRunPullHealer(bot, ai);

    // #1116 f2: a leash or tether walk under way is checked again for a ring that appeared on it, and stopped before the member
    // enters one. It runs before the two supervise calls, so a walk they send this tick is the record they make below.
    RecheckGuardedPartyWalk(bot, ai);
    // dmn-r10: the guarded support route is the spline the guard read; a spline that took its place (a generator's re-path, a later move) is
    // read by the same guard before it walks on, and a pet on a unit the leash holds it from is recalled.
    ai::StandLeashRouteSupervise(ai, bot);
    ai::StandLeashPetSupervise(ai, bot);
    // #945: a member past the stand-pull leash's edge is walked back inside it.
    bool const leashWalked = SuperviseStandLeash(bot, ai);
    // #1049: ... and one past the fight tether's bound (the tank's, or the stand's) when the leash left it alone this tick.
    SuperviseFightTether(bot, ai, leashWalked);

    // H4: a dead bot with a pending resurrection from its own party answers it ("accept resurrect", the legacy action, with the offerer's guid as the event's
    // object: the shape the action reads). At most once per second per bot; the core's accept (ResurrectResponse, Response 0 = accept, MiscHandler.cpp:507-534)
    // is what the engine side turns the action into.
    if (!bot->IsAlive() && bot->IsResurrectRequested() && ActionRegistered(ai, "accept resurrect"))
        if (Player* offerer = ResurrectOffererOf(bot))
        {
            // A body the run's revive read found in a live, unpulled pack's reach (RunRec::rezBodyHeld, DungeonRunPolicy.h
            // SyncRezBodyHeld). The raise does not land on the corpse: the core records the caster's own place when the spell
            // lands, lifted onto the floor there, and teleports the member to it when it answers (Player::SetResurrectRequestData,
            // Player::ResurrectUsingRequestData). That recorded place cannot be read from the module, and the caster's place a
            // tick later is not it: a caster that walked out of the pack after the spell landed would still raise the member in
            // it. So no offer is taken over a held body; it is declined instead (which clears the core's single request slot,
            // so a later offer is judged afresh), and the run's far-body rescue raises the member at the lead bot where its rules
            // allow. The hold is the run's alone while it is active: an ended run's record (RunOf's fallback) or a paused one
            // keeps its last copy, and a body released by hand afterwards is nobody's to veto.
            run::RunRec* const heldRec = RunOf(bot);
            bool const held = heldRec && heldRec->run.state == DungeonRun::State::Running &&
                std::find(heldRec->rezBodyHeld.begin(), heldRec->rezBodyHeld.end(), bot->GetName()) != heldRec->rezBodyHeld.end();
            if (held)
            {
                if (bot->GetSession())
                {
                    WorldPackets::Misc::ResurrectResponse decline{ WorldPacket(CMSG_RESURRECT_RESPONSE) };
                    decline.Response = 1;
                    bot->GetSession()->HandleResurrectResponse(decline);
                    sLog.outString("TortoiseBots: %s declined the resurrection offered by %s: its body lies in a live pack the run "
                        "does not revive in, and the raise lands where the caster stood when the spell landed, a place the run "
                        "cannot check", bot->GetName().c_str(), offerer->GetName().c_str());
                }
            }
            else
            {
                uint32 const nowMs = NowMs();
                uint32& last = LastAcceptMs()[guid];
                if (!last || nowMs - last >= 1000)
                {
                    last = nowMs;
                    bool const done = ai->DoSpecificAction("accept resurrect", Event("resurrect request", offerer->GetGUID(), bot), true);
                    sLog.outString("TortoiseBots: %s answers the resurrection offered by %s: %s", bot->GetName().c_str(), offerer->GetName().c_str(), done ? "accepted" : "the action did not accept");
                }
            }
        }

    // N7 (package N): a resurrection request that is NOT from the bot's party or its commander (a GM or a player outside) is DECLINED, not left pending: the core
    // keeps one request per player and refuses a second caster's while one is stored (Spell::EffectResurrect, SpellEffects.cpp:3833), so a stranger's request
    // would block the party priest and the body would wait. The core's own decline: ResurrectResponse with Response != 0 clears the request whoever sent it
    // (WorldSession::HandleResurrectResponse, MiscHandler.cpp:511-515).
    if (!bot->IsAlive() && bot->IsResurrectRequested() && !ResurrectOffererOf(bot) && bot->GetSession())
    {
        WorldPackets::Misc::ResurrectResponse decline{ WorldPacket(CMSG_RESURRECT_RESPONSE) };
        decline.Response = 1;
        bot->GetSession()->HandleResurrectResponse(decline);
        sLog.outString("TortoiseBots: %s declined a resurrection request from outside its party and commander", bot->GetName().c_str());
    }

    // A brain that was built after `.tb role` (the engine was off, or it was rebuilt) starts with no forced role: the stored role is applied
    // before its first tick, so the kit it runs is the one the role asks for.
    if (auto role = Roles().find(guid); role != Roles().end() && ai->GetForcedRole() != role->second)
        ApplyKit(ai, role->second, true);
    else if (ai->GetForcedRole() == 0 && Roles().find(guid) == Roles().end())
    {
        bool const hasTankKit = ai->ContainsStrategy(STRATEGY_TYPE_TANK);
        if (bot->GetGroup() || hasTankKit)
        {
            uint32 const nowMs = NowMs();
            uint32& last = LastRoleCheckMs()[guid];
            if (!last || nowMs - last >= 1000)
            {
                last = nowMs;
                // The factory's own bear kit counts as tanking: without it a feral druid below Cat Form had its kit rebuilt every second
                // and fought with white swings only (arena 2026-12-05).
                bool const shouldTank = (AiFactory::GetPlayerRoles(bot) & BOT_ROLE_TANK) != 0 || AiFactory::BuildsBearKit(bot, ai);
                if (shouldTank != hasTankKit)
                    ApplyKit(ai, 0, false);
            }
        }
    }

    // R6 (review item 5): a run's leader out of combat with no pull under way never follows its commander (ShouldHoldLead): it holds where it stands.
    if (RunLeads().count(guid))
    {
        bool const following = ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) || ai->HasStrategy("follow", BotState::BOT_STATE_REACTION);
        ai::PullStrategy* pull = ai::PullStrategy::Get(ai);
        bool const pullActive = pull && (pull->HasPullStarted() || pull->IsCommandActive());
        if (ShouldHoldLead(following, bot->IsInCombat(), pullActive))
        {
            WriteStay(ai, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetMapId());
            ai->SetMovementStrategy("stay");
            ai->SetRunHoldActive(true);
            // #846: the stand is the run's hold like any order's; remember it so a fight's lift can put it back on the spot.
            RememberLeadStand(bot);
        }
    }

    // M2: an interrupt order that could not cast at its first look keeps trying at every tick while the target still casts (kInterruptWindowMs).
    {
        uint32 pendingSeq = 0;
        std::string pendingResult;
        if (tactics::PollPendingInterrupt(bot, ai, pendingSeq, pendingResult))
        {
            // The ticket is the sequence's, not the bot's newest order: a later order of this bot must not hide a landing interrupt (the engine
            // would call the sequence `lost` after 30 s, and the interrupt is ended by its own terminal word below).
            if (luabots::PublishesInterruptTerminal(pendingResult))
                PushOrderOutcome(guid, pendingSeq, "interrupt", pendingResult);
            auto pendingRec = Recs().find(guid);
            if (pendingRec != Recs().end() && pendingRec->second.seq == pendingSeq)
                pendingRec->second.result = pendingResult;
            if (pendingResult != "ok" && pendingResult.compare(0, 7, "pending") != 0)
                sLog.outString("TortoiseBots order: %s seq %u (interrupt) -> %s", bot->GetName().c_str(), pendingSeq, pendingResult.c_str());
        }
    }

    auto rec = Recs().find(guid);
    if (rec == Recs().end())
        return;
    if (rec->second.seq != 0)
    {
        std::string errandResult;
        bool const hasErrandUpdate =
            (tbhost::prof::PollOrderErrand(bot, rec->second.seq, errandResult) ||
             tbhost::ride::PollOrderErrand(bot, rec->second.seq, errandResult));
        if (hasErrandUpdate && rec->second.result != errandResult)
        {
            rec->second.result = errandResult;
            rec->second.ring.Push(rec->second.seq, rec->second.verb, errandResult);
            Outcomes().Push(rec->second.seq, errandResult);
            if (errandResult.compare(0, 5, "fail:") == 0)
                sLog.outString("TortoiseBots order: %s seq %u (%s) -> %s", bot->GetName().c_str(), rec->second.seq, rec->second.verb.c_str(), errandResult.c_str());
        }
    }
    if (rec->second.queue.empty())
        return;
    uint32 const now = NowMs();
    // The breath watchdog owns the bot's movement while it surfaces (SurfaceForBreath). Every queued order waits here
    // instead of pulling the bot back down; refreshing queuedAt stops the order age timer from expiring an order the watchdog
    // made wait, and the queue (the bot's engine is ticking) is the same one the run reads as pending.
    if (ai::SurfacingForBreath(ai))
    {
        for (Order& pending : rec->second.queue)
            pending.queuedAt = now;
        return;
    }
    while (!rec->second.queue.empty())
    {
        Order order = std::move(rec->second.queue.front());
        rec->second.queue.pop_front();
        // A sight-pull move that outlived its pull (the tank's come or a follower's follow) is a benign discard: it runs nothing, places no
        // hold, cancels no pending interrupt and no errand, and never expires into a failure the run would pause over.
        bool const staleSightMove = order.losSerial != 0 && !LosPullMoveLive(bot, order);
        // #1108: the same for a stand-pull walk back whose hold was released, cleared, moved on or superseded since it was queued: Run answers
        // fail:cancelled without doing anything, so the drop must not cancel the tank's pending interrupt or an errand either.
        bool const staleHoldWalk = !staleSightMove && order.verb == "come" && order.standHoldToken != 0 &&
            !StandHoldWalkLiveFor(bot, order);
        bool const staleRetreat = !staleSightMove && !staleHoldWalk && order.verb == "come" &&
            (order.retreatGen != 0 || order.keepCombatStay) && !FightBackRetreatLiveFor(bot, order);
        bool const staleStandReturn = !staleSightMove && !staleHoldWalk && !staleRetreat &&
            (order.verb == "come" || order.verb == "follow") && order.standReturnToken != 0 &&
            !StandReturnMoveLiveFor(bot, order.standReturnToken);
        bool const expired = !staleSightMove && !staleHoldWalk && !staleRetreat && !staleStandReturn &&
            now - order.queuedAt > OrderMaxAgeMs;
        // The pending interrupt this order drops (0 = none), by its own sequence: a newer interrupt that runs supersedes it, any other order
        // cancels it. Its ticket must end with that word; a sequence left `pending:interrupt` is called `lost` by the engine after 30 s, even
        // when it landed. An expired order runs nothing, so an expired interrupt replaces nothing and the pending attempt keeps its own poll.
        uint32 const droppedInterrupt = staleSightMove || staleHoldWalk || staleRetreat || staleStandReturn ? 0
            : order.verb == "interrupt" ? (expired ? 0 : tactics::PendingInterruptSeq(bot))
                                        : tactics::CancelPendingInterrupt(bot);
        if (!staleSightMove && !staleHoldWalk && !staleRetreat && !staleStandReturn && order.verb != "gather" && order.verb != "craft")
            tbhost::prof::CancelOrderErrand(bot);
        if (!staleSightMove && !staleHoldWalk && !staleRetreat && !staleStandReturn && order.verb != "ride")
            tbhost::ride::CancelOrderErrand(bot);
        std::string result = staleSightMove || staleRetreat || staleStandReturn ? "ok" : staleHoldWalk ? "fail:cancelled" : expired ? "fail:expired" : Run(bot, ai, order);
        if (result == "ok" || result.compare(0, 7, "pending") == 0)
            NoteRanOrderPassive(rec->second, order);
        // TBF-B1 review finding 2: this order's own outcome is kept for the provider whatever the record's newest word is (a newer
        // order may have taken `seq` over, and its ok/fail used to be the only one the API ever saw).
        rec->second.ring.Push(order.seq, order.verb, result);
        Outcomes().Push(order.seq, result);
        // TBF-B2 review finding: the dropped interrupt's ticket, by its own sequence, one terminal word (superseded or cancelled).
        std::vector<luabots::OutcomePush> interruptDrops;
        luabots::InterruptDropPushes(order.verb, droppedInterrupt, interruptDrops);
        for (luabots::OutcomePush const& drop : interruptDrops)
            PushOrderOutcome(guid, drop.seq, "interrupt", drop.word);
        if (rec->second.seq == order.seq)       // a later order of the same bot keeps the later one's name and seq
            rec->second.result = result;
        if (result != "ok" && result.compare(0, 7, "pending") != 0)
            sLog.outString("TortoiseBots order: %s seq %u (%s) -> %s", bot->GetName().c_str(), order.seq, order.verb.c_str(), result.c_str());
        if (result.compare(0, 5, "fail:") == 0 && !order.placeMaintenance && !order.fromRun && !staleHoldWalk)
            TellOrderFailure(bot, order.owner, order.verb, result);
        if (droppedInterrupt)
            sLog.outString("TortoiseBots order: %s seq %u (interrupt) -> %s", bot->GetName().c_str(), droppedInterrupt,
                luabots::DroppedInterruptResult(order.verb == "interrupt").c_str());
    }
}

// #1300: the player who gave an order that failed is told why, once per bot+verb+code every 8 s: a line in chat and
// TBM:ORDER_FAIL for the addon. Only the player's own orders (not the run's, not a walk-back or release the host places).
void TellOrderFailure(Player* bot, ObjectGuid owner, std::string const& verb, std::string const& result)
{
    if (!bot || owner.IsEmpty() || owner == bot->GetGUID())
        return;
    Player* const player = ObjectAccessor::FindPlayer(owner);
    if (!player || !player->IsInWorld() || !player->GetSession())
        return;
    std::string const code = orderfail::CodeOf(result);
    if (code.empty() || code == "cancelled")
        return;
    static std::map<std::string, uint32> lastTold;
    uint32 const now = NowMs();
    std::string const key = std::to_string(bot->GetGUID().GetCounter()) + "|" + verb + "|" + code;
    auto const it = lastTold.find(key);
    if (!orderfail::ShouldTell(it != lastTold.end(), it != lastTold.end() ? it->second : 0, now))
        return;
    if (lastTold.size() > 4096)
        lastTold.clear();
    lastTold[key] = now;
    std::string blocker;
    if (code == "rest-in-combat")
        for (auto const& [guid, ref] : bot->GetCombatManager().GetPvECombatRefs())
            if (Unit* other = ref ? ref->GetOther(bot) : nullptr; other && other->IsAlive())
            {
                blocker = other->GetName();
                if (!other->GetVictim())
                    blocker += " (it attacks nobody)";
                break;
            }
    std::string const text = orderfail::Sentence(bot->GetName(), verb, code, orderfail::DetailOf(result), blocker);
    addon::Send(player, orderfail::AddonLine(bot->GetName(), verb, code, text));
    ChatHandler(player->GetSession()).SendSysMessage(text);
}

bool IsCommandedBot(Player* bot)
{
    return bot && !CommanderGuid(bot->GetGUID()).IsEmpty();
}

uint32 LastCommandSeq(ObjectGuid bot)
{
    auto const rec = Recs().find(bot);
    return rec == Recs().end() ? 0 : rec->second.commandSeq;
}

uint32 CancelPlaceWalkBackOrders(ObjectGuid bot)
{
    auto rec = Recs().find(bot);
    if (rec == Recs().end())
        return 0;
    return uint32(CancelPlaceWalkBacks(rec->second.queue, [bot](Order const& order)
    {
        PushOrderOutcome(bot, order.seq, order.verb, "fail:cancelled");
        auto rec = Recs().find(bot);
        if (rec != Recs().end() && rec->second.seq == order.seq)
            rec->second.result = "fail:cancelled";
    }));
}

OrderStatus LastOrder(ObjectGuid bot)
{
    OrderStatus status;
    if (auto rec = Recs().find(bot); rec != Recs().end())
    {
        status.seq = rec->second.seq;
        status.verb = rec->second.verb;
        status.result = rec->second.result;
    }
    return status;
}

bool PollOrderEvent(ObjectGuid bot, OrderStatus& out)
{
    auto rec = Recs().find(bot);
    if (rec == Recs().end())
        return false;
    OrderTransitionRing::Entry entry;
    if (!rec->second.ring.Take(entry))
        return false;
    out.seq = entry.seq;
    out.verb = entry.verb;
    out.result = entry.result;
    return true;
}

bool OrderOutcome(uint32 seq, std::string& result)
{
    return Outcomes().Find(seq, result);
}

uint32 ReserveOrderSeq()
{
    return ++SeqCounter();
}

uint32 LatestOrderSeq()
{
    return SeqCounter();
}

void PublishOrderOutcome(ObjectGuid bot, uint32 seq, std::string const& verb, std::string const& result)
{
    PushOrderOutcome(bot, seq, verb, result);
}

void ForgetBotRecords(Player* bot)
{
    if (!bot)
        return;
    ObjectGuid const guid = bot->GetGUID();
    if (auto rec = Recs().find(guid); rec != Recs().end())
    {
        // Every accepted sequence ends with ONE terminal word before the queue and the record go. The queued orders, the pending
        // interrupt and the multi-tick errand (with its own finished word when it reached one) must not be left `queued`/`pending`:
        // the engine would only end those tickets as `lost` at its 30 s timeout.
        for (Order const& order : rec->second.queue)
            PushOrderOutcome(guid, order.seq, order.verb, "fail:logged-out");
        if (uint32 const pendingInterrupt = tactics::PendingInterruptSeq(guid))
            PushOrderOutcome(guid, pendingInterrupt, "interrupt", "fail:logged-out");
        uint32 errandSeq = 0;
        std::string errandResult;
        bool const errand = tbhost::prof::OrderErrandAtLogout(guid, errandSeq, errandResult) ||
                            tbhost::ride::OrderErrandAtLogout(guid, errandSeq, errandResult);
        if (errand)
            PushOrderOutcome(guid, errandSeq, rec->second.verb, errandResult.empty() ? "fail:logged-out" : errandResult);
        // The pending work itself goes too: nothing ticks for a guid that left the world.
        tactics::CancelPendingInterrupt(bot);
        tbhost::prof::CancelOrderErrand(bot);
        tbhost::ride::CancelOrderErrand(bot);
    }
    // TBF-B1 review finding 7: the bot's order record (the ring with it), the accept clock and the role-check clock go at logout:
    // none of them grows with every bot guid that ever ticked, and nothing of the old session reaches the next reader.
    Recs().erase(guid);
    LastAcceptMs().erase(guid);
    LastRoleCheckMs().erase(guid);
    RunHolds().erase(guid);
}

uint8 WantedRole(ObjectGuid bot)
{
    auto role = Roles().find(bot);
    return role == Roles().end() ? uint8(0) : role->second;
}

bool ReleasePlaceStay(Player* bot, uint32 seq, float x, float y, float z, uint32 map)
{
    if (!bot)
        return false;
    OrderStatus const last = LastOrder(bot->GetGUID());
    if (last.seq != seq || last.verb != "come")
        return false;      // another order owns the bot now: only the placement's own stay is ours to clear
    PlayerbotAI* ai = AiOf(bot);
    if (!ai || !ai->GetAiObjectContext())
        return false;
    ai::PositionMap& positions = ai->GetAiObjectContext()->GetValue<ai::PositionMap&>("position")->Get();
    ai::PositionEntry const& stay = positions["stay"];
    if (!place::StayOwnedByRow(stay.valueSet, stay.mapId, stay.x, stay.y, stay.z, x, y, z, map))
        return false;      // a newer stay elsewhere, or a point on another map: not this row's
    // Clear the stay only: the bot keeps whatever movement mode it has now (a new master's follow, a death, a teleport). Reset/follow here
    // used to clobber a newer order this row no longer owns.
    ai->ChangeStrategy("-stay", BotState::BOT_STATE_REACTION);
    ai->ChangeStrategy("-stay", BotState::BOT_STATE_NON_COMBAT);
    ai->ChangeStrategy("-stay", BotState::BOT_STATE_COMBAT);
    return true;
}

bool ReleasePlacePassive(Player* bot, uint32 seq)
{
    if (!bot)
        return false;
    PlayerbotAI* ai = AiOf(bot);
    if (!ai || !ai->GetAiObjectContext())
        return false;
    auto rec = Recs().find(bot->GetGUID());
    if (rec == Recs().end() || !place::TakeOwnerPassive(rec->second.placePassive, seq))
        return true;      // not a fall back's passive (an owner's, a `hold`'s, a `flee`'s, another row's, or a newer order's): never the row's to drop
    ai->ChangeStrategy("-passive", BotState::BOT_STATE_REACTION);
    ai->ChangeStrategy("-passive", BotState::BOT_STATE_NON_COMBAT);
    ai->ChangeStrategy("-passive", BotState::BOT_STATE_COMBAT);
    return true;
}

bool ReleasePlaceDisengage(Player* bot, uint32 seq)
{
    if (!bot)
        return false;
    OrderStatus const last = LastOrder(bot->GetGUID());
    if (last.seq != seq || last.verb != "come")
        return false;      // the fall-back order is not the bot's own any more
    if (!ReleasePlacePassive(bot, seq))
        return false;
    PlayerbotAI* ai = AiOf(bot);
    if (!ai || !ai->GetAiObjectContext())
        return false;
    // The bot fights what follows it now; the non-combat stay still brings it back to the spot after the fight.
    ai->ChangeStrategy("-stay", BotState::BOT_STATE_COMBAT);
    return true;
}

bool ReleasePlaceHold(Player* bot, float x, float y, float z)
{
    PlayerbotAI* ai = AiOf(bot);
    if (!ai || !ai->GetAiObjectContext())
        return false;
    ai::PositionMap& positions = ai->GetAiObjectContext()->GetValue<ai::PositionMap&>("position")->Get();
    ai::PositionEntry const& stay = positions["stay"];
    if (!stay.valueSet)
        return false;
    float const dx = stay.x - x, dy = stay.y - y, dz = stay.z - z;
    if (dx * dx + dy * dy > 1.0f || std::fabs(dz) > 2.0f)
        return false;      // a movement order wrote its own stay: leave it alone
    ai->ChangeStrategy("-stay", BotState::BOT_STATE_REACTION);
    ai->ChangeStrategy("-stay", BotState::BOT_STATE_NON_COMBAT);
    ai->ChangeStrategy("-stay", BotState::BOT_STATE_COMBAT);
    ai->ChangeStrategy("-passive", BotState::BOT_STATE_REACTION);
    ai->ChangeStrategy("-passive", BotState::BOT_STATE_NON_COMBAT);
    ai->ChangeStrategy("-passive", BotState::BOT_STATE_COMBAT);
    return true;
}

// ---- O6: the queue as a call (TbOrdersApi.h) ----

namespace
{
// The refusals PullRequestAction::Execute would make later (PullActions.cpp:200-224), asked now (commands/Party.cpp:528 CheckPullTarget, same codes and
// texts): a refused pull must change no bot's state, and the run leader's pause rules read the code.
bool CheckPullUnit(Player* bot, ObjectGuid guid, std::string& code, std::string& detail)
{
    Unit* target = ObjectAccessor::GetUnit(*bot, guid);
    if (!target || !target->IsInWorld() || target->GetMapId() != bot->GetMapId())
    {
        code = "invalid-target";
        detail = "The target is not on the tank's map any more.";
        return false;
    }
    if (!target->IsAlive())
    {
        code = "dead-target";
        detail = "The target is dead.";
        return false;
    }
    if (sServerFacade.IsFriendlyTo(target, bot))
    {
        code = "friendly";
        detail = "The target is friendly to the tank and cannot be pulled.";
        return false;
    }
    float const maxPullDistance = sPlayerbotAIConfig.reactDistance * 3;
    if (target->GetDistance(bot) > maxPullDistance)
    {
        code = "too-far";
        detail = "The target is too far from the tank to pull (more than " + std::to_string(uint32(maxPullDistance)) + " yd).";
        return false;
    }
    if (!ai::AttackersValue::IsValid(target, bot, nullptr, false))
    {
        code = "invalid-target";
        detail = "The tank cannot pull the target: it is not attackable, evading, out of the tank's sight, or a player.";
        return false;
    }
    return true;
}
}

bool PreflightOrder(Player* bot, OrderSpec const& spec, std::string& code, std::string& detail)
{
    PlayerbotAI* ai = bot ? AiOf(bot) : nullptr;
    if (!ai || !ai->GetAiObjectContext())
    {
        code = "no-engine";
        detail = "the bot has no running engine (`.tb engine <bot> on`)";
        return false;
    }
    if (auto rec = Recs().find(bot->GetGUID()); rec != Recs().end() && rec->second.queue.size() >= OrderQueueMax)
    {
        code = "queue-full";
        detail = "the bot's engine is not ticking: " + std::to_string(rec->second.queue.size()) + " orders wait";
        return false;
    }
    auto const need = [&](char const* key)
    {
        if (ActionRegistered(ai, key))
            return true;
        code = "action-not-registered";
        detail = std::string("the legacy action `") + key + "` is not registered in this build";
        return false;
    };
    std::string const& verb = spec.verb;
    if (verb == "follow")
        // `.tb order follow <member>` needs both actions (its needAction[1]); a bare follow needs only the shortcut.
        return need("follow chat shortcut") && (spec.arg.empty() || need("follow target"));
    if (verb == "stay")
        return need("stay chat shortcut");
    if (verb == "endpull")
        return need("end pull");
    if (verb == "come" || verb == "move-direct" || verb == "hold" || verb == "free")
        return true;   // free drops every order (the kit, follow, the explicit attack target); no action of its own
    if (verb == "release")
    {
        if (!need("release"))
            return false;
        if (!BotMgr::Instance().ReleaseHasEntrance(bot))
        {
            code = "no-entrance";
            detail = "the instance has no entrance point (no script or no trigger target): a release would revive the bot outside, so it is held";
            return false;
        }
        return true;
    }
    if (verb == "sell")
        return need("sell");
    if (verb == "buy")
        return need("buy");
    if (verb == "repair")
        return need("repair");
    if (verb == "train")
        return need("trainer");
    if (verb == "mail")
        return need("mail");
    if (verb == "learn-prof" || verb == "gather" || verb == "craft")
        return true;
    if (verb == "ah")
        return need("ah") && need("ah bid") && need("ah cancel");
    if (verb == "rest")
    {
        bool const needMana = bot->GetPowerType() == POWER_MANA && bot->GetPower(POWER_MANA) < bot->GetMaxPower(POWER_MANA);
        bool const needHealth = bot->GetHealth() < bot->GetMaxHealth();
        if (!bot->IsAlive())
        {
            code = "not-alive";
            detail = "the bot is dead";
            return false;
        }
        return (!needMana || need("drink")) && (!needHealth || need("food"));
    }
    if (verb == "assist")
        return need("attack rti target");   // the victim is the member's, resolved by the caller (spec.who) and again at the run
    if (verb == "attack" || verb == "focus" || verb == "pull" || verb == "pullback")
    {
        char const* key = (verb == "attack" || verb == "focus") ? "attack rti target" : "pull my target";
        if (!need(key))
            return false;
        if (verb == "focus" && !ai->GetAiObjectContext()->GetValue<std::string>("rti"))
        {
            code = "value-not-registered";
            detail = "the value `rti` is not registered in this build";
            return false;
        }
        if (!bot->GetGroup())
        {
            code = "no-party";
            detail = "the order uses the raid mark of the bot's party; the bot is in no party";
            return false;
        }
        if (verb == "pull" || verb == "pullback")
        {
            if (!ai->HasStrategy("pull", BotState::BOT_STATE_COMBAT) || !run::IsTankMember(bot))
            {
                code = "no-pull-strategy";
                detail = "the bot has no `pull` combat strategy or is not a tank (give it the tank role)";
                return false;
            }
            return CheckPullUnit(bot, spec.unit, code, detail);
        }
        Unit* unit = ObjectAccessor::GetUnit(*bot, spec.unit);
        if (!unit)
        {
            code = "target-not-found";
            detail = "no such unit on the bot's map";
            return false;
        }
        if (!unit->IsAlive())
        {
            code = "target-dead";
            detail = "the target is dead";
            return false;
        }
        if (!bot->IsValidAttackTarget(unit))
        {
            code = "not-attackable";
            detail = "the core says this bot may not attack that unit";
            return false;
        }
        return true;
    }
    if (tactics::IsTacticalVerb(spec.verb))
        return tactics::Preflight(bot, spec, code, detail);
    code = "unknown-verb";
    detail = verb;
    return false;
}

bool QueueOrder(Player* bot, OrderSpec const& spec, std::string& code, std::string& detail, uint32& seq)
{
    if (!PreflightOrder(bot, spec, code, detail))
        return false;
    Order order;
    order.verb = spec.verb;
    order.arg = spec.arg;
    order.unit = spec.unit;
    order.who = spec.who;
    order.x = spec.x;
    order.y = spec.y;
    order.z = spec.z;
    order.map = spec.map;
    order.instance = spec.instance;
    order.directJoin = spec.directJoin;
    order.launchX = spec.launchX;
    order.launchY = spec.launchY;
    order.launchZ = spec.launchZ;
    order.placeMaintenance = spec.placeMaintenance;
    order.fromRun = spec.fromRun;
    order.precisePoint = spec.precisePoint;
    order.disengage = spec.disengage;
    order.placed = spec.placed;
    order.keepCombatStay = spec.keepCombatStay;
    order.retreatRunId = spec.retreatRunId;
    order.retreatStep = spec.retreatStep;
    order.retreatGen = spec.retreatGen;
    order.passiveToken = spec.passiveToken;
    order.standHoldToken = spec.standHoldToken;
    order.recallToken = spec.recallToken;
    order.standReturnToken = spec.standReturnToken;
    order.stayRangeYd = spec.stayRangeYd;
    order.losSerial = spec.losSerial;
    Player* commander = CommanderOf(bot);
    order.owner = (commander && !spec.fromRun) ? commander->GetGUID() : bot->GetGUID();
    bool const queued = Enqueue(bot, std::move(order), code, detail, seq);
    // Any accepted player order ends the bot's ritual-fill or `use` hold; a held bot's engine is paused, so the
    // order would otherwise sit in the queue. Released after queueing so a refused order never frees the bot.
    if (queued && !spec.fromRun && !spec.placeMaintenance && ai::OrderWakesBot(spec.verb))
        tbhost::ritualfill::ReleaseForOrder(bot);
    // The same goes for a downtime errand window: its engine is paused, so no accepted order (an attack
    // included) would run until the errand ends. Any owner order ends the window and runs at once. The order
    // takes the bot: a hand-back still waiting is dropped first, so the end below never announces a retry
    // this order would delete, and no new retry is kept.
    if (queued)
    {
        tbhost::downtime::CancelHandoff(bot->GetGUID());
        tbhost::downtime::End(bot, tbhost::downtime::kNoteBrokeOff, false, tbhost::downtime::HandBack::ToOrder);
    }
    return queued;
}

// The line-of-sight pull ended: every hold its own move placed goes with it — the tank's and the straggler's the move told to hold its ground.
// The run that placed them names them (RunSightHolds), so the release touches its own bots alone.
void ReleaseLosPullHold(uint32 runId)
{
    // That run's sight holds, named by the run that placed them (RunSightHolds): a completed pull leaves its move set, so this gate stays open for the
    // rest of the step, and with the entry gone the call costs one lookup. The entry goes first: a deferred record (a pull that ended in a fight) is
    // the out-of-combat resume's from here.
    auto const tracked = RunSightHolds().find(runId);
    if (tracked == RunSightHolds().end())
        return;
    std::vector<ObjectGuid> const sightHolds(tracked->second.begin(), tracked->second.end());
    RunSightHolds().erase(tracked);
    for (ObjectGuid const& guid : sightHolds)
    {
        Player* const bot = ObjectAccessor::FindPlayer(guid);
        if (!bot)
            continue;
        auto const found = RunHolds().find(guid);
        if (found == RunHolds().end() || found->second.losSerial == 0 || found->second.runId != runId)
            continue;
        run::RunRec* const runRec = RunOf(bot);
        if (!runRec ||
            !DungeonRun::LosHoldReleasedWithPull(found->second.runId, runRec->runId, DungeonRun::LosPullKeepsHold(runRec->run),
                DungeonRun::LosPullHoldIs(runRec->run, found->second.step, found->second.losSerial)))
            continue;
        ReleaseSightHold(bot, AiOf(bot), DungeonRun::SightHoldExit::PullEnd);
    }
}

// A straggler's hold this move placed, released when the move is refused after it (a hold that could not be placed, the batch's own): the move never
// went out, so the hold and the movement it replaced go back at once, a fight or not (SightHoldExit::RefusedMove, never the pull-end deferral).
void ReleaseLosStragglerHold(Player* bot)
{
    ReleaseSightHold(bot, bot ? AiOf(bot) : nullptr, DungeonRun::SightHoldExit::RefusedMove);
}

// A member leaving the run's party: the sight-pull hold that run placed on it goes with the binding. The run's own release could no longer find it
// (RunOf reads the roster the binding is being removed from), so the bot would stay parked where the pull put it until another order. Only that run's
// sight hold, by its number: a hold a newer order placed is not this run's. The member gets its movement back at once (SightHoldExit::MemberLeaves).
void ReleaseLosStragglerHoldOfRun(Player* bot, uint32 runId)
{
    if (!bot)
        return;
    auto const found = RunHolds().find(bot->GetGUID());
    PlayerbotAI* const ai = AiOf(bot);
    // A record of this run's pull goes with the binding; so does an overlay no record names any more (nothing else could release it).
    bool const recordIsThis = found != RunHolds().end() &&
        DungeonRun::LosHoldReleasesWithBinding(found->second.losSerial != 0, found->second.runId, runId);
    bool const orphan = found == RunHolds().end() && ai && ai->SightHoldActive();
    if (!recordIsThis && !orphan)
        return;
    ReleaseSightHold(bot, ai, DungeonRun::SightHoldExit::MemberLeaves);
}

// The bot died: the sight hold does not outlive it (SightHoldExit::Death), so a resurrected bot is not walked to a stay the pull left behind and the
// run's record keeps no corpse's claim.
void ReleaseLosStragglerHoldOnDeath(Player* bot)
{
    ReleaseSightHold(bot, bot ? AiOf(bot) : nullptr, DungeonRun::SightHoldExit::Death);
}

// Why the bot cannot take the sight move's straggler hold right now (DungeonRun::LosStragglerHoldBlocked), with the reason in `why`: true when it cannot.
// The move asks every straggler this BEFORE it applies any hold, so a move refused over one participant leaves no hold to roll back in a fight.
bool LosStragglerHoldRefusal(Player* bot, PlayerbotAI* ai, uint32 losSerial, std::string& why)
{
    Order order;
    order.verb = "stay";
    order.fromRun = true;
    order.losSerial = losSerial;
    if (bot)
    {
        order.x = bot->GetPositionX();
        order.y = bot->GetPositionY();
        order.z = bot->GetPositionZ();
        order.map = bot->GetMapId();
    }
    DungeonRun::LosHoldBlocked const blocked = DungeonRun::LosStragglerHoldBlocked(
        bot && bot->IsInWorld() && bot->IsAlive(), bot && bot->IsBeingTeleported(), bot && bot->IsInFlight(),
        ai && ai->GetAiObjectContext(), ai && ai::SurfacingForBreath(ai), bot && LosPullMoveLive(bot, order));
    switch (blocked)
    {
        case DungeonRun::LosHoldBlocked::None: return false;
        case DungeonRun::LosHoldBlocked::Dead: why = "is dead or out of the world"; return true;
        case DungeonRun::LosHoldBlocked::Teleporting: why = "is teleporting"; return true;
        case DungeonRun::LosHoldBlocked::Flying: why = "is on a taxi"; return true;
        case DungeonRun::LosHoldBlocked::NoEngine: why = "has no engine"; return true;
        case DungeonRun::LosHoldBlocked::Surfacing: why = "is surfacing for breath"; return true;
        case DungeonRun::LosHoldBlocked::PullOver: why = "is no longer part of the line-of-sight pull"; return true;
    }
    return true;
}

// Whether the bot can take the sight move's hold now: false, with the reason in `why`, when it cannot (TbOrdersApi.h).
bool LosStragglerHoldReady(Player* bot, uint32 losSerial, std::string& why)
{
    return !LosStragglerHoldRefusal(bot, bot ? AiOf(bot) : nullptr, losSerial, why);
}

// The sight pull's straggler hold, applied there and then instead of queued (TbOrdersApi.h): each bot drains its own order queue, and a bot surfacing
// for breath holds every order back, so a queued hold could still be waiting while the tank walked toward the cover. False, with the reason, when the
// bot cannot take it now; the caller refuses the whole move.
bool ApplyLosStragglerHold(Player* bot, uint32 losSerial, std::string& why)
{
    PlayerbotAI* const ai = bot ? AiOf(bot) : nullptr;
    if (LosStragglerHoldRefusal(bot, ai, losSerial, why))
        return false;
    Order order;
    order.verb = "stay";
    order.fromRun = true;
    order.losSerial = losSerial;
    if (bot)
    {
        order.x = bot->GetPositionX();
        order.y = bot->GetPositionY();
        order.z = bot->GetPositionZ();
        order.map = bot->GetMapId();
    }
    if (!PlaceLosStragglerHold(bot, ai, order))
    {
        why = "would not take the stay";
        return false;
    }
    return true;
}

// The ground watch of `.tb order` (TbOrdersApi.h): the one place the console and the script provider agree on when a queued order drops it.
void AfterOrderQueued(Player* bot, std::string const& verb, ObjectGuid unit)
{
    if (!bot)
        return;
    bool const ownPull = verb == "pull" && onyxia::GroundBoss(bot->GetGUID()) == unit &&
        onyxia::GroundOwner(bot->GetGUID()) == bot->GetGUID();
    if (!ownPull)
        onyxia::ForgetGround(bot->GetGUID());
}

uint8 BotNaturalRoles(Player* bot)
{
    return bot ? uint8(AiFactory::GetPlayerRoles(bot)) : uint8(0);
}

bool ApplyRoleSpec(Player* bot, RoleSpecWrite const& write, bool& engineNow, std::string& code, std::string& detail)
{
    engineNow = false;
    if (!bot)
    {
        code = "no-bot";
        detail = "there is no such character in the world";
        return false;
    }
    ObjectGuid const guid = bot->GetGUID();
    bool const hostBot = BotMgr::Instance().IsBot(guid);
    PlayerbotAI* ai = AiOf(bot);
    bool const engine = ai && ai->GetAiObjectContext();

    // A spec order rebuilds the kit, so on a bot whose role a run, the dungeon finder or a group fill holds for a while it would leave the
    // party's slot and the kit disagreeing (the order queue does not refuse `.tb spec` in a run). The order is refused until that role
    // ends. The holders are asked directly: a run leader whose lasting role is already tank has active == lasting, which the stored-role
    // check alone let through (#1029 follow-up #5).
    if (TortoiseBots::slice::spec::SpecWriteRefused(write.roleSet, int(write.specTab),
            PlayerbotAIStorage::Instance().GetPlayerForcedRole(guid),
            PlayerbotAIStorage::Instance().GetPlayerLastingRole(guid), RoleHeldByFeature(bot)))
    {
        code = "temporary-role";
        detail = bot->GetName() + " is in a dungeon run, or a group fill or the dungeon finder holds its role: try the spec again after that ends";
        return false;
    }

    // #1029: a role order and a spec order settle each other, so the last one wins. A `.tb spec` of the protection tree is a tank order
    // (the tab says the bot plays the tank kit), and an owner's dps or healer role order supersedes a stored protection tab the same write
    // does not name; without that, whichever order came later was silently overridden by the other one.
    TortoiseBots::slice::spec::RoleSpecOrder const settled = TortoiseBots::slice::spec::SettleRoleSpecOrder(
        unsigned(bot->GetClass()),
        TortoiseBots::slice::spec::RoleSpecOrder{ write.roleSet, write.role, write.lasting, int(write.specTab),
            int(PlayerbotAIStorage::Instance().GetPlayerForcedSpecTab(guid)),
            PlayerbotAIStorage::Instance().GetPlayerLastingRole(guid),
            PlayerbotAIStorage::Instance().GetPlayerForcedRole(guid) });
    RoleSpecWrite const eff{ settled.roleSet, settled.role, static_cast<int8>(settled.specTab), settled.lasting };

    // Slice 10: a tank order is honoured only by a class this slice gives a tank kit. A real player has no bot kit, so the
    // rule is about the bot characters only.
    if (eff.roleSet && hostBot)
    {
        TortoiseBots::slice::hybrid::TankOrderStep const plan = TortoiseBots::slice::hybrid::PlanTankOrder(
            unsigned(bot->GetClass()), eff.role == RoleTank,
            PlayerbotAIStorage::Instance().GetPlayerForcedRole(guid) == RoleTank,
            ai && ai->GetForcedRole() == RoleTank);
        if (plan.refuse)
        {
            if (plan.clearStored)
                PlayerbotAIStorage::Instance().SetPlayerForcedRole(guid, 0);
            // A tank the class has no kit for is no lasting role either: its talents must not follow it.
            if (PlayerbotAIStorage::Instance().GetPlayerLastingRole(guid) == RoleTank)
                PlayerbotAIStorage::Instance().SetPlayerLastingRole(guid, 0);
            if (auto stored = Roles().find(guid); stored != Roles().end() && stored->second == RoleTank)
                Roles().erase(stored);
            if (ai && plan.clearAi)
                ApplyKit(ai, 0, true);
            else if (ai && plan.clearStored)
                ApplyKit(ai, ai->GetForcedRole(), false);   // the kit was built from the stored bit just cleared
            code = "no-tank-kit";
            detail = bot->GetName() + " has no tank kit in this slice: the tank role needs a warrior, a druid (bear) or a paladin (protection)";
            return false;
        }
    }

    if (eff.roleSet)
    {
        PlayerbotAIStorage::Instance().SetPlayerForcedRole(guid, eff.role);
        if (eff.lasting)
            PlayerbotAIStorage::Instance().SetPlayerLastingRole(guid, eff.role);
        if (hostBot)
        {
            if (eff.role)
                Roles()[guid] = eff.role;
            else
                Roles().erase(guid);
        }
    }
    int8 const oldSpecTab = PlayerbotAIStorage::Instance().GetPlayerForcedSpecTab(guid);
    bool const specChanged = eff.specTab >= -1 && eff.specTab != oldSpecTab;
    if (eff.specTab >= -1)
        PlayerbotAIStorage::Instance().SetPlayerForcedSpecTab(guid, eff.specTab);

    // A lasting release returns the bot to its own role. The ordered tank kit's own stance is a tank read for the automatic
    // role (HasTankSignal, SliceAiFactory.cpp), so it goes before the kit is rebuilt: otherwise the rebuild reads the stance
    // the release is undoing and builds the protection kit again. Its own (now tab-free) talents still name the tank, a
    // protection warrior's kit puts the stance back at once; a paladin's aura is decided below on the rebuilt kit, and a
    // druid's form is left to the kit (its cat rows shift it).
    if (eff.roleSet && eff.lasting && eff.role == 0 && hostBot && bot->GetClass() == CLASS_WARRIOR &&
        TortoiseBots::slice::spec::DefaultSpecRole(unsigned(bot->GetClass()), bot->GetLevel(), AiFactory::GetPlayerSpecTab(bot)) !=
            TortoiseBots::slice::hybrid::RoleTank)
        bot->RemoveAurasDueToSpell(71);   // Defensive Stance

    if (engine)
    {
        engineNow = true;
        sPlayerbotDbStore.InvalidateStrategySnapshots(ai);
        // A spec-only write rebuilds from the role the engine holds; a role write sets it first. The movement mode is kept.
        ApplyKit(ai, eff.roleSet ? eff.role : ai->GetForcedRole(), eff.roleSet);
        if (specChanged)
            autogear::RefitRecordedGearMode(bot);
    }
    else if (hostBot && (specChanged || eff.roleSet))
        ai::slice::aistore::InvalidateStrategySnapshots(guid.GetCounter());

    // #927: a spec word re-spends the talents into its tree, after the forced tab above is saved (a spec change, or points
    // spent outside the word's tree). A bare role (specTab -1) never respecs here.
    if (eff.specTab >= 0)
        TortoiseBots::talents::RespecForSpec(bot, eff.specTab, specChanged);

    // #1029: Righteous Fury (25780) belongs to the kit the engine plays, so the decision is taken on that kit after the writes (the engine
    // builds it above). A role a run or a group fill holds for a while keeps a forced protection tree, a `.tb spec` write sets no role, and a
    // cleared spec lets the role or the talents decide; the role or the written tab alone would strip the tank's aura or leave it on a
    // damage kit. A real player's character has no bot kit, so its own aura is never touched. A bare release without an engine leaves the
    // role automatic and the engine-off AI still holds the old one, so the kit is not known yet and the aura waits for the engine's tick.
    bool const kitKnown = engine || eff.role != 0 || eff.specTab >= -1;
    if (kitKnown && hostBot && bot->GetClass() == CLASS_PALADIN &&
        TortoiseBots::slice::hybrid::PaladinKitDropsRighteousFury(unsigned(bot->GetClass()),
            AiFactory::GetCombatKitSpecTab(bot, ai)))
        bot->RemoveAurasDueToSpell(25780);

    code.clear();
    detail.clear();
    return true;
}

bool SetBotRole(Player* bot, uint8 role, std::string& code, std::string& detail)
{
    PlayerbotAI* ai = bot ? AiOf(bot) : nullptr;
    if (!ai || !ai->GetAiObjectContext())
    {
        code = "no-engine";
        detail = "the bot has no running engine (`.tb engine <bot> on`)";
        return false;
    }
    // A release (role 0) puts the bot's own role back, never "none" over its owner's order.
    role = run::roles::RoleAfterTemporary(role, PlayerbotAIStorage::Instance().GetPlayerLastingRole(bot->GetGUID()));
    RoleSpecWrite write;
    write.roleSet = true;
    write.role = role;
    bool engineNow = false;
    if (!ApplyRoleSpec(bot, write, engineNow, code, detail))
        return false;
    // A bot taken out of free play keeps the free movement strategy through ApplyKit; a fill bot follows the player it was grouped with.
    ai->SetMovementStrategy("follow");
    return true;
}

// Issue #331: see TbOrdersApi.h. A bot that is away (logged out, or no engine yet) keeps the stored role and the role map; BeforeEngineTick
// applies the stored role to the kit before its first tick.
bool RestoreBotRole(ObjectGuid guid, uint8 role, std::string& how)
{
    // A release (role 0) puts the bot's own role back, never "none" over its owner's order.
    role = run::roles::RoleAfterTemporary(role, PlayerbotAIStorage::Instance().GetPlayerLastingRole(guid));
    Player* bot = ObjectAccessor::FindPlayer(guid);
    PlayerbotAI* ai = bot ? AiOf(bot) : nullptr;
    if (ai && ai->GetAiObjectContext())
    {
        std::string code, detail;
        bool const done = SetBotRole(bot, role, code, detail);
        if (done)
            how = "engine";
        else
            how = code;
        return done;
    }
    PlayerbotAIStorage::Instance().SetPlayerForcedRole(guid, role);
    if (role)
        Roles()[guid] = role;
    else
        Roles().erase(guid);
    how = "stored";
    return true;
}

// R6 (review item 1): see TbOrdersApi.h. The queue part is the pure CancelFromRun (TbOrderQueuePure.h, tools/test_run_cancel.cpp).
uint32 CancelRunOrders(ObjectGuid bot)
{
    auto rec = Recs().find(bot);
    if (rec == Recs().end())
        return 0;
    uint32 lastCancelled = 0;
    // Every removed sequence ends with its own terminal word, through the helper normal cancellation uses; only the record's newest
    // slot is a single one.
    size_t const removed = CancelFromRun(rec->second.queue, [&lastCancelled, bot](Order const& order) {
        lastCancelled = std::max(lastCancelled, order.seq);
        PushOrderOutcome(bot, order.seq, order.verb, "fail:cancelled");
    });
    // The bot's last order was one of them: its result must not read "queued" (nothing is going to run it), and the run's late-failure read hears the truth.
    if (removed && rec->second.seq == lastCancelled)
        rec->second.result = "fail:cancelled";
    return uint32(removed);
}

void HoldRunLead(ObjectGuid bot, bool on)
{
    if (on)
        RunLeads().insert(bot);
    else
        RunLeads().erase(bot);
}

void EndRunPull(Player* bot)
{
    PlayerbotAI* ai = bot ? AiOf(bot) : nullptr;
    if (!ai || !ai->GetAiObjectContext())
        return;
    // The tank: the pull strategy's own end (the "end pull" action restores the per-command pullback mode and the pet stance, then clears the pull).
    if (ai::PullStrategy* strategy = ai::PullStrategy::Get(ai); strategy && (strategy->HasPullStarted() || strategy->IsCommandActive()))
        ai->DoSpecificAction("end pull", Event("tb order", std::string(), bot), true);
    // Every bot: its own join window / party hold (the anchor copy and the stay it owns go with it).
    ai->EndPullWindow("run-end");
}

// ---- `.tb order <bot|party [leader]> <verb> [arg] [#token]` ----

bool HandleOrder(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    if (!RequireBuilt(handler, args, "order"))
        return false;
    Player* sender = SenderPlayer(handler);

    // A later command from the commander ends a pending `place ... cursor` request.
    if (sender)
        place::CancelPending(sender->GetGUID(), handler);

    // `party` takes the next word as the leader unless that word is already the verb.
    bool const leaderFollows = args.w.size() >= 2 && Lower(args.w[0]) == "party" && !IsVerb(Lower(args.w[1]));
    size_t pos = 0;
    Address who = ResolveAddress(args, pos, sender, leaderFollows);
    if (!who.ok())
        return Fail(handler, args, "order", who.code, who.detail);
    if (pos >= args.w.size())
        return Fail(handler, args, "order", "missing-verb", "follow, stay, come, attack, pull, interrupt, endpull, hold, free, assist, co, nc, release, stop, flee, guard, stance, engage, rebuff, aoe, autocc, sap, loot, corpserun");
    std::string verb = Lower(args.w[pos++]);
    if (verb == "end")
    {
        if (pos < args.w.size() && Lower(args.w[pos]) == "pull")
            ++pos;
        verb = "endpull";
    }
    // M3: the two-word toggle and corpse-run forms (`auto cc`, `corpse run`) normalise to the one-word verbs.
    if (verb == "auto" && pos < args.w.size() && Lower(args.w[pos]) == "cc")
    {
        ++pos;
        verb = "autocc";
    }
    else if (verb == "corpse" && pos < args.w.size() && Lower(args.w[pos]) == "run")
    {
        ++pos;
        verb = "corpserun";
    }
    if (!IsVerb(verb))
        return Fail(handler, args, "order", "unknown-verb", verb);
    std::string const rest = JoinFrom(args.w, pos);

    // The tactical verbs have their own words (a stance name, the engage seconds) and their own refusal codes.
    bool const tactical = tactics::IsTacticalVerb(verb);
    std::string tacticArg = rest;
    if (tactical)
    {
        if (!tactics::Enabled())
            return Fail(handler, args, "order", "disabled", "TortoiseBots.Orders.Tactical is 0");
        if (verb == "stance")
        {
            if (rest.empty())
                return Fail(handler, args, "order", "missing-argument", "stance <near|tank|turnback|turn|behind>");
            if (!tactics::NormaliseStance(rest, tacticArg))
                return Fail(handler, args, "order", "bad-argument", "stance <near|tank|turnback|turn|behind>");
        }
        else if (verb == "engage" && !rest.empty())
        {
            unsigned seconds = 0;
            if (!tactics::ParseEngageSeconds(rest, seconds))
                return Fail(handler, args, "order", "bad-argument", "engage [seconds 0-60]");
        }
        else if (verb == "aoe" || verb == "autocc" || verb == "sap" || verb == "loot")
        {
            bool ok = false;
            tactics::ToggleOp const op = tactics::ParseToggle(rest, ok);
            if (!ok)
                return Fail(handler, args, "order", "bad-argument", verb + " [on|off|status]");
            tacticArg = rest;
            // A `status` is a read, not an order: answer the current state per bot without queuing (D1).
            if (op == tactics::ToggleOp::Status)
            {
                Reply reply(handler, args, "order");
                reply.Begin();
                uint32 reads = 0, refused = 0;
                for (Player* bot : who.bots)
                {
                    std::string code, detail;
                    if (tactics::ToggleStatusFault(bot, verb, code, detail))
                    {
                        Rec rec("order");
                        rec.S("bot", bot->GetName()).S("verb", verb).S("status", "refused").S("code", code).T("msg", detail);
                        reply.Line(rec);
                        ++refused;
                        continue;
                    }
                    bool on = false;
                    tactics::ReadToggle(bot, verb, on);
                    Rec rec("order");
                    rec.S("bot", bot->GetName()).S("verb", verb).S("status", "read").S("state", on ? "on" : "off");
                    reply.Line(rec);
                    ++reads;
                }
                Rec end("order");
                end.S("verb", verb).N("bots", reads + refused).N("read", reads).N("queued", 0).N("refused", refused);
                reply.End(end);
                return true;
            }
        }
    }

    if (verb == "interrupt")
    {
        if (rest.empty())
            return Fail(handler, args, "order", "missing-argument", "interrupt <my | mark | skull | spawn:<id> | 32-hex guid>");
        Player* probeBot = who.bots.empty() ? nullptr : who.bots.front();
        if (!probeBot)
            return Fail(handler, args, "order", "not-alive", "no bot of the order is in the world");
        ObjectGuid unit;
        std::string code, detail;
        if (!ResolveTarget(probeBot, sender, rest, unit, code, detail))
        {
            if (code == "target-not-found")
                code = "no-target";
            else if (code == "target-dead")
                code = "dead-target";
            return Fail(handler, args, "order", code, detail);
        }
        Unit* target = ObjectAccessor::GetUnit(*probeBot, unit);
        if (!target || !target->IsInWorld())
            return Fail(handler, args, "order", "no-target", "no such unit on the bot's map");
        if (!target->IsNonMeleeSpellCast(true))
            return Fail(handler, args, "order", "not-casting", "the target is not casting an interruptible spell");
        // D6: the party order decides which bot, and only that bot receives the order.
        std::string action, reasons;
        Player* picked = tactics::PickInterruptBot(who.bots, target, action, reasons);
        if (!picked)
            return Fail(handler, args, "order", "no-interrupt", "no bot has a ready interrupt for this target" +
                (reasons.empty() ? std::string() : ": " + reasons));
        h3::OrderSpec spec;
        spec.verb = "interrupt";
        spec.arg = action;
        spec.unit = unit;
        uint32 seq = 0;
        if (!QueueOrder(picked, spec, code, detail, seq))
            return Fail(handler, args, "order", code.empty() ? "failed" : code, detail);
        Reply reply(handler, args, "order");
        reply.Begin();
        Rec rec("order");
        rec.S("bot", picked->GetName()).S("verb", "interrupt").N("seq", seq).S("status", "queued");
        reply.Line(rec);
        Rec end("order");
        end.S("verb", "interrupt").P("target", LabelParts(who.label)).N("bots", 1).N("queued", 1).N("refused", 0);
        reply.End(end);
        cmd::NoteOrder({ { picked, std::string() } }, verb, rest);
        return true;
    }

    // M2: `pull <target> [seconds] [ranged|body]`. The option is the same text the queued order parses on the bot's tick.
    std::string pullTarget = rest, pullOption;
    if (verb == "pull")
    {
        size_t const space = rest.find(' ');
        std::string optionText;
        if (space != std::string::npos)
        {
            pullTarget = rest.substr(0, space);
            optionText = rest.substr(space + 1);
        }
        ai::PullOrderOption option;
        // `stand` is a pullback's word: a plain pull walks in, so it refuses it.
        if (!ai::ParsePullOrderOption(optionText, option) || option.stationary)
            return Fail(handler, args, "order", "bad-argument", "pull <target> [seconds 0-60] [ranged|body] (stand is a pullback word)");
        pullOption = run::orders::PullOptionText(option);
    }

    if ((verb == "attack" || verb == "pull" || verb == "assist" || verb == "co" || verb == "nc" || verb == "learn-prof" || verb == "craft" || verb == "fly" || verb == "ride") && rest.empty())
        return Fail(handler, args, "order", "missing-argument", verb == "assist" ? "assist <member name>" :
            (verb == "co" || verb == "nc") ? "co|nc <+strategy,-strategy>" :
            verb == "learn-prof" ? "learn-prof <skill>" :
            verb == "craft" ? "craft <spell> [n]" :
            verb == "fly" ? "fly <node id|name>" :
            verb == "ride" ? "ride <transport entry>" : "attack|pull <my | mark | skull | spawn:<id> | 32-hex guid>");
    if ((verb == "stay" || verb == "come" || verb == "hold" || verb == "free" || verb == "endpull" || verb == "release" || verb == "repair" || verb == "gather" || verb == "taxi-learn" ||
            verb == "stop" || verb == "flee" || verb == "guard" || verb == "rebuff" || verb == "corpserun") && !rest.empty())
        return Fail(handler, args, "order", "unexpected-argument", rest);
    if (verb == "learn-prof" && TortoiseBots::prof::SkillIdFromName(rest) == 0)
        return Fail(handler, args, "order", "bad-argument", "unknown or unsupported profession (fishing is out)");
    if (verb == "craft")
    {
        uint32 spellId = 0;
        std::istringstream iss(rest);
        if (!(iss >> spellId) || spellId == 0)
            return Fail(handler, args, "order", "bad-argument", "craft <spellId> [n]");
    }
    if (verb == "ride")
    {
        uint32_t const entry = static_cast<uint32_t>(std::strtoul(rest.c_str(), nullptr, 10));
        if (!entry)
            return Fail(handler, args, "order", "bad-argument", "ride <transport entry>");
    }
    if (verb == "co" || verb == "nc")
        for (char c : rest)
            if (!(std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '+' || c == '-' || c == ',' || c == '_'))
                return Fail(handler, args, "order", "bad-argument", "strategy changes use letters, digits, space, + - , _");

    uint32 queued = 0, refused = 0;
    std::vector<std::pair<Player*, std::string>> outcomes;   // per bot, for the card it stands on: its refusal code, empty when queued
    // `order-begin`, one line per bot, `order-end` (grammar version 2: only `error` is a one-line reply).
    Reply reply(handler, args, "order");
    reply.Begin();
    auto const emit = [&](Rec const& rec) { reply.Line(rec); };
    for (Player* bot : who.bots)
    {
        auto const refuse = [&](std::string const& code, std::string const& detail, char const* name = nullptr)
        {
            ++refused;
            outcomes.push_back({ bot, code });
            Rec rec("order");
            rec.S("bot", bot->GetName()).S("verb", verb).S("status", "refused").S("code", code);
            if (name)
                rec.S("name", name);
            rec.T("msg", detail);
            emit(rec);
        };

        PlayerbotAI* ai = AiOf(bot);
        if (!ai || !ai->GetAiObjectContext())
        {
            refuse("no-engine", "the bot has no running engine (`.tb engine <bot> on`)");
            continue;
        }

        Player* commander = CommanderOf(bot);
        Order order;
        order.verb = verb;
        order.owner = commander ? commander->GetGUID() : bot->GetGUID();
        order.arg = rest;
        char const* needAction[3] = { nullptr, nullptr, nullptr };
        std::string code, detail;

        if (tactical)
        {
            order.arg = tacticArg;
            h3::OrderSpec spec;
            spec.verb = verb;
            spec.arg = tacticArg;
            if (!tactics::Preflight(bot, spec, code, detail))
            {
                refuse(code, detail);
                continue;
            }
        }
        else if (verb == "follow")
        {
            needAction[0] = "follow chat shortcut";
            if (!rest.empty())
            {
                order.arg = Lower(rest);
                needAction[1] = "follow target";
                if (order.arg != "none")
                {
                    Player* member = FindOnline(rest);
                    Group* group = bot->GetGroup();
                    if (!member || !group || !group->IsMember(member->GetGUID()) || member == bot)
                    {
                        refuse("not-in-group", rest + " is not another member of the bot's party");
                        continue;
                    }
                }
            }
        }
        else if (verb == "stay")
            needAction[0] = "stay chat shortcut";
        else if (verb == "tame")
            needAction[0] = "tame";
        else if (verb == "come")
        {
            // The spot: where the sender stands (a GM's character), or the bound commander from the console.
            Player* spot = sender ? sender : commander;
            if (!spot)
            {
                refuse("no-commander", "no sender and no bound commander to come to (`.tb master`)");
                continue;
            }
            if (spot->GetMapId() != bot->GetMapId() || spot->GetInstanceId() != bot->GetInstanceId())
            {
                refuse("other-map", "the bot is not on the map of " + spot->GetName());
                continue;
            }
            if (bot->GetDistance(spot) > sPlayerbotAIConfig.reactDistance)
            {
                refuse("too-far", "the spot is further than the engine's react distance (" + std::to_string(int(sPlayerbotAIConfig.reactDistance)) +
                    " yd): the stay position would be dropped");
                continue;
            }
            order.x = spot->GetPositionX();
            order.y = spot->GetPositionY();
            order.z = spot->GetPositionZ();
            order.map = spot->GetMapId();
        }
        else if (verb == "attack" || verb == "pull")
        {
            needAction[0] = verb == "attack" ? "attack rti target" : "pull my target";
            if (!ResolveTarget(bot, sender, verb == "pull" ? pullTarget : rest, order.unit, code, detail))
            {
                refuse(code, detail);
                continue;
            }
            if (verb == "pull")
                order.arg = pullOption;
            if (verb == "attack" && !bot->GetGroup())
            {
                refuse("no-party", "attack uses the raid mark of the bot's party; the bot is in no party");
                continue;
            }
            if (verb == "pull" && !ai->HasStrategy("pull", BotState::BOT_STATE_COMBAT))
            {
                refuse("no-pull-strategy", "the bot has no `pull` combat strategy (give it the tank role)");
                continue;
            }
        }
        else if (verb == "assist")
        {
            needAction[0] = "attack rti target";
            Player* member = FindOnline(rest);
            Group* group = bot->GetGroup();
            if (!member || !group || !group->IsMember(member->GetGUID()) || member == bot)
            {
                refuse("not-in-group", rest + " is not another member of the bot's party");
                continue;
            }
            Unit* victim = member->GetVictim();
            if (!victim)
                victim = ObjectAccessor::GetUnit(*bot, member->GetTarget());
            if (!victim || !victim->IsAlive() || !bot->IsValidAttackTarget(victim))
            {
                refuse("nothing-to-assist", member->GetName() + " has no attackable victim or target now");
                continue;
            }
            order.who = member->GetGUID();
        }
        else if (verb == "endpull")
            needAction[0] = "end pull";
        else if (verb == "release")
        {
            needAction[0] = "release";
            // D2: no entrance on the instance = the core would revive the bot at a graveyard OUTSIDE (Player::RepopAtGraveyard, Player.cpp:5366-5367): refused.
            if (!BotMgr::Instance().ReleaseHasEntrance(bot))
            {
                refuse("no-entrance", "the instance has no entrance point (no script or no trigger target): a release would revive the bot outside, so it is held");
                continue;
            }
        }
        else if (verb == "sell")
            needAction[0] = "sell";
        else if (verb == "buy")
            needAction[0] = "buy";
        else if (verb == "repair")
            needAction[0] = "repair";
        else if (verb == "train")
            needAction[0] = "trainer";
        else if (verb == "mail")
        {
            needAction[0] = "mail";
            if (!tbhost::town::FindNearestMailbox(bot))
            {
                refuse("no-mailbox", "no interactable mailbox within reach");
                continue;
            }
        }
        else if (verb == "ah")
        {
            if (!tbhost::ah::IsWorldAuctionEnabled())
            {
                refuse("auction-disabled", "world auction is disabled (TortoiseBots.World.Auction=0)");
                continue;
            }
            std::string const sub = Lower(order.arg);
            if (sub != "list" && sub != "sell" && sub.rfind("sell ", 0) != 0 &&
                sub.rfind("buy ", 0) != 0 && sub != "cancel" && sub.rfind("cancel ", 0) != 0)
            {
                refuse("bad-ah-subverb", "expected: ah sell [item] | ah buy <item> [n] | ah list | ah cancel <id>");
                continue;
            }
            needAction[0] = "ah";
            needAction[1] = "ah bid";
            needAction[2] = "ah cancel";
        }

        bool missing = false;
        for (char const* key : needAction)
            if (key && !ActionRegistered(ai, key))
            {
                refuse("action-not-registered", std::string("the legacy action `") + key + "` is not registered in this build", key);
                missing = true;
                break;
            }
        if (missing)
            continue;

        ObjectGuid const queuedUnit = order.unit;
        uint32 seq = 0;
        if (!Enqueue(bot, std::move(order), code, detail, seq))
        {
            refuse(code, detail);
            continue;
        }
        if (ai::OrderWakesBot(verb))
            tbhost::ritualfill::ReleaseForOrder(bot);
        AfterOrderQueued(bot, verb, queuedUnit);
        ++queued;
        outcomes.push_back({ bot, std::string() });
        Rec rec("order");
        rec.S("bot", bot->GetName()).S("verb", verb).N("seq", seq).S("status", "queued");
        emit(rec);
    }
    cmd::NoteOrder(outcomes, verb, rest);   // P1: each card's own order log
    Rec end("order");
    end.S("verb", verb).P("target", LabelParts(who.label)).N("bots", who.bots.size()).N("queued", queued).N("refused", refused);
    reply.End(end);
    return true;
}

// ---- `.tb role <bot|party [leader]> tank|healer|dps|none [#token]` ----

bool HandleRole(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    if (!RequireBuilt(handler, args, "role"))
        return false;
    bool const leaderFollows = args.w.size() >= 3 && Lower(args.w[0]) == "party";
    size_t pos = 0;
    Address who;
    if (!args.w.empty() && target::IsRoleWord(Lower(args.w[0])))
    {
        // TB-1: no name means the sender's own character (the first word is already the role).
        std::string code, detail;
        Player* self = ResolveTestTarget(handler, std::string_view(), code, detail);
        if (!self)
            return Fail(handler, args, "role", code, detail);
        who.bots.push_back(self);
        who.label = self->GetName();
    }
    else
    {
        who = ResolveAddress(args, pos, SenderPlayer(handler), leaderFollows, true);
        if (!who.ok())
            return Fail(handler, args, "role", who.code, who.detail);
    }
    if (pos >= args.w.size())
        return Fail(handler, args, "role", "missing-role", "tank, healer (heal), dps or none");
    std::string const word = Lower(args.w[pos]);
    uint8 role;
    if (word == "tank")
        role = RoleTank;
    else if (word == "healer" || word == "heal")
        role = RoleHealer;
    else if (word == "dps")
        role = RoleDps;
    else if (word == "none" || word == "clear")
        role = 0;
    else
        return Fail(handler, args, "role", "bad-role", word);

    char const* const roleName = role == RoleTank ? "tank" : role == RoleHealer ? "healer" : role == RoleDps ? "dps" : "none";
    uint32 queued = 0;
    Reply reply(handler, args, "role");
    reply.Begin();
    auto const emit = [&](Rec const& rec) { reply.Line(rec); };
    for (Player* bot : who.bots)
    {
        Rec rec("role");
        rec.S("bot", bot->GetName()).S("role", roleName);
        PlayerbotAI* ai = AiOf(bot);
        // Slice 10: a tank order is honoured only by a class this slice gives a tank kit (SliceHybridPolicy.h). Without this a shaman
        // (restoration only, D2) would store the tank bit, PlayerbotAI::IsTank would answer true and the run would admit it as its tank.
        // The refusal also clears a tank bit already on the bot (the two reads IsTank makes, the kit built from them and this tick's role
        // map): an order from an older build, `.bot role` (its shaman tank kit is not in this slice) or the dungeon finder can leave one.
        TortoiseBots::slice::hybrid::TankOrderStep const plan = TortoiseBots::slice::hybrid::PlanTankOrder(
            unsigned(bot->GetClass()), role == RoleTank,
            PlayerbotAIStorage::Instance().GetPlayerForcedRole(bot->GetGUID()) == RoleTank,
            ai && ai->GetForcedRole() == RoleTank);
        if (plan.refuse)
        {
            bool cleared = false;
            if (plan.clearStored)
            {
                PlayerbotAIStorage::Instance().SetPlayerForcedRole(bot->GetGUID(), 0);
                cleared = true;
            }
            // A tank the class has no kit for is no lasting role either: its talents must not follow it.
            if (PlayerbotAIStorage::Instance().GetPlayerLastingRole(bot->GetGUID()) == RoleTank)
            {
                PlayerbotAIStorage::Instance().SetPlayerLastingRole(bot->GetGUID(), 0);
                cleared = true;
            }
            auto stored = Roles().find(bot->GetGUID());
            if (stored != Roles().end() && stored->second == RoleTank)
            {
                Roles().erase(stored);
                cleared = true;
            }
            if (ai && plan.clearAi)
            {
                ApplyKit(ai, 0, true);
                cleared = true;
            }
            else if (ai && cleared)
                ApplyKit(ai, ai->GetForcedRole(), false);   // the kit was built from the stored bit just cleared
            rec.S("status", "refused").S("code", "no-tank-kit");
            if (cleared)
                rec.S("cleared", "yes");
            rec.T("msg", bot->GetName() + " has no tank kit in this slice: the tank role needs a warrior, a druid (bear) or a paladin (protection)");
            emit(rec);
            continue;
        }
        if (!ai)
        {
            // No engine yet: ApplyRoleSpec stores the role for the brain that is built later (BeforeEngineTick compares it with the AI's) and
            // takes the same decisions the engine path takes, the Righteous Fury cleanup included (#1029).
            RoleSpecWrite write;
            write.roleSet = true;
            write.role = role;
            write.lasting = true;
            bool engineNow = false;
            std::string code, detail;
            if (!ApplyRoleSpec(bot, write, engineNow, code, detail))
            {
                rec.S("status", "refused").S("code", code).T("msg", detail);
                emit(rec);
                continue;
            }
            rec.S("status", "stored");
            emit(rec);
            continue;
        }
        // An engine runs: the order is queued FIRST and nothing is stored when that is refused; the role is committed when the order runs (Run).
        Order order;
        order.verb = "role";
        order.arg = std::to_string(unsigned(role));
        Player* commander = CommanderOf(bot);
        order.owner = commander ? commander->GetGUID() : bot->GetGUID();
        std::string code, detail;
        uint32 seq = 0;
        if (!Enqueue(bot, std::move(order), code, detail, seq))
        {
            rec.S("status", "refused").S("code", code).T("msg", detail);
            emit(rec);
            continue;
        }
        ++queued;
        rec.N("seq", seq).S("status", "queued");
        emit(rec);
    }
    Rec end("role");
    end.S("role", roleName).P("target", LabelParts(who.label)).N("bots", who.bots.size()).N("queued", queued);
    reply.End(end);
    return true;
}

// ---- `.tb master <bot|party [leader]> <commander|none> [#token]` ----

bool HandleMaster(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    if (!RequireBuilt(handler, args, "master"))
        return false;
    // `party <leader> <commander>` has three words, `party <commander>` two (the one bot party, or the bots already bound to a commander).
    bool const leaderFollows = args.w.size() >= 3 && Lower(args.w[0]) == "party";
    size_t pos = 0;
    Address who = ResolveAddress(args, pos, SenderPlayer(handler), leaderFollows);
    if (!who.ok())
        return Fail(handler, args, "master", who.code, who.detail);
    if (pos >= args.w.size())
        return Fail(handler, args, "master", "missing-commander", "name the commander, or `none` to release the bots");
    std::string const name = args.w[pos];
    bool const release = Lower(name) == "none";
    Player* commander = release ? nullptr : FindOnline(name);
    if (!release && !commander)
        return Fail(handler, args, "master", "no-such-player", name + " is not in the world");
    std::map<ObjectGuid, cmd::master_bind::Verdict> verdicts;   // per bot, when the plain rule refuses the commander (BG2 row 5)
    if (!release && !MayLeadBots(handler, commander->GetGUID()))   // N5
    {
        // BG2 live row 5 (host/cmd/TbMasterBindPure.h): where the plain rule refuses the commander, one battleground instance and one
        // team still let an operator bind a pool bot to the human he watches. Every other refusal stays, and a command whose every
        // bot is refused refuses the way it always did (nothing is changed).
        bool bindable = false;
        for (Player* bot : who.bots)
        {
            cmd::master_bind::Facts facts;
            facts.botInstance = bot->GetBattlegroundId();
            facts.commanderInstance = commander->GetBattlegroundId();
            facts.sameTeam = bot->GetBGTeam() == commander->GetBGTeam();
            verdicts[bot->GetGUID()] = cmd::master_bind::Judge(facts);
            bindable = bindable || verdicts[bot->GetGUID()] == cmd::master_bind::Verdict::Allowed;
        }
        if (!bindable)
        {
            auto const itr = verdicts.find(who.bots.front()->GetGUID());
            cmd::master_bind::Verdict const verdict = itr == verdicts.end() ? cmd::master_bind::Verdict::NotAllowed : itr->second;
            return Fail(handler, args, "master", cmd::master_bind::CodeOf(verdict), cmd::master_bind::DetailOf(verdict, name));
        }
    }
    if (!release && IsHostBot(commander))
    {
        std::string code, detail;
        if (!CheckBotAccess(handler, commander, code, detail))
            return Fail(handler, args, "master", code, detail);
    }
    for (Player* bot : who.bots)
        if (bot == commander)
            return Fail(handler, args, "master", "self-master", "a bot cannot command itself");

    // One row per addressed bot; the BG verdict of the plain refusal is the caller's own pre-refusal, and h3::ApplyMaster
    // (the body `.bot commander bind` shares) does the writes, the kit rebuild and the card note.
    std::vector<MasterRow> rows(who.bots.size());
    for (size_t i = 0; i < who.bots.size(); ++i)
    {
        Player* bot = who.bots[i];
        MasterRow& row = rows[i];
        row.bot = bot;
        if (!verdicts.empty())
        {
            // BG2 row 5: the commander is another real player; only a bot inside the same match instance and on the same team binds.
            auto const itr = verdicts.find(bot->GetGUID());
            cmd::master_bind::Verdict const verdict = itr == verdicts.end() ? cmd::master_bind::Verdict::NotAllowed : itr->second;
            if (verdict != cmd::master_bind::Verdict::Allowed)
            {
                row.refused = true;
                row.code = cmd::master_bind::CodeOf(verdict);
                row.detail = cmd::master_bind::DetailOf(verdict, name);
            }
        }
    }
    ApplyMaster(commander, who.bots, who.leader, rows);

    uint32 done = 0, queued = 0, refused = 0;
    Reply reply(handler, args, "master");
    reply.Begin();
    for (MasterRow const& row : rows)
    {
        Rec rec("master");
        rec.S("bot", row.bot->GetName());
        if (row.refused)
        {
            ++refused;
            rec.S("status", "refused").S("code", row.code).S("msg", row.detail);
        }
        else
        {
            ++done;
            rec.S("commander", row.commanderName);
            if (!release)
                rec.B("commander_in_party", row.commanderInParty);
            if (row.queued)
            {
                ++queued;
                rec.N("seq", row.seq).S("status", "queued");
            }
            else if (row.rekitRefused)
                rec.S("status", "bound").S("rekit", "refused").S("code", row.rekitCode);
            else
                rec.S("status", "bound");
        }
        reply.Line(rec);
    }
    Rec end("master");
    end.P("target", LabelParts(who.label)).S("commander", release ? std::string() : std::string(commander->GetName())).N("bots", who.bots.size()).N("bound", done).N("queued", queued).N("refused", refused);
    reply.End(end);
    return true;
}

// ---- `.tb spec <bot|party [leader]> <tab|spec|none> [#token]` ----

bool HandleSpec(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    if (!RequireBuilt(handler, args, "spec"))
        return false;
    bool const leaderFollows = args.w.size() >= 3 && Lower(args.w[0]) == "party";
    size_t pos = 0;
    Address who = ResolveAddress(args, pos, SenderPlayer(handler), leaderFollows);
    if (!who.ok())
        return Fail(handler, args, "spec", who.code, who.detail);
    if (pos >= args.w.size())
        return Fail(handler, args, "spec", "missing-argument", "specify tab (0, 1, 2), spec name, or none");

    std::string word = Lower(args.w[pos]);
    for (size_t i = pos + 1; i < args.w.size(); ++i)
        word += "_" + Lower(args.w[i]);

    for (Player* bot : who.bots)
    {
        int checkTab = -1;
        if (!TortoiseBots::slice::spec::ParseSpecArg(unsigned(bot->GetClass()), word, checkTab))
            return Fail(handler, args, "spec", "bad-argument", args.w[pos]);
    }

    uint32 queued = 0;
    Reply reply(handler, args, "spec");
    reply.Begin();
    for (Player* bot : who.bots)
    {
        int tab = -1;
        TortoiseBots::slice::spec::ParseSpecArg(unsigned(bot->GetClass()), word, tab);
        Rec rec("spec");
        rec.S("bot", bot->GetName());
        if (tab < 0)
            rec.S("tab", "auto").S("spec", "auto");
        else
            rec.N("tab", tab).S("spec", TortoiseBots::slice::spec::SpecTabName(unsigned(bot->GetClass()), tab));

        PlayerbotAI* ai = AiOf(bot);
        if (!ai)
        {
            // No engine yet: ApplyRoleSpec settles this tab against the stored role and writes the role a protection tab names, so the
            // brain built later plays the kit this order decided (a lasting dps role plus a protection tab becomes a tank order).
            RoleSpecWrite write;
            write.specTab = int8(tab);
            bool engineNow = false;
            std::string code, detail;
            if (!ApplyRoleSpec(bot, write, engineNow, code, detail))
            {
                rec.S("status", "refused").S("code", code).T("msg", detail);
                reply.Line(rec);
                continue;
            }
            rec.S("status", "stored");
            reply.Line(rec);
            continue;
        }
        Order order;
        order.verb = "spec";
        order.arg = std::to_string(tab);
        Player* commander = CommanderOf(bot);
        order.owner = commander ? commander->GetGUID() : bot->GetGUID();
        std::string code, detail;
        uint32 seq = 0;
        if (!Enqueue(bot, std::move(order), code, detail, seq))
        {
            rec.S("status", "refused").S("code", code).T("msg", detail);
            reply.Line(rec);
            continue;
        }
        ++queued;
        rec.N("seq", seq).S("status", "queued");
        reply.Line(rec);
    }
    Rec end("spec");
    end.P("target", LabelParts(who.label)).N("bots", who.bots.size()).N("queued", queued);
    reply.End(end);
    return true;
}
}
}

namespace TortoiseBots
{
namespace player
{
namespace cmdr
{
// The player commander's three switches: read here, in the host file that already reads the bot configuration and owns the
// shared binding writes (h3::ApplyMaster), so the player-side handler needs no compat pre-include of its own. Every gate is
// the shared pure rule over these (runtime/RemoteCommanderPolicy.h).
RemoteCommander::FeatureGates Gates()
{
    PlayerbotAIConfig const& config = sPlayerbotAIConfig;
    RemoteCommander::FeatureGates gates;
    gates.remoteCommander = config.remoteCommander;
    gates.dungeonSelfClear = config.dungeonSelfClear;
    gates.botLfgGroups = config.botLfgGroups;
    return gates;
}
}
}
}

#else   // not built with the slice: every command says so

namespace TortoiseBots
{
namespace h3
{
void AfterOrderQueued(Player*, std::string const&, ObjectGuid) {}

bool HandleOrder(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    return RequireBuilt(handler, args, "order");
}

bool HandleRole(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    return RequireBuilt(handler, args, "role");
}

bool HandleSpec(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    return RequireBuilt(handler, args, "spec");
}

bool HandleMaster(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    return RequireBuilt(handler, args, "master");
}
}
}

#endif
