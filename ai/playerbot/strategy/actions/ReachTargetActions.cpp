// Implemented inline by ReachTargetActions.h, except the stand-pull leash hook (#945).
#include "ReachTargetActions.h"
#include "playerbot/strategy/values/TargetValue.h"
#include "playerbot/policy/combat/StandPullLeashPolicy.h"
#include "playerbot/policy/combat/FightTetherPolicy.h"
#include "playerbot/strategy/values/PossibleTargetsValue.h"   // #1088 r3: the keep-out ring read of a leash point
#include "playerbot/FightTetherGlue.h"
#include "playerbot/AvoidAoePolicy.h"
#include "playerbot/PullAggroEstimatePolicy.h"   // AggroWakeRangeYd: the idle pack's waking range against the member
#include "host/TbCoreGlue.h"
#include "host/TbGuidKey.h"
#include "MotionMaster.h"
#include "MoveSpline.h"
#include "PathGenerator.h"
#include "host/run/TbRunPlan.h"
#include <list>
#include <unordered_map>
#include <vector>

namespace
{
constexpr uint32 kStandPullWalkBackMs = 3000;

// Whether a member standing at (x, y, z) sees the unit (eye height, the run's stand checks' own line).
bool StandPullPointSees(Player* bot, Unit* target, float x, float y, float z)
{
    float const h = 2.0f;
    return bot->GetMap() && IsInLineOfSightCompat(bot->GetMap(), x, y, z + h, target->GetPositionX(), target->GetPositionY(),
        target->GetPositionZ() + h);
}

// Whether a member standing at (x, y, z) sees the point (px, py, pz) (eye height at both ends).
bool PointSeesPoint(Player* bot, float x, float y, float z, float px, float py, float pz)
{
    float const h = 2.0f;
    return bot->GetMap() && IsInLineOfSightCompat(bot->GetMap(), x, y, z + h, px, py, pz + h);
}

// dmn-r9c: one idle unit of the support walk's read: a live hostile nobody has pulled (no victim), with the range it wakes on the
// member; 0 when the unit is not one. Same read as the path walk's own idle-pack step-back (possible targets no los: around a
// corner the next pack has no sight line to the member yet).
static float StandPullIdlePackRadius(PlayerbotAI* ai, Player* bot, ObjectGuid const& guid)
{
    Unit* const unit = ai->GetUnit(guid);
    // Only a creature that can start this fight by proximity has a waking range for the member: it must be hostile to it (the
    // core's _IsTargetAcceptable), aggressive (CreatureAI::MoveInLineOfSight starts nobody else), and never neutral to all
    // (Creature::CanStartAttack): a defensive guard, a critter beside the road or a faction neutral to this member is no pack.
    if (!unit || !unit->IsInWorld() || !sServerFacade.IsAlive(unit) || !sServerFacade.IsHostileTo(unit, bot))
        return 0.0f;
    Creature* const creature = unit->ToCreature();
    if (!creature)
        return 0.0f;
    if (!creature->HasReactState(REACT_AGGRESSIVE) || creature->IsNeutralToAll())
        return 0.0f;
    // dmn-r11 (Opus F1): idle is no victim, not in combat, not crowd-controlled by us (the pull's sheep / sap beside the stand), not
    // evading. The cheap reads come first; the aura lookups of the crowd-control read only for a unit that passed them.
    if (!ai::StandLeashUnitIsIdle(unit->GetVictim() != nullptr, unit->IsInCombat(), false, creature->IsInEvadeMode()) ||
        !ai::StandLeashUnitIsIdle(false, false, ai::FindNonCcTargetStrategy::IsCrowdControlled(ai, unit), false))
        return 0.0f;
    // The core's own waking range against this member, never GetAttackDistance alone: CanStartAttack measures edge to edge
    // (PullAggroEstimatePolicy.h AggroWakeRangeYd), so a guard that stops at the attack distance approves a walk the pack wakes on.
    return ai::AggroWakeRangeYd(creature->GetAttackDistance(bot), creature->m_CombatDistance, creature->GetCombatReach(),
        bot->GetCombatReach());
}

// Whether `target` stands inside an idle unit's waking range plus the member's reach (StandPullTargetNearIdlePack): a walk
// toward it wakes the pack beside it. The read is the support walk's own (possible targets no los), every idle unit of it but the
// target itself, asked one by one until one covers it: no fixed number of units is read (the dangerous one need not come first).
bool StandPullTargetNearIdlePackRead(PlayerbotAI* ai, Player* bot, Unit* target, float reachYd,
    ObjectGuid* packGuid = nullptr)
{
    if (packGuid)
        *packGuid = ObjectGuid();
    if (!ai || !ai->GetAiObjectContext() || !target || !target->IsInWorld())
        return false;
    float const tx = target->GetPositionX(), ty = target->GetPositionY(), tz = target->GetPositionZ();
    for (ObjectGuid const& guid : ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible targets no los")->Get())
    {
        if (guid == target->GetGUID())
            continue;
        float const radius = StandPullIdlePackRadius(ai, bot, guid);
        if (radius <= 0.0f)
            continue;
        Unit* const unit = ai->GetUnit(guid);
        if (!unit)
            continue;
        ai::StandPullIdlePack const pack{unit->GetPositionX(), unit->GetPositionY(), radius, unit->GetPositionZ()};
        if (ai::StandPullTargetNearIdlePack(tx, ty, tz, &pack, 1, reachYd))
        {
            if (packGuid)
                *packGuid = guid; // the run's tick reads this unit again: a patrol that walks off is no blocker
            return true;
        }
    }
    return false;
}

// The tank's reach toward `target` under the leash (StandPullTankReach: a unit past the chase edge that is on nobody else, for
// the whole fight, is held; one on another member past kStandPullTankPickupYd too, and one standing inside an idle pack's waking
// range whatever else): true when held, and then a chase of THIS target under way ends (the tank stands where it is; a dodge, a
// follow or a run walk is left alone). `facts` already holds the leash's tank read. A hold the give-up cannot free
// (StandPullHoldStallsPull) is reported to the run, which pauses: the party is shot at from past an idle pack and nothing will
// move it by itself.
bool StandPullTankHeld(PlayerbotAI* ai, Player* bot, Unit* target, ai::StandPullLeash const& leash, ai::StandPullReachFacts& facts)
{
    facts.tx = target->GetPositionX();
    facts.ty = target->GetPositionY();
    facts.tz = target->GetPositionZ();
    Unit* const victim = target->GetVictim();
    Player* const victimOwner = victim ? victim->GetCharmerOrOwnerPlayerOrPlayerItself() : nullptr;
    // Another member of the party: a unit on the tank itself is where the tank stands.
    facts.targetHitsParty = victimOwner && victimOwner != bot && bot->IsInSameRaidWith(victimOwner);
    facts.fleeing = TortoiseBots::run::UnitIsFleeing(target); // a runner is the tank's to go after
    // The tank's walk ends at the core's own melee range: a unit already inside it is fought where the tank stands (the core's reach is
    // not asked for it), so a stall is read only for a unit the tank cannot hit. The walk spacing (AiPlayerbot.MeleeDistance, 1.5 yd) is
    // no attack range: the core's melee range counts both bodies' combat reaches and is never below 5 yd.
    facts.bx = bot->GetPositionX();
    facts.by = bot->GetPositionY();
    facts.bz = bot->GetPositionZ();
    float const meleeRange = bot->GetMeleeRange(target);
    facts.reachYd = meleeRange;
    facts.tankReaches = bot->IsWithinMeleeRange(target);
    // Every distance: a target inside the chase edge is no safe approach by itself (an idle unit just outside the edge wakes on the
    // few yards to such a target, and the give-up frees the hold only away from the pack), so the read is asked whenever a leash holds
    // the tank. The hold comes before the give-up and the edge in StandPullTankReach.
    ObjectGuid blocker;
    if (leash.on)
        facts.targetNearIdlePack = StandPullTargetNearIdlePackRead(ai, bot, target, meleeRange, &blocker);
    if (ai::StandPullTankReach(leash, facts) == ai::StandPullReach::Free)
        return false;
    // The report names this unit and the idle unit that held the walk; the run reads both on its own tick, after refreshing the leash's
    // clocks, and pauses only while the hold still stands there (a unit that came or was hurt since is no stall, and neither is a
    // patrol that walked off the unit's spot).
    float stalledYd = 0.0f;
    if (ai::StandPullHoldStallsPull(leash, facts, stalledYd))
        TortoiseBots::run::NoteStandPullHold(bot, target, blocker);
    MotionMaster& mm = *bot->GetMotionMaster();
    if (mm.GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE && sServerFacade.GetChaseTarget(bot) == target)
    {
        mm.Clear();
        mm.Clear(MOTION_SLOT_DEFAULT);
        mm.MoveIdle();
    }
    return true;
}

// gnome-full-1517: the stand chase veto (DungeonRun::StandChaseVetoedUnit). The tank past its stand's 40 yd edge and within 50 yd of one of the row's next
// pull/boss rows is no reach, whatever the leash says: in the Gnomeregan step-170 wipe the leash was already gone when it chased the
// next packs. The row's own creatures are never vetoed, whatever their distance (the host read resolves their spawns, their formations and
// the fight record's survivors): the tank must reach its own pack. Ends a chase of THIS target only, exactly like StandPullTankHeld (nothing
// else is stopped, no move is issued), and writes one log line per bot per 5 s.
bool StandChaseVetoHeld(Player* bot, Unit* target)
{
    ai::StandChaseVeto veto;
    if (!TortoiseBots::run::StandChaseVetoOfMember(bot, target, veto) || !veto.on)
        return false;
    MotionMaster& mm = *bot->GetMotionMaster();
    if (mm.GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE && sServerFacade.GetChaseTarget(bot) == target)
    {
        mm.Clear();
        mm.Clear(MOTION_SLOT_DEFAULT);
        mm.MoveIdle();
    }
    thread_local std::unordered_map<uint64, uint32> lastLog;
    uint32 const now = WorldTimer::getMSTime();
    uint64 const key = TortoiseBots::guid::Key(bot->GetGUID());
    auto const last = lastLog.find(key);
    if (last == lastLog.end() || now - last->second >= 5000)
    {
        if (lastLog.size() > 4096)
            lastLog.clear();
        lastLog[key] = now;
        float const away = ai::StandPullLeashDistance(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), veto.x, veto.y,
            veto.z);
        sLog.outBasic("[BOT] stand-chase-veto %s target=%u guid=%llu stand=%.1f", (bot->GetName()).c_str(), target->GetEntry(),
            (unsigned long long)key, away);
    }
    return true;
}

// fu-holdleash: the tank's reach toward `target` under a sweeping hold's fight leash (DungeonRun::HoldTankLeashFor, ai::HoldTankReach).
// zf-stairs-2010: the tank's chase followed a Sandfury down the ramp to the stairs' base, 50 yd off the hold spot, in between the run's
// 4 s move orders (HoldLeashTick); zf-full2-1733: 29.7 yd off on wave 2, then the wipe. The tank stands and fights what comes to the
// spot; inside a crew-guard hold's crew bound (radius + 10 yd) every unit is free, so one the sweep picks at 14-18 yd is not
// held and the sweep does not stall; past the bound the tank stands and fights what comes to it. True when held, and then a
// chase of THIS target under way ends (taunt, ranged shot and target switch still run; nothing else is stopped).
bool HoldTankHeld(Player* bot, Unit* target)
{
    if (!PlayerbotAI::IsTank(bot, true))
        return false;
    ai::HoldTankLeash leash;
    if (!TortoiseBots::run::HoldLeashOfTank(bot, leash))
        return false;
    if (ai::HoldTankReach(leash, target->GetPositionX(), target->GetPositionY(), target->GetPositionZ())
            == ai::StandPullReach::Free)
        return false;
    MotionMaster& mm = *bot->GetMotionMaster();
    if (mm.GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE && sServerFacade.GetChaseTarget(bot) == target)
    {
        mm.Clear();
        mm.Clear(MOTION_SLOT_DEFAULT);
        mm.MoveIdle();
    }
    return true;
}
}

