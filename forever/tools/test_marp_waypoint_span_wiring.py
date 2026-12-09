"""Wiring pins for #1043 (Maraudon marp-139): a creature whose waypoint path never moves is no patroller.

runtime/DungeonRunPolicy.h proves the rule (WaypointPathWalks: some node at least kPatrolMinSpanYd from the first) in
tools/test_dungeon_run_policy.cpp (TestWaypointPathWalks), and TestPatrolStandPullStandingWaypointSpawnPullsPlain proves
the stand pull's answer (the "walk no patrol" note and the plain pull, never the patrol wait). The pins here prove the
ForeverCore glue no standalone test can run:

  * no patrol read takes a plain WAYPOINT movement for a patroller any more (all four ownWaypoint reads and all four
    formation-leader reads go through one helper);
  * the helper keeps today's answer for a path it cannot read (no path id, no path, fewer than two nodes);
  * the helper asks the policy's WaypointPathWalks for the span.

Run: python3 -m unittest forever/tools/test_marp_waypoint_span_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent


def repo(rel):
    return (ROOT / rel).read_text()


def block(source, marker, end_marker):
    start = source.index(marker)
    end = source.index(end_marker, start)
    return source[start:end]


class WaypointSpanGlue(unittest.TestCase):
    def setUp(self):
        self.glue = repo("forever/src/host/run/TbRunFacts.cpp")

    def test_every_patrol_read_goes_through_the_helper(self):
        self.assertNotIn("ownWaypoint = creature->GetDefaultMovementType()", self.glue)
        self.assertNotIn("== WAYPOINT_MOTION_TYPE", self.glue)
        # the four own reads: ObserveCreature, wait_clear's scan, the stand pull's units, the other patrols' scan
        self.assertEqual(self.glue.count("o.ownWaypoint = WalksWaypointPath(creature);"), 4)
        # ... and the four formation-leader reads next to them, plus the lap read's pair
        self.assertEqual(self.glue.count("WalksWaypointPath(leader)"), 5)

    def test_the_lap_read_uses_the_helper(self):
        lap = block(self.glue, "std::uint32_t PatrolLapMs(RunState* state, Creature* creature)", "// Once per spawn per run")
        self.assertIn("!WalksWaypointPath(creature)", lap)
        self.assertIn("!WalksWaypointPath(leader)", lap)
        self.assertNotIn("WAYPOINT_MOTION_TYPE", lap)

    def test_the_helper_asks_the_policy_for_the_span(self):
        helper = block(self.glue, "bool WalksWaypointPath(Creature* creature)\n{", "// A listed patroller's lap")
        self.assertIn("GetDefaultMovementType() != WAYPOINT_MOTION_TYPE", helper)
        self.assertIn("WalkedPathId(creature->GetSpawnId(), creature->GetEntry(), creature)", helper)
        self.assertIn("sWaypointMgr->GetPath(pathId)", helper)
        # an unreadable path keeps today's answer: a WAYPOINT creature is a patrol
        self.assertIn("path->Nodes.size() < 2", helper)
        self.assertIn("return true;", helper)
        self.assertIn("DungeonRun::WaypointPathWalks(nodes)", helper)

    def test_the_policy_helper_is_a_span_check(self):
        policy = repo("runtime/DungeonRunPolicy.h")
        span = block(policy, "constexpr float kPatrolMinSpanYd", "// A pause a script adds at a waypoint")
        self.assertIn("kPatrolMinSpanYd = 0.5f", span)
        self.assertIn("nodes.size() < 2", span)
        self.assertIn("ai::PlanDistance(nodes[0].x, nodes[0].y, nodes[0].z, nodes[i].x, nodes[i].y, nodes[i].z)", span)
        self.assertIn("kPatrolMinSpanYd)", span)


if __name__ == "__main__":
    unittest.main()
