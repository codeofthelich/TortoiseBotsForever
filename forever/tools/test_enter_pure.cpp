// `.tb enter` through a server-side area trigger, without the core (forever/src/host/TbEnterPure.h).
//   g++ -std=c++17 -Wall -Wextra -Iforever/src -I. forever/tools/test_enter_pure.cpp -o /tmp/t && timeout 30 /tmp/t
//
// The spawn id, the action type and the world_safe_locs row are the core's own load-time data (areatrigger,
// areatrigger_template_actions, world_safe_locs). The rows used here are the ones the core ships: Ruins of Lordaeron's
// entrance is spawn 5 on map 0 (properties 300, a 3 yd sphere), whose action 2 names world_safe_locs 1104100 on map
// 2999; spawn 6 is the exit from map 2999 (properties 301, a 3 yd sphere) back to world_safe_locs 1104101 on map 0, and
// Hall of Thanes' entrance is spawn 8 on map 3065 (properties 303, a 2.5 yd sphere) for world_safe_locs 1104103.
// The shape checks mirror AreaTrigger::SearchUnitIn* (ForeverCore AreaTrigger.cpp:793-940), which is what decides
// whether the core's own trigger acts on the bot after the walk.
#include "host/TbEnterPure.h"

#include <cmath>
#include <cstdio>
#include <string_view>
#include <unordered_map>
#include <vector>

using namespace TortoiseBots::enterpure;

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