// Whether this bot's explicit attack target is the unit and the order was no run's own: a player's or GM's command always executes
// (the leash is the party's automation, player control comes first). The run marks its own orders as the automated target, and every
// command commit clears that mark (AttackAction::CommitExplicitAttackTarget).
bool ai::StandPullPlayerOrdered(PlayerbotAI* ai, Unit* target)
{
    return target && ai::StandPullPlayerOrdered(ai, target->GetGUID());
}

bool ai::StandPullPlayerOrdered(PlayerbotAI* ai, ObjectGuid const& target)
{
    if (!ai || !ai->GetAiObjectContext() || target.IsEmpty())
        return false;
    ObjectGuid const explicitTarget = ai->GetAiObjectContext()->GetValue<ObjectGuid>("explicit attack target")->Get();
    ObjectGuid const automatedTarget = ai->GetAiObjectContext()->GetValue<ObjectGuid>("automated attack target")->Get();
    return ai::StandPullPlayerOrder(TortoiseBots::guid::Key(explicitTarget), TortoiseBots::guid::Key(automatedTarget),
        TortoiseBots::guid::Key(target));
}

// #1080: whether the walk the leash is about to send a member on goes into the ring of a live hostile proximity mine (Gnomeregan's
// Dark Iron Land Mine, AvoidAoePolicy.h): it ends in one, or it starts outside and crosses one on the way (PathEntersAoeHazard on the
// path the walk takes; the straight line from the member is the fallback when the navmesh finds no path, and a walk out of a ring is no
// refusal). #1116: the leash sends a MOVE_PATHFINDING point move, so its own PathGenerator path is judged, not only the line, and a
// mine on a detour is found. The pack that comes to the stand drops them at its own feet, and the avoid-aoe step-out moves the
// members out of their rings; a walk back or an edge move into one would undo it (walk out, walk back, blown up). One scan of the
// mine's entry over the walk's reach, only when the map lists a mine and only for a walk the leash is about to make.
// #1088 r4: exported (ReachTargetActions.h) for the host's one walk-allowed point (TbOrders.cpp PartyWalkAllowed): both party walks ask
// it there too, so a point the leash's own sight fallback picked after its check is still checked before the move.
bool ai::StandPullWalkEntersMineRing(Player* bot, float x, float y, float z)
{
    if (!sPlayerbotAIConfig.avoidCreatureAuras || !bot->GetMap() || !ai::ProximityMineMapListed(bot->GetMapId()))
        return false;
    // The leash walks with MOVE_PATHFINDING: one PathGenerator::CalculatePath(dest,
    // false), which its point generator travels as a straight line when the
    // navmesh finds no path. The path is built once here, as the walk builds it.
    float const bx = bot->GetPositionX(), by = bot->GetPositionY(), bz = bot->GetPositionZ();
    std::vector<std::array<float, 3>> walkPath;
    float farYd = 0.0f;
    PathGenerator path(bot);
    if (path.CalculatePath(x, y, z, false) && !(static_cast<uint32>(path.GetPathType()) & PATHFIND_NOPATH))
    {
        for (G3D::Vector3 const& point : path.GetPath())
        {
            walkPath.push_back({ point.x, point.y, point.z });
            float const dx = point.x - bx, dy = point.y - by;
            float const dist = std::sqrt(dx * dx + dy * dy);
            if (dist > farYd)
                farYd = dist;
        }
    }
    if (walkPath.size() < 2)
    {
        walkPath = { { bx, by, bz }, { x, y, z } };
        float const dx = x - bx, dy = y - by;
        farYd = std::sqrt(dx * dx + dy * dy);
    }
    for (ai::ProximityMine const& mine : ai::kProximityMines)
    {
        if (mine.mapId != bot->GetMapId())
            continue;
        // Every mine the walked path can touch: its last point stands up to
        // `farYd` from the bot, and the ring is the mine's own reach (the grid
        // query adds both combat reaches to its radius itself).
        float const scan = ai::ProximityMineScanYd(mine, farYd);
        std::list<Creature*> found;
        bot->GetCreatureListWithEntryInGrid(found, mine.entry, scan);
        for (Creature* const unit : found)
        {
            if (!unit || !unit->IsInWorld() || !unit->IsAlive() || !sServerFacade.IsHostileTo(unit, bot))
                continue;
            if (ai::PathEntersAoeHazard(ai::ProximityMineCircle(mine, unit->GetPositionX(), unit->GetPositionY(),
                    unit->GetPositionZ(), unit->GetCombatReach(), bot->GetCombatReach()), walkPath))
                return true;
        }
    }
    return false;
}

int ai::StandPullLeashVerdict(PlayerbotAI* ai, Player* bot, Unit* target, float reachYd, float& wx, float& wy, float& wz)
{
    if (!ai || !bot || !target || !target->IsInWorld() || target->GetMapId() != bot->GetMapId() ||
        sServerFacade.IsFriendlyTo(bot, target))
        return 0;
    // Player control first: a player's or GM's explicit attack order walks and chases as it would without the leash. The party's own
    // reaches keep the leash; only this order's unit is exempt, and only while it is the ordered one.
    if (StandPullPlayerOrdered(ai, target))
        return 0;
    bool const tank = PlayerbotAI::IsTank(bot, true);
    // gnome-full-1517: the tank's step-long outer bound sits before the leash read: in the evidence the leash was gone, and this must hold then.
    if (tank && StandChaseVetoHeld(bot, target))
        return 1;
    StandPullLeash leash;
    StandPullReachFacts facts;
    uint64_t tankTarget = 0;
    if (!TortoiseBots::run::StandLeashOfMember(bot, leash, facts.tankFighting, tankTarget))
        return (tank && HoldTankHeld(bot, target)) ? 1 : 0; // fu-holdleash: a sweeping hold's leash, no stand pull to read
    leash.on = true;
    if (tank)
    {
        if (StandPullTankHeld(ai, bot, target, leash, facts))
            return 1;
        return HoldTankHeld(bot, target) ? 1 : 0;
    }
    facts.melee = !ai->IsRanged(bot) && !PlayerbotAI::IsHeal(bot, true);
    facts.bx = bot->GetPositionX();
    facts.by = bot->GetPositionY();
    facts.bz = bot->GetPositionZ();
    facts.tx = target->GetPositionX();
    facts.ty = target->GetPositionY();
    facts.tz = target->GetPositionZ();
    // Only a melee member walks to the unit (a ranged one shoots it from the edge, pack or no pack); the policy reads the fact for
    // that half alone, at any distance: a target inside the chase edge can stand by an idle unit too, and the walk's first yards are
    // already in its waking range. During a give-up release the same fact keeps the member with a tank the pack still holds. The
    // margin is the reach its walk ends at.
    if (facts.melee)
        facts.targetNearIdlePack = StandPullTargetNearIdlePackRead(ai, bot, target, reachYd);
    facts.reachYd = reachYd;
    facts.tanksTarget = tankTarget && tankTarget == TortoiseBots::guid::Key(target->GetGUID());
    Unit* const victim = target->GetVictim();
    Player* const victimOwner = victim ? victim->GetCharmerOrOwnerPlayerOrPlayerItself() : nullptr;
    facts.targetHitsParty = victimOwner && (victimOwner == bot || bot->IsInSameRaidWith(victimOwner));
    StandPullReach verdict = StandPullLeashReach(leash, facts, wx, wy, wz);
    if (verdict == StandPullReach::Free)
        return 0;
    // A unit attacking the party is held only when the point the member would stand on sees it (its edge point, or the spot
    // it holds on it): else the reach goes for it as before (round-6 review).
    if (facts.targetHitsParty || (facts.melee && facts.tanksTarget))
    {
        bool const here = verdict == StandPullReach::Hold;
        if (!StandPullPointSees(bot, target, here ? facts.bx : wx, here ? facts.by : wy, here ? facts.bz : wz))
        {
            facts.pointSees = false;
            verdict = StandPullLeashReach(leash, facts, wx, wy, wz);
            if (verdict == StandPullReach::Free)
                return 0;
        }
    }
    // #1088 r3 (Maraudon orange step 285): the creature keep-out ring wins over the leash. A ringed hold point (where the member
    // stands) or ringed walk-to point is no place to hold it or send it: the member is released (Free), so its own reach and the
    // keep-out step decide, and a refused walk is asked again on the reach's normal tick (no clock of its own).
    if (verdict != StandPullReach::Free && sPlayerbotAIConfig.avoidCreatureAuras)
    {
        bool const here = verdict == StandPullReach::Hold;
        bool const endRinged = ai::StandLeashEndRinged(ai, here ? facts.bx : wx, here ? facts.by : wy, here ? facts.bz : wz);
        verdict = StandPullRingVerdict(verdict, sPlayerbotAIConfig.avoidCreatureAuras, endRinged);
        if (verdict == StandPullReach::Free)
            return 0;
    }
    // Held, walked to the edge or walked back: a chase of THIS target under way ends first (the core's chase follows a
    // fleeing or evading unit past the edge). Only that chase: a dodge, a follow or a run walk is left alone.
    MotionMaster& mm = *bot->GetMotionMaster();
    if (mm.GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE && sServerFacade.GetChaseTarget(bot) == target)
    {
        mm.Clear();
        mm.Clear(MOTION_SLOT_DEFAULT);
        mm.MoveIdle();
    }
    if (verdict == StandPullReach::Hold)
        return 1;
    // A point move (to the edge toward the target, or back to it): one per member per kStandPullWalkBackMs (the map's
    // own thread owns its bots: one table per thread), held in between.
    thread_local std::unordered_map<uint64, uint32> lastMove;
    uint32 const now = WorldTimer::getMSTime();
    uint64 const key = TortoiseBots::guid::Key(bot->GetGUID());
    auto const last = lastMove.find(key);
    if (last != lastMove.end() && now - last->second < kStandPullWalkBackMs)
        return 1;
    if (lastMove.size() > 4096)
        lastMove.clear();
    lastMove[key] = now;
    // The walk goes into a live mine's ring (#1080): the member stays where it is for this window, no walk into the blast.
    if (StandPullWalkEntersMineRing(bot, wx, wy, wz))
        return 1;
    return 2;
}

