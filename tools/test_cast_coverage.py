"""tools/cast_coverage.py: Cast rows fold into per-class and per-spec tables, filters apply, bad rows are skipped."""
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest

TOOL = pathlib.Path(__file__).resolve().parent / "cast_coverage.py"
SNAPSHOT = pathlib.Path(__file__).resolve().parent / "fixtures" / "cast_coverage" / "class-spells-sample.csv"

ROWS = "\n".join([
    # time, bot, event, position, race, class, level, spell, id, what, who, count
    '2026-12-08 21:00:00+00,Mia,Cast,"POINT(1 2)",1,8,60.00,"Frostbolt","116","rank=3 target=enemy combat=1","role=dps spec=frost","count=14"',
    '2026-12-08 21:01:00+00,Mia,Cast,"POINT(1 2)",1,8,60.00,"Frostbolt","116","rank=3 target=enemy combat=1","role=dps spec=frost","count=6"',
    '2026-12-08 21:01:00+00,Mia,Cast,"POINT(1 2)",1,8,60.00,"Ice Barrier","11426","rank=1 target=self combat=0","role=dps spec=frost","count=1"',
    '2026-12-08 21:00:00+00,Joe,Cast,"POINT(1 2)",1,8,25.00,"Fireball","133","rank=2 target=enemy combat=1","role=dps spec=fire","count=9"',
    '2026-12-08 21:00:00+00,Ann,Cast,"POINT(1 2)",2,5,60.00,"Renew","139","rank=4 target=ally combat=1","role=healer spec=holy","count=3"',
    '2026-12-08 21:00:00+00,Ann,SelfBuff,"POINT(1 2)",2,5,60.00,"Power Word: Fortitude","60"',
    '2026-12-08 21:00:00+00,Bad,Cast,"POINT(1 2)",2,5,60.00,"Renew","139","rank=4","role=healer spec=holy","count=oops"',
    "",
])


def run(*args):
    return subprocess.run([sys.executable, str(TOOL), *args], capture_output=True, text=True)


class CastCoverageTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.dir.name, "bot_events.csv")
        pathlib.Path(self.path).write_text(ROWS)

    def tearDown(self):
        self.dir.cleanup()

    def test_groups_per_class_and_spec(self):
        result = run(self.path)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("== mage / frost: 2 spells, 1 bots ==", result.stdout)
        self.assertIn("== mage / fire: 1 spells, 1 bots ==", result.stdout)
        self.assertIn("== priest / holy: 1 spells, 1 bots ==", result.stdout)
        frostbolt = next(line for line in result.stdout.splitlines() if line.startswith("Frostbolt"))
        self.assertIn("20", frostbolt.split())      # 14 + 6 casts
        self.assertIn("100%", frostbolt)             # all in combat
        self.assertIn("enemy:20", frostbolt)
        self.assertNotIn("Power Word", result.stdout)  # a SelfBuff row is not a Cast row
        self.assertNotIn("oops", result.stdout)

    def test_class_and_level_filters(self):
        result = run(self.path, "--class", "mage", "--min-level", "60")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("mage / frost", result.stdout)
        self.assertNotIn("mage / fire", result.stdout)  # the level 25 bot
        self.assertNotIn("priest", result.stdout)

    def test_known_spells_lists_the_never_cast(self):
        known = os.path.join(self.dir.name, "known.csv")
        pathlib.Path(known).write_text("class,spell_name\nmage,Frostbolt\nmage,Frost Nova\nmage,Blink\npriest,Renew\n")
        result = run(self.path, "--known-spells", known)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("mage: 2 listed spells never cast", result.stdout)
        self.assertIn("  frost nova", result.stdout)
        self.assertIn("  blink", result.stdout)
        self.assertIn("priest: 0 listed spells never cast", result.stdout)

    def test_known_spells_by_id(self):
        known = os.path.join(self.dir.name, "known_ids.csv")
        pathlib.Path(known).write_text("class,spell_id\n8,116\n8,122\nmage,11426\n5,139\n")
        result = run(self.path, "--known-spells", known)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("mage: 1 listed spells never cast", result.stdout)
        self.assertIn("  122", result.stdout)
        self.assertIn("priest: 0 listed spells never cast", result.stdout)

    def test_reads_the_spell_audit_snapshot_format(self):
        # The fixture is a trimmed copy of the audit's class-spells.csv: a # comment line, then class,name,spell_ids,...
        result = run(self.path, "--known-spells", str(SNAPSHOT))
        self.assertEqual(result.returncode, 0, result.stderr)
        # Frostbolt (116) and Fireball (133) were cast under an id of their id list; Blink and Frost Nova were not.
        self.assertIn("mage: 2 listed spells never cast", result.stdout)
        self.assertIn("  blink", result.stdout)
        self.assertIn("  frost nova", result.stdout)
        self.assertNotIn("  frostbolt", result.stdout)
        # Renew (139) was cast, Heal was not.
        self.assertIn("priest: 1 listed spells never cast", result.stdout)
        self.assertIn("  heal", result.stdout)
        # A listed class with no Cast row is named with all its spells.
        self.assertIn("warrior: 1 listed spells never cast (no Cast rows for this class)", result.stdout)
        self.assertIn("  charge", result.stdout)
        # Common rows are checked against every class's casts.
        self.assertIn("common (any class): 3 listed spells never cast", result.stdout)

    def test_any_listed_id_counts_as_cast(self):
        rows = ('2026-12-08 21:00:00+00,Mia,Cast,"POINT(1 2)",1,8,60.00,"Frostbolt","8408","rank=7 target=enemy combat=1",'
                '"role=dps spec=frost","count=2"\n')
        other = os.path.join(self.dir.name, "rank7.csv")
        pathlib.Path(other).write_text(rows)
        result = run(other, "--known-spells", str(SNAPSHOT), "--class", "mage")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("  frostbolt", result.stdout)
        self.assertIn("mage: 3 listed spells never cast", result.stdout)
        self.assertNotIn("warrior", result.stdout)

    def test_known_file_without_usable_rows_fails(self):
        for body in ("# only a comment\n", "foo,bar\n1,2\n", "# note\nclass,name,spell_ids\n"):
            bad = os.path.join(self.dir.name, "bad.csv")
            pathlib.Path(bad).write_text(body)
            result = run(self.path, "--known-spells", bad)
            self.assertEqual(result.returncode, 2, body)
            self.assertIn("no usable rows", result.stderr)

    def test_filtered_class_with_no_rows_gets_a_report(self):
        rows = ('2026-12-08 21:00:00+00,Mia,Cast,"POINT(1 2)",1,8,60.00,"Frostbolt","116","rank=3 target=enemy combat=1",'
                '"role=dps spec=frost","count=14"\n')
        mage_only = os.path.join(self.dir.name, "mage_only.csv")
        pathlib.Path(mage_only).write_text(rows)
        result = run(mage_only, "--class", "warrior")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("no Cast rows for", result.stdout)
        self.assertIn("Warrior", result.stdout)
        self.assertNotIn("no Cast rows found", result.stderr)

    def test_filtered_class_with_no_rows_lists_its_known_spells(self):
        rows = ('2026-12-08 21:00:00+00,Mia,Cast,"POINT(1 2)",1,8,60.00,"Frostbolt","116","rank=3 target=enemy combat=1",'
                '"role=dps spec=frost","count=14"\n')
        mage_only = os.path.join(self.dir.name, "mage_only.csv")
        pathlib.Path(mage_only).write_text(rows)
        known = os.path.join(self.dir.name, "warrior_known.csv")
        pathlib.Path(known).write_text("class,spell_ids\nwarrior,6673\nwarrior,100\n")
        result = run(mage_only, "--class", "warrior", "--known-spells", known)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("warrior: 2 listed spells never cast", result.stdout)
        self.assertIn("  6673", result.stdout)
        self.assertIn("  100", result.stdout)

    def test_no_cast_rows_is_an_error(self):
        empty = os.path.join(self.dir.name, "empty.csv")
        pathlib.Path(empty).write_text('2026-12-08 21:00:00+00,Ann,SelfBuff,"POINT(1 2)",2,5,60.00,"Renew","60"\n')
        result = run(empty)
        self.assertEqual(result.returncode, 2)
        self.assertIn("no Cast rows", result.stderr)

    def test_missing_file_and_unknown_class(self):
        self.assertEqual(run(os.path.join(self.dir.name, "nope.csv")).returncode, 2)
        self.assertEqual(run(self.path, "--class", "bard").returncode, 2)


if __name__ == "__main__":
    unittest.main()
