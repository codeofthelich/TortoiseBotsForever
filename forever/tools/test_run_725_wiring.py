"""Wiring pins for TBF #725: a boss row for a pooled boss sees every pool spawn.

A boss step's instance search used to read only the spawn ids of its own unit rows, so the three other rows of a
pooled boss (one alive per reset) were never observed, and a dead-and-gone non-own spawn was ignored. The pins
here prove the glue no standalone test can run: the spawn index carries every plan step's entry, the boss search
asks that index for every spawn of the entry on the run's map and difficulty, and a dead-and-gone non-own spawn
reaches the facts.

`forever/tools/test_run_facts.cpp` proves the pure rule (the pool cases) and `tools/test_dungeon_run_policy.cpp`
proves the policy ends the step.

Run: python3 -m unittest forever/tools/test_run_725_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SRC = ROOT / "forever" / "src"


def text(rel):
    return (SRC / rel).read_text()


def block(source, marker, end_marker):
    start = source.index(marker)
    end = source.index(end_marker, start)
    return source[start:end]


class PooledBossRows(unittest.TestCase):
    def test_the_spawn_index_carries_the_plan_steps_entries(self):
        units = text("host/run/TbPlanUnits.cpp")
        build = block(units, "SpawnIndex BuildSpawnIndex(", "// Every indexed spawn of `entry`")
        self.assertIn("for (ai::DungeonPlan const* plan : plans.All())", build)
        self.assertIn("for (ai::PlanStep const& step : plan->steps)", build)
        self.assertIn("if (step.entry)", build)
        self.assertIn("wanted.insert(step.entry);", build)
        # Both loads build the index with the plan table they validate against, and a reload also keeps the entries of the plan snapshots the runs in
        # progress still hold (the boot load has none), so a boss step the edit drops stays indexed for the run that still searches it.
        self.assertIn("BuildSpawnIndex(staged->units.store, next, keepEntries)", units)
        self.assertIn("BuildSpawnIndex(staged.units.store, plans, {})", units)

    def test_the_boss_search_reads_the_entry_index_not_the_steps_rows(self):
        facts = text("host/run/TbRunFacts.cpp")
        boss = block(facts, "bool BossSpawns(ai::PlanStep const& step", "void HopCandidates(")
        self.assertIn("SpawnsOfEntryOnMap(_c.map, step.entry)", boss)
        self.assertIn("spawn.spawnId == spawns.own", boss)
        self.assertIn("SpawnsOfStep(_c, step)", boss)
        # The old source of the list (the step's own unit rows) is gone.
        self.assertNotIn("spawns.all", boss)

    def test_the_entry_index_filters_by_map_and_difficulty(self):
        units = text("host/run/TbPlanUnits.cpp")
        helper = block(units, "void AppendSpawnsOfEntry(", "// Reads the table through the schema guard")
        self.assertIn("IndexKey(map->GetId(), entry)", helper)
        self.assertIn("map->GetDifficultyID()", helper)
        self.assertIn("spawn.difficulties", helper)
        check = block(units, "std::shared_ptr<PlanCheck const> CheckPlanOnMap(", "std::vector<SpawnRef> SpawnsOfEntryOnMap(")
        self.assertIn("AppendSpawnsOfEntry(index, map, entry, list)", check)
        lookup = block(units, "std::vector<SpawnRef> SpawnsOfEntryOnMap(", "void FillUnitReloadHost(")
        self.assertIn("AppendSpawnsOfEntry(InstalledIndex(), map, entry, out)", lookup)

    def test_a_dead_and_gone_non_own_spawn_is_read(self):
        pure = text("host/run/TbRunFactsPure.h")
        search = block(pure, "inline void ReadBossSearch(", "// ---- paths ----")
        gone = block(search, "if (!s.loaded)\n        {", "if (s.alive)")
        self.assertIn("f.bossSearchOwnDead = true;", gone)
        self.assertIn("f.bossSearchDead = true;", gone)
        self.assertIn("else\n                f.bossSearchDead = true;", gone)


if __name__ == "__main__":
    unittest.main()
