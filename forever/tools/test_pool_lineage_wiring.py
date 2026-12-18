"""Wiring pins for the pool lineages (TBF #299): the store, the roll, the creation request, the reset and the dashboard.

The behaviour is proved by forever/tools/pool_lineage_check.cpp (the real store against the fake characters database) and
by forever/tools/pool_reset_check.cpp (the reset clears the lineage rows). This file pins what that cannot show from
source text alone: every call site exists, the table name is the same on both cores and in the SQL file, and the dashboard's
`pool` object carries the fields the Server panel reads.

Run: python3 -m unittest forever.tools.test_pool_lineage_wiring
"""
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
TOOLS = ROOT / "forever" / "tools"
SCRIPTS = (ROOT / "forever/src/TbScripts.cpp").read_text()
CREATE = (ROOT / "forever/src/host/pool/TbPoolCreate.cpp").read_text()
CREATE_H = (ROOT / "forever/src/host/pool/TbPoolCreate.h").read_text()
RESET = (ROOT / "forever/src/host/pool/TbPoolReset.cpp").read_text()
STORE = (ROOT / "forever/src/host/pool/TbPoolLineageStore.cpp").read_text()
STORE_H = (ROOT / "forever/src/host/pool/TbPoolLineageStore.h").read_text()
ROLL = (ROOT / "forever/src/host/pool/TbPoolLineage.cpp").read_text()
ROLL_H = (ROOT / "forever/src/host/pool/TbPoolLineage.h").read_text()
SCHED = (ROOT / "forever/src/host/pool/TbPoolScheduler.cpp").read_text()
SCHED_H = (ROOT / "forever/src/host/pool/TbPoolScheduler.h").read_text()
DASH = (ROOT / "forever/src/TbDashboard.cpp").read_text()
ARMORY = (ROOT / "tools/observability/internal/armory/lineage.go").read_text()
SQL = (ROOT / "forever/sql/characters/2026_11_26_00_tb_pool_lineage.sql").read_text()
CLAIM_SQL = (ROOT / "forever/sql/characters/2026_11_26_01_tb_pool_lineage_claim.sql").read_text()
REGISTRY = (ROOT / "forever/src/host/pool/TbPoolRegistry.cpp").read_text()
REGISTRY_H = (ROOT / "forever/src/host/pool/TbPoolRegistry.h").read_text()
CHAR_GUARD = (ROOT / "forever/src/host/TbCharStore.h").read_text()
GUARD_TEST = (ROOT / "tools/test_forever_no_direct_queries.py").read_text()
POLICY = (ROOT / "runtime/LineagePolicy.h").read_text()


def func(text, signature):
    """The text of the function whose definition line contains `signature` (up to its closing brace)."""
    i = text.index(signature)
    j = text.index("{", i)
    depth = 0
    for k in range(j, len(text)):
        if text[k] == "{":
            depth += 1
        elif text[k] == "}":
            depth -= 1
            if depth == 0:
                return text[i:k + 1]
    raise AssertionError(signature)


