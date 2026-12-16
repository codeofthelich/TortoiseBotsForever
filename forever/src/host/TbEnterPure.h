// `.tb enter` through a server-side area trigger: the pick, the gate, the spawn's real shape and the follower rule,
// without the core (forever/tools/test_enter_pure.cpp).
//
// Ruins of Lordaeron (2999) and Hall of Thanes (3065) have no areatrigger_teleport row: the way in is an `areatrigger`
// spawn whose template action teleports the player to a `world_safe_locs` row on the instance map. The host reads every
// spawn's actions from AreaTriggerDataStore once at load, indexes the destination maps here, and lets the bot walk into
// the spawn's own shape: the core's static spawn searches that shape every tick (AreaTrigger::SearchUnitIn*,
// AreaTrigger.cpp:793-940) and teleports a player it finds there, so the host never teleports an entrance itself. The
// gate below says whether the spawn's template would act on the bot at all; the shape answers where to walk in and
// where a waiting follower - or a bot sent back out of another instance - is safely outside it. A party enters on its
// leader: the rule for waiting followers is here too.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace TortoiseBots::enterpure
{
constexpr std::uint32_t kSewerKey = 277507;

// A sharing script checks the party on the source map on each click. Keep one
// key holder there until the rest have crossed, even if that holder leads.
template<class Member, class HasKey>
bool OrderObjectEntry(std::vector<Member>& party, Member leader, std::uint32_t requestedKey, HasKey hasKey)
{
    auto first = std::find(party.begin(), party.end(), leader);
    if (first != party.end())
        std::rotate(party.begin(), first, first + 1);
    // The grate script fixes the item. Omitting the optional argument
    // must still reserve a carrier, and a different item cannot replace it.
    if (requestedKey && requestedKey != kSewerKey)
        return false;
    auto last = std::find_if(party.rbegin(), party.rend(), hasKey);
    if (last == party.rend())
        return false;
    std::rotate(last.base() - 1, last.base(), party.end());
    return true;
}

// On the world thread the commit pass only installs jobs. No member can
// start a click between an earlier member's check and the last one's.
template<class Party, class Check, class Commit>
bool StartObjectParty(Party const& party, Check ready, Commit commit)
{
    for (auto member : party)
        if (!ready(member))
            return false;
    for (auto member : party)
        commit(member);
    return true;
}

inline bool ValidObjectEntry(uint32_t entry, uint32_t map, bool trigger, bool direct)
{
    // The script chooses the destination, independently of the requested map.
    // Only allow verified pairs before any member can click.
    return entry == 656283 && map == 2959 && !trigger && !direct;
}

// areatrigger_template_actions.ActionType of a teleport (the core's AREATRIGGER_ACTION_TELEPORT, AreaTriggerTemplate.h:41).
inline constexpr uint32_t kTeleportAction = 2;

// One action of one spawn's template: the spawn id (areatrigger.SpawnId), the action, and the world_safe_locs row it names.
struct AtCandidate
{
    uint32_t spawnId = 0;
    uint32_t actionType = 0;
    uint32_t safeLocId = 0;
    uint32_t safeLocMap = 0;
};

// The destination-map index: one pass over every candidate, and per map the smallest spawn id that teleports onto it.
// An action that is not a teleport, or an unset spawn id, is not an entrance.
inline std::unordered_map<uint32_t, AtCandidate> BuildServerAtIndex(std::vector<AtCandidate> const& candidates)
{
    std::unordered_map<uint32_t, AtCandidate> index;
    for (AtCandidate const& candidate : candidates)
    {
        if (candidate.spawnId == 0 || candidate.actionType != kTeleportAction)
            continue;
        auto const inserted = index.emplace(candidate.safeLocMap, candidate);
        if (!inserted.second && candidate.spawnId < inserted.first->second.spawnId)
            inserted.first->second = candidate;
    }
    return index;
}

// The entrance a request for `map` resolves to in the index; nullptr = the map has none. Read it again right before a
// queued entry walks in: an areatrigger reload rebuilds the index, so this is the route as the server stands now.
inline AtCandidate const* IndexedServerAtEntry(std::unordered_map<uint32_t, AtCandidate> const& index, uint32_t map)
{
    auto const itr = index.find(map);
    return itr == index.end() ? nullptr : &itr->second;
}

// The same pick from a candidate list, for the pure test and a one-off question. spawnId 0 = none.
inline AtCandidate PickServerAtEntry(std::vector<AtCandidate> const& candidates, uint32_t map)
{
    std::unordered_map<uint32_t, AtCandidate> const index = BuildServerAtIndex(candidates);
    AtCandidate const* const found = IndexedServerAtEntry(index, map);
    return found ? *found : AtCandidate{};
}

// The template's action-set flags that gate a STATIC spawn: the core's UpdateTargetList filters (AreaTrigger.cpp:700-755).
struct AtGate
{
    bool onlyTriggeredByCaster = false;
    bool creatorsPartyOnly = false;
    bool allowWhileGhost = false;
    bool allowWhileDead = false;
    bool canAffectUninteractible = false;
};

// What the entering character is, for the same filters.
struct AtUnit
{
    bool alive = true;
    bool ghost = false;          // DEAD: a ghost waiting to be resurrected
    bool corpse = false;         // CORPSE
    bool uninteractible = false;
};

// Why a static spawn does not act on `unit` ("" = it does). `meetsConditions` is the spawn template's `areatrigger`
// condition set, which the host asks of the core's ConditionMgr.
inline std::string_view StaticSpawnRefusal(AtGate const& gate, AtUnit const& unit, bool meetsConditions)
{
    // A static spawn has no caster guid and no caster to match: a template that fires only for one fires for nobody.
    if (gate.onlyTriggeredByCaster)
        return "caster-only";
    if (gate.creatorsPartyOnly)
        return "party-only";
    if (unit.ghost && !gate.allowWhileGhost)
        return "dead";
    if (unit.corpse && !gate.allowWhileDead)
        return "dead";
    if (!unit.alive && !unit.ghost && !unit.corpse)
        return "dead";
    if (unit.uninteractible && !gate.canAffectUninteractible)
        return "interactible";
    if (!meetsConditions)
        return "condition";
    return {};
}

// Where a bot stands against the entrance spawn it is about to use. A static spawn searches the players of its own map
// in its own phase shift (AreaTrigger::SearchUnits, AreaTrigger.cpp:764-768: PlayerListSearcher over
// Cell::VisitWorldObjects, filtered by InSamePhase), so a bot ordered from another map or another phase is a character
// the entrance would never have seen. The distance is not the test: the core collects by the shape's radius and then
// keeps only the units inside the real shape (SearchUnitInBox/Polygon/Cylinder, AreaTrigger.cpp:793-940), whose walk
// point is AtShapeContains's business.
struct AtSource
{
    uint32_t spawnMap = 0;
    uint32_t botMap = 0;
    bool samePhase = true;
};

// Why the bot cannot use the spawn where it stands ("" = it can).
inline std::string_view SourceSpawnRefusal(AtSource const& source)
{
    if (source.spawnMap != source.botMap)
        return "other-map";
    if (!source.samePhase)
        return "phase";
    return {};
}

// A point in the world; `AtQuat` is the spawn's rotation in the core's own layout (AreaTrigger::_rotation).
struct AtPoint
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct AtQuat
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};