bool ai::StandPullLeashHoldsTarget(PlayerbotAI* ai, Player* bot, Unit* target, float reachYd, bool standLeash,
    StandPullLeash const& leashIn, bool tankFighting, uint64_t tankTarget)
{
    if (!ai || !bot || !target || !target->IsInWorld() || target->GetMapId() != bot->GetMapId() ||
        sServerFacade.IsFriendlyTo(bot, target))
        return false;
    bool const tank = PlayerbotAI::IsTank(bot, true);
    if (tank)
    {
        ai::StandChaseVeto veto;
        if (TortoiseBots::run::StandChaseVetoOfMember(bot, target, veto) && veto.on)
            return true;
    }
    if (!standLeash)
    {
        if (!tank)
            return false;
        ai::HoldTankLeash hold;
        if (!TortoiseBots::run::HoldLeashOfTank(bot, hold))
            return false;
        return ai::HoldTankReach(hold, target->GetPositionX(), target->GetPositionY(), target->GetPositionZ()) !=
            ai::StandPullReach::Free;
    }
    StandPullLeash leash = leashIn;
    leash.on = true;
    StandPullReachFacts facts;
    facts.tankFighting = tankFighting;
    if (tank)
    {
        facts.tx = target->GetPositionX();
        facts.ty = target->GetPositionY();
        facts.tz = target->GetPositionZ();
        Unit* const victim = target->GetVictim();
        Player* const victimOwner = victim ? victim->GetCharmerOrOwnerPlayerOrPlayerItself() : nullptr;
        facts.targetHitsParty = victimOwner && victimOwner != bot && bot->IsInSameRaidWith(victimOwner);
        facts.fleeing = TortoiseBots::run::UnitIsFleeing(target);
        if (StandPullTankReach(leash, facts) != StandPullReach::Free)
            return true;
        ai::HoldTankLeash hold;
        if (!TortoiseBots::run::HoldLeashOfTank(bot, hold))
            return false;
        return ai::HoldTankReach(hold, facts.tx, facts.ty, facts.tz) != StandPullReach::Free;
    }
    facts.melee = !ai->IsRanged(bot) && !PlayerbotAI::IsHeal(bot, true);
    facts.bx = bot->GetPositionX();
    facts.by = bot->GetPositionY();
    facts.bz = bot->GetPositionZ();
    facts.tx = target->GetPositionX();
    facts.ty = target->GetPositionY();
    facts.tz = target->GetPositionZ();
    facts.reachYd = reachYd;
    facts.tanksTarget = tankTarget && tankTarget == TortoiseBots::guid::Key(target->GetGUID());
    Unit* const victim = target->GetVictim();
    Player* const victimOwner = victim ? victim->GetCharmerOrOwnerPlayerOrPlayerItself() : nullptr;
    facts.targetHitsParty = victimOwner && (victimOwner == bot || bot->IsInSameRaidWith(victimOwner));
    float wx = 0.0f, wy = 0.0f, wz = 0.0f;
    StandPullReach verdict = StandPullLeashReach(leash, facts, wx, wy, wz);
    if (verdict == StandPullReach::Free)
        return false;
    if (facts.targetHitsParty || (facts.melee && facts.tanksTarget))
    {
        bool const here = verdict == StandPullReach::Hold;
        if (!StandPullPointSees(bot, target, here ? facts.bx : wx, here ? facts.by : wy, here ? facts.bz : wz))
        {
            facts.pointSees = false;
            verdict = StandPullLeashReach(leash, facts, wx, wy, wz);
            if (verdict == StandPullReach::Free)
                return false;
        }
    }
    if (verdict != StandPullReach::Free && sPlayerbotAIConfig.avoidCreatureAuras)
    {
        bool const here = verdict == StandPullReach::Hold;
        bool const endRinged = StandLeashEndRinged(ai, here ? facts.bx : wx, here ? facts.by : wy, here ? facts.bz : wz);
        verdict = StandPullRingVerdict(verdict, sPlayerbotAIConfig.avoidCreatureAuras, endRinged);
        if (verdict == StandPullReach::Free)
            return false;
    }
    return verdict == StandPullReach::Hold;
}

