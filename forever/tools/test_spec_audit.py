#!/usr/bin/env python3
"""Pins for forever/tools/spec_audit.py (#210 phase A).

  * rule 3: the level-60 known model per spec (talent in the build, talent left out, trainer at 60, trainer above
    60, a kBookSpells id, a class-line-only spell, a spell the class lacks, an allow.csv row);
  * rule 5: a trigger's `ai->HasSpell("pyroblast")` is dead for a frost build and live for a fire build, and a
    condition the regex cannot read is `unread`;
  * `--check` passes on the nine committed tables and fails when one of them is edited.

Run: python3 -m unittest forever/tools/test_spec_audit.py
"""
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import spec_audit  # noqa: E402

ROOT = spec_audit.ROOT


def entry(sources, ids=(100,), level=None, line=1):
    return {'ids': list(ids), 'sources': set(sources.split('+')), 'level': level, 'line': line}


class KnownAt60Test(unittest.TestCase):
    """Rule 3: what a spec knows at level 60."""

    def context(self, table, build=(), book=(), allow=None):
        return spec_audit.SpecContext('mage', 'fire', table, set(build), set(book), allow or {})

    def test_talent_in_build_is_yes_talent(self):
        context = self.context({'pyroblast': entry('talent')}, build={'pyroblast'})
        self.assertEqual(context.status('pyroblast')[0], 'yes-talent')

    def test_talent_not_taken_is_no_talent(self):
        context = self.context({'pyroblast': entry('talent')})
        self.assertEqual(context.status('pyroblast')[0], 'no-talent')

    def test_talent_not_taken_beats_line_and_trainer(self):
        context = self.context({'pyroblast': entry('line+talent+trainer', level=1)})
        self.assertEqual(context.status('pyroblast')[0], 'no-talent')

    def test_trainer_at_60_is_yes(self):
        context = self.context({'fireball': entry('line+trainer', level=60)})
        self.assertEqual(context.status('fireball')[0], 'yes')

    def test_trainer_above_60_is_not_yes(self):
        context = self.context({'fireball': entry('trainer', level=62)})
        self.assertNotEqual(context.status('fireball')[0], 'yes')

    def test_book_spell_is_yes(self):
        context = self.context({'frostbolt': entry('line', ids=(200,))}, book={200})
        self.assertEqual(context.status('frostbolt')[0], 'yes')

    def test_line_only_is_line_only(self):
        context = self.context({'shoot': entry('line')})
        self.assertEqual(context.status('shoot')[0], 'line-only')

    def test_missing_spell_is_no(self):
        context = self.context({})
        self.assertEqual(context.status('summon water elemental')[0], 'no')

    def test_allow_row_is_allow(self):
        context = self.context({}, allow={('mage', 'icicles'): 'no Forever equivalent'})
        self.assertEqual(context.status('icicles')[0], 'allow')

    def test_common_row_is_yes(self):
        # a pet form or a racial: the class trainer never teaches it, but the pet/race knows the spell
        context = spec_audit.SpecContext('warlock', 'affliction', {}, set(), set(), {},
                                         {'torment': entry('named')})
        self.assertEqual(context.status('torment'), ('yes', 'common row: pet/racial spell on Forever'))

    def test_known_ids_cover_known_rows_and_book_spells(self):
        table = {'pyroblast': entry('talent', ids=(11366,)), 'fireball': entry('trainer', ids=(133,), level=1)}
        context = self.context(table, build={'pyroblast'}, book={200})
        self.assertEqual(context.ids_known(), {200, 11366, 133})


class DeadConditionTest(unittest.TestCase):
    """Rule 5: dead/live conditions of a class trigger file."""

    SOURCE = 'ai/playerbot/strategy/mage/MageTriggers.cpp'

    def test_has_spell_is_dead_for_frost_and_live_for_fire(self):
        text = 'bool FireBlastTrigger::IsActive()\n{\n    return ai->HasSpell("pyroblast");\n}\n'
        conditions = spec_audit.find_conditions(text, self.SOURCE)
        self.assertEqual(len(conditions), 1)
        table = {'pyroblast': entry('talent')}
        fire = spec_audit.SpecContext('mage', 'fire', table, {'pyroblast'}, set(), {})
        frost = spec_audit.SpecContext('mage', 'frost', table, set(), set(), {})
        self.assertEqual(spec_audit.evaluate(conditions[0], fire), ('live', 'talent node is in the build'))
        self.assertEqual(spec_audit.evaluate(conditions[0], frost)[0], 'dead')

    def test_has_spell_by_id_uses_the_known_ids(self):
        text = 'bool FireBlastTrigger::IsActive() { return bot->HasSpell(11366); }\n'
        conditions = spec_audit.find_conditions(text, self.SOURCE)
        self.assertEqual(len(conditions), 1)
        table = {'pyroblast': entry('talent', ids=(11366,))}
        fire = spec_audit.SpecContext('mage', 'fire', table, {'pyroblast'}, set(), {})
        self.assertEqual(spec_audit.evaluate(conditions[0], fire)[0], 'live')

    def test_unreadable_condition_is_unread(self):
        text = 'bool X::IsActive() { return ai->HasAura(RANK_MACRO, bot); }\n'
        conditions = spec_audit.find_conditions(text, self.SOURCE)
        self.assertEqual(conditions[0]['kind'], 'unread')
        context = spec_audit.SpecContext('mage', 'fire', {}, set(), set(), {})
        self.assertEqual(spec_audit.evaluate(conditions[0], context)[0], 'unread')

    def test_aura_on_a_target_is_out_of_scope(self):
        text = 'bool X::IsActive() { return ai->HasAura("living bomb", target); }\n'
        self.assertEqual(spec_audit.find_conditions(text, self.SOURCE), [])


class CheckTablesTest(unittest.TestCase):
    """`--check` against the committed tables."""

    def test_check_passes_on_committed_tables(self):
        self.assertEqual(spec_audit.check_tables(ROOT), [])

    def test_check_fails_on_an_edited_table(self):
        tables, _summary = spec_audit.build_tables(ROOT)
        rel = sorted(tables)[0]
        tables[rel] += 'fire\tspell\tedited\tno\t-\t-\n'
        problems = spec_audit.check_tables(ROOT, tables)
        self.assertTrue(any(rel in problem for problem in problems), problems)


if __name__ == '__main__':
    unittest.main()