// The core builds a static spawn's rotation as G3D::Quat::fromYPRAngles (dep/g3dlite/source/Quat.cpp:163) from the
// spawn point's orientation plus the create properties' roll/pitch/yaw offsets (AreaTrigger.cpp:1381-1410, 1687-1701).
inline AtQuat QuatFromYpr(float yaw, float pitch, float roll)
{
    float const angles[3] = { roll * 0.5f, pitch * 0.5f, yaw * 0.5f };
    float const s[3] = { std::sin(angles[0]), std::sin(angles[1]), std::sin(angles[2]) };
    float const c[3] = { std::cos(angles[0]), std::cos(angles[1]), std::cos(angles[2]) };
    return AtQuat{
        s[0] * c[1] * c[2] - c[0] * s[1] * s[2],
        c[0] * s[1] * c[2] + s[0] * c[1] * s[2],
        c[0] * c[1] * s[2] - s[0] * s[1] * c[2],
        c[0] * c[1] * c[2] + s[0] * s[1] * s[2],
    };
}

// The rotation the core applies with G3D::Matrix3(Quat) * v (dep/g3dlite/source/Matrix3.cpp:122): shape space to world.
inline AtPoint RotateShape(AtQuat const& q, AtPoint const& v)
{
    float const xx = 2.0f * q.x * q.x;
    float const xy = 2.0f * q.x * q.y;
    float const xz = 2.0f * q.x * q.z;
    float const xw = 2.0f * q.x * q.w;
    float const yy = 2.0f * q.y * q.y;
    float const yz = 2.0f * q.y * q.z;
    float const yw = 2.0f * q.y * q.w;
    float const zz = 2.0f * q.z * q.z;
    float const zw = 2.0f * q.z * q.w;
    return AtPoint{
        (1.0f - yy - zz) * v.x + (xy - zw) * v.y + (xz + yw) * v.z,
        (xy + zw) * v.x + (1.0f - xx - zz) * v.y + (yz - xw) * v.z,
        (xz - yw) * v.x + (yz + xw) * v.y + (1.0f - xx - yy) * v.z,
    };
}

