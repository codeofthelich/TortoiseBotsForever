#!/usr/bin/env python3
"""Tests for forever_instances.py: the generated Forever instance table.

The fixture under testdata/forever_instances/ is a miniature core (SQL + the instance scripts) and a miniature
module (the dungeon plans, the boss ability table and the live rows). Every value a test reads is written there, so
the tests run without a core checkout. One test talks to the real core when FOREVER_CORE names one, because the
generated table's own numbers must come from the pinned text.
"""
import io
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stderr
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import forever_instances as fi  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
FIXTURE = os.path.join(HERE, "testdata", "forever_instances")
FIXTURE_CORE = os.path.join(FIXTURE, "core")
FIXTURE_MODULE = os.path.join(FIXTURE, "module")
FIXTURE_CSV = os.path.join(FIXTURE, "new-forever-bosses.csv")
MMAPS = os.path.join(FIXTURE_MODULE, "mmaps.txt")


def fixture_rows(live="live-empty.csv", tdb=None, core=FIXTURE_CORE):
    return fi.build(
        core=core,
        bosses_csv=FIXTURE_CSV,
        abilities_csv=os.path.join(FIXTURE_MODULE, "boss_abilities.csv"),
        plans_dir=os.path.join(FIXTURE_MODULE, "sql", "world"),
        tdb=tdb,
        mmaps_list=MMAPS,
        live_csv=os.path.join(FIXTURE_MODULE, live),
    )


def row(rows, map_id):
    for r in rows:
        if r["map"] == str(map_id):
            return r
    raise AssertionError("no row for map %s: %r" % (map_id, [r["instance"] for r in rows]))


