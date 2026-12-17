"""Wiring checks for issue #1271: bots must not walk through walls or floors.

Covers the three remaining movement paths:
  * the open-world follow step probes the floor along the straight segment and
    walks to that ground height instead of the bot's own Z;
  * the catch-up teleport lands on a known floor near the master, clear of
    geometry, instead of blindly on the master's coordinates;
  * a body pull only chases on its own floor: another floor is walked by a
    complete navmesh path or refused, never straight-lined across the floor.

Run: python3 -m unittest forever/tools/test_1271_movement_wiring.py
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FOLLOW = (ROOT / "ai/playerbot/strategy/actions/FollowActions.cpp").read_text()
REACH = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.h").read_text()
TBOTMGR = (ROOT / "forever/src/TbBotMgr.cpp").read_text()


class OpenFollowStepWiringTest(unittest.TestCase):
    def test_open_step_probes_floor_along_the_segment(self):
        at = FOLLOW.index("bool FollowAction::RescueStalledOpenFollow(")
        end = FOLLOW.index("bool FollowAction::UseHoldBeforePacks(", at)
        step = FOLLOW[at:end]
        self.assertIn("ai::OpenFollowStepLineZ(", step)
        self.assertIn("ai::OpenFollowStepSampleOk(", step)
        self.assertIn("FollowGroundHeight(map, x, y, lineZ + 0.5f)", step)
        self.assertIn("ai::kOpenFollowStepSampleYd", step)
        self.assertIn("MovePoint(bot->GetMapId(), step.x, step.y, stepGroundZ,", step)
        self.assertNotIn("step.y, bot->GetPositionZ()", step)


class CatchUpLandingWiringTest(unittest.TestCase):
    def test_catch_up_validates_a_floor_landing_beside_the_master(self):
        start = TBOTMGR.index("if (wanted && reason.empty())")
        end = TBOTMGR.index("\n        if (wanted)", start)
        block = TBOTMGR[start:end]
        self.assertIn("tbhost::catchup::CatchUpLandingOffsetAt(", block)
        self.assertIn("tbhost::catchup::CatchUpLandingOk(", block)
        self.assertIn("Trinity::IsValidMapCoord(x, y)", block)
        self.assertIn("masterMapPtr->GetHeight(", block)
        self.assertIn("IsInLineOfSightCompat(masterMapPtr", block)
        # No floor beside the master (swimming, a boat): the master's own spot, as before; never a blocked catch-up.
        self.assertIn("if (!foundLanding)\n                    landing = master->GetWorldLocation();", block)
        self.assertIn("me->TeleportTo(landing)", block)
        self.assertNotIn("me->TeleportTo(master->GetWorldLocation())", block)


class BodyPullFloorWiringTest(unittest.TestCase):
    def move_into_range(self):
        at = REACH.index("class ReachPullAction")
        start = REACH.index("bool MoveIntoRange(Unit* target, float distance) override", at)
        end = REACH.index("\n    };", start)
        return REACH[start:end]

    def test_body_pull_checks_floor_and_complete_path(self):
        self.assertIn("playerbot/policy/pull/PullReachPolicy.h", REACH)
        move = self.move_into_range()
        self.assertIn("ai::BodyPullSameFloor(", move)
        self.assertIn("ai::ChooseBodyPullApproach(", move)
        self.assertIn("targetGround.getPathStepFrom(WorldPosition(bot), bot, true)", move)
        self.assertIn("ai::BodyPullApproach::WalkPath", move)
        self.assertIn("ai::BodyPullApproach::Refuse", move)
        self.assertIn("Cannot reach ", move)
        self.assertLess(move.index("ChooseBodyPullApproach"), move.index("ChaseTo("))


if __name__ == "__main__":
    unittest.main()
