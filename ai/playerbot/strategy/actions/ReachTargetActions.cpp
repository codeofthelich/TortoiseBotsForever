// Implemented inline by ReachTargetActions.h, except the stand-pull leash hook (#945).
#include "ReachTargetActions.h"
#include "playerbot/policy/combat/StandPullLeashPolicy.h"
#include "playerbot/policy/combat/FightTetherPolicy.h"
#include "playerbot/strategy/values/PossibleTargetsValue.h"   // #1088 r3: the keep-out ring read of a leash point
#include "playerbot/FightTetherGlue.h"
#include "playerbot/AvoidAoePolicy.h"
#include "host/TbCoreGlue.h"
#include "host/TbGuidKey.h"
#include "MotionMaster.h"
#include "PathGenerator.h"
#include "host/run/TbRunPlan.h"
#include <unordered_map>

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

// The tank's reach toward `target` under the leash (StandPullTankReach: a unit past the chase edge that is on nobody else, for
// the whole fight, is held; one on another member past kStandPullTankPickupYd too): true when held, and then a chase of THIS target
// under way ends (the tank stands where it is; a dodge, a follow or a run walk is left alone). `facts` already holds the leash's tank read.
bool StandPullTankHeld(Player* bot, Unit* target, ai::StandPullLeash const& leash, ai::StandPullReachFacts& facts)
{
    facts.tx = target->GetPositionX();
    facts.ty = target->GetPositionY();
    facts.tz = target->GetPositionZ();
    Unit* const victim = target->GetVictim();
    Player* const victimOwner = victim ? victim->GetCharmerOrOwnerPlayerOrPlayerItself() : nullptr;
    // Another member of the party: a unit on the tank itself is where the tank stands.
    facts.targetHitsParty = victimOwner && victimOwner != bot && bot->IsInSameRaidWith(victimOwner);
    facts.fleeing = TortoiseBots::run::UnitIsFleeing(target); // a runner is the tank's to go after
    if (ai::StandPullTankReach(leash, facts) == ai::StandPullReach::Free)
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
        if (StandPullTankHeld(bot, target, leash, facts))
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
        bool const endRinged = PossibleTriggersValue::EndPointRinged(ai, here ? facts.bx : wx, here ? facts.by : wy,
            here ? facts.bz : wz, nullptr, false);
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
            // gnome-full-1517: the chase the core already runs (an attack order) ends here too, before the leash's own tank read.
            if (StandChaseVetoHeld(bot, chased))
                return false;
            StandPullLeash tankLeash;
            StandPullReachFacts tankFacts;
            uint64_t tankTank = 0;
            if (TortoiseBots::run::StandLeashOfMember(bot, tankLeash, tankFacts.tankFighting, tankTank))
            {
                tankLeash.on = true;
                StandPullTankHeld(bot, chased, tankLeash, tankFacts);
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
// A walk back's own bookkeeping per bot (one table per map thread): the unit the member was walked back from (no pick, no reach for
// kFightTetherTargetHoldMs: a unit it could only shoot from outside the bound would send it out again, and back), and the headway of
// the walks (a walk that does not bring it closer goes straight to the reference's spot, then gives the member to its own movement).
struct FightTetherWalked
{
    uint64 targetKey = 0;
    bool holdOn = false;           // explicit flags with a start time, so an unset deadline never reads as active on a high clock
    uint32 holdStartMs = 0;
    bool backoffOn = false;
    uint32 backoffStartMs = 0;
    float lastDist = 0.0f;
    unsigned noHeadway = 0;
};

std::unordered_map<uint64, FightTetherWalked>& FightTetherWalkedTable()
{
    thread_local std::unordered_map<uint64, FightTetherWalked> table;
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
        auto& table = FightTetherWalkedTable();
        auto const walked = table.find(TortoiseBots::guid::Key(bot->GetGUID()));
        // A unit the member was just walked back from stays out of its reach, unless it can shoot it where it stands (in range and in
        // sight): then it is no reason to move, and the unit it shares with the tank is its pick again.
        if (walked != table.end() && walked->second.holdOn && walked->second.targetKey == TortoiseBots::guid::Key(target->GetGUID()))
        {
            if (WorldTimer::getMSTime() - walked->second.holdStartMs >= kFightTetherTargetHoldMs)
                walked->second.holdOn = false;
            else if (!ShootableFromHere(ai, bot, target, m, reachYd))
                return true;
        }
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
    auto& table = FightTetherWalkedTable();
    if (table.size() > 4096)
        table.clear();
    FightTetherWalked& walked = table[TortoiseBots::guid::Key(bot->GetGUID())];
    walked.targetKey = TortoiseBots::guid::Key(target->GetGUID());
    walked.holdOn = true;
    walked.holdStartMs = WorldTimer::getMSTime();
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
    auto& table = FightTetherWalkedTable();
    uint32 const now = WorldTimer::getMSTime();
    uint64 const key = TortoiseBots::guid::Key(bot->GetGUID());
    if (table.size() > 4096)
        table.clear();
    FightTetherWalked& walked = table[key];
    if (!FightTetherOutside(tether, m))
    {
        // Back inside: the headway count starts over.
        walked.noHeadway = 0;
        walked.lastDist = 0.0f;
        return false;
    }
    if (walked.backoffOn)
    {
        if (now - walked.backoffStartMs < kFightTetherBackoffMs)
            return false;
        walked.backoffOn = false;
    }
    // One walk back per member per kFightTetherWalkBackMs, no count: it fires every time the member is past the bound.
    thread_local std::unordered_map<uint64, uint32> lastWalk;
    auto const last = lastWalk.find(key);
    if (last != lastWalk.end() && now - last->second < kFightTetherWalkBackMs)
        return false;
    // Walks that make no headway (a wall or another floor between) go straight to the reference's own spot, a point the navmesh knows;
    // with still none the member is left to its own movement a while.
    if (!FightTetherWalkBack(tether, m, wx, wy, wz, walked.noHeadway >= kFightTetherDirectAfterWalks))
        return false; // a cast under way
    // Headway is measured to the spot the walk heads for (a healer walks to the living tank, whatever the anchor: with the tank out
    // fetching a pack, a walk toward it takes the healer away from the stand and is still headway).
    float rx = 0.0f, ry = 0.0f, rz = 0.0f;
    FightTetherReference(tether, m, rx, ry, rz);
    // The hazard covering the walk point, if any: hazard avoidance comes first at the member's own feet, and one that covers only the
    // point the walk heads for shortens the walk below. The rejection is still counted, like a ring's: a point a hazard covers for
    // good (the bot's own spot in a damaging liquid, the escape action's to leave) must not freeze the walk-back on the same point.
    bool hazardAtMember = false;
    bool const hazardNear = FightTetherHazardNear(ai, bot, wx, wy, wz, hazardAtMember);
    float const dist = FightTetherDist(m.x, m.y, m.z, rx, ry, rz);
    if (walked.lastDist > 0.0f && dist > walked.lastDist - kFightTetherHeadwayYd)
        ++walked.noHeadway;
    else
        walked.noHeadway = 0;
    walked.lastDist = dist;
    if (walked.noHeadway >= kFightTetherNoHeadwayWalks)
    {
        walked.noHeadway = 0;
        walked.lastDist = 0.0f;
        walked.backoffOn = true;
        walked.backoffStartMs = now;
        return false;
    }
    if (lastWalk.size() > 4096)
        lastWalk.clear();
    lastWalk[key] = now;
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
    if ((sPlayerbotAIConfig.avoidCreatureAuras && PossibleTriggersValue::EndPointRinged(ai, wx, wy, wz, nullptr, false)) ||
        StandPullWalkEntersMineRing(bot, wx, wy, wz))
        return false;
    // The unit the member fights: no pick and no reach toward it for a while (it was shot from outside the bound).
    Unit* const current = ai->GetAiObjectContext() ? ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get() : nullptr;
    if (current)
    {
        walked.targetKey = TortoiseBots::guid::Key(current->GetGUID());
        walked.holdOn = true;
        walked.holdStartMs = now;
    }
    return true;
}