// The transpose: world to shape space (the core's CoordinateFrame::pointToObjectSpace).
inline AtPoint UnrotateShape(AtQuat const& q, AtPoint const& v)
{
    float const xx = 2.0f * q.x * q.x;
    float const xy = 2.0f * q.x * q.y;
    float const xz = 2.0f * q.x * q.z;
    float const xw = 2.0f * q.x * q.w;
    float const yy = 2.0f * q.y * q.y;
    float const yz = 2.0f * q.y * q.z;
    float const yw = 2.0f * q.y * q.w;
    float const zz = 2.0f * q.z * q.z;
    float const zw = 2.0f * q.z * q.w;
    return AtPoint{
        (1.0f - yy - zz) * v.x + (xy + zw) * v.y + (xz - yw) * v.z,
        (xy - zw) * v.x + (1.0f - xx - zz) * v.y + (yz + xw) * v.z,
        (xz + yw) * v.x + (yz - xw) * v.y + (1.0f - xx - yy) * v.z,
    };
}

// The shapes the core's static spawn tests (AreaTrigger::SearchUnitInBox/Polygon/Cylinder/Disk and the sphere's
// distance test). A bounded plane is not here: the core admits a unit within its combat reach of a rectangle, not at a
// point the host can walk to and check; a spawn of that kind is refused rather than guessed at.
enum class AtShapeKind
{
    Sphere,
    Box,
    Cylinder,
    Disk,
    Polygon,
};

// One spawn shape, in the core's terms. `origin` is the spawn point and `rotation` its world rotation; the extents,
// radii and vertices are the base (progress 0) values the static spawn runs with (AreaTriggerShapeInfo::Sphere/Box/...).
struct AtShape
{
    AtShapeKind kind = AtShapeKind::Sphere;
    AtPoint origin;
    AtQuat rotation;

    float radius = 0.0f;             // sphere radius, cylinder radius, disk outer radius
    float innerRadius = 0.0f;        // disk
    float height = 0.0f;             // cylinder/disk: full height from zOffset up
    float zOffset = 0.0f;            // cylinder/disk
    float extentsX = 0.0f;           // box half-extents (the core spans +-extentsX, +-extentsY)
    float extentsY = 0.0f;
    float extentsZ = 0.0f;           // box: the core's Extents.z, the box spans +-extentsZ/2
    std::vector<AtPoint> vertices;   // polygon: the core's rotated vertex offsets (x, y; z unused)
    float polygonHalfHeight = 0.0f;  // polygon: the core spans +-Height around the spawn's z
};

// A scale or morph curve changes a static spawn's shape: the core's SearchUnitIn* blends the base value with its target
// by the morph progress, then multiplies the radius/extents by CalcCurrentScale. A static spawn's progress stays 0, so the
// curve values at 0 are the ones that run; one rule for every shape keeps the walk point and the core's test in step.
inline float ShapeValueAt(float base, float target, float progress, float scale = 1.0f)
{
    return (base + (target - base) * progress) * scale;
}

// The farthest a point of the shape can be from its origin on the horizontal plane: the distance at which an outside
// point is guaranteed to be outside, whatever the direction.
inline float ShapeFootprintRadius(AtShape const& shape)
{
    switch (shape.kind)
    {
        case AtShapeKind::Sphere:
        case AtShapeKind::Cylinder:
        case AtShapeKind::Disk:
            return shape.radius;
        case AtShapeKind::Box:
            return std::sqrt(shape.extentsX * shape.extentsX + shape.extentsY * shape.extentsY);
        case AtShapeKind::Polygon:
        {
            float extent = 0.0f;
            for (AtPoint const& vertex : shape.vertices)
                extent = std::max(extent, std::sqrt(vertex.x * vertex.x + vertex.y * vertex.y));
            return extent;
        }
    }
    return 0.0f;
}