bool ai::StandPullLeashSupervise(PlayerbotAI* ai, Player* bot, float& wx, float& wy, float& wz)
{
    if (!ai || !bot || !bot->IsAlive() || !bot->IsInWorld() || !bot->IsInCombat())
        return false;
    if (PlayerbotAI::IsTank(bot, true))
    {
        // The tank is never walked back, but a chase it already runs (a unit inside the chase edge that then moved off, the
        // tank staying in melee reach so its reach never asks again) ends once the unit stands past the edge (#949 review).
        MotionMaster& mm = *bot->GetMotionMaster();
        Unit* const chased = mm.GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE ? sServerFacade.GetChaseTarget(bot) : nullptr;
        if (chased && chased->IsInWorld() && chased->GetMapId() == bot->GetMapId() && !sServerFacade.IsFriendlyTo(bot, chased))
        {
            // An explicit player/GM order's chase is the player's: the leash does not end it (the same exemption the reach read makes).
            if (StandPullPlayerOrdered(ai, chased))
                return false;
            // gnome-full-1517: the chase the core already runs (an attack order) ends here too, before the leash's own tank read.
            if (StandChaseVetoHeld(bot, chased))
                return false;
            StandPullLeash tankLeash;
            StandPullReachFacts tankFacts;
            uint64_t tankTank = 0;
            if (TortoiseBots::run::StandLeashOfMember(bot, tankLeash, tankFacts.tankFighting, tankTank))
            {
                tankLeash.on = true;
                StandPullTankHeld(ai, bot, chased, tankLeash, tankFacts);
            }
            HoldTankHeld(bot, chased); // fu-holdleash: a chase that started inside the hold's edge ends once the unit is past it
        }
        return false;
    }
    StandPullLeash leash;
    StandPullSuperviseFacts facts;
    uint64_t tankTarget = 0;
    if (!TortoiseBots::run::StandLeashOfMember(bot, leash, facts.reach.tankFighting, tankTarget))
        return false;
    leash.on = true;
    StandPullReachFacts& reach = facts.reach;
    reach.melee = !ai->IsRanged(bot) && !PlayerbotAI::IsHeal(bot, true);
    reach.bx = bot->GetPositionX();
    reach.by = bot->GetPositionY();
    reach.bz = bot->GetPositionZ();
    facts.underAttack = !bot->getAttackers().empty();
    Unit* const target = ai->GetAiObjectContext() ? ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get() : nullptr;
    // The member's explicit order walks and chases as it would without the leash: no walk-back, no chase end.
    if (target && StandPullPlayerOrdered(ai, target))
        return false;
    if (target && target->IsInWorld() && target->GetMapId() == bot->GetMapId() && !sServerFacade.IsFriendlyTo(bot, target))
    {
        facts.hasTarget = true;
        reach.tx = target->GetPositionX();
        reach.ty = target->GetPositionY();
        reach.tz = target->GetPositionZ();
        reach.reachYd = reach.melee ? sPlayerbotAIConfig.meleeDistance : ai->GetRange("spell");
        reach.tanksTarget = tankTarget && tankTarget == TortoiseBots::guid::Key(target->GetGUID());
        Unit* const victim = target->GetVictim();
        Player* const victimOwner = victim ? victim->GetCharmerOrOwnerPlayerOrPlayerItself() : nullptr;
        reach.targetHitsParty = victimOwner && (victimOwner == bot || bot->IsInSameRaidWith(victimOwner));
    }
    // A chase under way is the same walk a new reach would hold: during a release a melee member whose chased unit stands inside
    // an idle pack's waking range ends that chase here. Its reach is not asked again once it stands in the unit's range, so the
    // suspension alone would let it follow the pack in. Every other suspension (the lead bot's roam, a sight pull) frees it.
    if (leash.membersSuspended && leash.suspendedByRelease && reach.melee)
    {
        MotionMaster& mm = *bot->GetMotionMaster();
        Unit* const chased = mm.GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE ? sServerFacade.GetChaseTarget(bot) : nullptr;
        if (chased && chased->IsInWorld() && chased->GetMapId() == bot->GetMapId() && !sServerFacade.IsFriendlyTo(bot, chased) &&
            !StandPullPlayerOrdered(ai, chased) &&
            ai::StandPullReleaseChaseHeld(leash, reach.tankFighting, reach.melee,
                StandPullTargetNearIdlePackRead(ai, bot, chased, sPlayerbotAIConfig.meleeDistance)))
        {
            mm.Clear();
            mm.Clear(MOTION_SLOT_DEFAULT);
            mm.MoveIdle();
            return false;
        }
    }
    if (!StandPullLeashWalkBack(leash, facts, wx, wy, wz))
        return false;
    // One walk back per member per kStandPullWalkBackMs (the map's own thread owns its bots: one table per thread). The slot
    // is taken before the sight check below, so a member whose walk-back point is blind casts one ray per slot, not one per
    // engine tick (#949 r6 L1).
    thread_local std::unordered_map<uint64, uint32> lastWalk;
    uint32 const now = WorldTimer::getMSTime();
    uint64 const key = TortoiseBots::guid::Key(bot->GetGUID());
    auto const last = lastWalk.find(key);
    if (last != lastWalk.end() && now - last->second < kStandPullWalkBackMs)
        return false;
    if (lastWalk.size() > 4096)
        lastWalk.clear();
    lastWalk[key] = now;
    // A walk back into a live mine's ring would undo the avoid-aoe step-out and walk the member into the blast (#1080).
    if (StandPullWalkEntersMineRing(bot, wx, wy, wz))
        return false;
    // The walk-back point must see the member's target (a caster is not walked out of sight of what it is casting at).
    if (facts.hasTarget && !StandPullPointSees(bot, target, wx, wy, wz))
    {
        facts.pointSees = false;
        if (!StandPullLeashWalkBack(leash, facts, wx, wy, wz))
            return false;
    }
    return true;
}

// dmn-r9c: the leash's hold over the party's pull window (StandPullLeashPolicy.h StandPullLeashHoldsPullWindow), read live.
static bool StandPullPullWindowLeash(Player* bot, ai::StandPullLeash& leash, bool& tankFighting)
{
    if (!bot || !bot->IsAlive() || !bot->IsInWorld())
        return false;
    uint64_t tankTarget = 0;
    tankFighting = false;
    return TortoiseBots::run::StandLeashOfMember(bot, leash, tankFighting, tankTarget);
}

bool ai::StandPullSafeDistanceWalkOffFor(PlayerbotAI* ai, Player* bot)
{
    StandPullLeash leash;
    bool tankFighting = false;
    // ShouldWait is asked for every candidate action (WaitForAttackMultiplier): the run read is skipped unless a pull window runs.
    if (!ai || !ai->HasPullWindow() || !StandPullPullWindowLeash(bot, leash, tankFighting))
        return false;
    return StandPullSafeDistanceWalkOff(leash, tankFighting, TortoiseBots::run::StandLeashLeadOfMember(bot));
}

bool ai::StandPullHealerPassesWaitFor(PlayerbotAI* ai, Player* bot)
{
    StandPullLeash leash;
    bool tankFighting = false;
    // Same gate: asked for a heal or support candidate action, the run read is skipped unless a pull window runs.
    if (!ai || !ai->HasPullWindow() || !StandPullPullWindowLeash(bot, leash, tankFighting))
        return false;
    return StandPullHealerPassesWait(leash, tankFighting, PlayerbotAI::IsHeal(bot, true),
        StandPullHealerAct::Support);
}

