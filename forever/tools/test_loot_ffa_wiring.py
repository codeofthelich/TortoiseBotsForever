#!/usr/bin/env python3
"""Wiring pin for AiPlayerbot.DungeonRunLootFfa on ForeverCore.

The run leader's loot step has a free-for-all detour (runtime/DungeonRunPolicy.h LootFfaStep) that switches the
party to ffa when a loot order is refused on the loot rules. The Forever facts glue must copy the key into
Facts::lootFfaOn (default 0), and the glue's loot-method gates must let that detour run and then restore the
method. The policy table (tools/test_dungeon_run_policy.cpp) proves the detour rules; these checks pin the glue:

  * the config struct carries a lootFfa flag and ApplyConfig copies it to f.lootFfaOn (never forced off);
  * the host ReadConfig reads sPlayerbotAIConfig.dungeonRunLootFfa;
  * the run-knob table lists the key as read at the host read;
  * the tick loot-method gate and the task act gate allow ffa only while the run's detour is live.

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
    def test_config_carries_and_applies_loot_ffa(self):
        self.assertRegex(PURE, r"bool lootFfa = false;")
        self.assertIn("f.lootFfaOn = c.lootFfa;", PURE)
        self.assertNotIn("f.lootFfaOn = false;", PURE)

    def test_host_reads_the_config_member(self):
        self.assertIn("c.lootFfa = sPlayerbotAIConfig.dungeonRunLootFfa;", FACTS)

    def test_knob_table_marks_it_read_at_the_host_read(self):
        row = [line for line in KNOBS.splitlines() if line.startswith("DungeonRunLootFfa\t")]
        self.assertEqual(len(row), 1)
        cols = row[0].split("\t")
        self.assertEqual(cols[2], "read")
        m = re.fullmatch(r"(.+):(\d+)", cols[3])
        self.assertIsNotNone(m, cols[3])
        lines = (ROOT / m.group(1)).read_text().splitlines()
        self.assertIn("dungeonRunLootFfa", lines[int(m.group(2)) - 1])

    def test_the_tick_and_task_gates_allow_ffa_only_for_the_live_detour(self):
        self.assertIn("facts.lootFfaOn && run.lootFfaLive && facts.lootMethod", RUNCPP)
        self.assertIn("kLootFfa", RUNCPP)
        self.assertIn("ffaDetour && PolicyLootMethod(uint32(group->GetLootMethod())) == RC::kLootFfa", TASKS)
        self.assertIn("runRec && runRec->run.lootFfaLive", TASKS)
        # the normal gate and its wiring tokens stay
        self.assertIn("RunLootMethodOk(facts.lootMethod, methodWhy)", RUNCPP)
        self.assertIn("RunLootMethodOk(PolicyLootMethod(uint32(group->GetLootMethod())), why)", TASKS)

    def test_the_host_restores_the_saved_method_and_threshold_on_pause_stop_end_and_start(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        self.assertIn("r.lootRestoreThreshold = f.lootThreshold;", policy)
        self.assertIn('order += " " + std::to_string(r.lootRestoreThreshold);', policy)
        self.assertIn("DungeonRun::LootRestoreOrder(rec.run)", TASKS)
        self.assertIn("SetLootMethodForParty(leader ? leader : commander, commander, bots, parsed.task)", TASKS)
        self.assertIn("rec.run.lootFfaLive = false;", TASKS)
        self.assertIn("run.state == State::Paused && run.lootFfaLive", RUNCPP)
        self.assertGreaterEqual(RUNCPP.count("tasks::RestoreLootMethod(rec, nowMs);"), 3)
        self.assertEqual(RUNCPP.count("stale && stale->run.lootFfaLive"), 2)
        self.assertIn("tasks::RestoreLootMethod(*stale, nowMs);", RUNCPP)

    def test_restore_never_overwrites_a_method_changed_since_the_detour_and_throttles_refusals(self):
        self.assertIn("LootRestoreStillFfa(int(group->GetLootMethod()))", TASKS)
        self.assertIn("LootRestoreLogDue(clock, rec.lootRestoreRefusedLogMs)", TASKS)
        start = TASKS.index("bool RestoreLootMethod(RunRec& rec, uint32 nowMs)")
        end = TASKS.index("// ====", start)
        body = TASKS[start:end]
        self.assertLess(body.index("LootRestoreStillFfa"), body.index("SetLootMethodForParty"))
        self.assertIn("rec.run.lootFfaLive = false;", body)


if __name__ == "__main__":
    unittest.main()