int main()
{
    // 1. Ruins of Lordaeron has no client trigger: the way in is server-at spawn 5, whose teleport action names
    //    world_safe_locs 1104100 on map 2999. Spawn 6 is the exit, from map 2999 back to map 0, and must not be
    //    taken for the entrance.
    {
        std::vector<AtCandidate> const candidates = {
            { 6, kTeleportAction, 1104101, 0 },
            { 5, kTeleportAction, 1104100, 2999 },
        };
        AtCandidate const picked = PickServerAtEntry(candidates, 2999);
        CHECK(picked.spawnId == 5);
        CHECK(picked.safeLocId == 1104100);
        CHECK(picked.safeLocMap == 2999);
    }
    // 2. An action that is not a teleport is ignored: cast (0), aura (1) and tavern (3) never open an entrance.
    {
        std::vector<AtCandidate> const candidates = {
            { 3, 0, 1104100, 2999 },
            { 4, 1, 1104100, 2999 },
            { 5, 3, 1104100, 2999 },
        };
        CHECK(PickServerAtEntry(candidates, 2999).spawnId == 0);
        CHECK(PickServerAtEntry(candidates, 2999).safeLocId == 0);
    }
    // 2b. A non-teleport action next to a teleport one does not hide the teleport.
    {
        std::vector<AtCandidate> const candidates = {
            { 4, 1, 1104100, 2999 },
            { 5, kTeleportAction, 1104100, 2999 },
        };
        CHECK(PickServerAtEntry(candidates, 2999).spawnId == 5);
    }
    // 3. Two candidates that both lead onto the map give the smallest spawn id, whatever their order.
    {
        std::vector<AtCandidate> const candidates = {
            { 9, kTeleportAction, 1104100, 2999 },
            { 5, kTeleportAction, 1104100, 2999 },
            { 7, kTeleportAction, 1104100, 2999 },
        };
        CHECK(PickServerAtEntry(candidates, 2999).spawnId == 5);
        std::vector<AtCandidate> const reversed = { candidates[2], candidates[1], candidates[0] };
        CHECK(PickServerAtEntry(reversed, 2999).spawnId == 5);
    }
    // 4. A teleport onto another map is not the entrance to this one, and is the entrance to its own map.
    {
        std::vector<AtCandidate> const candidates = { { 5, kTeleportAction, 1104101, 0 } };
        CHECK(PickServerAtEntry(candidates, 2999).spawnId == 0);
        CHECK(PickServerAtEntry(candidates, 0).spawnId == 5);
    }
    // 5. An unset spawn id is not an entrance, even when it is the only teleport onto the map.
    {
        std::vector<AtCandidate> const candidates = { { 0, kTeleportAction, 1104100, 2999 } };
        CHECK(PickServerAtEntry(candidates, 2999).spawnId == 0);
    }
    // 6. No candidates at all (an instance with neither kind of entrance).
    {
        CHECK(PickServerAtEntry({}, 2999).spawnId == 0);
        CHECK(PickServerAtEntry({}, 2999).safeLocId == 0);
    }

    // ---- the destination index: one pass, one entry per map ----
    // 7. The index answers every destination map without a second scan, and holds one row per map: 2999 and 3065 are
    //    different entrances, the exit (map 0) is a third. The lookup of an absent map says so.
    {
        std::vector<AtCandidate> const candidates = {
            { 6, kTeleportAction, 1104101, 0 },
            { 5, kTeleportAction, 1104100, 2999 },
            { 12, kTeleportAction, 1104122, 3065 },
            { 7, kTeleportAction, 1104103, 2999 },   // another entrance to the same map: the smallest spawn id wins
        };
        std::unordered_map<uint32_t, AtCandidate> const index = BuildServerAtIndex(candidates);
        CHECK(index.size() == 3);
        AtCandidate const* const ruins = IndexedServerAtEntry(index, 2999);
        CHECK(ruins && ruins->spawnId == 5);
        CHECK(ruins && ruins->safeLocId == 1104100);
        AtCandidate const* const thanes = IndexedServerAtEntry(index, 3065);
        CHECK(thanes && thanes->spawnId == 12);
        AtCandidate const* const back = IndexedServerAtEntry(index, 0);
        CHECK(back && back->spawnId == 6);
        CHECK(IndexedServerAtEntry(index, 1234) == nullptr);
    }
    // 8. The index drops what is not an entrance: a non-teleport action and an unset spawn id leave no row at all.
    {
        std::vector<AtCandidate> const candidates = {
            { 3, 0, 1104100, 2999 },
            { 0, kTeleportAction, 1104100, 3065 },
        };
        CHECK(BuildServerAtIndex(candidates).empty());
    }
    // 9. The index takes the smallest spawn id whichever order the store visits the spawns in (ForEachAreaTriggerSpawn
    //    is unordered).
    {
        std::vector<AtCandidate> const ascending = {
            { 5, kTeleportAction, 1104100, 2999 },
            { 7, kTeleportAction, 1104103, 2999 },
            { 9, kTeleportAction, 1104104, 2999 },
        };
        std::vector<AtCandidate> const descending = { ascending[2], ascending[1], ascending[0] };
        CHECK(IndexedServerAtEntry(BuildServerAtIndex(ascending), 2999)->spawnId == 5);
        CHECK(IndexedServerAtEntry(BuildServerAtIndex(descending), 2999)->spawnId == 5);
        CHECK(IndexedServerAtEntry(BuildServerAtIndex(descending), 2999)->safeLocId == 1104100);
    }

    // ---- the trigger gate: the core's own filters for a STATIC spawn (AreaTrigger::UpdateTargetList) ----
    AtGate const plain;
    AtUnit const alive;
    // 10. An ordinary static spawn that meets its conditions acts on a living, interactible bot.
    CHECK(StaticSpawnRefusal(plain, alive, true).empty());
    // 11. A template that fires only for its caster (or its caster's party) never fires for a static spawn: it has
    //     neither a caster guid nor a caster, so the entrance must refuse the bot rather than teleport it.
    {
        AtGate casterOnly;
        casterOnly.onlyTriggeredByCaster = true;
        CHECK(StaticSpawnRefusal(casterOnly, alive, true) == "caster-only");
        AtGate partyOnly;
        partyOnly.creatorsPartyOnly = true;
        CHECK(StaticSpawnRefusal(partyOnly, alive, true) == "party-only");
    }
    // 12. Death state: a ghost needs AllowWhileGhost, a corpse AllowWhileDead; a dead bot that is neither is refused.
    {
        AtUnit const ghost{ false, true, false, false };
        AtUnit const corpse{ false, false, true, false };
        AtUnit const dead{ false, false, false, false };
        CHECK(StaticSpawnRefusal(plain, ghost, true) == "dead");
        CHECK(StaticSpawnRefusal(plain, corpse, true) == "dead");
        CHECK(StaticSpawnRefusal(plain, dead, true) == "dead");
        AtGate ghostOk;
        ghostOk.allowWhileGhost = true;
        CHECK(StaticSpawnRefusal(ghostOk, ghost, true).empty());
        AtGate deadOk;
        deadOk.allowWhileDead = true;
        CHECK(StaticSpawnRefusal(deadOk, corpse, true).empty());
    }
    // 13. An uninteractible character is filtered out unless the template allows it.
    {
        AtUnit const frozen{ true, false, false, true };
        CHECK(StaticSpawnRefusal(plain, frozen, true) == "interactible");
        AtGate frozenOk;
        frozenOk.canAffectUninteractible = true;
        CHECK(StaticSpawnRefusal(frozenOk, frozen, true).empty());
    }
    // 14. The trigger's `areatrigger` conditions are the last gate: a bot they refuse is not teleported in. A template
    //     flag still wins (the core filters the target out before it reads the conditions).
    {
        CHECK(StaticSpawnRefusal(plain, alive, false) == "condition");
        AtGate casterOnly;
        casterOnly.onlyTriggeredByCaster = true;
        CHECK(StaticSpawnRefusal(casterOnly, alive, false) == "caster-only");
    }

    // ---- the source spawn: the map and phase the core's search visits ----
    // 15. The core's static spawn searches its own map only (AreaTrigger::SearchUnits, Cell::VisitWorldObjects), so a bot
    //     on another map is not an entrance user, however close it is to the spawn's coordinates.
    {
        AtSource const here{ 2999, 2999, true };
        CHECK(SourceSpawnRefusal(here).empty());
        AtSource const elsewhere{ 2999, 0, true };
        CHECK(SourceSpawnRefusal(elsewhere) == "other-map");
    }
    // 16. ... and only its own phase shift: the searcher visits the players it can see (InSamePhase, GridNotifiers.h:415).
    {
        AtSource const otherPhase{ 2999, 2999, false };
        CHECK(SourceSpawnRefusal(otherPhase) == "phase");
        AtSource const wrongMapAndPhase{ 2999, 0, false };
        CHECK(SourceSpawnRefusal(wrongMapAndPhase) == "other-map");
    }
    // 16b. There is no distance rule: the core collects candidates by the shape's radius and then keeps the units inside
    //      the real shape, so a bot anywhere on the map and in the phase walks in. The walk point is the shape's own.
    {
        AtSource const anywhere{ 2999, 2999, true };
        CHECK(SourceSpawnRefusal(anywhere).empty());
    }

    // ---- the shape: the core's own containment test (AreaTrigger::SearchUnitIn*) ----
    // 17. Sphere (Ruins of Lordaeron's entrance is a 3 yd sphere): the centre and the boundary are inside, a point past
    //     the radius is not. This is the distance the core's SearchUnitInSphere keeps, on all three axes, and its
    //     IsWithinDist adds the unit's combat reach (WorldObject::IsWithinDist3d), which the bot carries.
    {
        AtShape sphere;
        sphere.kind = AtShapeKind::Sphere;
        sphere.origin = { 1804.4f, 180.0f, 70.4f };
        sphere.radius = 3.0f;
        CHECK(ShapeContains(sphere, AtPoint{ 1804.4f, 180.0f, 70.4f }));
        CHECK(ShapeContains(sphere, AtPoint{ 1804.4f, 183.0f, 70.4f }));
        CHECK(!ShapeContains(sphere, AtPoint{ 1804.4f, 183.1f, 70.4f }));
        CHECK(!ShapeContains(sphere, AtPoint{ 1804.4f, 180.0f, 73.6f }));
        // A player's combat reach is 1.5 yd: a bot 4.4 yd from the centre is inside the core's test and is taken in.
        CHECK(ShapeContains(sphere, AtPoint{ 1804.4f, 184.4f, 70.4f }, 1.5f));
        CHECK(!ShapeContains(sphere, AtPoint{ 1804.4f, 184.6f, 70.4f }, 1.5f));
        CHECK(!ShapeContains(sphere, AtPoint{ 1804.4f, 184.4f, 70.4f }));
        AtPoint walk;
        CHECK(ShapeInsidePoint(sphere, walk));
        CHECK(ShapeContains(sphere, walk));
    }
    // 18. A 10x4 yd box rotated a quarter turn: a point 4.5 yd along the world Y axis is inside the rotated long axis,
    //     while the same point in an unrotated box is outside it - the rotation is the core's, built from the spawn's
    //     orientation (G3D::Quat::fromYPRAngles). A bot 8 yd off the long axis is refused.
    {
        AtShape box;
        box.kind = AtShapeKind::Box;
        box.origin = { 0.0f, 0.0f, 0.0f };
        box.rotation = QuatFromYpr(1.5707963267948966f, 0.0f, 0.0f);
        box.extentsX = 5.0f;   // 10 yd along the box's own x
        box.extentsY = 2.0f;   // 4 yd along its own y
        box.extentsZ = 4.0f;   // 4 yd tall
        CHECK(ShapeContains(box, AtPoint{ 0.0f, 0.0f, 0.0f }));
        CHECK(ShapeContains(box, AtPoint{ 0.0f, 4.5f, 0.0f }));   // rotated: local x = 4.5
        CHECK(ShapeContains(box, AtPoint{ 0.0f, 4.5f, 1.9f }));
        CHECK(!ShapeContains(box, AtPoint{ 4.5f, 0.0f, 0.0f }));   // unrotated long side: local y = 4.5
        CHECK(!ShapeContains(box, AtPoint{ 0.0f, 8.0f, 0.0f }));   // 8 yd off the box's 10 yd axis
        CHECK(!ShapeContains(box, AtPoint{ 0.0f, 4.5f, 2.1f }));
        AtPoint walk;
        CHECK(ShapeInsidePoint(box, walk));
        CHECK(ShapeContains(box, walk));
    }
    // 18b. A 30 degree turn, where a quarter turn cannot tell a rotation from a swap of the axes: local (4, 1) becomes
    //      world (4 cos 30 - 1 sin 30, 4 sin 30 + 1 cos 30) = (2.9641, 2.8660), inside the box's 5 x 2 half-extents in
    //      its own frame, while the same world point is outside an unrotated box (y 2.8660 > 2).
    {
        AtShape box;
        box.kind = AtShapeKind::Box;
        box.origin = { 0.0f, 0.0f, 0.0f };
        box.rotation = QuatFromYpr(0.5235987755982988f, 0.0f, 0.0f);
        box.extentsX = 5.0f;
        box.extentsY = 2.0f;
        box.extentsZ = 4.0f;
        AtPoint const world = RotateShape(box.rotation, AtPoint{ 4.0f, 1.0f, 0.0f });
        CHECK(std::abs(world.x - 2.9641f) < 0.001f && std::abs(world.y - 2.8660f) < 0.001f);
        CHECK(ShapeContains(box, world));
        AtShape unrotated = box;
        unrotated.rotation = QuatFromYpr(0.0f, 0.0f, 0.0f);
        CHECK(!ShapeContains(unrotated, world));   // the same point, unrotated
        // local (4, 2.5) is past the 2 yd half-extent: world (4 cos 30 - 2.5 sin 30, 4 sin 30 + 2.5 cos 30) = (2.2141, 4.1651).
        CHECK(!ShapeContains(box, AtPoint{ 2.2141f, 4.1651f, 0.0f }));
        AtPoint walk;
        CHECK(ShapeInsidePoint(box, walk));
        CHECK(ShapeContains(box, walk));
    }
    // 19. Cylinder (the core's zOffset and height are the axis range) and disk: G3D::Cylinder::contains measures to the
    //     axis SEGMENT, so the ends are round caps: a point just under the base is inside, one past the cap's radius is
    //     not, and the disk keeps the same inner hole out.
    {
        AtShape cylinder;
        cylinder.kind = AtShapeKind::Cylinder;
        cylinder.origin = { 10.0f, 20.0f, 30.0f };
        cylinder.radius = 5.0f;
        cylinder.height = 4.0f;
        CHECK(ShapeContains(cylinder, AtPoint{ 10.0f, 20.0f, 32.0f }));
        CHECK(ShapeContains(cylinder, AtPoint{ 10.0f, 20.0f, 29.9f }));   // 0.1 yd under the base: the cap reaches
        CHECK(ShapeContains(cylinder, AtPoint{ 10.0f, 20.0f, 34.5f }));   // 0.5 yd over the top: the cap reaches
        CHECK(!ShapeContains(cylinder, AtPoint{ 10.0f, 20.0f, 24.9f }));  // 5.1 yd under: past the cap
        CHECK(!ShapeContains(cylinder, AtPoint{ 15.1f, 20.0f, 32.0f }));
        AtPoint cylinderWalk;
        CHECK(ShapeInsidePoint(cylinder, cylinderWalk));
        CHECK(ShapeContains(cylinder, cylinderWalk));

        AtShape disk;
        disk.kind = AtShapeKind::Disk;
        disk.origin = { 0.0f, 0.0f, 0.0f };
        disk.innerRadius = 2.0f;
        disk.radius = 6.0f;
        disk.height = 2.0f;
        CHECK(!ShapeContains(disk, AtPoint{ 0.0f, 0.0f, 1.0f }));
        CHECK(ShapeContains(disk, AtPoint{ 3.0f, 0.0f, 1.0f }));
        CHECK(!ShapeContains(disk, AtPoint{ 6.1f, 0.0f, 1.0f }));
        CHECK(ShapeContains(disk, AtPoint{ 4.0f, 0.0f, 4.5f }));          // over the top cap, outside the inner cap
        CHECK(ShapeContains(disk, AtPoint{ 4.0f, 0.0f, -2.5f }));         // under the base cap, outside the inner cap
        CHECK(!ShapeContains(disk, AtPoint{ 4.0f, 0.0f, 8.5f }));         // past the outer cap
        AtPoint diskWalk;
        CHECK(ShapeInsidePoint(disk, diskWalk));
        CHECK(ShapeContains(disk, diskWalk));
    }
    // 20. Polygon: the z range is +-Height, the 2D test is the core's ray cast over the (already rotated) vertices.
    //     A vertex average finds the walk point of a concave polygon too, and it is checked with the same test.
    {
        AtShape polygon;
        polygon.kind = AtShapeKind::Polygon;
        polygon.origin = { 100.0f, 200.0f, 10.0f };
        polygon.polygonHalfHeight = 3.0f;
        polygon.vertices = { { -4.0f, -2.0f }, { 4.0f, -2.0f }, { 4.0f, 2.0f }, { -4.0f, 2.0f } };
        CHECK(ShapeContains(polygon, AtPoint{ 100.0f, 200.0f, 10.0f }));
        CHECK(ShapeContains(polygon, AtPoint{ 103.9f, 201.9f, 12.9f }));
        CHECK(!ShapeContains(polygon, AtPoint{ 104.1f, 200.0f, 10.0f }));
        CHECK(!ShapeContains(polygon, AtPoint{ 100.0f, 200.0f, 13.1f }));
        AtPoint polygonWalk;
        CHECK(ShapeInsidePoint(polygon, polygonWalk));
        CHECK(ShapeContains(polygon, polygonWalk));
    }
    // 21. The points the entry job uses: the way in is inside, the hold and the way back out of another copy are outside.
    //     A bot already outside keeps its own spot; a bot inside is sent to a point past the shape's footprint, and that
    //     point passes the same containment test (the core's next tick would not take it in again).
    {
        AtShape box;
        box.kind = AtShapeKind::Box;
        box.origin = { 0.0f, 0.0f, 0.0f };
        box.rotation = QuatFromYpr(0.7f, 0.0f, 0.0f);
        box.extentsX = 3.0f;
        box.extentsY = 2.0f;
        box.extentsZ = 4.0f;
        AtPoint inside;
        CHECK(ShapeInsidePoint(box, inside));
        CHECK(ShapeContains(box, inside));

        AtPoint outside;
        CHECK(ShapeOutsidePoint(box, inside, 2.0f, outside));
        CHECK(!ShapeContains(box, outside));

        AtPoint const outsideAlready{ 40.0f, -12.0f, 3.0f };
        CHECK(ShapeOutsidePoint(box, outsideAlready, 2.0f, outside));
        CHECK(outside.x == outsideAlready.x && outside.y == outsideAlready.y && outside.z == outsideAlready.z);

        AtShape sphere;
        sphere.kind = AtShapeKind::Sphere;
        sphere.origin = { 1804.4f, 180.0f, 70.4f };
        sphere.radius = 3.0f;
        CHECK(ShapeOutsidePoint(sphere, sphere.origin, 2.0f, outside));
        CHECK(!ShapeContains(sphere, outside));
        // A spot just outside the strict radius but inside the core's test (radius + the bot's 1.5 yd combat reach) is
        // not a safe hold: the margin moves it out instead of keeping it.
        AtPoint const withinReach{ 1804.4f, 184.0f, 70.4f };
        CHECK(!ShapeContains(sphere, withinReach));
        CHECK(ShapeContains(sphere, withinReach, 1.5f));
        CHECK(ShapeOutsidePoint(sphere, withinReach, 5.0f, outside));
        CHECK(outside.y != withinReach.y);
        CHECK(!ShapeContains(sphere, outside, 1.5f));
    }
    // 21b. A scale or morph curve blends the base shape values with their targets and multiplies them by the scale, the
    //      way the core's SearchUnitIn* does before it tests the point.
    {
        CHECK(ShapeValueAt(3.0f, 9.0f, 0.0f) == 3.0f);
        CHECK(ShapeValueAt(3.0f, 9.0f, 1.0f) == 9.0f);
        CHECK(ShapeValueAt(3.0f, 9.0f, 0.5f) == 6.0f);
        CHECK(ShapeValueAt(3.0f, 9.0f, 0.0f, 2.0f) == 6.0f);
        CHECK(ShapeValueAt(3.0f, 9.0f, 1.0f, 0.5f) == 4.5f);
    }

    // ---- the follower wait: the party it was ordered with and the copy the core will send it to ----
    AtLeader leader;                 // the leader inside instance 7, and the core selects that same copy for the follower
    leader.found = true;
    leader.onTargetMap = true;
    leader.instanceable = true;
    leader.leaderInstance = 7;
    leader.coreInstance = 7;
    // 22. A follower of the ordered party enters when the instance the core would send it to is its leader's.
    CHECK(FollowState(true, leader) == Follow::Ready);
    // 23. A leader still entering keeps the follower waiting; one neither inside nor entering refuses it.
    {
        AtLeader early = leader;
        early.onTargetMap = false;
        early.entering = true;
        CHECK(FollowState(true, early) == Follow::Wait);
        early.entering = false;
        CHECK(FollowState(true, early) == Follow::LeaderRefused);
    }
    // 24. The same map is not the same copy: the core's own selection decides where the follower lands (a human group
    //     member's live instance first, then an active instance lock, then the party's recent instance; MapManager.cpp:265-304).
    //     A leader in another instance, or a selection that names another copy still, keeps the follower out.
    {
        AtLeader otherCopy = leader;
        otherCopy.leaderInstance = 8;
        CHECK(FollowState(true, otherCopy) == Follow::InstanceMismatch);
        // The party's recent instance is 7 (the leader's), but a human member already stands in instance 9: the core sends
        // the follower to the human's live copy, not to its leader's, so it must not be released.
        AtLeader humanElsewhere = leader;
        humanElsewhere.coreInstance = 9;
        CHECK(FollowState(true, humanElsewhere) == Follow::InstanceMismatch);
        AtLeader unsettled = leader;
        unsettled.leaderInstance = 0;
        unsettled.coreInstance = 0;
        CHECK(FollowState(true, unsettled) == Follow::LeaderRefused);
        // A leader still entering is not a mismatch to cancel: it waits, and the selection is read again when it lands.
        AtLeader enteringOther = leader;
        enteringOther.onTargetMap = false;
        enteringOther.entering = true;
        enteringOther.coreInstance = 9;
        CHECK(FollowState(true, enteringOther) == Follow::Wait);
    }
    // 25. A bot that left (or changed) its party while it waited is cancelled outright, even while the leader enters.
    {
        AtLeader entering = leader;
        entering.onTargetMap = false;
        entering.entering = true;
        CHECK(FollowState(false, entering) == Follow::GroupChanged);
        CHECK(FollowState(false, leader) == Follow::GroupChanged);
    }
    // 26. A target that is not an instance needs no instance id (an entrance that leads to another open-world map).
    {
        AtLeader open;               // found, on the target map, not an instance
        open.found = true;
        open.onTargetMap = true;
        CHECK(FollowState(true, open) == Follow::Ready);
    }

    CHECK(ValidObjectEntry(656283, 2959, false, false));
    CHECK(!ValidObjectEntry(656283, 36, false, false));
    CHECK(!ValidObjectEntry(656243, 2959, false, false));
    CHECK(!ValidObjectEntry(0, 2959, false, false));
    CHECK(!ValidObjectEntry(656283, 0, false, false));
    CHECK(!ValidObjectEntry(656283, 2959, true, false));
    CHECK(!ValidObjectEntry(656283, 2959, false, true));
    std::vector<int> party{ 2, 1, 3 };
    for (unsigned key : { 0u, 277507u })
    {
        for (int holder : { 1, 2, 3 })
        {
            party = { 2, 1, 3 };
            CHECK(OrderObjectEntry(party, 1, key, [holder](int id) { return id == holder; }));
            CHECK(party.back() == holder);
        }
        CHECK(!OrderObjectEntry(party, 1, key, [](int) { return false; }));
        party = { 2, 1, 3 };
        CHECK(OrderObjectEntry(party, 1, key, [](int id) { return id != 3; }));
        CHECK(party == std::vector<int>({1, 3, 2}));
    }
    CHECK(!OrderObjectEntry(party, 1, 12345, [](int) { return true; }));
    party = { 1 };
    CHECK(OrderObjectEntry(party, 1, 0, [](int) { return true; }));

    int starts = 0, clicks = 0;
    std::vector<int> pending;
    auto commit = [&](int id) { ++starts; pending.push_back(id); };
    CHECK(!StartObjectParty(party, [&](int id) { return id != party.back(); }, commit));
    for (int id : pending)
        if (id) ++clicks;
    CHECK(starts == 0 && clicks == 0);
    CHECK(StartObjectParty(party, [](int) { return true; }, commit));
    CHECK(pending == party);

    if (failures)
    {
        std::printf("%d check(s) FAILED\n", failures);
        return 1;
    }
    std::printf("all enter-pure checks passed\n");
    return 0;
}
