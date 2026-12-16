#!/usr/bin/env python3
"""Open-water swimming wiring: bots lower route points over deep water, split walk/swim legs, and broadcast their
swim state through SetSwim, so they enter and cross water instead of running on its surface or being dropped in.

Run: python3 tools/test_open_water_swim_wiring.py
"""
import os
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
MOVES = open(os.path.join(ROOT, "ai/playerbot/strategy/actions/MovementActions.cpp"), encoding="utf-8").read()
HEADER = open(os.path.join(ROOT, "ai/playerbot/strategy/actions/MovementActions.h"), encoding="utf-8").read()
AI = open(os.path.join(ROOT, "ai/playerbot/PlayerbotAI.cpp"), encoding="utf-8").read()
WORLDPOS = open(os.path.join(ROOT, "ai/playerbot/WorldPosition.cpp"), encoding="utf-8").read()
POLICY = open(os.path.join(ROOT, "ai/playerbot/policy/move/BotSwimPolicy.h"), encoding="utf-8").read()
WORLDPOS_H = open(os.path.join(ROOT, "ai/playerbot/WorldPosition.h"), encoding="utf-8").read()
TRAVEL = open(os.path.join(ROOT, "ai/playerbot/strategy/actions/MoveToTravelTargetAction.cpp"), encoding="utf-8").read()
CHAIN_POLICY = open(os.path.join(ROOT, "ai/playerbot/TravelLegChainPolicy.h"), encoding="utf-8").read()
TB_SCRIPTS = open(os.path.join(ROOT, "forever/src/TbScripts.cpp"), encoding="utf-8").read()
PET_SWIM_H = open(os.path.join(ROOT, "forever/src/host/TbPetSwim.h"), encoding="utf-8").read()


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class OpenWaterSwimWiring(unittest.TestCase):
    def test_dispatch_lowers_and_splits_walk_and_swim_legs(self):
        dispatch = body(MOVES, "bool MovementAction::DispatchMovement(", "\nbool ai::BotLiquidRead(")
        # A leg stop leaves the reused route starting behind the bot: anchor on the bot and drop the stale prefix up to
        # the first point at its feet, then any following duplicate points.
        self.assertIn("if (path[i].distance(splineStart) < 0.6f)\n        {\n            if (i > 0)\n                path.erase(path.begin(), path.begin() + i);\n            break;\n        }", dispatch)
        self.assertIn("path.front() = splineStart;\n    while (path.size() > 1 && path[1].distance(splineStart) < 0.6f)\n        path.erase(path.begin() + 1);", dispatch)
        self.assertLess(dispatch.index("path.front() = splineStart;"),
                        dispatch.index("std::vector<bool> swimPoint = LowerSwimPathForBot(bot, path);"))
        lower = dispatch.index("std::vector<bool> swimPoint = LowerSwimPathForBot(bot, path);")
        build = dispatch.index("std::vector<G3D::Vector3> pointPath = WorldPosition().toPointsArray(path);")
        split = dispatch.index("ai::BotSwimPolicy::RouteLeg leg = ai::BotSwimPolicy::FirstRouteLeg(swimPoint);")
        smooth = dispatch.index("SmoothGroundPathTurns(bot, pointPath, legSpeed);")
        state = dispatch.index("SetBotSwimState(bot, swimLeg);")
        launch = dispatch.index("init.Launch();")
        self.assertLess(lower, build)
        self.assertLess(build, split)
        self.assertLess(split, smooth)
        self.assertLess(smooth, state)
        self.assertLess(state, launch)
        # Lowering happens before the core clamp, so the clamp sees the swimLowered mark.
        self.assertLess(lower, dispatch.index("for (std::size_t i = 0; i < pointPath.size(); ++i)"))
        self.assertIn("pointPath.resize(legPoints);\n        path.resize(legPoints);", dispatch)
        self.assertIn("float const legSpeed = swimLeg ? bot->GetSpeed(MOVE_SWIM) :", dispatch)

    def test_lowering_is_open_water_and_safe_kinds_only(self):
        lower = body(MOVES, "std::vector<bool> LowerSwimPathForBot(", "\n// A rounded-corner point")
        self.assertIn("SwimWaterAt(terrain, p.getX(), p.getY(), p.getZ(), collisionHeight, level, floorZ)", lower)
        self.assertIn("BotSwimPolicy::RoutePointNeedsLowering(p.getZ(), swimZ)", lower)
        self.assertIn("BotSwimPolicy::UnderGround(swimZ, floorZ)", lower)
        self.assertIn("p.setZ(swimZ);\n        p.swimLowered = true;", lower)
        self.assertNotIn("DungeonRunSwimOn", lower)
        water = body(MOVES, "bool SwimLiquidRead(", "\n// The bot's core movement flags")
        self.assertIn("map_liquidHeaderTypeFlags::Water", water)
        self.assertIn("map_liquidHeaderTypeFlags::Ocean", water)
        self.assertIn("map_liquidHeaderTypeFlags::Magma", water)
        self.assertIn("map_liquidHeaderTypeFlags::Slime", water)
        self.assertIn("!BotSwimPolicy::FeetReachFloor(level, floorZ, collisionHeight)", water)
        self.assertNotIn("ABOVE_WATER", water)
        # A swim leg swims straight: the drift and the rounded corners are for walk legs only.
        dispatch = body(MOVES, "bool MovementAction::DispatchMovement(", "\nbool ai::BotLiquidRead(")
        self.assertIn("if (!swimLeg)\n        SmoothGroundPathTurns(bot, pointPath, legSpeed);", dispatch)

    def test_swim_leg_exits_where_the_feet_reach_the_bank(self):
        dispatch = body(MOVES, "bool MovementAction::DispatchMovement(", "\nbool ai::BotLiquidRead(")
        self.assertIn("std::vector<bool> swimPoint = LowerSwimPathForBot(bot, path);\n    AddSwimExitPoints(bot, path, swimPoint);", dispatch)
        exits = body(MOVES, "void AddSwimExitPoints(", "\n// A rounded-corner point")
        self.assertIn("if (!swimPoint[i] || swimPoint[i + 1])", exits)
        self.assertIn("float const probeZ = level - 0.05f;", exits)
        self.assertIn("probeZ,\n                    collisionHeight, probeLevel, probeFloor))", exits)
        self.assertIn("BotSwimPolicy::FeetReachFloor(probeLevel, probeFloor, collisionHeight)", exits)
        self.assertIn("for (int n = 0; n < BotSwimPolicy::kSwimExitRefineSteps; ++n)", exits)
        self.assertIn("BotSwimPolicy::ClimbLeavesGround(lineZ, groundZ)", exits)
        self.assertIn("path.insert(path.begin() + i + 1, added.begin(), added.end());", exits)
        self.assertIn("swimPoint.insert(swimPoint.begin() + i + 1, added.size(), false);", exits)

    def test_steep_swim_exit_is_rerouted_off_steep_ground(self):
        steep = body(MOVES, "bool SwimExitClimbTooSteep(", "\n// A full navmesh route")
        self.assertIn("return !ai::PermissivePathWalkable(walk);", steep)
        finder = body(MOVES, "bool FindSteepFreePath(", "\n// A rounded-corner point")
        self.assertIn("BuildNavMeshRoute(bot, start, target, NAV_GROUND | NAV_WATER | NAV_ROAD, out);", finder)
        self.assertNotIn("NAV_GROUND_STEEP", finder)
        route = body(MOVES, "bool BuildNavMeshRoute(", "\nbool ai::PetWaterLiquidRouteCheck(")
        self.assertIn("query->findPath(startRef, endRef, startNearest, endNearest, &filter, polys, &polyCount,", route)
        self.assertIn("query->findStraightPath(startNearest, endNearest, polys, polyCount, straight, nullptr, nullptr,", route)
        dispatch = body(MOVES, "bool MovementAction::DispatchMovement(", "\nbool ai::BotLiquidRead(")
        self.assertIn("if (SwimExitClimbTooSteep(path, swimPoint))", dispatch)
        self.assertIn("if (FindSteepFreePath(bot, target, steepFree))", dispatch)
        self.assertIn("if (!SwimExitClimbTooSteep(steepFree, steepFreeSwim))", dispatch)

    def test_movement_state_broadcasts_swim_and_runs_every_tick(self):
        state = body(MOVES, "void SetBotSwimState(", "\n// Lowers every route point")
        self.assertIn("if (bot->SetSwim(swim))\n        bot->UpdateSpeed(MOVE_SWIM);", state)
        self.assertNotIn("m_movementInfo.AddMovementFlag(MOVEMENTFLAG_SWIMMING)", MOVES)
        self.assertNotIn("m_movementInfo.RemoveMovementFlag(MOVEMENTFLAG_SWIMMING)", MOVES)
        tick = body(MOVES, "void ai::UpdateBotSwimmingState(", "\nvoid MovementAction::UpdateMovementState()")
        self.assertIn("spline.GetId() == lastMove.splineId", tick)
        self.assertIn("SwimLiquidRead(map ? map->GetTerrain() : nullptr, bot->GetPositionX(),", tick)
        self.assertIn("swim = BotSwimPolicy::ShouldSwim(waterRead, level, floorZ, bot->GetCollisionHeight(), bot->IsInWater(),", tick)
        self.assertNotIn("swim = deep || bot->IsInWater()", tick)
        self.assertIn("void UpdateBotSwimmingState(PlayerbotAI* ai, Player* bot);", HEADER)
        self.assertIn("ai::UpdateBotSwimmingState(this, bot);", AI)
        self.assertIn("void MovementAction::UpdateMovementState()\n{\n    ai::UpdateBotSwimmingState(ai, bot);\n}", MOVES)

    def test_water_turns_validate_swim_points_on_the_water_mesh(self):
        point = body(MOVES, "bool PathTurnPointOnMesh(", "\n// Adds subtle natural")
        self.assertIn("SwimWaterAt(terrain, point.x, point.y, point.z, bot->GetCollisionHeight(), level, floorZ)", point)
        self.assertIn("probe.ClosestCorrectPoint(swim ? 1.0f : 0.7f, swim ? 3.0f : 1.2f, bot->GetInstanceId(), swim)", point)
        self.assertIn("point.z = BotSwimPolicy::SwimZ(level, bot->GetCollisionHeight());", point)
        smooth = body(MOVES, "void SmoothGroundPathTurns(", "\nbool MovementAction::isPossible()")
        self.assertNotIn("bot->IsInWater()", smooth)
        self.assertNotIn("MOVEMENTFLAG_SWIMMING", smooth)
        self.assertIn("bool ClosestCorrectPoint(float maxRange, float maxHeight = 5.0f, uint32 instanceId = 0, bool includeWater = false);", WORLDPOS_H)
        query = body(WORLDPOS, "bool WorldPosition::ClosestCorrectPoint(", "\nbool WorldPosition::GetReachableRandomPointOnGround(")
        self.assertIn("uint16 const includeFlags = includeWater ? NAV_WATER : NAV_GROUND;", query)
        self.assertIn("includeWater ? 0 : NAV_WATER", query)

    def test_policy_has_route_leg_split(self):
        self.assertIn("inline RouteLeg FirstRouteLeg(std::vector<bool> const& swimPoint)", POLICY)
        self.assertIn("if (swimPoint[0] != swimPoint[1])", POLICY)
        self.assertIn("if (leg.swim && leg.end + 1 < swimPoint.size())", POLICY)

    def test_pet_water_paths_follow_the_bot_owner_swim_depth(self):
        self.assertIn("void AdjustPetWaterRoute(WorldObject const* source, Movement::PointsArray& path);", PET_SWIM_H)
        pet = body(MOVES, "void ai::AdjustPetWaterRoute(", "\n// The bot's core movement flags")
        self.assertIn("dynamic_cast<Pet const*>(source)", pet)
        self.assertIn("owner->GetSession()->IsBot()", pet)
        self.assertIn("float const ownerHeight = owner->GetCollisionHeight();", pet)
        self.assertIn("float const petHeight = pet->GetCollisionHeight();", pet)
        self.assertIn("SwimWaterAt(terrain, p.x, p.y, p.z, ownerHeight, level, floorZ)", pet)
        self.assertIn("BotSwimPolicy::SwimZ(level, petHeight)", pet)
        self.assertIn("p.z = swimZ;", pet)
        self.assertIn("PathGenerator::SetWaterRouteAdjust(&ai::AdjustPetWaterRoute);", TB_SCRIPTS)
        # WaterRouteAdjust is skipped for a single-water-polygon or shortcut route, so the water lowering also rides
        # the LiquidRouteCheck hook (called for every route; it always returns false, changing no route choice).
        self.assertIn("bool PetWaterLiquidRouteCheck(WorldObject const* source, Movement::PointsArray const& path, bool waterPolys);", PET_SWIM_H)
        self.assertIn("PathGenerator::SetLiquidRouteCheck(&ai::PetWaterLiquidRouteCheck);", TB_SCRIPTS)
        checker = body(MOVES, "bool ai::PetWaterLiquidRouteCheck(", "\n// The bot's core movement flags")
        self.assertIn("if (!source || path.size() < 2 || !dynamic_cast<Pet const*>(source))", checker)
        self.assertIn("Movement::PointsArray& adjusted = const_cast<Movement::PointsArray&>(path);", checker)
        self.assertIn("ai::AdjustPetWaterRoute(source, adjusted);", checker)
        self.assertIn("adjusted.front() = start;\n    return false;", checker)
        # A pet on dry land whose forced-destination shortcut ends in water gets its mesh route rebuilt.
        self.assertIn("if (adjusted.size() == 2)", checker)
        self.assertIn("SwimLiquidRead(terrain, adjusted.back().x, adjusted.back().y, adjusted.back().z,", checker)
        self.assertIn("BuildNavMeshRoute(pet, start, target,", checker)
        self.assertIn("NAV_GROUND | NAV_GROUND_STEEP | NAV_WATER | NAV_MAGMA_SLIME | NAV_ROAD, meshRoute)", checker)
        route = body(MOVES, "bool BuildNavMeshRoute(", "\nbool ai::PetWaterLiquidRouteCheck(")
        self.assertIn("query->findPath(startRef, endRef, startNearest, endNearest, &filter, polys, &polyCount,", route)
        self.assertIn("query->findStraightPath(startNearest, endNearest, polys, polyCount, straight, nullptr, nullptr,", route)

    def test_swim_leg_starts_where_the_water_gets_too_deep(self):
        # The walk leg goes on to where the feet stop reaching the floor; the swim starts there, not yards before on the beach.
        self.assertIn("inline constexpr float kSwimEntryMinWalk = 1.0f;", POLICY)
        entry = body(MOVES, "void AddSwimEntryPoints(Player* bot, std::vector<WorldPosition>& path, std::vector<bool>& swimPoint)",
                     "\n}\n")
        self.assertIn("if (swimPoint[i] || !swimPoint[i + 1])\n            continue;", entry)
        self.assertIn("!BotSwimPolicy::FeetReachFloor(probeLevel, probeFloor, collisionHeight)", entry)
        self.assertIn("if (entryAt < BotSwimPolicy::kSwimEntryMinWalk)\n            continue;", entry)
        # No step before the swim point reads deep water: the limit is in the last step before it, not "no entry".
        self.assertIn("float walkingAt = 0.0f, entryAt = length;", entry)
        self.assertNotIn("if (entryAt < 0.0f)", entry)
        # A little before the limit, at the water surface: on the floor at the limit itself the bot read as deep water and looped.
        self.assertIn("inline constexpr float kSwimEntryMargin = 0.25f;", POLICY)
        self.assertIn("float const entryAlong = std::max(0.0f, walkingAt - BotSwimPolicy::kSwimEntryMargin);", entry)
        self.assertIn("from.getY() + dy * entryAlong / length, level));", entry)
        self.assertNotIn("length - entryAt <", entry)
        self.assertIn("swimPoint.insert(swimPoint.begin() + i + 1, false);", entry)
        dispatch = body(MOVES, "bool MovementAction::DispatchMovement(", "\nbool ai::BotLiquidRead(")
        # Once, on the final route: after the steep-bank check and its replacement route, before the points are launched.
        self.assertEqual(dispatch.count("AddSwimEntryPoints("), 1)
        self.assertIn("    }\n    AddSwimEntryPoints(bot, path, swimPoint);\n    std::vector<G3D::Vector3> pointPath", dispatch)

    def test_tiny_mode_switch_leg_takes_the_next_mode(self):
        # A first segment of a few centimetres that switches walking/swimming launched a spline that ended at once, re-dispatched
        # every tick forever (a bot standing at the depth limit): the bot's point takes the next point's mode before the split.
        self.assertIn("inline constexpr float kSwimMinSwitchLeg = 0.5f;", POLICY)
        dispatch = body(MOVES, "bool MovementAction::DispatchMovement(", "\nbool ai::BotLiquidRead(")
        self.assertIn("if (swimPoint.size() >= 2 && pointPath.size() >= 2 && swimPoint[0] != swimPoint[1] &&\n"
                      "        (pointPath[1] - pointPath[0]).length() < ai::BotSwimPolicy::kSwimMinSwitchLeg)\n"
                      "        swimPoint[0] = swimPoint[1];\n"
                      "    ai::BotSwimPolicy::RouteLeg leg = ai::BotSwimPolicy::FirstRouteLeg(swimPoint);", dispatch)

    def test_speed_change_keeps_the_swim_leg(self):
        # A speed change while a module swim leg flies must not let the core point generator relaunch it through its own
        # pathfinder, which swims on the surface: the bot jumped up and back at each change (taurens every 5 s).
        gen = body(MOVES, "class DispatchedPathPointGenerator : public PointMovementGenerator", "\n};")
        update = body(gen, "bool Update(Unit* owner, uint32 diff) override", "return PointMovementGenerator::Update(owner, diff);")
        self.assertIn("owner->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING) && !owner->movespline->Finalized() &&\n"
                      "            HasFlag(MOVEMENTGENERATOR_FLAG_SPEED_UPDATE_PENDING)", update)
        self.assertIn("RemoveFlag(MOVEMENTGENERATOR_FLAG_SPEED_UPDATE_PENDING);", update)

    def test_swim_exit_chains_the_walk_leg_before_the_shore_stop(self):
        self.assertIn("TRAVEL_SWIM_EXIT_CHAIN_REMAIN_MS = 600", CHAIN_POLICY)
        due = body(TRAVEL, "bool MoveToTravelTargetAction::TravelLegChainDue(", "\nbool MoveToTravelTargetAction::TravelMoveMadeNoProgress()")
        self.assertIn("if (bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING))\n        return ai::SwimExitTailDue(bot, lastMove.splineId);", due)
        self.assertIn("if (bot->IsInWater() || bot->IsUnderWater())\n        return false;", due)
        tail = body(MOVES, "bool ai::SwimExitTailDue(", "\nvoid ai::AdjustPetWaterRoute(")
        self.assertIn("!bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING)", tail)
        self.assertIn("spline.GetId() != ownSplineId", tail)
        self.assertIn("spline.timeRemaining() > TRAVEL_SWIM_EXIT_CHAIN_REMAIN_MS", tail)
        self.assertIn("return !IsDeepSwimWaterAt(bot, WorldPosition(bot->GetMapId(), end.x, end.y, end.z));", tail)
        dispatch = body(MOVES, "bool MovementAction::DispatchMovement(", "\nbool ai::BotLiquidRead(")
        # Only the exit tail of the bot's own swim leg takes over: any other dispatch during a swim is no exit.
        self.assertIn("bool const swimExitChain = ai::SwimExitTailDue(bot, dispatchMove.splineId);", dispatch)
        self.assertNotIn("bool const swimExitChain = bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING)", dispatch)
        # The AI wakes at the swim leg's own speed, just before its exit tail.
        self.assertIn("float const swimTime = legSpeed > 0.1f ? size / legSpeed : size / runSpeed;", dispatch)
        self.assertIn("float const marginTime = static_cast<float>(TRAVEL_SWIM_EXIT_CHAIN_REMAIN_MS) / 1000.0f;", dispatch)
        self.assertIn("if (swimExitChain)\n    {", dispatch)
        self.assertIn("leg.swim = false;\n                leg.end = firstWalk;", dispatch)
        self.assertIn("while (leg.end + 1 < swimPoint.size() && !swimPoint[leg.end + 1])\n                    ++leg.end;", dispatch)
        self.assertIn("if (walkDist <= 4.0f)", dispatch)
        self.assertIn("if (swimExitChain && path.size() >= 2)", dispatch)
        self.assertIn("path.insert(path.begin() + 1, shore);", dispatch)
        self.assertIn("bool IsDeepSwimWaterAt(Player* bot, const WorldPosition& pos);", HEADER)
        self.assertIn("bool ai::IsDeepSwimWaterAt(Player* bot, const WorldPosition& pos)", MOVES)


if __name__ == "__main__":
    unittest.main()
