#!/usr/bin/env python3
"""TBF #1045: razorfen_kraul leg 0 (roogug) run steps 29-41, plan_clearance on the changed rows.

The dev run rfk-dev-1-2003 paused twice at steps 29 and 38 of this stretch. plan_clearance's joiner rule finds why the rows
fight in chains: the packs stand 12-18 yd from each other, so a pull of one brings the next. Migration
2026_12_08_01_tortoisebots_plan_razorfen_kraul_roogug_joiners.sql makes each cluster ONE pull row that owns every unit that
would join (the rows' shape is pinned below), and forever/data/plans/pins-razorfen_kraul.tsv records the patroller findings the rows
cannot own. The test reads the shipped plan after every later migration (the terrace order migration moved leg 0's rows from
seq 24 on by one), runs the clearance on leg 0 seq 24-37 (the changed rows and the walks into them), and proves the rule bites:
the plan file's own rows fail the same check.

usage: python3 forever/tools/test_rfk_roogug_1045.py"""
import math
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import plan_clearance as PC  # noqa: E402
import test_plan_rows_forever as T  # noqa: E402

ROOT = os.path.dirname(HERE)
MIGRATION = os.path.join(ROOT, 'sql', 'world', '2026_12_08_01_tortoisebots_plan_razorfen_kraul_roogug_joiners.sql')
PINS = os.path.join(ROOT, 'data', 'plans', 'pins-razorfen_kraul.tsv')
FIRST = 29          # the stretch's first row in the shipped plan (the migration writes it as 28; the terrace order migration moved it by one)
STRETCH_LAST = 37   # the stretch's last pull row; the Roogug boss row follows at 40
LAST_OLD = 42       # the plan file's last leg 0 row the migration replaces
SCOPE = PC.scope_rows((0, 24, 37))
OLD_SCOPE = PC.scope_rows((0, 24, 41))


def plan_file():
    return T.read_plan(T.shipped()['razorfen_kraul'][0])


def merged():
    """The plan file after every later migration: the rows the server holds once the roogug and terrace migrations ran."""
    return T.final_plan('razorfen_kraul')


def stretch_pins():
    """The pins of the rows this test checks (leg 0 seq 24-38 of the shipped plan, the walk into the mound approach row
    included): the file also carries the terrace migration's rows, which this test does not exercise."""
    return {k: v for k, v in PC.load_pins(PINS).items() if k[0] == 0 and 24 <= k[1] <= 38}


