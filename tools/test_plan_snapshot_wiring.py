"""Plan table readers on a map thread hold a snapshot (Codex 12-12 on fu/bfd-runcode: the swim lookup read the plan table while a
`.bot run reloadplans` replaced and freed it).

ReloadableTable::Install publishes the new table with one atomic store and Snapshot() hands out a shared_ptr that owns the table, so
a reload cannot free it under the reader. ai::DungeonRunSwimOn reads no table at all (the lock-free swim mark list). The bot-AI and
host readers that ask "is this creature a plan boss" run on map threads and take ai::DungeonPlanSnapshot() once per call; none
may go back to a bare ai::GetDungeonPlans() (a reference into the table). The pure half is tools/test_dungeon_plan_reload_policy.cpp
(TestSnapshotOutlivesTheReload, TestSnapshotReadersRaceTheReload). Run: python3 tools/test_plan_snapshot_wiring.py
"""
import os
import re
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(path):
    with open(os.path.join(ROOT, path), encoding="utf-8") as fh:
        return fh.read()


# Every map-thread reader of the plan table's boss lookup.
BOSS_READERS = (
    "ai/playerbot/PlayerbotAISpells.cpp",
    "ai/playerbot/strategy/values/PartyMemberToHeal.cpp",
    "ai/playerbot/strategy/warlock/WarlockSpreadTargeting.h",
    "ai/playerbot/strategy/warrior/WarriorGapCloser.cpp",
    "ai/playerbot/strategy/paladin/PaladinTriggers.cpp",
    "forever/src/slice/SliceVictimEscape.cpp",
    "forever/src/host/cmd/TbCmdCombat.cpp",
    "forever/src/host/cmd/TbCmdFeeds.cpp",
    "forever/src/host/raids/TbObservedRaids.cpp",
)


class PlanSnapshotWiring(unittest.TestCase):
    def test_the_holder_publishes_atomically_and_hands_out_a_snapshot(self):
        body = read("ai/playerbot/DungeonPlanReloadPolicy.h")
        self.assertIn("std::shared_ptr<const Table> Snapshot() const { return std::atomic_load(&current_); }", body)
        self.assertIn("std::atomic_store(&current_, std::move(next));", body)
        self.assertIn("retired_.push_back(std::atomic_load(&current_));", body)
        # No plain read or write of the current pointer is left.
        self.assertNotIn("return *current_;", body)
        self.assertNotIn("current_ = std::move(next);", body)
        self.assertNotIn("std::move(current_)", body)

    def test_the_manager_exposes_the_snapshot_beside_the_world_thread_view(self):
        self.assertIn("std::shared_ptr<DungeonPlanTable const> DungeonPlanSnapshot();", read("ai/playerbot/DungeonPlanMgr.h"))
        self.assertIn("return DungeonPlanHolder().Snapshot();", read("ai/playerbot/DungeonPlanMgr.cpp"))

    def test_the_swim_lookup_reads_no_table(self):
        mgr = read("ai/playerbot/DungeonPlanMgr.cpp")
        m = re.search(r"bool ai::DungeonRunSwimOn\(std::uint32_t mapId\)\s*\{(.*?)\n\}", mgr, re.S)
        self.assertIsNotNone(m)
        self.assertNotIn("GetDungeonPlans", m.group(1))
        self.assertNotIn("Holder", m.group(1))

    def test_every_boss_reader_takes_a_snapshot(self):
        for rel in BOSS_READERS:
            text = read(rel)
            self.assertIn("DungeonPlanSnapshot()->IsBossEntry(", text, rel)
            self.assertNotIn("GetDungeonPlans().IsBossEntry(", text, rel)

    def test_no_bot_ai_reader_keeps_a_table_reference(self):
        # The bot AI and the slice run on map threads: none of them may hold a reference into the plan table.
        skip = ("ai/playerbot/DungeonPlanMgr.cpp", "ai/playerbot/DungeonPlanMgr.h", "forever/src/slice/SliceLinkStubs.cpp")
        for base in ("ai/playerbot", "forever/src/slice"):
            for dirpath, _dirs, files in os.walk(os.path.join(ROOT, base)):
                for name in files:
                    if not name.endswith((".cpp", ".h")):
                        continue
                    rel = os.path.relpath(os.path.join(dirpath, name), ROOT)
                    if rel in skip:
                        continue
                    code = re.sub(r"//[^\n]*", "", read(rel))   # a comment may name the world-thread view
                    self.assertNotRegex(code, r"(?<![\w:])(ai::)?GetDungeonPlans\(\)", rel)


if __name__ == "__main__":
    unittest.main()
