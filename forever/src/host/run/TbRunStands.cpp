// Slice 6, package N6 (D-b): see TbRunStands.h. Built with TORTOISEBOTS_SLICE1 only.
//
// The legacy glue (commands/Commander.cpp:7532 ApproachStandSearch, :7603 NearestReachablePoint) ported call for call, with these differences (said, not hidden):
//  * NO STAND IN OR OVER LIQUID. The legacy ring search never asked for liquid (Turtle's mesh has no lava floor the path would cross; the ForeverCore mesh of
//    Ragefire Chasm has magma next to the floor). Every candidate, every vertex of its path and every leg between two vertices (sampled every <= 1.5 yd) is
//    refused by the ONE rule of TbRunLiquid.h (the core's IsInWater bits incl. OCEAN_FLOOR ORed in, plus liquid present with its level >= z - 0.6).
//    With AiPlayerbot.DungeonRunSwim on the swim rule takes its place (SwimStand, PathSwimRefusedOnMap): a stand and a route over water are a pull's way
//    to a pack in a pool, and magma, dark water and a damaging liquid still refuse.
//  * NO STAND OFF THE NAVMESH. A candidate needs a complete path (DetourPointReachable: not partial beyond the slop, not a shortcut, not "not using path"); a point
//    with no map height is dropped before any path is asked.
//  * ExcludeSteepSlopes is not ported (TbCompat_Unported.h): the path may use a slope Turtle excludes; the verdict is never stricter than the core's own path.
//  * The boss anchor circle (BossAnchorOfBoss) is not linked on this build: a boss stand is not held inside an anchor. Ragefire Chasm has no boss-tactic rows.
// Cost: one ring search = at most (25 - ApproachStandMinRing)/5 + 1 rings x 12 points; each point costs one height read, a few liquid reads and at most ONE
// PathFinder query and ONE line-of-sight ray (a point with no height, in liquid, or with no complete path costs less). For RFC (pull radius 10-30 yd,
// min ring 12-35) that is 12-60 candidates, once per request. R6: plus one liquid read per 1.5 yd of each COMPLETE path (a 60 yd path = 41 reads, a few us each).
#include "host/TbCoreGlue.h"
#include "host/run/TbRunStands.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1


#include "host/run/TbRun.h"
#include "ai/playerbot/DungeonPlanMgr.h"
#include "host/run/TbRunFactsPure.h"
#include "host/run/TbRunLiquid.h"

#include <chrono>
#include <cmath>
#include <list>

#include "Group.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "Pet.h"
#include "Player.h"
#include "PathGenerator.h"
#include "Unit.h"

#include "host/TbUnitHelpers.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/WorldPosition.h"
#include "runtime/DungeonRunPolicy.h"