// ---- dmn-r10: the ONE stand-leash movement policy's glue (StandPullLeashPolicy.h StandLeashJudgeMove) ----------------------------------
// Every movement source asks here: MovementAction::MoveTo2 (destination, every point move, flee, follow, support walk), the dispatch and
// the swim hand-off (route), the follow action, the pet attack command, the mage's Blink, the reach's friendly chase, and the per-tick
// supervision of the one guarded route object. This reads the world; the policy decides.
namespace
{
bool StandLeashRead(PlayerbotAI* ai, Player* bot, ai::StandPullLeash& leash, bool& tankFighting, bool& isLead)
{
    if (!ai || !bot || !bot->IsAlive() || !bot->IsInWorld())
        return false;
    uint64_t tankTarget = 0;
    tankFighting = false;
    if (!TortoiseBots::run::StandLeashOfMember(bot, leash, tankFighting, tankTarget))
        return false;
    isLead = TortoiseBots::run::StandLeashLeadOfMember(bot);
    return true;
}

// The member's facts for a source and the leash read; false when no leash holds the member (no run, the lead bot, phase Off).
bool StandLeashFacts(PlayerbotAI* ai, Player* bot, ai::StandLeashSource source, ai::StandPullLeash& leash,
    ai::StandLeashMoveFacts& f, ObjectGuid const& servedTarget = ObjectGuid())
{
    bool tankFighting = false, isLead = false;
    if (!StandLeashRead(ai, bot, leash, tankFighting, isLead))
        return false;
    if (isLead || ai::StandLeashPhaseOf(leash, tankFighting) == ai::StandLeashPhase::Off)
        return false;
    f = ai::StandLeashMoveFacts();
    f.source = source;
    f.isLead = isLead;
    f.playerOrdered = !servedTarget.IsEmpty() && ai::StandPullPlayerOrdered(ai, servedTarget);
    f.tankFighting = tankFighting;
    f.melee = !ai->IsRanged(bot) && !PlayerbotAI::IsHeal(bot, true);
    f.bx = bot->GetPositionX();
    f.by = bot->GetPositionY();
    f.bz = bot->GetPositionZ();
    return true;
}

// One scan of the idle units in the member's read: whether any stands there at all, and whether the route passes one's aggro radius.
// Every unit is asked, never a fixed first few (the creature standing on the route need not come first in the read).
void StandLeashScanIdlePacks(PlayerbotAI* ai, Player* bot, std::vector<WorldPosition> const* route, bool& anyIdle, bool& crosses,
    float slackYd = 0.0f)
{
    anyIdle = false;
    crosses = false;
    std::vector<ai::StandPullWalkPoint> points;
    if (route && route->size() >= 2)
    {
        points.reserve(route->size());
        for (WorldPosition const& point : *route)
            points.push_back(ai::StandPullWalkPoint{point.getX(), point.getY(), point.getZ()});
    }
    for (ObjectGuid const& guid : ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible targets no los")->Get())
    {
        float const radius = StandPullIdlePackRadius(ai, bot, guid);
        if (radius <= 0.0f)
            continue;
        anyIdle = true;
        if (points.size() < 2)
            continue;
        Unit* const unit = ai->GetUnit(guid);
        if (ai::StandPullSupportWalkPassesIdlePack(points.data(), points.size(),
                ai::StandPullIdlePack{unit->GetPositionX(), unit->GetPositionY(), radius + slackYd, unit->GetPositionZ()}))
        {
            crosses = true;
            return;
        }
    }
}

// The guarded route object: the id of the spline a guarded move launched (one per member, the map's own thread owns its bots).
struct StandLeashRouteRecord
{
    uint32 splineId = 0;
    ai::StandLeashSource source = ai::StandLeashSource::PointMove;
    uint32 checkedMs = 0; // dmn-r11: the last time the whole remaining route was read against the live idle packs
};

std::unordered_map<uint64, StandLeashRouteRecord>& StandLeashRoutes()
{
    static thread_local std::unordered_map<uint64, StandLeashRouteRecord> routes;
    return routes;
}
}

bool ai::StandLeashHoldsMember(PlayerbotAI* ai, Player* bot)
{
    StandPullLeash leash;
    StandLeashMoveFacts f;
    return StandLeashFacts(ai, bot, StandLeashSource::PointMove, leash, f);
}

// The listed keep-out creatures of the bot's cached "possible triggers" list (the 15 yd read the ring checks use), with their rows.
static void StandLeashRingUnitsOf(PlayerbotAI* ai, std::vector<ai::StandLeashRingUnit>& out)
{
    if (!sPlayerbotAIConfig.avoidCreatureAuras || !ai || !ai->GetAiObjectContext())
        return;
    // Codex r18: the creature the player ordered this bot to attack is no ring of its (the existing explicit-target exemption of every
    // keep-out check): a member that attacks its own ordered target is neither refused its walk nor stepped out of melee range.
    ObjectGuid const explicitTarget = ai->GetAiObjectContext()->GetValue<ObjectGuid>("explicit attack target")->Get();
    for (ObjectGuid const& guid : ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible triggers")->Get())
    {
        Unit* const unit = ai->GetUnit(guid);
        ai::CreatureAuraKeepout const* const row = PossibleTriggersValue::KeepoutFor(unit);
        if (!row || unit->GetGUID() == explicitTarget)
            continue;
        ai::StandLeashRingUnit ru;
        ru.x = unit->GetPositionX();
        ru.y = unit->GetPositionY();
        ru.z = unit->GetPositionZ();
        ru.keepout = row->keepoutRadius;
        out.push_back(ru);
    }
}

bool ai::StandLeashEndRinged(PlayerbotAI* ai, float x, float y, float z)
{
    return StandLeashEndRinged(ai, x, y, z, nullptr);
}

bool ai::StandLeashEndRinged(PlayerbotAI* ai, float x, float y, float z, std::vector<StandLeashRingUnit>* rings)
{
    if (!sPlayerbotAIConfig.avoidCreatureAuras || !ai)
        return false;
    // The rings this read can place come with the answer: a walk's end point inside one is clamped to its edge, never freed.
    std::vector<StandLeashRingUnit> units;
    StandLeashRingUnitsOf(ai, units);
    if (rings)
        *rings = units;
    if (PossibleTriggersValue::EndPointRinged(ai, x, y, z, nullptr, false))
        return true;
    return StandLeashInRing(x, y, units);
}

// The living hostiles nobody has pulled in the member's read, with their aggro radius and their spot (the idle-pack read the path
// walks ask, kept whole here: the ring step-out refuses a point nearer to any of them). False when the read cannot be made: the
// step-out is then not taken at all (the member keeps its place).
static bool StandLeashIdlePacksOf(PlayerbotAI* ai, Player* bot, std::vector<ai::StandPullIdlePack>& out)
{
    if (!ai || !bot || !ai->GetAiObjectContext())
        return false;
    for (ObjectGuid const& guid : ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible targets no los")->Get())
    {
        float const radius = StandPullIdlePackRadius(ai, bot, guid);
        if (radius <= 0.0f)
            continue;
        Unit* const unit = ai->GetUnit(guid);
        if (!unit || !unit->IsInWorld())
            continue;
        out.push_back(ai::StandPullIdlePack{unit->GetPositionX(), unit->GetPositionY(), radius, unit->GetPositionZ()});
    }
    return true;
}

// The plain keep-out check (no clear radius): the walks of a member no stand pull holds (the fight tether, any party walk outside a
// pull) keep the row's own radius; the wider clear radius is the stand pull's, where the pack's auras overlap the stand.
bool ai::StandLeashEndKeepout(PlayerbotAI* ai, float x, float y, float z)
{
    if (!sPlayerbotAIConfig.avoidCreatureAuras || !ai)
        return false;
    return PossibleTriggersValue::EndPointRinged(ai, x, y, z, nullptr, false);
}

bool ai::StandLeashRingStepOut(PlayerbotAI* ai, Player* bot, float& wx, float& wy, float& wz)
{
    if (!sPlayerbotAIConfig.avoidCreatureAuras || !ai || !bot || !bot->IsAlive() || !bot->IsInWorld() || !bot->IsInCombat() ||
        PlayerbotAI::IsTank(bot, true))
        return false;
    StandPullLeash leash;
    StandLeashMoveFacts facts;
    if (!StandLeashFacts(ai, bot, ai::StandLeashSource::PointMove, leash, facts))
        return false;
    std::vector<StandLeashRingUnit> units;
    StandLeashRingUnitsOf(ai, units);
    if (units.empty())
        return false;
    // The step clock is read and stamped before the idle-pack read and the search: the read walks the whole idle-pack list,
    // the search takes up to 16 headings x 40 steps of mmap height and line of sight, and a member with no walkable landing
    // would otherwise repeat both every tick. One attempt per kStandPullWalkBackMs, found or not; a found landing is walked
    // at that pace.
    thread_local std::unordered_map<uint64, uint32> lastStep;
    uint32 const now = WorldTimer::getMSTime();
    uint64 const key = TortoiseBots::guid::Key(bot->GetGUID());
    auto const last = lastStep.find(key);
    if (last != lastStep.end() && now - last->second < kStandPullWalkBackMs)
        return false;
    if (lastStep.size() > 4096)
        lastStep.clear();
    lastStep[key] = now;
    std::vector<ai::StandPullIdlePack> idle;
    if (!StandLeashIdlePacksOf(ai, bot, idle))
        return false;
    float ox = 0.0f, oy = 0.0f;
    // The pushes place the point in 2D; the member walks to it, so every candidate the search would take needs the walkable mesh
    // under it (a tile the map holds), a floor within step-out reach of its own height, and its own sight of it. The search asks
    // this of each heading, so a point that fails is passed over and the next one is tried, not left in the aura.
    auto walkable = [bot](float x, float y, float& z) -> bool
    {
        WorldPosition const point(bot->GetMapId(), x, y, bot->GetPositionZ());
        if (!bot->GetMap() || !point.isValid() || !point.isMmapLoaded(bot->GetInstanceId()))
            return false;
        float const groundZ = point.GetHeight();
        if (groundZ <= INVALID_HEIGHT || std::fabs(groundZ - bot->GetPositionZ()) > kStandLeashStepOutDropYd)
            return false;
        float const h = 2.0f;   // eye height, the stand checks' own line
        if (!IsInLineOfSightCompat(bot->GetMap(), bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ() + h, x, y, groundZ + h))
            return false;
        z = groundZ;
        return true;
    };
    float outZ = 0.0f;
    if (!StandLeashRingStepOutPoint(bot->GetPositionX(), bot->GetPositionY(), leash.x, leash.y, units, idle, walkable, ox, oy, outZ))
        return false;
    wx = ox;
    wy = oy;
    wz = outZ;
    return true;
}

bool ai::StandLeashCoreChaseHeld(PlayerbotAI* ai, Player* bot, float endX, float endY, float endZ)
{
    // The core chase / follow cannot state its route: it is held when an idle pack's aggro radius (widened by kStandLeashChaseSlackYd)
    // meets the navmesh path from the member to the point the generator will pathfind to (the straight line where the mesh gives none;
    // Codex r12: a switchback leaves the straight corridor), not for an idle unit anywhere in the read.
    // Codex r19: the end point is the follow slot / the chase offset, never the target's own position: a follow to a formation slot
    // beyond a bend, a chase to an offset, walks a route the target's position does not show.
    StandPullLeash leash;
    StandLeashMoveFacts f;
    if (!StandLeashFacts(ai, bot, StandLeashSource::HostileReach, leash, f))
        return false;
    bool crosses = false;
    StandLeashScanIdlePacks(ai, bot, nullptr, f.idlePackInRead, crosses); // one cheap read: no idle unit, no path to compute
    if (!f.idlePackInRead)
        return false;
    WorldPosition const from(bot);
    WorldPosition const to(bot->GetMapId(), endX, endY, endZ);
    std::vector<WorldPosition> route = from.GetPathTo(to, bot);
    if (route.size() < 2)
    {
        route.clear();
        route.push_back(from);
        route.push_back(to);
    }
    StandLeashScanIdlePacks(ai, bot, &route, f.idlePackInRead, f.routeCrossesIdlePack, kStandLeashChaseSlackYd);
    f.routeStated = true;
    return StandLeashRouteHeld(leash, f);
}

// Codex r15 high: the host's walk-backs (the stand leash's, the fight tether's) go through the same idle-pack route guard as every other
// walk of a member under the leash: the navmesh route to the point must not pass an idle pack's aggro radius, or the walk is not made
// (the member holds where it stands). False with no leash holding the member.
bool ai::StandLeashWalkBackVetoed(PlayerbotAI* ai, Player* bot, float x, float y, float z)
{
    if (!StandLeashHoldsMember(ai, bot))
        return false;
    WorldPosition const from(bot);
    WorldPosition const to(bot->GetMapId(), x, y, z);
    std::vector<WorldPosition> const route = from.GetPathTo(to, bot);
    if (route.size() < 2)
        return StandLeashRouteUnstated(ai, bot, StandLeashSource::LeashWalk);
    return StandLeashRouteVetoed(ai, bot, StandLeashSource::LeashWalk, route);
}

// The point a running generator will walk to: the last vertex of its launched spline. A follow's formation slot is the generator's own
// (its requested angle and offset are private); the spline it walks is the public statement of where that slot is. False: no spline to
// read (a finished or paused move).
static bool StandLeashSplineEnd(Player* bot, float& x, float& y, float& z)
{
    if (!bot || bot->movespline->Finalized())
        return false;
    auto const& spline = bot->movespline->_Spline();
    int32 last = -1;
    for (int32 i = 0; i <= spline.last() && i < spline.getPointCount(); ++i)
        last = i;
    if (last < 0)
        return false;
    G3D::Vector3 const& p = spline.getPoint(last);
    x = p.x;
    y = p.y;
    z = p.z;
    return true;
}

// ... and the point move it starts is recorded like a guarded launch: the supervision judges the spline the core's point generator launches
// (and the one it launches again after a root or a cast), against the live idle packs.
// Codex r18 (high): the route the core's point generator launched is read BEFORE it is trusted. A walk back is previewed on a separate
// path query, and the generator may plan another route; the launched spline's remaining vertices are read against the live idle packs
// here, at once, and a spline that fails it is stopped on the spot (the member holds in place). The recheck clock starts only after it passed.
static bool StandLeashLaunchedSplineHeld(PlayerbotAI* ai, Player* bot, StandLeashSource source)
{
    std::vector<WorldPosition> route;
    route.emplace_back(bot);
    auto const& spline = bot->movespline->_Spline();
    for (int32 i = std::max(0, bot->movespline->_currentSplineIdx()) + 1; i <= spline.last() && i < spline.getPointCount(); ++i)
    {
        G3D::Vector3 const& p = spline.getPoint(i);
        route.emplace_back(bot->GetMapId(), p.x, p.y, p.z);
    }
    return route.size() >= 2 && StandLeashRouteVetoed(ai, bot, source, route);
}

bool ai::StandLeashWalkBackRemember(PlayerbotAI* ai, Player* bot)
{
    if (!ai || !bot)
        return false;
    StandLeashRouteRemember(bot, StandLeashSource::LeashWalk);
    if (bot->movespline->Finalized() || !StandLeashLaunchedSplineHeld(ai, bot, StandLeashSource::LeashWalk))
    {
        // Not yet inspected unless it passed: the record's clock starts now only for a spline that did.
        auto& routes = StandLeashRoutes();
        auto const it = routes.find(TortoiseBots::guid::Key(bot->GetGUID()));
        if (it != routes.end() && !bot->movespline->Finalized())
            it->second.checkedMs = WorldTimer::getMSTime();
        return true;
    }
    MotionMaster& mm = *bot->GetMotionMaster();
    mm.Clear();
    mm.Clear(MOTION_SLOT_DEFAULT);
    mm.MoveIdle();
    bot->StopMoving();
    StandLeashRoutes().erase(TortoiseBots::guid::Key(bot->GetGUID()));
    sLog.outString("TortoiseBots: the route the core launched for %s's walk back crosses an idle pack during the stand pull: the walk is stopped",
        bot->GetName().c_str());
    return false;
}

bool ai::StandLeashRouteGuardOn(PlayerbotAI* ai, Player* bot, StandLeashSource source)
{
    return source != StandLeashSource::Hazard && StandLeashHoldsMember(ai, bot);
}

ai::StandLeashMoveVerdict ai::StandLeashJudgeDestination(PlayerbotAI* ai, Player* bot, StandLeashSource source, float x, float y, float z,
    ObjectGuid const& servedTarget)
{
    StandPullLeash leash;
    StandLeashMoveFacts f;
    if (!StandLeashFacts(ai, bot, source, leash, f, servedTarget))
        return StandLeashMoveVerdict();
    f.dx = x;
    f.dy = y;
    f.dz = z;
    // Codex r19: a ringed end point no longer frees the walk from the leash (that let a member walk INTO the ring past the edge). The
    // policy clamps it to the ring's edge and still bounds it by the stand; the read's rings come along for that clamp. r20: the rings
    // are read for every destination (a clear end point can project the stand's edge point into a ring) and the judge takes the vector
    // itself, so no pointer into it outlives the vector.
    std::vector<StandLeashRingUnit> rings;
    if (source != StandLeashSource::Hazard && sPlayerbotAIConfig.avoidCreatureAuras)
    {
        if (ai::StandLeashEndRinged(ai, x, y, z, &rings))
            f.endPointRinged = true;
    }
    StandLeashMoveVerdict const v = StandLeashJudgeMove(leash, f, rings);
    // r21: the policy's clamp knows only the rings this read can place; the end point's own verdict came from the snapshot-aware check
    // too, so the point substituted for the walk is asked the same full check before it goes out. One the snapshot knows and the nearby
    // list does not is otherwise walked into.
    if (v.move == StandLeashMove::ToEdge && ai::StandLeashEndRinged(ai, v.x, v.y, v.z))
    {
        StandLeashMoveVerdict held;
        held.move = StandLeashMove::Hold;
        return held;
    }
    return v;
}

// A move that cannot state its route (a core chase, a lone point) with an idle unit in the read is no walk.
bool ai::StandLeashRouteUnstated(PlayerbotAI* ai, Player* bot, StandLeashSource source)
{
    StandPullLeash leash;
    StandLeashMoveFacts f;
    if (!StandLeashFacts(ai, bot, source, leash, f))
        return false;
    bool crosses = false;
    StandLeashScanIdlePacks(ai, bot, nullptr, f.idlePackInRead, crosses);
    f.routeStated = false;
    return StandLeashRouteHeld(leash, f);
}

// Every segment of the route the move would take is checked, not only its end point: around a wall or a ramp the straight line to the
// destination misses the idle pack the navmesh route passes through (dmn-r9c).
bool ai::StandLeashRouteVetoed(PlayerbotAI* ai, Player* bot, StandLeashSource source, std::vector<WorldPosition> const& route,
    ObjectGuid const& servedTarget)
{
    StandPullLeash leash;
    StandLeashMoveFacts f;
    if (!StandLeashFacts(ai, bot, source, leash, f, servedTarget))
        return false;
    f.routeStated = route.size() >= 2;
    StandLeashScanIdlePacks(ai, bot, &route, f.idlePackInRead, f.routeCrossesIdlePack);
    return StandLeashRouteHeld(leash, f);
}

ai::StandLeashChase ai::StandLeashFriendlyChase(PlayerbotAI* ai, Player* bot, Unit* target, float& x, float& y, float& z)
{
    if (!target || !StandLeashHoldsMember(ai, bot))
        return StandLeashChase::Free;
    StandLeashMoveVerdict const v = StandLeashJudgeDestination(ai, bot, StandLeashSource::SupportWalk, target->GetPositionX(),
        target->GetPositionY(), target->GetPositionZ());
    if (v.move == StandLeashMove::Hold)
        return StandLeashChase::Held;
    // A chase generator follows its patient wherever the patient goes: under the leash the support walk is a point move to where the
    // patient is (or to the edge toward it), judged and routed like every other.
    x = v.move == StandLeashMove::ToEdge ? v.x : target->GetPositionX();
    y = v.move == StandLeashMove::ToEdge ? v.y : target->GetPositionY();
    z = v.move == StandLeashMove::ToEdge ? v.z : target->GetPositionZ();
    return StandLeashChase::Point;
}

// The party's pull window is not released by its own clock while the leash's window phase runs (the pack is still on its way).
bool ai::StandLeashKeepsJoinDelayFor(PlayerbotAI* ai, Player* bot)
{
    StandPullLeash leash;
    bool tankFighting = false, isLead = false;
    if (!ai || !ai->HasPullWindow() || !StandLeashRead(ai, bot, leash, tankFighting, isLead))
        return false;
    return StandLeashKeepsJoinDelay(leash, tankFighting, isLead);
}

// A pet command: the unit the pet would walk to (or the target of its attack command).
bool ai::StandLeashPetHeld(PlayerbotAI* ai, Player* bot, Unit* target)
{
    if (!target)
        return false;
    StandPullLeash leash;
    StandLeashMoveFacts f;
    if (!StandLeashFacts(ai, bot, StandLeashSource::PetCommand, leash, f))
        return false;
    f.dx = target->GetPositionX();
    f.dy = target->GetPositionY();
    f.dz = target->GetPositionZ();
    return StandLeashJudgeMove(leash, f).move == StandLeashMove::Hold;
}

// The mage's Blink: a fixed jump of `jumpYd` along `heading`; not cast where it lands past the stand's edge.
bool ai::StandLeashBlinkHeld(PlayerbotAI* ai, Player* bot, float heading, float jumpYd)
{
    StandPullLeash leash;
    StandLeashMoveFacts f;
    if (!StandLeashFacts(ai, bot, StandLeashSource::Blink, leash, f))
        return false;
    f.dx = f.bx + std::cos(heading) * jumpYd;
    f.dy = f.by + std::sin(heading) * jumpYd;
    f.dz = f.bz;
    return StandLeashJudgeMove(leash, f).move == StandLeashMove::Hold;
}

// The guarded route object: the spline a guarded move launched is the route that was checked, and it is dispatched unchanged. Its id is
// remembered here (MovementAction's dispatch and the swim hand-off, after their launch).
void ai::StandLeashRouteRemember(Player* bot, StandLeashSource source)
{
    if (!bot)
        return;
    auto& routes = StandLeashRoutes();
    if (routes.size() > 4096)
        routes.clear(); // the leash tables' own rule: a table grown by bots that left is dropped whole
    StandLeashRouteRecord& record = routes[TortoiseBots::guid::Key(bot->GetGUID())];
    record.splineId = bot->movespline->GetId();
    record.source = source;
    // Codex r18: remembering a launch is not inspecting it. The exact-route callers (MovementActions: dispatched unchanged after their own
    // check) are covered by that check; the host walk-backs inspect the launched spline in StandLeashWalkBackRemember before the clock
    // starts. A record nobody inspected is due at once.
    record.checkedMs = WorldTimer::getMSTime() - kStandLeashRouteRecheckMs;
}

void ai::StandLeashRouteForget(Player* bot)
{
    if (bot)
        StandLeashRoutes().erase(TortoiseBots::guid::Key(bot->GetGUID()));
}

// Called every engine tick for every member (TbOrders.cpp). A different spline under a guarded one (the point generator's re-path after a
// speed change or a root, a later move that did not ask) is read like the route it replaced: the idle-pack guard over what it will walk;
// a spline that fails it is stopped (#1116 f2 is the same idea for the keep-out rings). A finished spline, or a leash that no longer
// holds the member, ends the record.
void ai::StandLeashRouteSupervise(PlayerbotAI* ai, Player* bot)
{
    if (!ai || !bot)
        return;
    // The core chase and follow re-plan their own route after they start, so no start-time check covers them: while the leash holds the
    // member (an idle pack near the line to the target; a follow also when its target would take it past the stand's edge), a running
    // chase or follow generator (whoever started it) ends here, on every engine tick; only that generator ends.
    MotionMaster& chaseMm = *bot->GetMotionMaster();
    auto const generator = chaseMm.GetCurrentMovementGeneratorType();
    if ((generator == CHASE_MOTION_TYPE || generator == FOLLOW_MOTION_TYPE) && bot->GetMap() && bot->GetMap()->IsDungeon() &&
        StandLeashHoldsMember(ai, bot)) // a stand pull is a dungeon's: the one run-table read comes only for a chasing or following bot
    {
        Unit* const generated = sServerFacade.GetChaseTarget(bot);
        // Player control first: the core chase of the bot's current player-issued attack target is the player's, not the leash's.
        // Erase the guarded point-move record it replaced; the record half must not judge that chase either.
        if (generator == CHASE_MOTION_TYPE && generated && StandPullPlayerOrdered(ai, generated))
        {
            StandLeashRouteForget(bot);
            return;
        }
        bool held = false;
        if (generator == FOLLOW_MOTION_TYPE && generated && generated->IsInWorld() && generated->GetMapId() == bot->GetMapId())
        {
            // r21: the follow walks to its formation slot, not to the followed unit, so the edge rule asks where the launched spline
            // ends (the slot the generator chose, re-read after every re-plan); the target's own position let a leader inside the stand
            // pass its follower a slot past the edge. A finished spline has no end to judge: the target's position answers then, as before.
            float endX = 0.0f, endY = 0.0f, endZ = 0.0f;
            bool const hasEnd = StandLeashSplineEnd(bot, endX, endY, endZ);
            held = StandLeashJudgeDestination(ai, bot, StandLeashSource::Follow, hasEnd ? endX : generated->GetPositionX(),
                hasEnd ? endY : generated->GetPositionY(), hasEnd ? endZ : generated->GetPositionZ()).move != StandLeashMove::Allow;
        }
        if (!held)
        {
            // The route read walks the navmesh: a spline the member did not have last time is read at once (a re-plan is a route no
            // read has judged yet), an unchanged one once per kStandLeashChaseReadMs per member, not every tick.
            struct ChaseRead
            {
                uint32 splineId = 0;
                uint32 readMs = 0;
            };
            static thread_local std::unordered_map<uint64, ChaseRead> chaseReads;
            uint32 const nowMs = WorldTimer::getMSTime();
            ChaseRead& read = chaseReads[TortoiseBots::guid::Key(bot->GetGUID())];
            uint32 const splineId = bot->movespline->GetId();
            if (read.splineId != splineId || nowMs - read.readMs >= kStandLeashChaseReadMs)
            {
                read.splineId = splineId;
                read.readMs = nowMs;
                // Codex r19: the route the generator walks is the spline it launched (a follow walks to its formation slot, a chase
                // to its offset, and each re-plan launches a new one), never a path query to the target's own position.
                held = StandLeashLaunchedSplineHeld(ai, bot,
                    generator == FOLLOW_MOTION_TYPE ? StandLeashSource::Follow : StandLeashSource::HostileReach);
            }
            if (chaseReads.size() > 4096)
                chaseReads.clear();
        }
        if (held)
        {
            chaseMm.Clear();
            chaseMm.Clear(MOTION_SLOT_DEFAULT);
            chaseMm.MoveIdle();
            bot->StopMoving();
            // A follow or chase the bot re-issues every tick is ended (and would log) every tick: one line per member per 5 s, the
            // stand-chase veto's own cadence.
            static thread_local std::unordered_map<uint64, uint32> endsLogMs;
            uint32 const logNow = WorldTimer::getMSTime();
            uint64 const botKey = TortoiseBots::guid::Key(bot->GetGUID());
            auto const logged = endsLogMs.find(botKey);
            if (logged == endsLogMs.end() || logNow - logged->second >= 5000)
            {
                if (endsLogMs.size() > 4096)
                    endsLogMs.clear();
                endsLogMs[botKey] = logNow;
                sLog.outString("TortoiseBots: a core %s of %s ends during the stand pull",
                    generator == CHASE_MOTION_TYPE ? "chase" : "follow", bot->GetName().c_str());
            }
        }
    }
    auto& routes = StandLeashRoutes();
    auto const it = routes.find(TortoiseBots::guid::Key(bot->GetGUID()));
    if (it == routes.end())
        return;
    StandPullLeash leash;
    bool tankFighting = false, isLead = false;
    StandLeashPhase phase = StandLeashPhase::Off;
    if (StandLeashRead(ai, bot, leash, tankFighting, isLead) && !isLead)
        phase = StandLeashPhaseOf(leash, tankFighting);
    uint32 const current = bot->movespline->GetId();
    bool const moveAlive = bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE;
    switch (StandLeashRouteRecheck(phase, bot->movespline->Finalized(), current == it->second.splineId, it->second.source, moveAlive))
    {
        case StandLeashRouteCheck::Forget:
            routes.erase(it);
            return;
        case StandLeashRouteCheck::Keep:
            // dmn-r11 (Codex r11 high 2): the same spline is read again against the live idle packs on a bounded cadence: a patrol that
            // walks into a later segment after the launch is no route the launch approved.
            if (bot->movespline->Finalized() || WorldTimer::getMSTime() - it->second.checkedMs < kStandLeashRouteRecheckMs)
                return; // a paused move (rooted, casting: the generator resumes with a new spline) has no route to read until it does
            break; // the clock is restarted below, only once the route has passed
        case StandLeashRouteCheck::Judge:
            break;
    }
    // The replacement's route: the member, then what is left of the spline (the core's own first vertex is the member's position).
    std::vector<WorldPosition> route;
    route.emplace_back(bot);
    auto const& spline = bot->movespline->_Spline();
    for (int32 i = std::max(0, bot->movespline->_currentSplineIdx()) + 1; i <= spline.last() && i < spline.getPointCount(); ++i)
    {
        G3D::Vector3 const& p = spline.getPoint(i);
        route.emplace_back(bot->GetMapId(), p.x, p.y, p.z);
    }
    if (route.size() < 2 || !StandLeashRouteVetoed(ai, bot, StandLeashSource::PointMove, route))
    {
        it->second.splineId = current; // it passes the same guard: it is the guarded route now
        it->second.checkedMs = WorldTimer::getMSTime();
        return;
    }
    MotionMaster& mm = *bot->GetMotionMaster();
    mm.Clear();
    mm.Clear(MOTION_SLOT_DEFAULT);
    mm.MoveIdle();
    bot->StopMoving();
    routes.erase(it);
    sLog.outString("TortoiseBots: a replaced route of %s's walk crosses an idle pack during the stand pull: the walk is stopped",
        bot->GetName().c_str());
}

// ---- #1049: the fight tether (FightTetherPolicy.h) -------------------------------------------------------------------------------

namespace
{
constexpr uint32 kFightTetherReadMs = 250;   // the run's read (and a healer's sight ray) is shared this long by one bot's asks

struct FightTetherRead
{
    uint32 ms = 0;
    bool on = false;
    ai::FightTether tether;
    bool seesTank = true;
};

// The tether and the member's facts for this bot, read live; false when the bot is not tethered (no bot-only running run, the tank, a
// dead bot, not in a dungeon, the key off, or no fight now).
bool ReadFightTether(PlayerbotAI* ai, Player* bot, ai::FightTether& tether, ai::FightTetherMember& m)
{
    if (!ai || !bot || !bot->IsAlive() || !bot->IsInWorld() || sPlayerbotAIConfig.dungeonRunFightTetherYd <= 0.0f)
        return false;
    Map* const map = bot->GetMap();
    if (!map || !map->IsDungeon() || PlayerbotAI::IsTank(bot, true))
        return false;
    bool const healer = PlayerbotAI::IsHeal(bot, true);
    // The bots of a map are updated by that map's thread: one table per thread.
    thread_local std::unordered_map<uint64, FightTetherRead> cache;
    uint64 const key = TortoiseBots::guid::Key(bot->GetGUID());
    uint32 const now = WorldTimer::getMSTime();
    FightTetherRead& read = cache[key];
    if (!read.ms || now - read.ms >= kFightTetherReadMs)
    {
        if (cache.size() > 4096)
        {
            cache.clear();
            return false;
        }
        read.ms = now ? now : 1;
        read.on = TortoiseBots::run::FightTetherOfMember(bot, read.tether);
        read.seesTank = true;
        if (read.on && healer && read.tether.tankAlive)
            read.seesTank = PointSeesPoint(bot, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(),
                read.tether.tx, read.tether.ty, read.tether.tz);
    }
    if (!read.on)
        return false;
    tether = read.tether;
    m = ai::FightTetherMember();
    m.role = healer ? ai::FightTetherRole::Healer : (ai->IsRanged(bot) ? ai::FightTetherRole::Ranged : ai::FightTetherRole::Melee);
    m.x = bot->GetPositionX();
    m.y = bot->GetPositionY();
    m.z = bot->GetPositionZ();
    m.healRangeYd = ai->GetRange("spell");
    m.seesTank = read.seesTank;
    m.casting = bot->IsNonMeleeSpellCast(false, false, true);
    return true;
}

// Whether the unit the melee member chases runs from the fight (a melee member is tethered only then).
bool MemberTargetFleeing(PlayerbotAI* ai, Unit* target)
{
    if (target)
        return TortoiseBots::run::UnitIsFleeing(target);
    Unit* const current = ai->GetAiObjectContext() ? ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get() : nullptr;
    return current && TortoiseBots::run::UnitIsFleeing(current);
}
}

namespace
{
// The walk back's bookkeeping per bot (one table per map thread): the policy's FightTetherWalkState, read and written by its
// functions here.
std::unordered_map<uint64, ai::FightTetherWalkState>& FightTetherWalkStateTable()
{
    thread_local std::unordered_map<uint64, ai::FightTetherWalkState> table;
    return table;
}

// Whether the member shoots (or hits) the unit from where it stands: in reach and in sight.
bool ShootableFromHere(PlayerbotAI* ai, Player* bot, Unit* target, ai::FightTetherMember const& m, float reachYd)
{
    float const reach = reachYd > 0.0f ? reachYd :
        (m.role == ai::FightTetherRole::Melee ? sPlayerbotAIConfig.meleeDistance : ai->GetRange("spell"));
    return bot->GetDistance(target) <= reach && bot->IsWithinLOSInMap(target);
}
}

bool ai::FightTetherHoldsTarget(PlayerbotAI* ai, Player* bot, Unit* target, float reachYd)
{
    if (!target || !target->IsInWorld() || target->GetMapId() != bot->GetMapId())
        return false;
    FightTether tether;
    FightTetherMember m;
    if (!ReadFightTether(ai, bot, tether, m))
        return false;
    {
        auto& table = FightTetherWalkStateTable();
        auto const walked = table.find(TortoiseBots::guid::Key(bot->GetGUID()));
        // A unit the member was just walked back from stays out of its reach, unless it can shoot it where it stands (in range and in
        // sight): then it is no reason to move, and the unit it shares with the tank is its pick again. The sight ray is asked only for
        // the held unit: with no hold on it, nothing casts it.
        uint64 const targetKey = TortoiseBots::guid::Key(target->GetGUID());
        if (walked != table.end() && walked->second.holdOn && walked->second.targetKey == targetKey &&
            FightTetherTargetHeld(walked->second, targetKey, WorldTimer::getMSTime(),
                                  [&] { return ShootableFromHere(ai, bot, target, m, reachYd); }))
            return true;
    }
    if (m.role == FightTetherRole::Melee)
        m.targetFleeing = TortoiseBots::run::UnitIsFleeing(target);
    if (reachYd <= 0.0f)
        reachYd = m.role == FightTetherRole::Melee ? sPlayerbotAIConfig.meleeDistance : ai->GetRange("spell");
    if (FightTetherMayReach(tether, m, target->GetPositionX(), target->GetPositionY(), target->GetPositionZ(), reachYd))
        return false;
    // Past what the bound's edge reaches: still no reason to hold a unit the member shoots from where it stands, inside the bound.
    return !(!FightTetherOutside(tether, m) && ShootableFromHere(ai, bot, target, m, reachYd));
}

void ai::FightTetherNoteRefusedReach(PlayerbotAI*, Player* bot, Unit* target)
{
    if (!bot || !target)
        return;
    auto& table = FightTetherWalkStateTable();
    if (table.size() > 4096)
        table.clear();
    FightTetherWalkState& walked = table[TortoiseBots::guid::Key(bot->GetGUID())];
    FightTetherHoldTarget(walked, TortoiseBots::guid::Key(target->GetGUID()), WorldTimer::getMSTime());
}

bool ai::FightTetherReachHeld(PlayerbotAI* ai, Player* bot, Unit* target, float reachYd)
{
    if (!FightTetherHoldsTarget(ai, bot, target, reachYd))
        return false;
    // Only a chase of THIS target under way ends (the core's chase follows a runner past the bound); a dodge, a follow, a run walk stay.
    MotionMaster& mm = *bot->GetMotionMaster();
    if (mm.GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE && sServerFacade.GetChaseTarget(bot) == target)
    {
        mm.Clear();
        mm.Clear(MOTION_SLOT_DEFAULT);
        mm.MoveIdle();
    }
    return true;
}

bool ai::FightTetherAllowsPoint(PlayerbotAI* ai, Player* bot, float x, float y, float z)
{
    FightTether tether;
    FightTetherMember m;
    if (!ReadFightTether(ai, bot, tether, m))
        return true;
    // A kite or a flee is a ranged member's: a melee member's own landing is the chase's.
    m.targetFleeing = false;
    return FightTetherPointAllowed(tether, m, x, y, z);
}

namespace
{
// An active hazard (fire, a ground effect) covering the member's own feet or the walk's end: hazard avoidance comes first, so a hazard
// at the feet is no walk at all, while a hazard that covers only the end is shortened out by ShortenOutOfHazards. `atMember` tells the
// two apart.
bool FightTetherHazardNear(PlayerbotAI* ai, Player* bot, float x, float y, float z, bool& atMember)
{
    atMember = false;
    AiObjectContext* const context = ai->GetAiObjectContext();
    if (!context)
        return false;
    WorldPosition const here(bot);
    WorldPosition const end(bot->GetMapId(), x, y, z);
    bool found = false;
    for (HazardPosition const& hazard : context->GetValue<std::list<HazardPosition>>("hazards")->Get())
    {
        if (here.distance(hazard.first) <= hazard.second)
        {
            atMember = true;
            return true;
        }
        if (end.distance(hazard.first) <= hazard.second)
            found = true;
    }
    return found;
}

// The walk (wx, wy, wz) moved out of the hazards that cover its end: each of them, in the list's order, proposes its edge on the
// member's side (FightTetherHazardShortPoint), and the first point that no hazard covers and no walk to which crosses one is taken, so
// the order of the list does not decide whether a usable point is found. False when none is: no walk.
bool ShortenOutOfHazards(PlayerbotAI* ai, Player* bot, ai::FightTether const& tether, ai::FightTetherMember const& m,
    float& wx, float& wy, float& wz)
{
    AiObjectContext* const context = ai->GetAiObjectContext();
    if (!context)
        return false;
    std::list<HazardPosition> const& hazards = context->GetValue<std::list<HazardPosition>>("hazards")->Get();
    WorldPosition const end(bot->GetMapId(), wx, wy, wz);
    for (HazardPosition const& hazard : hazards)
    {
        if (end.distance(hazard.first) > hazard.second)
            continue;
        float ox = 0.0f, oy = 0.0f, oz = 0.0f;
        if (!ai::FightTetherHazardShortPoint(tether, m, wx, wy, wz, hazard.first.getX(), hazard.first.getY(), hazard.first.getZ(),
                hazard.second, ox, oy, oz))
            continue;
        WorldPosition const point(bot->GetMapId(), ox, oy, oz);
        bool blocked = false;
        for (HazardPosition const& other : hazards)
            if (point.distance(other.first) <= other.second ||
                ai::FightTetherSegmentDistance(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), ox, oy, oz,
                    other.first.getX(), other.first.getY(), other.first.getZ()) <= other.second)
            {
                blocked = true;
                break;
            }
        if (blocked)
            continue;
        wx = ox;
        wy = oy;
        wz = oz;
        return true;
    }
    return false;
}
}

bool ai::FightTetherSupervise(PlayerbotAI* ai, Player* bot, float& wx, float& wy, float& wz)
{
    if (!ai || !bot || !bot->IsAlive() || !ai->CanMove())
        return false;
    FightTether tether;
    FightTetherMember m;
    if (!ReadFightTether(ai, bot, tether, m))
        return false;
    if (m.role == FightTetherRole::Melee)
        m.targetFleeing = MemberTargetFleeing(ai, nullptr);
    auto& table = FightTetherWalkStateTable();
    uint32 const now = WorldTimer::getMSTime();
    uint64 const key = TortoiseBots::guid::Key(bot->GetGUID());
    if (table.size() > 4096)
        table.clear();
    FightTetherWalkState& walked = table[key];
    // Back inside the bound, backing off, or walked too recently: no walk this tick.
    if (FightTetherSuperviseGate(walked, FightTetherOutside(tether, m), now) != FightTetherGate::Go)
        return false;
    if (!FightTetherWalkBack(tether, m, wx, wy, wz, FightTetherWalkDirect(walked)))
        return false; // a cast under way
    // The hazard covering the walk point, if any: hazard avoidance comes first at the member's own feet, and one that covers only the
    // point the walk heads for shortens the walk below. The rejection is still counted, like a ring's: a point a hazard covers for
    // good (the bot's own spot in a damaging liquid, the escape action's to leave) must not freeze the walk-back on the same point.
    bool hazardAtMember = false;
    bool const hazardNear = FightTetherHazardNear(ai, bot, wx, wy, wz, hazardAtMember);
    // Headway is measured to the spot the walk heads for (a healer walks to the living tank, whatever the anchor: with the tank out
    // fetching a pack, a walk toward it takes the healer away from the stand and is still headway).
    if (!FightTetherNoteWalkHeadway(walked, FightTetherHeadwayDist(tether, m), now))
        return false; // no headway for a while: the member is left to its own movement
    if (hazardNear)
    {
        // Only the walk's end is covered: move it out to the edge of the hazard(s), on the member's side, as long as a point the
        // tether allows is left clear of every hazard. A hazard at the member's own feet is the escape action's; no point is no walk.
        if (hazardAtMember || !ShortenOutOfHazards(ai, bot, tether, m, wx, wy, wz))
            return false;
    }
    // #1088 r3: a walk into a creature keep-out ring is never made (the host's PartyWalkAllowed refuses it too, the single check
    // point of both leash walks). The veto comes after the headway and the throttle on purpose: a blocked point is a walk that makes
    // no headway, so the existing direct walk (the reference's own spot, tried after kFightTetherDirectAfterWalks) and the backoff
    // still engage, and a member whose edge point stays ringed is not stuck retrying it forever; the retry costs one read per
    // throttle slot, not one per tick. What it must not do is hold the member's target for a move it did not make: no target hold.
    // #1083 (Gnomeregan's mine rings) is part of the same veto, on the final point and before the hold: a tether walk that crosses
    // into a live mine's ring is refused here as well, so the walk-back never leads the member into the blast.
    if ((sPlayerbotAIConfig.avoidCreatureAuras && ai::StandLeashEndKeepout(ai, wx, wy, wz)) ||
        StandPullWalkEntersMineRing(bot, wx, wy, wz))
        return false;
    // The unit the member fights: no pick and no reach toward it for a while (it was shot from outside the bound).
    Unit* const current = ai->GetAiObjectContext() ? ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get() : nullptr;
    if (current)
        FightTetherHoldTarget(walked, TortoiseBots::guid::Key(current->GetGUID()), now);
    return true;
}
