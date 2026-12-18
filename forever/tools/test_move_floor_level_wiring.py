"""Wiring checks for same-level floor height, single-point/chase floor guards, and shaft refusal back-off.

Run: python3 -m unittest forever/tools/test_move_floor_level_wiring.py
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
MOVE = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
WORLD_POS = (ROOT / "ai/playerbot/WorldPosition.cpp").read_text()
FORMATIONS = (ROOT / "ai/playerbot/strategy/values/Formations.cpp").read_text()
STANCES = (ROOT / "ai/playerbot/strategy/values/Stances.cpp").read_text()
FLEE = (ROOT / "ai/playerbot/FleeManager.cpp").read_text()
LAST_MOVE = (ROOT / "ai/playerbot/strategy/values/LastMovementValue.h").read_text()
WAIT_FOR_ATTACK = (ROOT / "ai/playerbot/strategy/actions/WaitForAttackAction.cpp").read_text()
HUNTER = (ROOT / "ai/playerbot/strategy/hunter/HunterActions.cpp").read_text()
ROGUE = (ROOT / "ai/playerbot/strategy/rogue/RogueActions.h").read_text()
DRUID = (ROOT / "ai/playerbot/strategy/druid/DruidActions.h").read_text()
POSITION = (ROOT / "ai/playerbot/strategy/actions/PositionAction.cpp").read_text()
AOE = (ROOT / "ai/playerbot/strategy/values/AoeValues.cpp").read_text()
REACH = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.h").read_text()


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class MoveFloorLevelWiringTest(unittest.TestCase):
    def test_single_point_and_land_walk_share_shaft_and_floor_guards(self):
        land = body(MOVE, "bool MovementAction::LaunchLandWalk(")
        self.assertIn("ai::FirstShaftIndex(path.size(),", land)
        self.assertIn("ai::FirstAirborneIndex(path.size(),", land)
        self.assertIn("lastMove.shaftRefusal = ai::ShaftRefusalFor(", land)
        self.assertIn("if (navZ - p.z > kMaxWaypointDrop ||", land)
        self.assertIn("ai::MagmaAtMoveZ(bot, p.x, p.y, p.z).moveInMagma", land)

        dispatch = body(MOVE, "bool MovementAction::DispatchMovement(")
        single = dispatch[:dispatch.index("bool const hazardRewrote =")]
        self.assertIn("!generatePath && !bot->IsFlying()", single)
        self.assertIn("ai::SegmentIsShaft(", single)
        self.assertIn("dispatchMove.shaftRefusal = ai::ShaftRefusalFor(", single)
        self.assertIn("navmeshPointCount", dispatch)
        self.assertIn("dispatchMove.movePathType & (ai::kPathTypeNormal | ai::kPathTypeIncomplete)", dispatch)
        self.assertIn("ai::FirstShaftIndex(path.size(),", dispatch)

        resolve = body(MOVE, "TravelPath MovementAction::ResolveMovePath(")
        self.assertIn("cachedMovePathType", resolve)
        self.assertIn("WorldPosition::LastPathStepType() = lastMove.cachedMovePathType;", resolve)
        self.assertIn("cachedMovePathType", LAST_MOVE)

    def test_shaft_refusal_backs_off_in_moveto2_and_persists_across_clear(self):
        self.assertIn("ShaftRefusal shaftRefusal;", LAST_MOVE)
        clear_fn = body(LAST_MOVE, "        void clear()", "\n        }")
        self.assertNotIn("shaftRefusal", clear_fn)

        mto2 = body(MOVE, "bool MovementAction::MoveTo2(")
        self.assertIn("ai::ShaftRefusalActive(lastMove.shaftRefusal,", mto2)
        self.assertLess(mto2.index("ai::ShaftRefusalActive("), mto2.index("DispatchMovement("))
        self.assertIn("lastMove.shaftRefusal = ai::ShaftRefusalFor(endPos.GetMapId()", mto2)

    def test_chase_and_follow_guard_against_floor_sink(self):
        chase = body(MOVE, "bool MovementAction::ChaseTo(")
        self.assertIn("SameLevelFloorHeight(bot->GetMap(), endPoint.x, endPoint.y, endPoint.z,", chase)
        self.assertIn("chaseFloorExempt", chase)
        self.assertIn("bool endValid =", chase)
        self.assertIn("bool holdForHazard =", chase)
        self.assertIn("ai::FirstShaftIndex(path.size(),", chase)
        self.assertNotIn("ai::FirstAirborneIndex(", chase)
        self.assertIn("obj->GetPositionZ() - clampedTargetZ > kMaxWaypointDrop", chase)
        self.assertIn("obj->GetNearPoint(bot, destX, destY, destZ, distance, obj->ToAbsoluteAngle(angle));", chase)

        follow = body(MOVE, "bool MovementAction::Follow(Unit* target, float distance, float angle)")
        self.assertIn("SameLevelFloorHeight(bot->GetMap(), outFx, outFy, target->GetPositionZ(),", follow)
        self.assertIn("target->GetPositionZ() - outClampedZ > kMaxWaypointDrop", follow)
        self.assertIn("altOffsets", follow)

    def test_destination_callers_use_same_level_floor_height(self):
        for fn_sig in (
            "bool MovementAction::MoveNear(uint32 mapId,",
            "bool MovementAction::MoveNear(WorldObject* target,",
            "bool MovementAction::HoldChaseOutOfMagma(",
            "bool MovementAction::HoldMeleeChaseOutOfMagma(",
            "bool MovementAction::HoldOutsideKeepout(",
            "bool MovementAction::FleeStepAway(",
            "bool AvoidAoeAction::StrafeToSafety(",
            "bool SetBehindTargetAction::Execute(",
            "bool RearFlankAction::Execute(",
            "bool TankFaceAwayAction::Execute(",
            "bool MoveOutOfCollisionAction::Execute(",
            "bool AvoidEliteAction::Execute(",
        ):
            with self.subTest(fn=fn_sig):
                fn = body(MOVE, fn_sig)
                self.assertTrue(
                    "SameLevelFloorHeight(" in fn or "FloorHeightOnSameLevel(" in fn,
                    fn_sig,
                )

        random_pt = body(WORLD_POS, "bool WorldPosition::GetReachableRandomPointOnGround(")
        self.assertIn("ResolveSameLevelFloorHeight(", random_pt)
        self.assertIn("ai::FloorHeightOnSameLevel(", FLEE)
        self.assertIn("ai::FloorMaxStepForDistance(", FLEE)
        self.assertIn("ClosestCorrectPoint(3.0f, allowedStep, bot->GetInstanceId())", FLEE)
        flee_step = body(MOVE, "bool MovementAction::FleeStepAway(")
        self.assertIn("ai::FloorMaxStepForDistance(distance)", flee_step)
        self.assertIn("ResolveFloorHeightAtLevel(", STANCES)
        self.assertIn("floorExempt", STANCES)
        self.assertIn("ai::FloorClampWithinStep(", FORMATIONS)
        self.assertIn("ai::kFloorStepUpMaxYd", FORMATIONS)
        self.assertIn("ResolveFloorHeight(", WAIT_FOR_ATTACK)
        self.assertIn("ResolveFloorHeight(", HUNTER)
        self.assertIn("ResolveFloorHeight(", ROGUE)
        self.assertIn("ResolveFloorHeight(", DRUID)
        self.assertIn("ai::FloorHeightOnSameLevel(", POSITION)
        self.assertIn("z = returnPos.z;", POSITION)
        self.assertIn("ai::FloorHeightOnSameLevel(", AOE)
        self.assertIn("return WorldPosition();", AOE[AOE.index("WorldPosition AoePositionValue::Calculate()"):])
        self.assertIn("firingPosition.ResolveFloorHeight(", REACH)


if __name__ == "__main__":
    unittest.main()