namespace TortoiseBots
{
namespace run
{
namespace
{
StandCost& TotalsRw()
{
    static StandCost totals;
    return totals;
}

struct Counter
{
    StandCost& cost;
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    explicit Counter(StandCost& c) : cost(c) {}
    ~Counter()
    {
        cost.costUs = uint32(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
        StandCost& t = TotalsRw();
        t.candidates += cost.candidates;
        t.pathQueries += cost.pathQueries;
        t.losQueries += cost.losQueries;
        t.costUs = std::max(t.costUs, cost.costUs);       // the worst single search
    }
};

float Dist(float ax, float ay, float az, float bx, float by, float bz)
{
    return ai::PlanDistance(ax, ay, az, bx, by, bz);
}

float DistLead(Player* lead, float x, float y, float z)
{
    return Dist(lead->GetPositionX(), lead->GetPositionY(), lead->GetPositionZ(), x, y, z);
}

// R6 (review items 2 and 3): one liquid rule for every point and every leg (TbRunLiquid.h): the core's bits (OCEAN_FLOOR ORed in near a floor), the level rule at
// the point's own z (a path laid on the lava surface reads ABOVE_WATER from 0.5 yd up, so no lift), and the legs between path points sampled every <= 1.5 yd.
bool InLiquid(Map* map, float x, float y, float z)
{
    return liquid::PointRefusedOnMap(map, x, y, z);
}

// AiPlayerbot.DungeonRunSwim: a stand and a route over water are allowed to the swim rule (TbRunLiquid.h: water, ocean or a
// liquid the core gives no damage; magma, dark water and a damaging liquid refuse), so a pull of a pack standing in a pool
// finds a wet stand instead of none and the run swims the hop. Off: every stand stays dry.
bool SwimStand(Map* map, float x, float y, float z)
{
    return liquid::SwimPointOnMap(map, x, y, z) == liquid::SwimWay::Swim;
}

// The move rule of TbRunLiquid.h (R6 round 2), not the plain "no wet sample at all": the path starts at the lead's own spot, and a lead that stands in
// water or lava (the very case the stall stand is searched for) must be able to walk out of it. Wet samples are allowed only as the contiguous prefix
// from the origin; a wet sample after the first dry one, and a wet end, refuse. The `come` that later walks to the stand is judged with the same rule
// (TbRunOrders.cpp CheckLeadMove), so the search never offers a stand the executor would refuse, and never refuses one it would accept (review fix 1).
template <class Points>
bool PathInLiquid(Map* map, Points const& points)
{
    return liquid::PathPrefixRefused(points, points.size(), [map](float x, float y, float z) { return liquid::PointRefusedOnMap(map, x, y, z); });
}

// The lead of the run: a living player in the world on a map.
Player* LeadOf(RunRec const& rec)
{
    Player* lead = ObjectAccessor::FindPlayer(rec.leader);
    return lead && lead->IsAlive() && lead->IsInWorld() && !lead->IsBeingTeleported() && lead->FindMap() ? lead : nullptr;
}

// Living hostile creatures (no pets or totems of anybody) within `range` of the lead (Commander.cpp:7093 HostileCreaturesAround).
void HostileCreaturesAround(Player* lead, float range, std::list<Unit*>& out)
{
    out.clear();
    Trinity::AnyUnfriendlyUnitInObjectRangeCheck check(lead, lead, range);
    Trinity::UnitListSearcher<Trinity::AnyUnfriendlyUnitInObjectRangeCheck> searcher(lead, out, check);
    Cell::VisitAllObjects(lead, searcher, range);
    out.remove_if([lead](Unit* unit) { return !unit->IsCreature() || !unit->GetOwnerGUID().IsEmpty() || !lead->IsHostileTo(unit) || !unit->IsAlive(); });
}
}

// The sight pull's idle hostiles: living hostile creatures out of combat near the stand (another pack not pulled yet; the pulled one is in
// combat), read ONCE wide enough for every route the search checks (kLosPullIdleReadYd: the stand's reach, the lead bot's, and every
// follower's own way from where it stands) and filtered per unit (LosIdleCounts). The search and the re-check before the move read the same set.
static void ReadLosIdleHostiles(Player* lead, DungeonRun::Run const& run, std::vector<Player*> const& followers,
    std::vector<DungeonRun::StandHostile>& idle)
{
    using namespace DungeonRun;
    float const reach = kLosPullMaxYd + kLosPullReachSlackYd + kLosPullIdleYd;   // the outer ring's accepted points too
    std::vector<PathPoint> followerPoints;
    followerPoints.reserve(followers.size());
    for (Player* const follower : followers)
        followerPoints.push_back(PathPoint{follower->GetPositionX(), follower->GetPositionY(), follower->GetPositionZ()});
    float const leadX = lead->GetPositionX(), leadY = lead->GetPositionY(), leadZ = lead->GetPositionZ();
    std::list<Unit*> around;
    HostileCreaturesAround(lead, std::max(DistLead(lead, run.losRefX, run.losRefY, run.losRefZ) + reach, kLosPullIdleReadYd), around);
    for (Unit* unit : around)
    {
        if (unit->IsInCombat())
            continue;
        float const ux = unit->GetPositionX(), uy = unit->GetPositionY(), uz = unit->GetPositionZ();
        if (LosIdleCounts(ux, uy, uz, run.losRefX, run.losRefY, run.losRefZ, leadX, leadY, leadZ, followerPoints))
            idle.push_back(StandHostile{ux, uy, uz, unit->GetEntry()});
    }
}

// A bot's navmesh path to a point (the lead bot's, or a follower's from where it stands), read onto the candidate: a complete path that ends on the point (the sight was read at the point, so a
// path that stops short of it is no way there), dry all the way, with its length and corners. One reading for the search and the re-check.
static void ReadLosPath(Player* mover, Map* map, DungeonRun::LosCandidate& c, uint32* queries)
{
    using namespace DungeonRun;
    PathGenerator path(mover);
    if (queries)
        ++*queries;
    PathCalculateCompat(path, c.x, c.y, c.z, false);
    uint32 const type = static_cast<uint32>(PathTypeCompat(path));
    G3D::Vector3 const end = PathActualEndCompat(path);
    c.reachable = (type & PATHFIND_NORMAL) && !(type & (PATHFIND_NOPATH | PATHFIND_INCOMPLETE | PATHFIND_NOT_USING_PATH | PATHFIND_SHORTCUT)) &&
        Dist(end.x, end.y, end.z, c.x, c.y, c.z) <= kArriveYd;
    Movement::PointsArray const& way = PathPointsCompat(path);
    if (c.reachable && !way.empty() && PathInLiquid(map, way))
        c.reachable = false;    // its path crosses liquid the run may not enter
    if (c.reachable)
    {
        c.pathYd = PathLengthCompat(path);
        for (G3D::Vector3 const& v : way)
            c.path.push_back(DungeonRun::PathPoint{v.x, v.y, v.z});
    }
}

bool SearchApproachStand(RunRec const& rec, uint32 team, float& ox, float& oy, float& oz, StandCost* costOut)
{
    using namespace DungeonRun;
    StandCost local;
    StandCost& cost = costOut ? *costOut : local;
    cost = StandCost();
    Counter counter(cost);
    Player* const lead = LeadOf(rec);
    ai::PlanStep const* const stepPtr = Current(rec.run);
    if (!lead || !stepPtr)
        return false;
    ai::PlanStep const& step = *stepPtr;
    Map* const map = lead->GetMap();
    std::vector<StandHostile> hostiles;
    float const reach = kApproachStandYd + kApproachStandHostileYd;
    std::list<Unit*> around;
    HostileCreaturesAround(lead, DistLead(lead, step.x, step.y, step.z) + reach, around);
    for (Unit* unit : around)
        if (Dist(unit->GetPositionX(), unit->GetPositionY(), unit->GetPositionZ(), step.x, step.y, step.z) <= reach)
            hostiles.push_back(StandHostile{unit->GetPositionX(), unit->GetPositionY(), unit->GetPositionZ(), unit->GetEntry()});
    std::vector<StandCandidate> candidates;
    bool const swim = ai::DungeonRunSwimOn(lead->GetMapId());
    float const minRing = ApproachStandMinRing(step);
    for (float ring = minRing; ring <= kApproachStandYd + 0.01f; ring += 5.0f)
        for (int i = 0; i < 12; ++i)
        {
            float const angle = static_cast<float>(i) * 3.14159265f / 6.0f;
            float const px = step.x + ring * std::cos(angle);
            float const py = step.y + ring * std::sin(angle);
            float const ground = GetHeightCompat(map, px, py, step.z + 5.0f);
            if (ground <= INVALID_HEIGHT || std::fabs(ground - step.z) > 10.0f)
                continue;
            ++cost.candidates;
            if (InLiquid(map, px, py, ground) && !(swim && SwimStand(map, px, py, ground)))
                continue;                       // never a stand in lava or water (the point itself, at its own z)
            StandCandidate c;
            c.x = px;
            c.y = py;
            c.z = ground;
            PathGenerator path(lead);
            ++cost.pathQueries;
            PathCalculateCompat(path, px, py, ground, false);
            uint32 const type = static_cast<uint32>(PathTypeCompat(path));
            G3D::Vector3 const end = PathActualEndCompat(path);
            c.reachable = !(type & (PATHFIND_NOT_USING_PATH | PATHFIND_SHORTCUT)) &&
                DetourPointReachable((type & PATHFIND_NOPATH) != 0, (type & PATHFIND_INCOMPLETE) != 0, Dist(end.x, end.y, end.z, px, py, ground),
                    DistLead(lead, end.x, end.y, end.z), DistLead(lead, px, py, ground), PathLengthCompat(path));
            if (!c.reachable)
                continue;
            Movement::PointsArray const& way = PathPointsCompat(path);
            if (!way.empty() && (swim ? liquid::PathSwimRefusedOnMap(map, way, way.size()) : PathInLiquid(map, way)))
                continue;                       // its path crosses liquid the run may not enter
            c.pathYd = PathLengthCompat(path);
            for (G3D::Vector3 const& v : way)
                c.path.push_back(PathPoint{v.x, v.y, v.z});
            ++cost.losQueries;
            c.los = IsInLineOfSightCompat(map, px, py, ground + 2.0f, step.x, step.y, step.z + 2.0f, true);
            candidates.push_back(std::move(c));
        }
    int const best = PickApproachStand(rec.run, step, candidates, hostiles, team);
    if (best < 0)
        return false;
    ox = candidates[static_cast<size_t>(best)].x;
    oy = candidates[static_cast<size_t>(best)].y;
    oz = candidates[static_cast<size_t>(best)].z;
    return true;
}

// The lead bot's living followers near it: they follow it by their own way, so each one's way is read from where it stands. One far off (a
// straggler) walks to the party first and is no part of this.
static void ReadLosFollowers(Player* lead, std::vector<Player*>& out)
{
    out.clear();
    Group* const group = lead->GetGroup();
    if (!group)
        return;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        Player* const member = ObjectAccessor::FindPlayer(slot.guid);
        if (!member || member == lead || !member->IsAlive() || !member->IsInWorld() || member->GetMap() != lead->GetMap())
            continue;
        if (Dist(member->GetPositionX(), member->GetPositionY(), member->GetPositionZ(), lead->GetPositionX(), lead->GetPositionY(),
                lead->GetPositionZ()) > DungeonRun::kLosPullMaxPathYd)
            continue;
        out.push_back(member);
    }
}

// Each follower's way to the point, read by the same path rules as the lead bot's.
static void ReadLosFollowerWays(std::vector<Player*> const& followers, Map* map, DungeonRun::LosCandidate const& point,
    std::vector<DungeonRun::LosCandidate>& out, uint32* queries)
{
    out.clear();
    for (Player* const follower : followers)
    {
        DungeonRun::LosCandidate way;
        way.x = point.x;
        way.y = point.y;
        way.z = point.z;
        ReadLosPath(follower, map, way, queries);
        out.push_back(std::move(way));
    }
}

void SearchLosPoint(RunRec const& rec, DungeonRun::Run& run, uint32 team, StandCost* costOut)
{
    using namespace DungeonRun;
    StandCost local;
    StandCost& cost = costOut ? *costOut : local;
    cost = StandCost();
    Counter counter(cost);
    std::vector<LosCandidate> candidates;
    std::vector<StandHostile> idle;
    Player* const lead = LeadOf(rec);
    if (!lead || run.losShooters.empty())
    {
        LosPullPicked(run, candidates, idle, team);
        return;
    }
    Map* const map = lead->GetMap();
    float const refX = run.losRefX, refY = run.losRefY, refZ = run.losRefZ;
    std::vector<Player*> followers;
    ReadLosFollowers(lead, followers);
    ReadLosIdleHostiles(lead, run, followers, idle);
    for (float ring = 3.0f; ring <= kLosPullMaxYd + 0.01f; ring += 3.0f)
    {
        // Closest first: a ring with a point the run takes ends the search (the farther rings cost rays and paths for nothing).
        if (PickLosPoint(run, candidates, idle, team) >= 0)
            break;
        for (int i = 0; i < 16; ++i)
        {
            float const angle = static_cast<float>(i) * 3.14159265f / 8.0f;
            float const px = refX + ring * std::cos(angle);
            float const py = refY + ring * std::sin(angle);
            float const ground = GetHeightCompat(map, px, py, refZ + 5.0f);
            if (ground <= INVALID_HEIGHT || std::fabs(ground - refZ) > 10.0f)
                continue;
            ++cost.candidates;
            LosCandidate c;
            c.x = px;
            c.y = py;
            c.z = ground;
            if (InLiquid(map, px, py, ground))
            {
                c.wet = true;               // never a stand in lava or water; no sight or path asked of it
                candidates.push_back(std::move(c));
                continue;
            }
            // Its sight first (one ray per shooter, the first that sees it is enough): a point that is seen needs no path.
            for (LosShooter const& shooter : run.losShooters)
            {
                ++cost.losQueries;
                if (IsInLineOfSightCompat(map, px, py, ground + 2.0f, shooter.x, shooter.y, shooter.z + 2.0f, true))
                {
                    ++c.seenBy;
                    break;
                }
            }
            if (c.seenBy == 0)
            {
                ReadLosPath(lead, map, c, &cost.pathQueries);
                // The lead bot's way passes: the followers' own ways must too (read only for such a point).
                if (c.reachable && LosPointRejectKind(run, c, idle, team) == LosReject::None)
                {
                    std::vector<LosCandidate> ways;
                    ReadLosFollowerWays(followers, map, c, ways, &cost.pathQueries);
                    c.followerBad = !LosRouteClear(run, c, ways, idle, team);
                }
            }
            candidates.push_back(std::move(c));
        }
    }
    LosPullPicked(run, candidates, idle, team);
}

bool LosPointStillClear(RunRec const& rec, DungeonRun::Run const& run, uint32 team)
{
    using namespace DungeonRun;
    Player* const lead = LeadOf(rec);
    if (!lead)
        return false;
    // The point as the search read it, read again from where the lead bot and each follower stand now and judged by the search's own rules
    // (LosRouteClear, sight aside: the point was picked unseen): the way is a complete, dry one that ends on the point, at most kLosPullMaxPathYd long, passes no
    // pack not cleared yet, and no pack out of combat (a patrol that walked in) stands within kLosPullIdleYd of the point or
    // kLosPullPathIdleYd of any stretch of the way.
    Map* const map = lead->GetMap();
    LosCandidate c;
    c.x = run.losX;
    c.y = run.losY;
    c.z = run.losZ;
    c.wet = InLiquid(map, c.x, c.y, c.z);
    if (!c.wet)
        ReadLosPath(lead, map, c, nullptr);
    std::vector<Player*> followers;
    ReadLosFollowers(lead, followers);
    std::vector<StandHostile> idle;
    ReadLosIdleHostiles(lead, run, followers, idle);
    std::vector<LosCandidate> ways;
    if (!c.wet)
        ReadLosFollowerWays(followers, map, c, ways, nullptr);
    return LosRouteClear(run, c, ways, idle, team);
}

std::vector<std::string> LosSightExposed(RunRec const& rec, DungeonRun::Run const& run, std::vector<DungeonRun::UnitFact> const& engaged)
{
    std::vector<std::string> exposed;
    Player* const lead = LeadOf(rec);
    if (!lead)
        return exposed;
    Map* const map = lead->GetMap();
    // Where each shooter stands now (a shooter out of the engaged read is dead or gone: no threat).
    std::vector<DungeonRun::LosShooter> shooters;
    for (DungeonRun::LosShooter const& shooter : run.losShooters)
        for (DungeonRun::UnitFact const& unit : engaged)
            if (unit.guid == shooter.guid)
            {
                shooters.push_back(DungeonRun::LosShooter{shooter.guid, unit.x, unit.y, unit.z});
                break;
            }
    auto seen = [&](Unit* unit)
    {
        if (!unit || !unit->IsAlive() || !unit->IsInWorld() || unit->GetMap() != map)
            return false;
        for (DungeonRun::LosShooter const& shooter : shooters)
            if (IsInLineOfSightCompat(map, unit->GetPositionX(), unit->GetPositionY(), unit->GetPositionZ() + 2.0f, shooter.x, shooter.y,
                    shooter.z + 2.0f, true))
                return true;
        return false;
    };
    // A bot and its pet: the pet follows the bot to the point, and a shooter that sees it breaks the hold as it would a bot.
    auto check = [&](Player* bot)
    {
        if (seen(bot))
            exposed.push_back(bot->GetName());
        if (Pet* const pet = bot->GetPet())
            if (seen(pet))
                exposed.push_back(bot->GetName() + "'s pet");
    };
    check(lead);
    if (Group* const group = lead->GetGroup())
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            if (Player* const member = ObjectAccessor::FindPlayer(slot.guid))
                if (member != lead)
                    check(member);
    return exposed;
}

bool SearchStallStand(RunRec const& rec, float& ox, float& oy, float& oz, StandCost* costOut)
{
    using namespace DungeonRun;
    StandCost local;
    StandCost& cost = costOut ? *costOut : local;
    cost = StandCost();
    Counter counter(cost);
    Player* const lead = LeadOf(rec);
    ai::PlanStep const* const stepPtr = Current(rec.run);
    if (!lead || !stepPtr)
        return false;
    ai::PlanStep const& step = *stepPtr;
    Map* const map = lead->GetMap();
    float const maxYd = MoveFallbackYd(step);
    auto reachable = [&](float px, float py, float pz) -> bool
    {
        float const ground = GetHeightCompat(map, px, py, pz + 5.0f);
        if (ground <= INVALID_HEIGHT || std::fabs(ground - pz) > 10.0f)
            return false;
        ++cost.candidates;
        if (InLiquid(map, px, py, ground))
            return false;                       // dry ground only (the stalled walk's own move had failed in the water)
        PathGenerator path(lead);
        ++cost.pathQueries;
        PathCalculateCompat(path, px, py, ground, false);
        uint32 const type = static_cast<uint32>(PathTypeCompat(path));
        if (type & (PATHFIND_NOT_USING_PATH | PATHFIND_SHORTCUT))
            return false;
        G3D::Vector3 const end = PathActualEndCompat(path);
        if (!DetourPointReachable((type & PATHFIND_NOPATH) != 0, (type & PATHFIND_INCOMPLETE) != 0, Dist(end.x, end.y, end.z, px, py, ground),
                DistLead(lead, end.x, end.y, end.z), DistLead(lead, px, py, ground), PathLengthCompat(path)))
            return false;
        Movement::PointsArray const& way = PathPointsCompat(path);
        if (!way.empty() && PathInLiquid(map, way))
            return false;
        // And its OWN path toward the plan's point leads on (Commander.cpp:7640: the pit the tank fell into has a ring point the lead's path reaches, no way out).
        PathGenerator probe(lead);
        ++cost.pathQueries;
        PathCalculateCompat(probe, G3D::Vector3(px, py, ground), G3D::Vector3(step.x, step.y, step.z), false);
        uint32 const probeType = static_cast<uint32>(PathTypeCompat(probe));
        G3D::Vector3 const probeEnd = PathActualEndCompat(probe);
        if (!DetourCandidateLeadsOn((probeType & PATHFIND_NOPATH) != 0, (probeType & PATHFIND_INCOMPLETE) != 0,
                Dist(probeEnd.x, probeEnd.y, probeEnd.z, px, py, ground), DistLead(lead, probeEnd.x, probeEnd.y, probeEnd.z),
                Dist(px, py, ground, step.x, step.y, step.z), Dist(probeEnd.x, probeEnd.y, probeEnd.z, step.x, step.y, step.z), ground - step.z))
            return false;
        ox = px;
        oy = py;
        oz = ground;
        return true;
    };
    if (reachable(step.x, step.y, step.z))
        return true;
    float const rings[] = {3.0f, 6.0f, 10.0f, 15.0f, 20.0f, 25.0f};
    for (float ring : rings)
        for (int i = 0; ring <= maxYd && i < 12; ++i)
        {
            float const angle = static_cast<float>(i) * 3.14159265f / 6.0f;
            if (reachable(step.x + ring * std::cos(angle), step.y + ring * std::sin(angle), step.z))
                return true;
        }
    return false;
}

void ReadTooFarLegWay(RunRec const& rec, float maxYd, std::vector<DungeonRun::PathPoint>& path, std::vector<DungeonRun::StandHostile>& hostiles)
{
    using namespace DungeonRun;
    path.clear();
    hostiles.clear();
    Player* const lead = LeadOf(rec);
    if (!lead || maxYd <= 0.0f)
        return;
    Run const& run = rec.run;
    float const ox = lead->GetPositionX(), oy = lead->GetPositionY(), oz = lead->GetPositionZ();
    // The mover's own path step loads the tiles between its spot and the goal before it queries (CheckLeadMove does the same): a goal in a part of the map
    // nothing has loaded yet answers NOPATH while the move itself would find the route.
    ai::WorldPosition const startPos(lead->GetMapId(), ox, oy, oz);
    ai::WorldPosition const goalPos(lead->GetMapId(), run.walkX, run.walkY, run.walkGoalZ);
    startPos.loadMapAndVMaps(goalPos, lead->GetInstanceId());
    PathGenerator way(lead);
    PathCalculateCompat(way, G3D::Vector3(ox, oy, oz), G3D::Vector3(run.walkX, run.walkY, run.walkGoalZ), false);
    uint32 const type = static_cast<uint32>(PathTypeCompat(way));
    // A leg is cut only from a complete navmesh route: a partial path may end at a dead end, a shortcut or a path not using the mesh is a straight line.
    // None of those: no path, and the plan's own earlier points are the legs (DungeonRun::PlanLegBack).
    if (!(type & (PATHFIND_NOPATH | PATHFIND_INCOMPLETE | PATHFIND_NOT_USING_PATH | PATHFIND_SHORTCUT)))
        for (G3D::Vector3 const& v : PathPointsCompat(way))
            path.push_back(PathPoint{v.x, v.y, v.z});
    std::list<Unit*> around;
    HostileCreaturesAround(lead, maxYd + kHopPullYd, around);
    for (Unit* unit : around)
        hostiles.push_back(StandHostile{unit->GetPositionX(), unit->GetPositionY(), unit->GetPositionZ(), unit->GetEntry()});
}

StandCost const& StandTotals()
{
    return TotalsRw();
}
}
}

#endif