class Wiring(unittest.TestCase):
    def test_the_table_is_the_turtle_builds_and_the_dashboards(self):
        self.assertIn('constexpr char const* kTableName = "tortoise_bots_lineage";', STORE_H)
        self.assertIn("CREATE TABLE IF NOT EXISTS `tortoise_bots_lineage`", SQL)
        self.assertIn("CREATE TABLE IF NOT EXISTS `tortoise_bots_lineage`", STORE)
        self.assertIn("FROM tortoise_bots_lineage WHERE guid = ?", ARMORY)

    def test_the_store_is_loaded_at_start_and_cleared_by_a_reset(self):
        init = func(SCRIPTS, "void OnWorldInitialized(")
        self.assertIn("pool::lineage::Load()", init)
        self.assertIn("pool::lineage::Update(diff)", func(SCRIPTS, "void OnBeforeMapsUpdate("))
        self.assertIn("pool::lineage::StatusLine()", func(SCRIPTS, "bool HandlePoolStatus("))
        self.assertIn("lineage::store::Reset()", RESET)
        self.assertNotIn("tb_pool_lineage", RESET)   # the old name never existed: the store owns the table

    def test_the_roll_uses_the_shared_policy_and_the_engine_keys(self):
        for key in ("randomBotLineage", "lineageLowBandReserve", "lineagePerHour", "lineagePoolCeiling", "lineageJoinParentGuild"):
            self.assertIn("sPlayerbotAIConfig." + key, ROLL)
        self.assertIn("CheckLineageRoll(", ROLL)
        self.assertIn("PickLineageParent(", ROLL)
        self.assertIn("PickLineageClass(", ROLL)
        self.assertIn("LineageLowBandWanted(", ROLL)
        self.assertIn("LineagePoolCeiling(", ROLL)
        self.assertIn('#include "runtime/LineagePolicy.h"', ROLL)
        # The shared policy is still TB's (headers only, no core includes), so both builds decide the same way.
        self.assertIn("enum class LineageRollGate", POLICY)
        self.assertNotIn('#include "', POLICY)   # std headers only: no core header, so both builds share it

    def test_a_lineage_alt_is_a_pool_creation_with_a_fixed_class(self):
        self.assertIn("struct LineageCreate", CREATE_H)
        self.assertIn("CreateStart StartLineage(", CREATE_H)
        self.assertIn("CreateStart StartLineage(LineageCreate const& request)", CREATE)
        self.assertIn("world::CensusRaceForClass(s.lineageFaction, s.lineageKlass", CREATE)
        self.assertIn("lineage::store::Record(alt)", CREATE)
        # Both confirmation paths record: a queued creation and an adopted one.
        self.assertEqual(CREATE.count("RecordLineage("), 4)   # definition + reconciliation + confirmation + adoption
        # The queue's rung is the level ladder's, not a hard-coded 60.
        self.assertIn("PoolLadderBandCount(ladder.maxLevel, ladder.bandSize)", ROLL)
        self.assertNotIn("== 60", ROLL)

    def test_the_ladder_settings_come_from_the_scheduler(self):
        self.assertIn("struct LadderSettings", SCHED_H)
        self.assertIn("LadderSettings LadderConfig();", SCHED_H)
        self.assertIn("LadderSettings LadderConfig()", SCHED)
        self.assertIn("PoolScheduler::LadderConfig()", ROLL)

    def test_the_guild_join_never_touches_a_real_players_guild(self):
        self.assertIn("tbhost::guild::IsPoolCharacter(memberGuid)", ROLL)
        self.assertIn("sPlayerbotAIConfig.guildMaxBotLimit", ROLL)
        self.assertIn("guild->AddMember(trans, PlayerGuid(alt.guid))", ROLL)
        self.assertIn("CharacterDatabase.CommitTransaction(trans)", ROLL)

    def test_the_server_panel_gets_the_pool_health_fields(self):
        body = func(DASH, "std::string BuildPoolHealth()")
        for field in ("lineage", "total", "ceiling", "ceiling_reached", "low_pool", "low_wanted", "per_hour", "sixty",
                      "alts", "alts_24h", "alts_alliance", "alts_horde", "oldest_sixty_unseen_sec", "sixty_cycle_sec",
                      "character_db_bytes", "bands"):
            self.assertIn('\\"' + field + '\\"', body, field)
        self.assertIn('ss << ",\\"pool\\":" << health', DASH)

    def test_the_characters_size_is_read_through_the_guarded_helper(self):
        self.assertIn("inline bool DatabaseBytes(uint64& bytes)", CHAR_GUARD)
        self.assertIn("information_schema`.`TABLES`", CHAR_GUARD)
        self.assertIn("CHAR_GUARD_CALLS = 5", GUARD_TEST)   # probe, guarded select, statement, queued statement, size read
        self.assertIn("TbCharStore::DatabaseBytes(s.characterDbBytes)", ROLL)
        self.assertIn("s.passes++ % 10 == 0", ROLL)

    def test_a_crash_between_the_character_and_its_lineage_row_is_finished(self):
        # The intent is written with the pool character claim before the core's creation...
        self.assertIn("std::uint32_t lineageParent", REGISTRY_H)
        self.assertIn("std::uint32_t lineageFounder", REGISTRY_H)
        for column in ("lineage_parent", "lineage_founder"):
            self.assertIn("`" + column + "`", REGISTRY)
            self.assertIn("`" + column + "`", CLAIM_SQL)
        self.assertIn("pending.lineageParent = s.lineageParent;", CREATE)
        self.assertIn("pending.lineageFounder = s.lineageFounder;", CREATE)
        self.assertIn("StoreCharacter(pending)", CREATE)
        # An old table gets the columns from the migration or from the guarded ALTER of the schema check.
        self.assertIn("ALTER TABLE `tb_pool_character` ADD COLUMN", REGISTRY)
        # ...and the reconciliation writes the row from that claim, beside the live confirmation path.
        reconcile = func(CREATE, "void Reconcile()")
        finish = reconcile.index("RecordLineage(claim, guid);")
        self.assertLess(reconcile.index("CharacterOwner(claim.name, found, guid, owner)"), finish)
        self.assertEqual(CREATE.count("RecordLineage("), 4)   # definition + reconcile + confirmation + adoption

    def test_the_pool_reset_check_passes(self):
        gxx = shutil.which("g++")
        if not gxx:
            self.skipTest("no g++")
        with tempfile.TemporaryDirectory(prefix="pool-lineage-store-") as tmp:
            tmp_path = pathlib.Path(tmp)
            for rel in ("forever/tools/pool_lineage_check.cpp",
                        "forever/src/host/pool/TbPoolLineageStore.h", "forever/src/host/pool/TbPoolLineageStore.cpp",
                        "forever/src/host/TbCharStore.h",
                        "ai/playerbot/policy/world/ForeverRacePairs.h",
                        "ai/playerbot/policy/world/PoolCompositionPolicy.h"):
                (tmp_path / rel).parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(ROOT / rel, tmp_path / rel)
            shutil.copytree(TOOLS / "pool_registry_fakes", tmp_path / "forever/tools/pool_registry_fakes")
            exe = tmp_path / "pool_lineage_check"
            subprocess.run([gxx, "-std=c++17", "-O0", "-Wall", "-Wextra",
                            "-I", str(tmp_path / "forever/tools/pool_registry_fakes"),
                            "-I", str(tmp_path / "forever/src"), "-I", str(tmp_path),
                            str(tmp_path / "forever/tools/pool_lineage_check.cpp"),
                            str(tmp_path / "forever/src/host/pool/TbPoolLineageStore.cpp"), "-o", str(exe)],
                           check=True, capture_output=True, text=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True)
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
        self.assertIn("RESULT: PASS", out.stdout)


if __name__ == "__main__":
    unittest.main()
