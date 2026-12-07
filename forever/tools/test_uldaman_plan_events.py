#!/usr/bin/env python3
"""Uldaman migration generation and explicit three-boss requirements, no compiler."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import plan_rows_forever as p

ROOT = Path(__file__).resolve().parents[1]
OLD = ROOT / 'sql/world/2026_11_29_10_tortoisebots_plan_uldaman.sql'
NEW = ROOT / 'sql/world/2026_12_04_00_tortoisebots_plan_uldaman.sql'


def generate(tables, path):
    header = [line for line in NEW.read_text().splitlines() if line.startswith('--') and not line.startswith('-- uldaman: map ')]
    p.write(path, header + [''],
            tables['ai_dungeon_plan'][1][0], tables,
            tables['ai_dungeon_step'][1], tables['ai_dungeon_step_unit'][1])


class LostDwarves(unittest.TestCase):
    def test_generated_and_idempotent(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / 'plan.sql'
            generate(p.parse_sql(OLD.read_text()), output)
            self.assertEqual(output.read_bytes(), NEW.read_bytes())
            generate(p.parse_sql(NEW.read_text()), output)
            self.assertEqual(output.read_bytes(), NEW.read_bytes())

    def test_required_individual_bosses_before_chest(self):
        t = p.parse_sql(NEW.read_text())
        steps = t['ai_dungeon_step'][1]
        chest = next(i for i, s in enumerate(steps) if s['kind'] == 'loot' and s['entry'] == 123329)
        bosses = steps[chest-3:chest]
        self.assertEqual([s['entry'] for s in bosses], [6906, 6907, 6908])
        for s in bosses:
            self.assertEqual(s['kind'], 'boss')
            self.assertTrue(s['flags'] & 262144)
            self.assertFalse(s['flags'] & 4096)
            units = [u for u in t['ai_dungeon_step_unit'][1] if (u['leg'], u['seq']) == (s['leg'], s['seq'])]
            self.assertEqual([(u['entry'], u['role']) for u in units], [(s['entry'], 'boss')])
            self.assertEqual([s[a] for a in 'xyz'], [units[0][a] for a in 'xyz'])
        self.assertEqual(steps[chest]['item'], 7740)

    def test_other_legs_and_item_dependencies_unchanged(self):
        old, new = (p.parse_sql(f.read_text()) for f in (OLD, NEW))
        for table in ('ai_dungeon_leg', 'ai_dungeon_leg_need'):
            self.assertEqual(old.get(table), new.get(table))
        for table in ('ai_dungeon_step', 'ai_dungeon_step_unit'):
            self.assertEqual([r for r in old[table][1] if r['leg'] != 0],
                             [r for r in new[table][1] if r['leg'] != 0])
        for leg in new['ai_dungeon_leg'][1]:
            seqs = [s['seq'] for s in new['ai_dungeon_step'][1] if s['leg'] == leg['leg']]
            self.assertEqual(seqs, list(range(len(seqs))))


if __name__ == '__main__':
    unittest.main()
