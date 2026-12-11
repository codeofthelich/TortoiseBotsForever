"""Wiring pins for #1152: a stored route leg whose points hang in the air is never flown, and never retried forever.

When the navmesh cannot reach a stored leg's end, the route replay keeps the stored points (a straight line). A bad
travel point thousands of yards above the ground (z 17478 over Northshire) then lifted pool bots into the sky until the
stuck teleport. The fallback checks every stored point past the head, in path order, against the ground or water under
it and walks only the grounded prefix before the first floating point instead of flying it. A map with no static
surface under a point answers INVALID_HEIGHT: that is a missing sample, not ground far below, so a taxi-landed bot
standing on Rut'theran's dock (z 26, surface -200000) is not refused every tick.

The refusal also had no way out when the stored point floated right ahead: the travel action's mesh-hop rescue reset the
move-retry budget on every hop, so the 6-fail drop never fired (Rageie, 1781 refusals in 17 min). A repeated hop to the
same corrected point is now no step.

Run: python3 -m unittest forever/tools/test_1152_stored_leg_air_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
MOVE = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
POLICY = (ROOT / "ai/playerbot/RouteReplayPolicy.h").read_text()
REPICK = (ROOT / "ai/playerbot/TravelRepickPolicy.h").read_text()
TRAVEL = (ROOT / "ai/playerbot/strategy/actions/MoveToTravelTargetAction.cpp").read_text()
TRAVEL_H = (ROOT / "ai/playerbot/strategy/actions/MoveToTravelTargetAction.h").read_text()


class StoredLegAirGuard(unittest.TestCase):
    def test_air_helper_skips_missing_surface_and_checks_navmesh_floor(self):
        start = MOVE.index("static bool DispatchPointAirborne(")
        helper = MOVE[start:MOVE.index("static bool ReplayStoredLeg(", start)]
        self.assertIn("map->GetWaterOrGroundLevel(bot->GetPhaseShift()", helper)
        self.assertIn("ai::StoredLegHangsInTheAir(pos.getZ(), surface)", helper)
        self.assertIn("ai::DispatchPointHangsInTheAir(", helper)
        # Missing static sample (INVALID_HEIGHT) is no evidence of air.
        self.assertNotIn("surface <= INVALID_HEIGHT", helper)

    def test_single_point_branch_refuses_air_before_launch(self):
        start = MOVE.index("if (singlePointMove)")
        branch = MOVE[start:MOVE.index("bool const hazardRewrote =", start)]
        air_idx = branch.index("DispatchPointAirborne(bot, movePosition,")
        self.assertLess(air_idx, branch.index("mm.MovePoint("))
        self.assertLess(air_idx, branch.index("WalkChecked("))
        self.assertIn("dispatchMove.moveFailReason = MOVE_FAIL_INVALID_DEST;", branch)

    def test_multi_point_guard_runs_after_replay_for_all_branches(self):
        start = MOVE.index("if (ReplayStoredLeg(bot, botPos, path, replayedGoal, replayPath))")
        section = MOVE[start:MOVE.index("route replay kept the stored leg", start)]
        self.assertIn("ai::FirstAirborneIndex(path.size(),", section)
        self.assertIn("DispatchPointAirborne(bot, path[i], surface)", section)
        self.assertIn("path.resize(airAt);", section)
        self.assertIn("if (path.size() < 2)", section)
        self.assertIn("replayLog.moveFailReason = MOVE_FAIL_INVALID_DEST;", section)
        self.assertIn("return false;", section)

    def test_stair_restore_never_restores_airborne_z(self):
        start = MOVE.index("bool const stairAirborne =")
        snippet = MOVE[start:start + 450]
        self.assertIn("ai::StoredLegHangsInTheAir(navmeshZ, clampedZ)", snippet)
        self.assertIn("DispatchPointAirborne(", snippet)
        self.assertIn("!stairAirborne && ai::KeepStairNavmeshZ(", snippet)

    def test_non_detailed_teleport_refuses_airborne_destination(self):
        start = MOVE.index("WorldPosition teleportPosition = movePath.GetBack();")
        snippet = MOVE[start:MOVE.index("bot->TeleportTo(teleportPosition.GetMapId()", start)]
        self.assertIn("!DispatchPointAirborne(bot, teleportPosition,", snippet)

    def test_the_limit_and_verdict_are_policy(self):
        self.assertIn("constexpr float kStoredLegMaxAirYd = 15.0f;", POLICY)
        self.assertIn("inline bool StoredLegHangsInTheAir(float pointZ, float surfaceZ)", POLICY)
        self.assertIn("inline bool DispatchPointHangsInTheAir(", POLICY)
        self.assertIn("std::size_t FirstAirborneIndex(std::size_t pointCount, Airborne&& airborne)", POLICY)
        self.assertIn("for (std::size_t i = 1; i < pointCount; ++i)", POLICY)
        self.assertIn("if (surfaceZ <= -100000.0f)\n            return false;", POLICY)
        self.assertNotIn("static constexpr float kStoredLegMaxAirYd", MOVE)

    def test_airborne_bot_bypasses_watched_rescue_block(self):
        start = TRAVEL.index("bool MoveToTravelTargetAction::TryRescueStuckTravel(")
        fn = TRAVEL[start:TRAVEL.index("bot->TeleportTo(landing.GetMapId()", start)]
        self.assertIn("ai::StuckTravelRescueWatched(watched, botAirborne)", fn)
        self.assertIn("ai::DispatchPointHangsInTheAir(", fn)


class RepeatedMeshHopGuard(unittest.TestCase):
    def test_the_hop_is_checked_before_the_teleport(self):
        start = TRAVEL.index("if (!onMesh.ClosestCorrectPoint(2.0f, 3.0f")
        hop = TRAVEL[start:TRAVEL.index("bot->TeleportTo(", start)]
        self.assertIn("ai::MeshHopRepeats(lastHopX, lastHopY, lastHopZ, lastHopAt,", hop)
        self.assertIn("return false;", hop)

    def test_a_successful_hop_is_remembered(self):
        self.assertIn("WorldPosition hop = botPos;", TRAVEL)
        self.assertIn("lastHopX = hop.getX();", TRAVEL)
        self.assertIn("lastHopAt = now;", TRAVEL)
        self.assertIn("time_t lastHopAt = 0;", TRAVEL_H)
        self.assertIn("constexpr time_t kMeshHopRepeatSeconds = 60;", REPICK)


if __name__ == "__main__":
    unittest.main()