class FixtureTable(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rows = fixture_rows()

    def test_server_at_entry_is_not_client_at(self):
        rol = row(self.rows, 2999)
        self.assertEqual(rol["entry"], "server-at")
        self.assertEqual(rol["enter_cmd"], "yes")  # R2: `.tb enter` sends the bots to the trigger's safe loc

    def test_action_that_is_not_a_teleport_is_ignored(self):
        kroldok = row(self.rows, 3039)
        self.assertEqual(kroldok["entry"], "unknown")

    def test_client_teleport_row_marks_the_entry(self):
        shapers = row(self.rows, 3001)
        self.assertEqual(shapers["entry"], "client-at")
        self.assertEqual(shapers["enter_cmd"], "yes")

    def test_npc_constant_resolves(self):
        pairs = [(b["name"], b["entry"]) for b in row(self.rows, 3001)["boss_detail"]]
        self.assertIn(("Nanaya", 261809), pairs)

    def test_boss_with_no_spawns_pulls_by_event(self):
        viktor = [b for b in row(self.rows, 2999)["boss_detail"] if b["entry"] == 256035][0]
        self.assertEqual(viktor["spawns"], 0)
        self.assertEqual(viktor["pull"], "event")

    def test_smartai_row_makes_the_pull_an_event(self):
        rath = [b for b in row(self.rows, 2999)["boss_detail"] if b["entry"] == 250657][0]
        self.assertEqual(rath["pull"], "event")

    def test_spawns_on_another_map_do_not_count(self):
        witherfang = [b for b in row(self.rows, 2999)["boss_detail"] if b["entry"] == 250483][0]
        self.assertEqual(witherfang["spawns"], 3)  # three rows on map 2999; the map 0 and map 3001 rows do not count

    def test_column_less_creature_insert_is_read(self):
        # The fixture has one REPLACE INTO `creature` VALUES row (canonical column order, no column list).
        rathmael = [b for b in row(self.rows, 2999)["boss_detail"] if b["entry"] == 250657][0]
        self.assertEqual(rathmael["spawns"], 2)

    def test_insert_ignore_creature_row_is_read(self):
        witherfang = [b for b in row(self.rows, 2999)["boss_detail"] if b["entry"] == 250483][0]
        self.assertEqual(witherfang["spawns"], 3)  # two columned rows plus one `INSERT IGNORE INTO` row

    def test_column_less_creature_template_row_is_read(self):
        grox = [b for b in row(self.rows, 3039)["boss_detail"] if b["entry"] == 255001][0]
        self.assertEqual(grox["ai"], "smart")  # the column-less REPLACE row, read through the base schema

    def test_parenthesised_delete_removes_the_rows(self):
        core = tempfile.mkdtemp(prefix="fi-core-parens")
        try:
            shutil.copytree(FIXTURE_CORE, core, dirs_exist_ok=True)
            with open(os.path.join(core, "sql", "custom", "world", "2026_01_05_00_world_test_parens.sql"), "w",
                      encoding="utf-8") as handle:
                handle.write("DELETE FROM `creature` WHERE (`map` = 3039 AND `guid` = 21300022);\n")
            rows = fixture_rows(core=core)
            grox = [b for b in row(rows, 3039)["boss_detail"] if b["entry"] == 255001][0]
            self.assertEqual(grox["spawns"], 0)
        finally:
            shutil.rmtree(core, ignore_errors=True)

    def test_instance_names_match_without_apostrophe_or_leading_the(self):
        self.assertEqual(fi.fold_name("Shapers Terrace"), fi.fold_name("Shaper's Terrace"))
        self.assertEqual(fi.fold_name("The Hall of Thanes"), fi.fold_name("Hall of Thanes"))
        self.assertEqual(row(self.rows, 3001)["aotc_pct"], "1")

    def test_hyjal_is_listed_as_not_in_the_core(self):
        hyjal = [r for r in self.rows if fi.fold_name(r["instance"]) == fi.fold_name("Hyjal Summit")][0]
        self.assertEqual(hyjal["present"], "no")
        self.assertEqual(hyjal["map"], "-")
        self.assertEqual(hyjal["verdict"], "no")

    def test_vanilla_map_is_excluded(self):
        self.assertFalse([r for r in self.rows if r["map"] == "36"])
        self.assertFalse([r for r in self.rows if r["instance"] == "Deadmines"])
        self.assertIn("#159", fi.render_md(self.rows))

    def test_game_object_entry(self):
        self.assertEqual(row(self.rows, 2998)["entry"], "object")
        # A game-object script is an entrance only to its verified destination (ValidObjectEntry: object 656283 into map 2959).
        self.assertEqual(row(self.rows, 2998)["enter_cmd"], "no")
        self.assertEqual(row(self.rows, 2998)["verdict"], "no")

    def test_object_entry_only_to_verified_destination(self):
        self.assertTrue(fi.entry_supported("object", 2959))
        self.assertFalse(fi.entry_supported("object", 2998))
        self.assertTrue(fi.entry_supported("server-at", 2998))
        self.assertTrue(fi.entry_supported("client-at", 2998))

    def test_sql_header_flags_become_the_note(self):
        self.assertEqual(row(self.rows, 2999)["note"], "INFERRED, No sniff")

    def test_deleted_spawns_are_not_counted(self):
        grox = [b for b in row(self.rows, 3039)["boss_detail"] if b["entry"] == 255001][0]
        self.assertEqual(grox["spawns"], 1)

    def test_map_delete_removes_the_rows(self):
        nanaya = [b for b in row(self.rows, 3001)["boss_detail"] if b["entry"] == 261809][0]
        self.assertEqual(nanaya["spawns"], 0)
        self.assertEqual(nanaya["pull"], "event")

    def test_mmaps_cell_names_the_map_file(self):
        self.assertEqual(row(self.rows, 2999)["mmaps"], "2999.mmap")
        self.assertEqual(row(self.rows, 3039)["mmaps"], "no")

    def test_verdict_needs_a_plan_the_entry_and_the_mmaps(self):
        self.assertEqual(row(self.rows, 2999)["verdict"], "no")  # no plan
        shapers = row(self.rows, 3001)  # plan, client-at, mmap present
        self.assertEqual(shapers["plan"], "shapers_terrace")
        self.assertEqual(shapers["verdict"], "untested")

    def test_a_live_pass_turns_a_verdict_yes(self):
        rows = fixture_rows(live="live-pass.csv")
        self.assertEqual(row(rows, 3001)["verdict"], "yes")

    def test_csv_has_the_spec_columns(self):
        text = fi.render_csv(self.rows)
        self.assertEqual(text.splitlines()[0], ",".join(fi.CSV_COLUMNS))
        self.assertTrue(text.endswith("\n"))

    def test_baseline_dump_is_read_before_the_core_deletes(self):
        rows = fixture_rows(tdb=os.path.join(FIXTURE, "tdb-baseline.sql"))
        grox = [b for b in row(rows, 3039)["boss_detail"] if b["entry"] == 255001][0]
        self.assertEqual(grox["spawns"], 1)  # the baseline spawn 21300020 is deleted by the core migration
        witherfang = [b for b in row(rows, 2999)["boss_detail"] if b["entry"] == 250483][0]
        self.assertEqual(witherfang["spawns"], 4)  # the three from the core SQL plus the baseline row

    def test_a_plan_does_not_make_an_unsupported_entrance_eligible(self):
        plans = tempfile.mkdtemp(prefix="fi-plans")
        try:
            with open(os.path.join(plans, "plan.sql"), "w", encoding="utf-8") as handle:
                handle.write("INSERT INTO `ai_dungeon_plan` (`plan`, `map`) VALUES ('ruins_of_lordaeron', 2999);\n")
            rows = fi.build(
                core=FIXTURE_CORE,
                bosses_csv=FIXTURE_CSV,
                abilities_csv=os.path.join(FIXTURE_MODULE, "boss_abilities.csv"),
                plans_dir=plans,
                mmaps_list=MMAPS,
                live_csv=os.path.join(FIXTURE_MODULE, "live-pass.csv"),
            )
            rol = row(rows, 2999)  # server-at entrance, plan and mmap present
            self.assertEqual(rol["plan"], "ruins_of_lordaeron")
            self.assertEqual(rol["enter_cmd"], "yes")
            self.assertEqual(rol["verdict"], "untested")
        finally:
            shutil.rmtree(plans, ignore_errors=True)


TDB_ENTRANCE = os.path.join(FIXTURE, "tdb-entrance.sql")


class EntranceRows(unittest.TestCase):
    """The entrance tables are replayed in file order, so a later core migration owns the last word."""

    MIGRATION = "2026_01_07_00_world_test_entry.sql"

    def core_with(self, *statements):
        core = tempfile.mkdtemp(prefix="fi-core-entry")
        self.addCleanup(shutil.rmtree, core, True)
        shutil.copytree(FIXTURE_CORE, core, dirs_exist_ok=True)
        with open(os.path.join(core, "sql", "custom", "world", self.MIGRATION), "w", encoding="utf-8") as handle:
            handle.write("\n".join(statements) + "\n")
        return core

    def test_a_deleted_client_teleport_is_no_entrance(self):
        core = self.core_with("DELETE FROM `areatrigger_teleport` WHERE `ID` = 10557;")
        rows = fixture_rows(tdb=TDB_ENTRANCE, core=core)
        kroldok = row(rows, 3039)  # the dump's only way in; the core migration removes it
        self.assertEqual(kroldok["entry"], "unknown")
        self.assertEqual(kroldok["enter_cmd"], "no")

    def test_a_deleted_entrance_keeps_the_verdict_no(self):
        core = self.core_with("DELETE FROM `areatrigger_teleport` WHERE `ID` = 10557;")
        plans = tempfile.mkdtemp(prefix="fi-plans")
        self.addCleanup(shutil.rmtree, plans, True)
        with open(os.path.join(plans, "plan.sql"), "w", encoding="utf-8") as handle:
            handle.write("INSERT INTO `ai_dungeon_plan` (`plan`, `map`) VALUES ('kroldok_stronghold', 3039);\n")
        mmaps = os.path.join(plans, "mmaps.txt")
        with open(mmaps, "w", encoding="utf-8") as handle:
            handle.write("2999.mmap\n3001.mmap\n3039.mmap\n")
        live = os.path.join(plans, "live.csv")
        with open(live, "w", encoding="utf-8") as handle:
            handle.write("map,date,result,report\n3039,2026-11-27,pass,fixture clear\n")
        rows = fi.build(
            core=core,
            bosses_csv=FIXTURE_CSV,
            abilities_csv=os.path.join(FIXTURE_MODULE, "boss_abilities.csv"),
            plans_dir=plans,
            tdb=TDB_ENTRANCE,
            mmaps_list=mmaps,
            live_csv=live,
        )
        self.assertEqual(row(rows, 3039)["verdict"], "no")  # plan, mmap and a live pass are not enough without a door

    def test_a_replaced_client_teleport_repoints_the_entrance(self):
        core = self.core_with("REPLACE INTO `areatrigger_teleport` (`ID`,`PortLocID`) VALUES (10557,1104100);")
        rows = fixture_rows(tdb=TDB_ENTRANCE, core=core)
        self.assertEqual(row(rows, 3039)["entry"], "unknown")
        self.assertEqual(row(rows, 2999)["entry"], "client-at")

    def test_an_updated_client_teleport_stops_matching_the_map(self):
        core = self.core_with("UPDATE `areatrigger_teleport` SET `PortLocID` = 1104101 WHERE `ID` = 10557;")
        rows = fixture_rows(tdb=TDB_ENTRANCE, core=core)
        self.assertEqual(row(rows, 3039)["entry"], "unknown")

    def test_a_whole_table_delete_clears_the_entrances(self):
        core = self.core_with("DELETE FROM `areatrigger_teleport`;")
        rows = fixture_rows(tdb=TDB_ENTRANCE, core=core)
        self.assertEqual(row(rows, 3001)["entry"], "unknown")
        self.assertEqual(row(rows, 3039)["entry"], "unknown")

    def test_a_deleted_safe_loc_removes_the_client_teleport(self):
        core = self.core_with("DELETE FROM `world_safe_locs` WHERE `ID` IN (1104200,1104300);")
        rows = fixture_rows(tdb=TDB_ENTRANCE, core=core)
        self.assertEqual(row(rows, 3001)["entry"], "unknown")

    def test_a_deleted_server_trigger_removes_the_server_entrance(self):
        core = self.core_with("DELETE FROM `areatrigger` WHERE `SpawnId` IN (5,6);")
        rows = fixture_rows(core=core)
        self.assertEqual(row(rows, 2999)["entry"], "unknown")

    def test_a_deleted_trigger_action_removes_the_server_entrance(self):
        core = self.core_with(
            "DELETE FROM `areatrigger_template_actions` WHERE `IsCustom` = 1 AND `AreaTriggerId` IN (300,301);")
        rows = fixture_rows(core=core)
        self.assertEqual(row(rows, 2999)["entry"], "unknown")

    def test_a_composite_key_delete_removes_the_trigger_properties(self):
        core = self.core_with(
            "DELETE FROM `areatrigger_create_properties` WHERE (`Id`,`IsCustom`) IN ((300,1),(301,1));")
        rows = fixture_rows(core=core)
        self.assertEqual(row(rows, 2999)["entry"], "unknown")

    def test_a_composite_key_delete_removes_the_trigger_actions(self):
        core = self.core_with(
            "DELETE FROM `areatrigger_template_actions` WHERE (`AreaTriggerId`,`IsCustom`) IN ((300,1),(301,1));")
        rows = fixture_rows(core=core)
        self.assertEqual(row(rows, 2999)["entry"], "unknown")

    def test_a_quoted_number_still_compares_as_a_number(self):
        core = self.core_with("DELETE FROM `areatrigger_teleport` WHERE `ID` = '10556';")
        rows = fixture_rows(core=core)
        self.assertEqual(row(rows, 3001)["entry"], "unknown")  # MySQL compares a numeric column to '10556' as 10556

    def test_a_grouped_delete_applies_every_condition_inside_the_parentheses(self):
        core = self.core_with(
            "DELETE FROM `areatrigger_teleport` WHERE (`ID` = 10556 OR `ID` = 10557) AND `PortLocID` = 1104200;")
        rows = fixture_rows(tdb=TDB_ENTRANCE, core=core)
        self.assertEqual(row(rows, 3001)["entry"], "unknown")     # the group's only teleport, deleted
        self.assertEqual(row(rows, 3039)["entry"], "client-at")   # its landing spot differs, so it stays

    def test_an_entrance_predicate_the_replay_cannot_read_stops_the_run(self):
        core = self.core_with("DELETE FROM `areatrigger_teleport` WHERE `Name` LIKE 'The Shaper%';")
        with self.assertRaises(fi.WhereError) as caught:
            fixture_rows(tdb=TDB_ENTRANCE, core=core)
        message = str(caught.exception)
        self.assertIn(self.MIGRATION, message)
        self.assertIn("LIKE", message)

    def test_an_entrance_column_the_replay_does_not_keep_stops_the_run(self):
        core = self.core_with("DELETE FROM `areatrigger_teleport` WHERE `Name` = 'The Shaper''s Terrace - entrance';")
        with self.assertRaises(fi.WhereError) as caught:
            fixture_rows(tdb=TDB_ENTRANCE, core=core)
        self.assertIn("does not keep `name`", str(caught.exception))
        self.assertIn(self.MIGRATION, str(caught.exception))


def make_checkout(tmp, scripts=True, sql=True):
    """A Git checkout of the fixture core's inputs; returns its HEAD."""
    for name, wanted in (("src", scripts), ("sql", sql)):
        if wanted:
            shutil.copytree(os.path.join(FIXTURE_CORE, name), os.path.join(tmp, name))
    subprocess.run(["git", "init", "-q", tmp], check=True)
    for command in (["add", "."], ["commit", "-q", "-m", "core"]):
        subprocess.run(["git", "-C", tmp, "-c", "user.name=t", "-c", "user.email=t@example.com"] + command,
                       check=True)
    return subprocess.run(["git", "-C", tmp, "rev-parse", "HEAD"], check=True,
                          capture_output=True, text=True).stdout.strip()


def commit_all(tmp, message):
    """Stage and commit everything in the fixture checkout; returns its HEAD."""
    for command in (["add", "-A"], ["commit", "-q", "-m", message]):
        subprocess.run(["git", "-C", tmp, "-c", "user.name=t", "-c", "user.email=t@example.com"] + command,
                       check=True)
    return subprocess.run(["git", "-C", tmp, "rev-parse", "HEAD"], check=True,
                          capture_output=True, text=True).stdout.strip()


def read_text(path):
    with open(path, encoding="utf-8") as handle:
        return handle.read()


class CoreInputs(unittest.TestCase):
    def test_a_checkout_subdirectory_reads_the_worktree_root(self):
        tmp = tempfile.mkdtemp(prefix="fi-core")
        try:
            head = make_checkout(tmp)
            from_root = (os.path.join(tmp, "out", "root.csv"), os.path.join(tmp, "out", "root.md"))
            from_src = (os.path.join(tmp, "out", "src.csv"), os.path.join(tmp, "out", "src.md"))
            with mock.patch.object(fi, "read_pin", return_value=head):
                self.assertEqual(fi.main(["--core", tmp, "--bosses", FIXTURE_CSV,
                                          "--out", from_root[0], "--md", from_root[1]]), 0)
                self.assertEqual(fi.main(["--core", os.path.join(tmp, "src"), "--bosses", FIXTURE_CSV,
                                          "--out", from_src[0], "--md", from_src[1]]), 0)
            self.assertEqual(read_text(from_root[0]), read_text(from_src[0]))
            self.assertEqual(read_text(from_root[1]), read_text(from_src[1]))
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_a_checkout_without_its_inputs_writes_nothing(self):
        for scripts, sql in ((True, False), (False, True)):
            tmp = tempfile.mkdtemp(prefix="fi-core")
            try:
                head = make_checkout(tmp, scripts=scripts, sql=sql)
                out = os.path.join(tmp, "out", "table.csv")
                md = os.path.join(tmp, "out", "table.md")
                with mock.patch.object(fi, "read_pin", return_value=head):
                    code = fi.main(["--core", tmp, "--bosses", FIXTURE_CSV, "--out", out, "--md", md])
                self.assertEqual(code, 2)
                self.assertFalse(os.path.exists(out), out)
                self.assertFalse(os.path.exists(md), md)
            finally:
                shutil.rmtree(tmp, ignore_errors=True)

    def clean_table(self, tmp, head):
        """The committed checkout's table, written to `tmp/out/clean.csv` and `tmp/out/clean.md`."""
        out = os.path.join(tmp, "out", "clean.csv")
        md = os.path.join(tmp, "out", "clean.md")
        with mock.patch.object(fi, "read_pin", return_value=head):
            self.assertEqual(fi.main(["--core", tmp, "--bosses", FIXTURE_CSV, "--out", out, "--md", md]), 0)
        return out, md

    def test_a_local_sql_edit_is_reported_and_ignored(self):
        tmp = tempfile.mkdtemp(prefix="fi-core")
        try:
            head = make_checkout(tmp)
            clean = self.clean_table(tmp, head)
            with open(os.path.join(tmp, "sql", "custom", "world", "2026_01_06_00_world_test_edit.sql"), "w",
                      encoding="utf-8") as handle:
                handle.write("DELETE FROM `areatrigger_teleport` WHERE `ID` = 10556;\n")
            out = os.path.join(tmp, "out", "table.csv")
            md = os.path.join(tmp, "out", "table.md")
            stderr = io.StringIO()
            with mock.patch.object(fi, "read_pin", return_value=head), redirect_stderr(stderr):
                code = fi.main(["--core", tmp, "--bosses", FIXTURE_CSV, "--out", out, "--md", md])
            self.assertEqual(code, 0)
            self.assertIn("2026_01_06_00_world_test_edit.sql", stderr.getvalue())
            self.assertEqual(read_text(clean[0]), read_text(out))
            self.assertEqual(read_text(clean[1]), read_text(md))
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_a_local_schema_edit_is_reported_and_ignored(self):
        tmp = tempfile.mkdtemp(prefix="fi-core")
        try:
            head = make_checkout(tmp)
            clean = self.clean_table(tmp, head)
            with open(os.path.join(tmp, "sql", "base", "dev", "world_database.sql"), "a",
                      encoding="utf-8") as handle:
                handle.write("\n-- a local edit changes how a column-less insert is read\n")
            out = os.path.join(tmp, "out", "table.csv")
            md = os.path.join(tmp, "out", "table.md")
            stderr = io.StringIO()
            with mock.patch.object(fi, "read_pin", return_value=head), redirect_stderr(stderr):
                code = fi.main(["--core", tmp, "--bosses", FIXTURE_CSV, "--out", out, "--md", md])
            self.assertEqual(code, 0)
            self.assertIn("world_database.sql", stderr.getvalue())
            self.assertEqual(read_text(clean[0]), read_text(out))
            self.assertEqual(read_text(clean[1]), read_text(md))
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_an_ignored_sql_file_does_not_reach_the_table(self):
        tmp = tempfile.mkdtemp(prefix="fi-core")
        try:
            head = make_checkout(tmp)
            clean = self.clean_table(tmp, head)
            with open(os.path.join(tmp, ".git", "info", "exclude"), "a", encoding="utf-8") as handle:
                handle.write("sql/custom/world/9999_local.sql\n")
            local = os.path.join(tmp, "sql", "custom", "world", "9999_local.sql")
            with open(local, "w", encoding="utf-8") as handle:
                handle.write("DELETE FROM `areatrigger_teleport` WHERE `ID` = 10556;\n")
            self.assertEqual(subprocess.run(["git", "-C", tmp, "check-ignore", "-q", "sql/custom/world/9999_local.sql"],
                                            capture_output=True).returncode, 0)
            out = os.path.join(tmp, "out", "table.csv")
            md = os.path.join(tmp, "out", "table.md")
            with mock.patch.object(fi, "read_pin", return_value=head):
                self.assertEqual(fi.main(["--core", tmp, "--bosses", FIXTURE_CSV, "--out", out, "--md", md]), 0)
            self.assertEqual(read_text(clean[0]), read_text(out))
            self.assertEqual(read_text(clean[1]), read_text(md))
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_an_unevaluable_entrance_migration_writes_nothing(self):
        tmp = tempfile.mkdtemp(prefix="fi-core")
        try:
            make_checkout(tmp)
            with open(os.path.join(tmp, "sql", "custom", "world", "2026_01_06_00_world_test_bad_entry.sql"), "w",
                      encoding="utf-8") as handle:
                handle.write("DELETE FROM `areatrigger_teleport` WHERE `Name` LIKE 'The Shaper%';\n")
            head = commit_all(tmp, "a predicate the replay cannot read")
            out = os.path.join(tmp, "out", "table.csv")
            md = os.path.join(tmp, "out", "table.md")
            stderr = io.StringIO()
            with mock.patch.object(fi, "read_pin", return_value=head), redirect_stderr(stderr):
                code = fi.main(["--core", tmp, "--bosses", FIXTURE_CSV, "--out", out, "--md", md])
            self.assertEqual(code, 2)
            self.assertIn("2026_01_06_00_world_test_bad_entry.sql", stderr.getvalue())
            self.assertIn("LIKE", stderr.getvalue())
            self.assertFalse(os.path.exists(out) or os.path.exists(md))
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_a_checkout_without_the_base_schema_writes_nothing(self):
        tmp = tempfile.mkdtemp(prefix="fi-core")
        try:
            make_checkout(tmp)
            os.remove(os.path.join(tmp, "sql", "base", "dev", "world_database.sql"))
            head = commit_all(tmp, "drop the base schema")
            out = os.path.join(tmp, "out", "table.csv")
            md = os.path.join(tmp, "out", "table.md")
            with mock.patch.object(fi, "read_pin", return_value=head):
                code = fi.main(["--core", tmp, "--bosses", FIXTURE_CSV, "--out", out, "--md", md])
            self.assertEqual(code, 2)
            self.assertFalse(os.path.exists(out) or os.path.exists(md))
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_a_missing_required_input_writes_nothing(self):
        tmp = tempfile.mkdtemp(prefix="fi-core")
        try:
            head = make_checkout(tmp)
            out = os.path.join(tmp, "out", "table.csv")
            md = os.path.join(tmp, "out", "table.md")
            stderr = io.StringIO()
            with mock.patch.object(fi, "read_pin", return_value=head), redirect_stderr(stderr):
                code = fi.main(["--core", tmp, "--bosses", os.path.join(tmp, "missing.csv"),
                                "--out", out, "--md", md])
            self.assertEqual(code, 2)
            self.assertIn("--bosses", stderr.getvalue())
            self.assertFalse(os.path.exists(out) or os.path.exists(md))
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


class PinCheck(unittest.TestCase):
    def test_pin_compare(self):
        tmp = tempfile.mkdtemp(prefix="fi")
        try:
            subprocess.run(["git", "init", "-q", tmp], check=True)
            with open(os.path.join(tmp, "x"), "w", encoding="utf-8") as f:
                f.write("x")
            subprocess.run(["git", "-C", tmp, "-c", "user.name=t", "-c", "user.email=t@example.com",
                            "add", "x"], check=True)
            subprocess.run(["git", "-C", tmp, "-c", "user.name=t", "-c", "user.email=t@example.com",
                            "commit", "-q", "-m", "x"], check=True)
            head = subprocess.run(["git", "-C", tmp, "rev-parse", "HEAD"], check=True,
                                  capture_output=True, text=True).stdout.strip()
            self.assertTrue(fi.pin_matches(tmp, head))
            self.assertFalse(fi.pin_matches(tmp, "0" * 40))
            self.assertEqual(fi.main(["--core", tmp, "--bosses", FIXTURE_CSV,
                                      "--out", os.path.join(tmp, "o.csv"),
                                      "--md", os.path.join(tmp, "o.md")]), 2)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


@unittest.skipUnless(os.environ.get("FOREVER_CORE"), "set FOREVER_CORE to run against the pinned core")
class PinnedCore(unittest.TestCase):
    def core_files(self):
        """The pinned commit's tree, as the CLI reads it: a sparse checkout on disk has no sql/ folder."""
        root = fi.worktree_root(os.environ["FOREVER_CORE"])
        self.assertIsNotNone(root)
        return fi.GitTreeFiles(root, fi.read_pin())

    def test_map_2999_bosses_and_spawns(self):
        rows = fi.build(
            core=self.core_files(),
            bosses_csv=os.path.join(ROOT, "forever", "data", "aotc", "new-forever-bosses.csv"),
            abilities_csv=os.path.join(ROOT, "data", "boss", "boss_abilities.csv"),
            plans_dir=os.path.join(ROOT, "forever", "sql", "world"),
            mmaps_list=os.path.join(ROOT, "forever", "data", "forever-instances", "mmaps-7509ecbf.txt"),
            live_csv=os.path.join(ROOT, "forever", "data", "forever-instances", "live.csv"),
        )
        rol = row(rows, 2999)
        self.assertEqual(int(rol["bosses"]), 6)
        rath = [b for b in rol["boss_detail"] if b["name"] == "Rath'mael"][0]
        self.assertEqual(rath["spawns"], 1)

    def test_ruins_of_lordaeron_plan_is_shipped_and_untested(self):
        rows = fi.build(
            core=self.core_files(),
            bosses_csv=os.path.join(ROOT, "forever", "data", "aotc", "new-forever-bosses.csv"),
            abilities_csv=os.path.join(ROOT, "data", "boss", "boss_abilities.csv"),
            plans_dir=os.path.join(ROOT, "forever", "sql", "world"),
            mmaps_list=os.path.join(ROOT, "forever", "data", "forever-instances", "mmaps-7509ecbf.txt"),
            live_csv=os.path.join(ROOT, "forever", "data", "forever-instances", "live.csv"),
        )
        rol = row(rows, 2999)
        self.assertEqual(rol["plan"], "ruins_of_lordaeron")
        self.assertEqual(rol["verdict"], "untested")  # a plan, the server-side entrance and the mmap; no live row yet

    def test_kroldok_stronghold_plan_is_shipped_and_untested(self):
        rows = fi.build(
            core=self.core_files(),
            bosses_csv=os.path.join(ROOT, "forever", "data", "aotc", "new-forever-bosses.csv"),
            abilities_csv=os.path.join(ROOT, "data", "boss", "boss_abilities.csv"),
            plans_dir=os.path.join(ROOT, "forever", "sql", "world"),
            mmaps_list=os.path.join(ROOT, "forever", "data", "forever-instances", "mmaps-7509ecbf.txt"),
            live_csv=os.path.join(ROOT, "forever", "data", "forever-instances", "live.csv"),
        )
        kds = row(rows, 3039)
        self.assertEqual(kds["plan"], "kroldok_stronghold")
        self.assertEqual(kds["verdict"], "untested")  # a plan, the server-side entrance and the mmap; no live row yet

    def test_hall_of_thanes_plan_is_shipped_and_untested(self):
        rows = fi.build(
            core=self.core_files(),
            bosses_csv=os.path.join(ROOT, "forever", "data", "aotc", "new-forever-bosses.csv"),
            abilities_csv=os.path.join(ROOT, "data", "boss", "boss_abilities.csv"),
            plans_dir=os.path.join(ROOT, "forever", "sql", "world"),
            mmaps_list=os.path.join(ROOT, "forever", "data", "forever-instances", "mmaps-7509ecbf.txt"),
            live_csv=os.path.join(ROOT, "forever", "data", "forever-instances", "live.csv"),
        )
        hot = row(rows, 3065)
        self.assertEqual(hot["plan"], "hall_of_thanes")
        self.assertEqual(hot["verdict"], "untested")  # a plan, the server-side entrance and the mmap; no live row yet
        self.assertEqual(hot["kill_data"], "4/4 smart")  # Faldrim, Magmatus, Plunder and Durgen each have ability rows
        self.assertEqual([b["entry"] for b in hot["boss_detail"]], [261306, 261316, 261311, 261319])


if __name__ == "__main__":
    unittest.main()
