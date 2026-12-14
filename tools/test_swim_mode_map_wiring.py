"""TBF #1032: the swim mode follows a map's swim-flagged plan rows, not the bare AiPlayerbot.DungeonRunSwim knob.

The live Blackfathom Deeps run of 12-07 ran with the knob at its default 0: the flagged move at step 17 met the dry liquid rule
and the breath watch was off. Every site that decided "swim mode on" now asks ai::DungeonRunSwimOn(mapId) (the knob, or the map's
plan carries a row flagged kPlanFlagSwimOk); the pure halves are in tools/test_dungeon_run_policy.cpp
(TestSwimFlaggedRowTurnsTheSwimModeOnWithTheKnobOff, TestSwimMapsArePublishedAsAnAtomicSnapshot). Run:
python3 tools/test_swim_mode_map_wiring.py
"""
import os
import re
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(path):
    with open(os.path.join(ROOT, path), encoding="utf-8") as fh:
        return fh.read()


KNOB = "sPlayerbotAIConfig.dungeonRunSwim"


class SwimModeMapWiring(unittest.TestCase):
    def test_the_only_bare_knob_reads_are_the_mode_itself(self):
        allowed = {
            "ai/playerbot/DungeonPlanMgr.cpp",             # DungeonRunSwimOn
            "forever/src/host/run/TbRunFacts.cpp",         # ReadConfig: the knob, ORed with the plan map after ApplyConfig
        }
        found = set()
        for base in ("ai", "forever/src", "runtime"):
            for dirpath, _dirs, files in os.walk(os.path.join(ROOT, base)):
                for name in files:
                    if name.endswith((".cpp", ".h")):
                        rel = os.path.relpath(os.path.join(dirpath, name), ROOT)
                        text = read(rel)
                        # the config's own load and declaration
                        if rel.startswith("ai/playerbot/PlayerbotAIConfig"):
                            continue
                        if KNOB in text:
                            found.add(rel)
        self.assertEqual(found - allowed, set(), "a swim site reads the bare knob: use ai::DungeonRunSwimOn(mapId)")
        for rel in allowed:
            self.assertIn(KNOB, read(rel))

    def test_swim_order_takes_the_flagged_map(self):
        body = read("forever/src/host/run/TbRunOrders.cpp")
        m = re.search(r"bool SwimOrder\(Party const& ctx\)\s*\{(.*?)\n\}", body, re.S)
        self.assertIsNotNone(m)
        fn = m.group(1)
        self.assertIn("ai::DungeonRunSwimOn(ctx.runRec->run.plan->map)", fn)
        self.assertIn("DungeonRun::MoveMaySwim(ctx.fromRun, liveStep, swimOn)", fn)

    def test_the_facts_swim_follows_the_plan_map(self):
        body = read("forever/src/host/run/TbRunFacts.cpp")
        self.assertIn("f.swim = ai::DungeonRunSwimOn(rec.run.plan->map);", body)

    def test_the_table_marks_swim_maps_at_the_seal(self):
        body = read("ai/playerbot/DungeonPlanPolicy.h")
        self.assertIn("swimMaps_.insert(entry.second.map);", body)
        self.assertIn("return Sealed() && swimMaps_.count(map) != 0;", body)
        mgr = read("ai/playerbot/DungeonPlanMgr.cpp")
        # The map-thread entry reads the published accepted snapshot only: a plan reload on the world thread swaps the
        # table with no lock, so any table read there is a data race.
        self.assertIn("return PublishedSwimModeOn(sPlayerbotAIConfig.dungeonRunSwim, mapId);", mgr)
        entry = re.search(r"bool ai::DungeonRunSwimOn\(std::uint32_t mapId\)\s*\{(.*?)\n\}", mgr, re.S)
        self.assertIsNotNone(entry)
        self.assertNotIn("GetDungeonPlans", entry.group(1))
        self.assertIn("return knob || SwimPlanMapNoted(map) || table.MapHasSwimRows(map);", body)
        # Published for the startup table and a committed reload only, never at a candidate's seal.
        self.assertNotIn("NoteSwimPlanMap(entry.second.map);", body)
        self.assertIn("NoteSwimPlanMap(map);", body)
        self.assertIn("table.PublishSwimMaps();", mgr)
        self.assertIn("GetDungeonPlans().PublishSwimMaps();", mgr)

    def test_the_breath_watch_and_route_lowering_use_the_mode(self):
        for rel in ("ai/playerbot/WorldPosition.cpp", "ai/playerbot/strategy/actions/MovementActions.cpp",
                    "forever/src/slice/SliceBossTactics.cpp", "forever/src/host/run/TbRunStands.cpp",
                    "forever/src/host/run/TbRun.cpp"):
            self.assertIn("ai::DungeonRunSwimOn(", read(rel), rel)


if __name__ == "__main__":
    unittest.main()
