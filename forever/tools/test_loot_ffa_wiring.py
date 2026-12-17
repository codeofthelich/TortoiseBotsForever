#!/usr/bin/env python3
"""Wiring pin for AiPlayerbot.DungeonRunLootFfa on ForeverCore.

ForeverCore snapshots the group's loot method on corpse creation, so switching a group to free-for-all mid-step
cannot change an existing corpse's round-robin entitlement. The detour must stay disabled on ForeverCore while any
saved restore guard stays hardened:

  * ApplyConfig forces f.lootFfaOn = false;
  * the host ReadConfig never reads sPlayerbotAIConfig.dungeonRunLootFfa;
  * the run-knob table marks DungeonRunLootFfa as ported-other;
  * the tick loot-method gate and task act gate enforce group loot / need-before-greed without an FFA bypass.

Run: python3 -m unittest forever/tools/test_loot_ffa_wiring.py
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
FACTS = (ROOT / "forever" / "src" / "host" / "run" / "TbRunFacts.cpp").read_text()
PURE = (ROOT / "forever" / "src" / "host" / "run" / "TbRunFactsPure.h").read_text()
RUNCPP = (ROOT / "forever" / "src" / "host" / "run" / "TbRun.cpp").read_text()
TASKS = (ROOT / "forever" / "src" / "host" / "run" / "TbRunTasks.cpp").read_text()
KNOBS = (ROOT / "forever" / "data" / "run-knobs-139.tsv").read_text()


class LootFfaWiring(unittest.TestCase):
    def test_config_forces_loot_ffa_off_on_forever(self):
        self.assertIn("f.lootFfaOn = false;", PURE)
        self.assertNotIn("f.lootFfaOn = c.lootFfa;", PURE)

    def test_host_does_not_read_the_config_member(self):
        self.assertNotIn("dungeonRunLootFfa", FACTS)

    def test_knob_table_marks_it_ported_other(self):
        row = [line for line in KNOBS.splitlines() if line.startswith("DungeonRunLootFfa\t")]
        self.assertEqual(len(row), 1)
        cols = row[0].split("\t")
        self.assertEqual(cols[2], "ported-other")

    def test_the_tick_and_task_gates_never_bypass_group_or_nbg_under_ffa(self):
        self.assertNotIn("lootFfaDetour", RUNCPP)
        self.assertNotIn("ffaDetour", TASKS)
        self.assertIn("RunLootMethodOk(facts.lootMethod, methodWhy)", RUNCPP)
        self.assertIn("RunLootMethodOk(PolicyLootMethod(uint32(group->GetLootMethod())), why)", TASKS)

    def test_the_host_restores_the_saved_method_and_threshold_on_pause_stop_end_and_start(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        self.assertIn("r.lootRestoreThreshold = f.lootThreshold;", policy)
        self.assertIn("r.lootRestoreGroup = f.lootGroupGuid;", policy)
        self.assertIn("f.lootGroupGuid = GuidKeyCompat(leadGroup->GetGUID());", FACTS)
        self.assertIn('order += " " + std::to_string(r.lootRestoreThreshold);', policy)
        self.assertIn("DungeonRun::LootRestoreOrder(rec.run)", TASKS)
        self.assertIn("SetLootMethodForParty(leader ? leader : commander, commander, bots, parsed.task)", TASKS)
        self.assertIn("rec.run.lootFfaLive = false;", TASKS)
        self.assertIn("rec.run.lootRestoreGroup = 0;", TASKS)
        self.assertIn("run.state == State::Paused && run.lootFfaLive", RUNCPP)
        self.assertGreaterEqual(RUNCPP.count("tasks::RestoreLootMethod(rec, nowMs);"), 3)
        self.assertEqual(RUNCPP.count("stale && stale->run.lootFfaLive"), 2)
        self.assertIn("tasks::RestoreLootMethod(*stale, nowMs);", RUNCPP)

    def test_restore_never_overwrites_another_group_or_a_changed_method_and_throttles_refusals(self):
        self.assertIn("JudgeLootRestore(", TASKS)
        self.assertIn("LootRestoreLogDue(clock, rec.lootRestoreRefusedLogMs)", TASKS)
        start = TASKS.index("bool RestoreLootMethod(RunRec& rec, uint32 nowMs)")
        end = TASKS.index("// ====", start)
        body = TASKS[start:end]
        self.assertLess(body.index("JudgeLootRestore"), body.index("SetLootMethodForParty"))
        self.assertIn("LootRestoreCheck::ClearDrop", body)
        self.assertIn("rec.run.lootFfaLive = false;", body)


if __name__ == "__main__":
    unittest.main()