// The squared distance from a point in shape space to the cylinder's axis segment: G3D's Cylinder::contains, which the
// core uses for cylinders and disks, measures to the segment, so the ends are round caps rather than flat ones.
inline float SquaredDistanceToAxis(AtPoint const& local, float zOffset, float height)
{
    float const low = std::min(zOffset, zOffset + height);
    float const high = std::max(zOffset, zOffset + height);
    float const dz = local.z < low ? low - local.z : (local.z > high ? local.z - high : 0.0f);
    return local.x * local.x + local.y * local.y + dz * dz;
}

// The core's own containment test for each shape, on the unit's feet position. `reach` is the unit's combat reach, which
// the core's sphere test adds to the radius (WorldObject::IsWithinDist); box, polygon, cylinder and disk tests do not.
inline bool ShapeContains(AtShape const& shape, AtPoint const& point, float reach = 0.0f)
{
    switch (shape.kind)
    {
        case AtShapeKind::Sphere:
        {
            float const dx = point.x - shape.origin.x;
            float const dy = point.y - shape.origin.y;
            float const dz = point.z - shape.origin.z;
            float const radius = shape.radius + (reach > 0.0f ? reach : 0.0f);
            return dx * dx + dy * dy + dz * dz <= radius * radius;
        }
        case AtShapeKind::Box:
        {
            AtPoint const local = UnrotateShape(shape.rotation, AtPoint{ point.x - shape.origin.x, point.y - shape.origin.y, point.z - shape.origin.z });
            return std::abs(local.x) <= shape.extentsX && std::abs(local.y) <= shape.extentsY && std::abs(local.z) <= shape.extentsZ * 0.5f;
        }
        case AtShapeKind::Cylinder:
        {
            AtPoint const local = UnrotateShape(shape.rotation, AtPoint{ point.x - shape.origin.x, point.y - shape.origin.y, point.z - shape.origin.z });
            return SquaredDistanceToAxis(local, shape.zOffset, shape.height) <= shape.radius * shape.radius;
        }
        case AtShapeKind::Disk:
        {
            AtPoint const local = UnrotateShape(shape.rotation, AtPoint{ point.x - shape.origin.x, point.y - shape.origin.y, point.z - shape.origin.z });
            float const distance2 = SquaredDistanceToAxis(local, shape.zOffset, shape.height);
            return distance2 <= shape.radius * shape.radius && distance2 > shape.innerRadius * shape.innerRadius;
        }
        case AtShapeKind::Polygon:
        {
            if (shape.vertices.size() < 3 || std::abs(point.z - shape.origin.z) > shape.polygonHalfHeight)
                return false;
            // Ray casting from the point; the vertices are the core's rotated offsets (Position::IsInPolygon2D).
            bool inside = false;
            for (std::size_t i = 0, j = shape.vertices.size() - 1; i < shape.vertices.size(); j = i++)
            {
                float const xi = shape.origin.x + shape.vertices[i].x;
                float const yi = shape.origin.y + shape.vertices[i].y;
                float const xj = shape.origin.x + shape.vertices[j].x;
                float const yj = shape.origin.y + shape.vertices[j].y;
                if (((yi > point.y) != (yj > point.y)) && (point.x < (xj - xi) * (point.y - yi) / (yj - yi) + xi))
                    inside = !inside;
            }
            return inside;
        }
    }
    return false;
}

// A point the bot can walk to that is inside the shape, checked with ShapeContains. Candidates are the shape's own
// centre and, for a polygon, its vertex average and points between that and each vertex (a concave polygon's average
// can sit outside it).
inline bool ShapeInsidePoint(AtShape const& shape, AtPoint& inside)
{
    std::vector<AtPoint> candidates;
    switch (shape.kind)
    {
        case AtShapeKind::Sphere:
            candidates.push_back(AtPoint{});
            break;
        case AtShapeKind::Box:
            candidates.push_back(AtPoint{});
            break;
        case AtShapeKind::Cylinder:
            candidates.push_back(AtPoint{ 0.0f, 0.0f, shape.zOffset + shape.height * 0.5f });
            candidates.push_back(AtPoint{ 0.0f, 0.0f, shape.zOffset });
            break;
        case AtShapeKind::Disk:
        {
            float const middle = (shape.innerRadius + shape.radius) * 0.5f;
            candidates.push_back(AtPoint{ middle, 0.0f, shape.zOffset + shape.height * 0.5f });
            candidates.push_back(AtPoint{ -middle, 0.0f, shape.zOffset + shape.height * 0.5f });
            candidates.push_back(AtPoint{ 0.0f, middle, shape.zOffset + shape.height * 0.5f });
            candidates.push_back(AtPoint{ 0.0f, -middle, shape.zOffset + shape.height * 0.5f });
            break;
        }
        case AtShapeKind::Polygon:
        {
            if (shape.vertices.empty())
                return false;
            AtPoint average;
            for (AtPoint const& vertex : shape.vertices)
            {
                average.x += vertex.x;
                average.y += vertex.y;
            }
            average.x /= float(shape.vertices.size());
            average.y /= float(shape.vertices.size());
            candidates.push_back(average);
            for (AtPoint const& vertex : shape.vertices)
            {
                candidates.push_back(AtPoint{ (average.x + vertex.x) * 0.5f, (average.y + vertex.y) * 0.5f, 0.0f });
                candidates.push_back(AtPoint{ average.x + (vertex.x - average.x) * 0.1f, average.y + (vertex.y - average.y) * 0.1f, 0.0f });
            }
            break;
        }
    }
    for (AtPoint const& local : candidates)
    {
        AtPoint const world = RotateShape(shape.rotation, local);
        AtPoint const point{ shape.origin.x + world.x, shape.origin.y + world.y, shape.origin.z + world.z };
        if (ShapeContains(shape, point))
        {
            inside = point;
            return true;
        }
    }
    return false;
}

