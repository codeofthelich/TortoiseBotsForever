"""Deployment tests for tools/module_update_preflight.py, the check run before a module update restarts the world.

probe is the tool's pure decision: it reports whether the operation may proceed and whether it would stop the
world. An absent enable key reaches it as an absent key. The SQL reader runs against a fake cursor, so no world,
SQL connection or service manager is required.
"""
import hashlib
import io
import os
from contextlib import redirect_stderr, redirect_stdout
from unittest.mock import patch
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import module_update_preflight as preflight  # noqa: E402


probe = preflight.plan


class PreflightCli(unittest.TestCase):
    def test_running_requires_source_even_with_empty_checkout(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(preflight, "connect") as connect:
            for extra in ([], ["--source-dir", ""], ["--sql-dir", tmp]):
                with redirect_stderr(io.StringIO()) as err, self.assertRaises(SystemExit) as exit_code:
                    preflight.main(["--world", "running"] + extra)
                self.assertEqual(exit_code.exception.code, 2)
                self.assertIn("--source-dir", err.getvalue())
            with redirect_stdout(io.StringIO()):
                self.assertEqual(preflight.main(["--world", "stopped"]), 0)
            connect.assert_not_called()

    def test_password_sources_and_warning(self):
        base = ["--world", "running", "--source-dir", "/src"]
        with patch.dict(os.environ, UPDATE_PREFLIGHT_DB_PASS="env_marker"), \
                patch("getpass.getpass", return_value="prompt_marker") as prompt:
            for extra, expected in (([], "env_marker"), (["--ask-pass"], "prompt_marker"),
                                    (["--db-pass=cli_marker"], "cli_marker")):
                with redirect_stderr(io.StringIO()) as err, redirect_stdout(io.StringIO()) as out:
                    args = preflight.parse_args(base + extra)
                self.assertTrue(args.db_pass == expected)
                self.assertEqual("process" in err.getvalue(), expected == "cli_marker")
                self.assertNotIn("_marker", err.getvalue() + out.getvalue())
            prompt.assert_called_once()

    def test_prompt_refuses_echo(self):
        import getpass
        with patch("getpass.getpass", side_effect=getpass.GetPassWarning), redirect_stderr(io.StringIO()):
            with self.assertRaises(SystemExit) as exit_code:
                preflight.parse_args(["--world", "running", "--source-dir", "/src", "--ask-pass"])
            self.assertEqual(exit_code.exception.code, 2)


class ModuleRestartContract(unittest.TestCase):
    def check_plan(self, operation, running, migrations, expected, *, enabled=True):
        self.assertIsNotNone(probe, "module restart preflight is not implemented")
        config = {} if enabled is None else {"Database.AutoUpdate.Enabled": enabled}
        decision = probe(operation=operation, running=running, restart_required=True,
                         migrations=migrations, config=config)
        self.assertEqual(decision, expected)  # (allowed, would_stop_world)

    def test_install_refuses_pending_sql(self):
        self.check_plan("install", True, "pending", (False, False))

    def test_update_refuses_unreadable_ledger(self):
        self.check_plan("update", True, "unknown", (False, False))

    def test_omitted_enable_key_cannot_bypass_pending_sql(self):
        self.check_plan("update", True, "pending", (False, False), enabled=None)

    def test_clean_running_update_can_restart(self):
        self.check_plan("update", True, "clean", (True, True))

    def test_stopped_world_allows_offline_update(self):
        self.check_plan("update", False, "pending", (True, False))

    def test_first_install_has_no_running_world_to_stop(self):
        # Only installation is allowed here. Startup must still run its own
        # migration checks before the world can accept players.
        self.check_plan("install", False, "unknown", (True, False), enabled=None)


class FakeCursor:
    """Answers the two SELECTs the reader may run and records every statement."""

    def __init__(self, include, updates):
        self.tables = {"updates_include": [row if isinstance(row, tuple) else (row, "RELEASED") for row in include],
                       "updates": [row if len(row) == 3 else row + ("RELEASED",) for row in updates]}
        self.statements = []
        self.rows = []

    def execute(self, sql):
        self.statements.append(sql)
        self.rows = self.tables[sql.split("FROM `", 1)[1].split("`", 1)[0]]

    def fetchall(self):
        return self.rows


def sha1(data):
    return hashlib.sha1(data.replace(b"\r\n", b"\n")).hexdigest().upper()


DEFAULTS = dict(preflight.UPDATER_DEFAULTS)


def module_file(name, data, folder="tortoisebots/world"):
    return (folder + "/" + name, name, data)


class SqlStateReader(unittest.TestCase):
    A = b"CREATE TABLE a (id INT);\n"
    B = b"INSERT INTO a VALUES (1);\r\n"
    C = b"INSERT INTO a VALUES (2);\n"
    FILES = [module_file("2026_01_01_00_a.sql", A), module_file("2026_01_02_00_b.sql", B),
             module_file("2026_01_03_00_c.sql", C)]
    INCLUDE = ["$/sql/updates/world", "$/sql/tortoisebots/world/"]

    def read(self, updates, include=INCLUDE, files=None, settings=DEFAULTS, source_dir=None):
        cursor = FakeCursor(include, updates)
        result = preflight.read_status(cursor, "world", settings, source_dir, self.FILES if files is None else files)
        self.assertTrue(all(sql.lstrip().upper().startswith("SELECT") for sql in cursor.statements), cursor.statements)
        return result

    def test_every_file_recorded_is_clean(self):
        updates = [("2026_01_01_00_a.sql", sha1(self.A)),
                   ("2026_01_02_00_b.sql", hashlib.sha1(self.B).hexdigest().upper()),  # an older raw-byte hash
                   ("renamed_c.sql", sha1(self.C))]  # same content under a name no longer on disk: a rename
        self.assertEqual(self.read(updates), ("clean", []))

    def test_missing_and_changed_files_are_named(self):
        updates = [("2026_01_01_00_a.sql", sha1(self.A + b"-- edit\n")), ("2026_01_02_00_b.sql", "")]
        state, names = self.read(updates)
        self.assertEqual(state, "pending")
        self.assertEqual(names, ["2026_01_01_00_a.sql (changed since it was applied)",
                                 "2026_01_03_00_c.sql (not applied yet)"])

    def test_copy_of_an_applied_file_that_is_still_there_runs_as_new(self):
        files = self.FILES + [module_file("2026_01_04_00_copy_of_a.sql", self.A)]
        updates = [(name, sha1(data)) for _, name, data in self.FILES]
        state, names = self.read(updates, files=files)
        self.assertEqual(state, "pending")
        self.assertEqual(names, ["2026_01_04_00_copy_of_a.sql (a copy of 2026_01_01_00_a.sql, which is still there, "
                                 "so it runs as a new file)"])
        decision = probe(operation="update", running=True, restart_required=True, migrations=state, config={})
        self.assertEqual(decision, (False, False))

    def test_stored_hash_must_match_exactly(self):
        updates = [("2026_01_01_00_a.sql", sha1(self.A).lower()), ("2026_01_02_00_b.sql", sha1(self.B)),
                   ("2026_01_03_00_c.sql", sha1(self.C))]
        self.assertEqual(self.read(updates), ("pending", ["2026_01_01_00_a.sql (changed since it was applied)"]))

    def test_an_empty_stored_hash_runs_again_only_without_rehash(self):
        updates = [("2026_01_01_00_a.sql", ""), ("2026_01_02_00_b.sql", sha1(self.B)), ("2026_01_03_00_c.sql", sha1(self.C))]
        self.assertEqual(self.read(updates), ("clean", []))
        no_rehash = dict(DEFAULTS, **{"Updates.AllowRehash": False})
        state, names = self.read(updates, settings=no_rehash)
        self.assertEqual(state, "pending")
        self.assertIn("2026_01_01_00_a.sql (recorded without a hash and Updates.AllowRehash is off", names[0])

    def test_archived_and_redundancy_switches(self):
        updates = [("2026_01_01_00_a.sql", sha1(b"old"), "ARCHIVED"), ("2026_01_02_00_b.sql", sha1(self.B), "ARCHIVED"),
                   ("2026_01_03_00_c.sql", sha1(self.C), "ARCHIVED")]
        archived = [("$/sql/tortoisebots/world", "ARCHIVED")]
        self.assertEqual(self.read(updates, include=archived), ("clean", []))
        checked = dict(DEFAULTS, **{"Updates.ArchivedRedundancy": True})
        self.assertEqual(self.read(updates, include=archived, settings=checked)[0], "pending")
        self.assertEqual(self.read(updates)[0], "pending")  # a RELEASED folder is always checked
        off = dict(DEFAULTS, **{"Updates.Redundancy": False})
        self.assertEqual(self.read(updates, settings=off), ("clean", []))

    def test_custom_folder_rules(self):
        folder = "custom/world"
        files = [module_file("2026_01_01_00_world_baseline_x.sql", self.A, folder),
                 module_file("2026_01_02_00_b.sql", self.B, folder), module_file("2026_01_03_00_c.sql", self.C, folder)]
        updates = [("2026_01_01_00_world_baseline_x.sql", sha1(b"old")), ("2026_01_02_00_b.sql", sha1(self.B)),
                   ("2026_01_03_00_c.sql", sha1(self.C))]
        self.assertEqual(self.read(updates, files=files), ("clean", []))  # a changed baseline is only re-hashed
        updates[1] = ("2026_01_02_00_b.sql", sha1(b"old"))
        self.assertEqual(self.read(updates, files=files)[1],
                         ["2026_01_02_00_b.sql (changed since it was applied)",
                          "2026_01_03_00_c.sql (runs again because an earlier custom file runs again)"])

    def test_custom_outside_sql_root_or_nested_in_module_is_ordinary(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp, "sql", "custom", "checkout")
            module = source / "sql/tortoisebots/world"
            name = "2026_01_01_00_world_baseline_x.sql"
            for subdir in ("", "custom"):
                folder = module / subdir
                folder.mkdir(parents=True)
                file = folder / name
                file.write_bytes(self.A)
                self.assertEqual(self.read([(name, sha1(b"old"))], source_dir=source),
                                 ("pending", [name + " (changed since it was applied)"]))
                file.unlink()

    def test_no_include_row_is_unknown(self):
        state, detail = self.read([], include=["$/sql/updates/world", "$/sql/tortoisebots/characters"])
        self.assertEqual(state, "unknown")
        self.assertIn("$/sql/tortoisebots/world", detail[0])

    def test_source_dir_reads_the_installed_copy_and_every_included_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            module = Path(tmp, "sql", "tortoisebots", "world")
            core = Path(tmp, "sql", "updates", "world")
            module.mkdir(parents=True)
            core.mkdir(parents=True)
            (core / "2025_core.sql").write_bytes(self.C)
            (module / "2026_01_01_00_a.sql").write_bytes(self.A)
            (module / "2026_01_03_00_c.sql").write_bytes(self.C)
            updates = [("2025_core.sql", sha1(self.C)), ("2026_01_01_00_a.sql", sha1(self.A))]
            state, names = self.read(updates, files=[], source_dir=tmp)
            self.assertEqual(state, "pending")
            self.assertEqual(names, ["2026_01_03_00_c.sql (a copy of 2025_core.sql, which is still there, "
                                     "so it runs as a new file)"])
            (core / "2025_core.sql").unlink()
            self.assertEqual(self.read(updates, files=[], source_dir=tmp), ("clean", []))
            state, detail = self.read(updates, include=["$/sql/tortoisebots/world"], source_dir=tmp + "/missing")
            self.assertEqual(state, "unknown")

    def test_updater_settings_come_from_the_config_and_its_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            conf = Path(tmp, "worldserver.conf")
            conf.write_text('[worldserver]\nLoginDatabaseInfo = "127.0.0.1;3306;u;secret;auth"\n'
                            '#    Updates.AllowRehash = 0\nUpdates.AllowRehash = 1\nUpdates.Redundancy = "no"\n')
            Path(tmp, "worldserver.conf.d").mkdir()
            Path(tmp, "worldserver.conf.d", "10-a.conf").write_text("Updates.AllowRehash = off\n")
            Path(tmp, "worldserver.conf.d", "20-b.conf").write_text("Updates.Redundancy = maybe\n")
            settings = preflight.read_updater_settings(conf)
            self.assertEqual(settings, {"Updates.Redundancy": True, "Updates.AllowRehash": False,
                                        "Updates.ArchivedRedundancy": False})
            self.assertNotIn("secret", preflight.describe_settings(settings, True))

    def test_refusal_names_files_and_unreadable_databases_without_settings(self):
        statuses = {"world": ("pending", ["2026_01_03_00_c.sql (not applied yet)"]),
                    "characters": ("unknown", ["cannot connect (OperationalError 1045)"]),
                    "hotfixes": ("clean", [])}
        decision = probe(operation="update", running=True, restart_required=True,
                         migrations=preflight.overall(statuses), config={})
        text = "\n".join(preflight.report("update", True, statuses, decision))
        self.assertEqual(decision, (False, False))
        self.assertTrue(text.startswith("REFUSE"))
        self.assertIn("2026_01_03_00_c.sql (not applied yet)", text)
        self.assertIn("characters: SQL state unreadable: cannot connect (OperationalError 1045)", text)
        self.assertNotIn("hotfixes", text)

    def test_driver_message_is_not_printed(self):
        err = RuntimeError(1045, "Access denied for user 'u'@'db.example' (using password: YES)")
        self.assertEqual(preflight.describe_error(err), "RuntimeError 1045")


if __name__ == "__main__":
    unittest.main()