class RoogugJoiners(unittest.TestCase):
    def test_the_changed_rows_are_clearance_clean_with_their_pins(self):
        steps, units = merged()
        pins = stretch_pins()
        errors, _ = PC.clearance(steps, units, 47, scope=SCOPE, waive=pins, unpulled_lanes=True)
        self.assertEqual(errors, [])
        # no pin outlives its finding (a deleted finding leaves its pin to be deleted too)
        self.assertEqual(PC.unused_pins(pins, steps, units, 47, scope=SCOPE, unpulled_lanes=True), [])

    def test_the_plan_files_own_rows_fail_the_same_check(self):
        """BEFORE: the rows this migration replaces carry the joiner findings (mutation proof of the check above)."""
        base = plan_file()
        steps = {(int(r['leg']), int(r['seq'])): r for r in base['ai_dungeon_step'][1]}
        errors, _ = PC.clearance(steps, base['ai_dungeon_step_unit'][1], 47, scope=OLD_SCOPE)
        joins = [e for e in errors if 'joins the fight' in e and 'lane' not in e]
        self.assertGreaterEqual(len(joins), 7, errors)

    def test_each_cluster_is_one_pull_that_owns_its_units(self):
        steps, units = merged()
        own = {}
        for u in units:
            own.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
        pulls = [(k, r) for k, r in sorted(steps.items()) if k[0] == 0 and FIRST <= k[1] <= STRETCH_LAST and r['kind'] == 'pull']
        self.assertEqual([k[1] for k, _ in pulls], [30, 31, 33, 34, 35, 36, 37])
        expect = {30: [4442, 4516, 4516, 4519], 31: [4518, 4518, 4532, 4532], 33: [4440], 34: [4623, 4623],
                  35: [4442, 4523, 4523], 36: [4442, 4442], 37: [4442]}
        for (leg, seq), row in pulls:
            got = sorted(int(u['entry']) for u in own[(leg, seq)])
            self.assertEqual(got, expect[seq], (seq, got))
            # the row's centre and radius hold every one of its required units (the run finds a pull's units inside the radius); the
            # patrol-role rows (a walker, a far joiner: group 10's 4516 20087336, a wider radius took Roogug's escort 20087334 in) are
            # owned for the clearance and never waited for
            for u in own[(leg, seq)]:
                d = math.hypot(float(u['x']) - float(row['x']), float(u['y']) - float(row['y']))
                if u['role'] == 'patrol':
                    continue
                self.assertLessEqual(d, float(row['radius']), (seq, u['entry'], d))
            self.assertLessEqual(len(str(row['comment'])), 255)
        # the approach rows (29 and 32) and the unchanged rows keep their places
        self.assertEqual((steps[(0, 29)]['kind'], float(steps[(0, 29)]['x']), float(steps[(0, 29)]['y'])), ('move', 2110.0, 1600.0))
        self.assertEqual((steps[(0, 32)]['kind'], float(steps[(0, 32)]['x']), float(steps[(0, 32)]['y'])), ('move', 2110.0, 1600.0))
        self.assertEqual(max(s for (leg, s) in steps if leg == 0), 40)
        # the Roogug boss row (it was seq 42) survives the migrations, renumbered, with the boss and both kill-first escorts
        boss = steps[(0, 40)]
        self.assertEqual((boss['kind'], int(boss['entry']), str(boss['entries'])), ('boss', 6168, '4516,4442'))
        self.assertEqual(sorted((u['entry'] and int(u['entry']), u['role']) for u in units if (int(u['leg']), int(u['seq'])) == (0, 40)),
                         [(4442, 'first'), (4516, 'first'), (6168, 'boss')])

    def test_no_spawn_of_a_listed_entry_stands_in_a_pull_that_is_not_its_own(self):
        """A pull takes every creature of its entries inside its radius: after the merge no spawn of those entries that is another
        row's (Roogug's two escorts, seq 37) may fall inside; the one allowed is group 10's own radius taking the 4442 patroller 20087345 (the plan
        file's row, unchanged)."""
        import plan_rows_forever as P
        steps, units = merged()
        spawns, _ = P.read_spawns(47)
        own = {}
        for u in units:
            own.setdefault((int(u['leg']), int(u['seq'])), []).append(u)
        strays = []
        for (leg, seq), row in sorted(steps.items()):
            if leg != 0 or not FIRST <= seq <= STRETCH_LAST or row['kind'] != 'pull':
                continue
            entries = {int(e) for e in str(row['entries']).split(',') if e}
            for sp in spawns:
                inside = sp['entry'] in entries and math.hypot(sp['x'] - float(row['x']), sp['y'] - float(row['y'])) <= float(row['radius']) \
                    and abs(sp['z'] - float(row['z'])) < 12
                mine = any(u['entry'] == sp['entry'] and math.hypot(sp['x'] - float(u['x']), sp['y'] - float(u['y'])) < 0.6 for u in own[(leg, seq)])
                if inside and not mine:
                    strays.append((seq, sp['guid'], sp['entry']))
        self.assertEqual(strays, [(30, 20087345, 4442)])

    def test_the_deletes_stay_inside_the_stretch_they_replace(self):
        """Both DELETEs are bounded to seq 28-42 (the plan file's leg 0 ends at 42): a step or unit row appended after it survives."""
        sql = open(MIGRATION).read()
        self.assertEqual(sql.count("`seq` BETWEEN 28 AND 42;"), 2)
        self.assertNotIn("`seq` >=", sql)
        base = plan_file()
        self.assertEqual(max(int(r['seq']) for r in base['ai_dungeon_step'][1] if int(r['leg']) == 0), LAST_OLD)

    def test_every_unit_row_stands_on_a_spawn(self):
        import plan_rows_forever as P
        steps, units = merged()
        spawns, _ = P.read_spawns(47)
        for u in units:
            if int(u['leg']) != 0 or int(u['seq']) < FIRST:
                continue
            on = [s for s in spawns if s['entry'] == int(u['entry']) and math.hypot(s['x'] - float(u['x']), s['y'] - float(u['y'])) < 0.6]
            self.assertTrue(on, f"unit {u['entry']} at {u['x']} {u['y']} (seq {u['seq']}) stands on no spawn")


if __name__ == '__main__':
    unittest.main()
