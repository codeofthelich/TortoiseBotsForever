"""Wiring pin for the wait that counts only steady unread guards and the walker it names.

A pull row's own spawns (CoreStepWorld::PackSpawns) never carried the spawn's own creature_addon path, so a pack walker
that did not hold the row was never named in its cleared note (WaitSpawnDropNotes reads walksPath). The wait_clear
timeout's step-on for a guard the map cannot read is the policy's own clock (Run::waitUnreadMs), and the host half has
no other line to pin here.

Run: python3 -m unittest forever/tools/test_waitunread_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent


class PackSpawnsNamesAWalker(unittest.TestCase):
    def test_the_pull_row_spawns_read_their_waypoint_path(self):
        facts = (ROOT / "forever" / "src" / "host" / "run" / "TbRunFacts.cpp").read_text()
        at = facts.index("bool PackSpawns(")
        body = facts[at:facts.index("bool StandPullOwn(", at)]
        self.assertIn("sObjectMgr->GetCreatureAddon(row.spawnId)", body)
        self.assertIn("fact.walksPath = addon && addon->PathId;", body)

    def test_the_policy_counts_the_steady_unread_time(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        self.assertIn("constexpr std::uint32_t kWaitUnreadSteadyMs = 30000;", policy)
        self.assertIn("r.waitUnreadMs += dt;", policy)
        self.assertIn("if (!readGuard && r.waitUnreadMs >= kWaitUnreadSteadyMs)", policy)


if __name__ == "__main__":
    unittest.main()