// A point checked to be OUTSIDE the shape: the given point itself when it already is, else the same direction at
// beyond the shape's footprint. The margin keeps a waiting follower clear of a shape whose own unit test has reach: it is
// applied to the given point too, so a spot the core's test would still take in is moved out rather than kept.
inline bool ShapeOutsidePoint(AtShape const& shape, AtPoint const& from, float margin, AtPoint& outside)
{
    if (!ShapeContains(shape, from, margin))
    {
        outside = from;
        return true;
    }
    AtPoint const local = UnrotateShape(shape.rotation, AtPoint{ from.x - shape.origin.x, from.y - shape.origin.y, from.z - shape.origin.z });
    float directionX = local.x;
    float directionY = local.y;
    float const length = std::sqrt(directionX * directionX + directionY * directionY);
    if (length < 0.0001f)
    {
        directionX = 1.0f;
        directionY = 0.0f;
    }
    else
    {
        directionX /= length;
        directionY /= length;
    }
    float distance = ShapeFootprintRadius(shape) + (margin > 0.0f ? margin : 0.0f);
    for (int attempt = 0; attempt < 6; ++attempt, distance += 5.0f)
    {
        AtPoint const offset = RotateShape(shape.rotation, AtPoint{ directionX * distance, directionY * distance, local.z });
        AtPoint const point{ shape.origin.x + offset.x, shape.origin.y + offset.y, shape.origin.z + offset.z };
        if (!ShapeContains(shape, point))
        {
            outside = point;
            return true;
        }
    }
    return false;
}

// What the entry job (TbBotMgr::UpdateEntry) knows about a queued follower's leader at one step.
struct AtLeader
{
    bool found = false;          // a player with the leader's guid is in the world
    bool teleporting = false;    // ... and is being teleported
    bool onTargetMap = false;    // ... and stands on the target map
    bool instanceable = false;   // the target map is an instance
    uint32_t leaderInstance = 0; // the instance the leader stands in
    uint32_t coreInstance = 0;   // the instance the core would send the follower to (MapManager::FindInstanceIdForPlayer)
    bool entering = false;       // the leader's own entry job is still running
};

enum class Follow
{
    Ready,            // release the follower
    Wait,             // the leader is still entering: nothing to do yet
    GroupChanged,     // the follower's party is not the one it was ordered with: cancel
    InstanceMismatch, // the core would send the follower to another copy than its leader's: cancel
    LeaderRefused,    // the leader is neither inside nor entering: cancel
};

// The core sends a group member to the instance it selects for the player: a human group member's live instance first, then
// an active instance lock, then the party's recent instance (MapManager.cpp:267-302). The party's recent instance alone is
// not enough - a human member can already stand in another copy - so the follower is released only when that selection is
// the leader's own instance: the same map is not the same copy.
inline Follow FollowState(bool sameGroup, AtLeader const& leader)
{
    if (!sameGroup)
        return Follow::GroupChanged;
    bool const inside = leader.found && !leader.teleporting && leader.onTargetMap;
    if (!inside)
        return leader.entering ? Follow::Wait : Follow::LeaderRefused;
    if (!leader.instanceable)
        return Follow::Ready;
    if (leader.leaderInstance == 0)
        return Follow::LeaderRefused;   // a leader the core has not put in a copy of the map yet
    return leader.leaderInstance == leader.coreInstance ? Follow::Ready : Follow::InstanceMismatch;
}
} // namespace TortoiseBots::enterpure
