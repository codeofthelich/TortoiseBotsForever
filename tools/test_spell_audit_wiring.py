#!/usr/bin/env python3
"""CI gate for tools/spell_audit.py: every spell name an action casts resolves on Forever for its class.

    python3 -m unittest tools/test_spell_audit_wiring.py

Fails on a new UNKNOWN name (an action whose spell no class spell on Forever carries: SpellIdValue would return 0
and the action would be skipped without a log line), on an allow.csv row that is no longer needed, and on a
constructor base the tool has no rule for. Fix a failure by renaming the spell to the Forever name, or, for a
deliberate Turtle-only action, add a row WITH a reason to forever/data/spell-audit/allow.csv.
"""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import spell_audit as sa  # noqa: E402


def names_of(source):
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, 'XActions.h')
        with open(path, 'w', encoding='utf-8') as handle:
            handle.write(source)
        found, problems = sa.action_names(path, 'XActions.h')
    return [name for name, _place in found], problems


class ParserTest(unittest.TestCase):
    def test_constructor_bases(self):
        names, problems = names_of('''
            class A : public CastSpellAction { A(PlayerbotAI* ai) : CastSpellAction(ai, "Fireball") {} };
            class B : public BuffOnPartyAction { B(PlayerbotAI* ai) : BuffOnPartyAction(ai, "arcane intellect") {} };
            class C { C(PlayerbotAI* ai) : CastMeleeAoeSpellAction(ai, "frost nova", 10.0f) {} };
        ''')
        self.assertEqual(names, ['fireball', 'arcane intellect', 'frost nova'])
        self.assertEqual(problems, [])

    def test_macros_and_helper_functions(self):
        names, _ = names_of('''
            inline std::string FreedomSpell() { return "blessing of freedom"; }
            BUFF_ACTION(CastFreedomAction, FreedomSpell());
            SPELL_ACTION(CastSmiteAction, "smite");
            GREATER_BUFF_PARTY_ACTION(CastBrillianceAction, "arcane brilliance", "arcane intellect");
            REACH_ACTION(ReachFoo, "charge", 25.0f);
            #define BUFF_ACTION(clazz, spell) class clazz
        ''')
        self.assertEqual(names, ['blessing of freedom', 'smite', 'arcane brilliance', 'arcane intellect'])

    def test_comments_do_not_count(self):
        names, _ = names_of('''
            // CastSpellAction(ai, "from a comment")
            /* class X : CastSpellAction(ai, "block comment") */
            class A { A(PlayerbotAI* ai) : CastSpellAction(ai, "real // spell") {} };
        ''')
        self.assertEqual(names, ['real // spell'])

    def test_not_spell_bases_are_skipped_and_new_bases_are_flagged(self):
        names, problems = names_of('''
            class A { A(PlayerbotAI* ai) : MovementAction(ai, "reach melee") {} };
            class B { B(PlayerbotAI* ai) : CastItemTargetAction(ai, "revive targets") {} };
            class C { C(PlayerbotAI* ai) : SomethingNewAction(ai, "mystery") {} };
        ''')
        self.assertEqual(names, [])
        self.assertEqual([kind for kind, _ in problems], ['UNCLASSIFIED'])

    def test_non_literal_spell_is_reported_not_guessed(self):
        names, problems = names_of('class A { A(PlayerbotAI* ai) : CastSpellAction(ai, kSpellName + "x") {} };')
        self.assertEqual(names, [])
        self.assertEqual([kind for kind, _ in problems], ['DYNAMIC'])

    def test_forwarding_constructor_parameter_is_not_a_name(self):
        names, problems = names_of('class T { T(PlayerbotAI* ai, std::string spell) : TrapOnTargetAction(ai, spell) {} };')
        self.assertEqual((names, problems), ([], []))

    def test_direct_cast_sites_are_audited(self):
        names, _ = names_of('''
            class V { bool Execute(Event& e) override { if (ai->CastSpell("vanish", bot)) return true;
                return !ai->CanCastSpell("shield slam", target); } };
        ''')
        self.assertEqual(names, ['vanish', 'shield slam'])

    def test_runtime_spell_lists_are_audited(self):
        names, _ = names_of('''
            class P { bool Execute(Event& e) override {
                std::vector<std::string> polySpells;
                polySpells.push_back("polymorph: turtle");
                altBlessings.push_back("x");
            } };
        ''')
        self.assertEqual(names, ['polymorph: turtle'])

    def test_pet_spells_are_tagged(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, 'PetActions.h')
            with open(path, 'w', encoding='utf-8') as handle:
                handle.write('class A { A(PlayerbotAI* ai) : CastPetSpellAction(ai, "torment") {} };')
            found, _ = sa.action_names(path, 'PetActions.h')
        self.assertTrue(found[0][1].startswith('pet:'))


class ExtractTest(unittest.TestCase):
    def test_build_initialises_the_name_index_once(self):
        path = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'forever', 'tools', 'spell_audit_extract.py')
        with open(path, encoding='utf-8') as handle:
            text = handle.read()
        build = text[text.index('\ndef build('):]
        build = build[:build.index('\ndef ', 1)]
        lines = [line.strip() for line in build.splitlines()]
        self.assertEqual(lines.count('names = {}'), 1)

    def test_talent_ids_come_from_the_talent_row_not_from_another_class(self):
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'forever', 'tools'))
        import spell_audit_extract as ex
        names = {16188: "nature's swiftness", 17116: "nature's swiftness", 99: 'shaman only'}
        abilities = [(134, 17116, 0), (373, 16188, 0), (373, 99, 0)]
        with tempfile.TemporaryDirectory() as tmp:
            trees = os.path.join(tmp, 'trees.csv')
            with open(trees, 'w', encoding='utf-8') as handle:
                handle.write('class,tree,tab,row,gate,node,talent_id,max_rank,parents,name\n'
                             "druid,1,0,0,0,1,5,1,,Nature's Swiftness\n"
                             'druid,1,0,0,0,2,,1,,Shaman Only\n')
            old = ex.TALENT_TREES
            ex.TALENT_TREES = trees
            try:
                table = ex.build((names, abilities, {5: [17116]}), {c: {} for c in ex.CLASS_ID.values()}, set(), {})
            finally:
                ex.TALENT_TREES = old
        druid = {k: v for k, v in table.items() if k[0] == 'druid'}
        self.assertIn(('druid', 17116), druid)
        self.assertNotIn(('druid', 16188), druid)
        self.assertNotIn(('druid', 99), druid)
        self.assertEqual(druid[('druid', 'name:shaman only')][1], {'talent'})  # a label only: no id, resolves nothing


class AuditTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.snapshot = sa.load_snapshot()
        cls.result = sa.audit(snapshot=cls.snapshot)

    def test_snapshot_covers_every_class(self):
        for klass in sa.CLASSES:
            self.assertGreater(len(self.snapshot.get(klass, {})), 50, klass)
        self.assertGreater(len(self.snapshot.get('common', {})), 10)
        self.assertIn('frostbolt', self.snapshot['mage'])
        self.assertIn('blessing of protection', self.snapshot['paladin'])

    def test_every_action_name_resolves_or_is_allowed(self):
        self.assertEqual(sa.failures(self.result), [])

    def test_the_tool_sees_the_actions(self):
        self.assertGreater(sum(d['actions'] for d in self.result['classes'].values()), 400)
        for klass in sa.CLASSES:
            self.assertGreater(self.result['classes'][klass]['actions'], 30, klass)

    def test_a_changed_direct_cast_name_fails(self):
        # Vanish is cast by name in RogueActions.h Execute, apart from the constructor name.
        path = os.path.join(sa.STRATEGY, 'rogue', 'RogueActions.h')
        with open(path, encoding='utf-8') as handle:
            text = handle.read()
        self.assertIn('CastSpell("vanish"', text)
        names, _ = names_of(text.replace('CastSpell("vanish"', 'CastSpell("vanish_typo"'))
        self.assertIn('vanish_typo', names)
        self.assertNotIn('vanish_typo', self.snapshot['rogue'])

    def test_the_growl_fallback_of_the_pull_strategy_is_audited(self):
        # DruidPullStrategy.cpp names Growl at a cast site; it is not an *Actions file.
        path = os.path.join(sa.STRATEGY, 'druid', 'DruidPullStrategy.cpp')
        self.assertIn(path, sa.strategy_sources('druid'))
        with open(path, encoding='utf-8') as handle:
            text = handle.read()
        self.assertRegex(text, r'CanCastSpell\(\s*"growl"')
        with tempfile.TemporaryDirectory() as tmp:
            typo = os.path.join(tmp, 'DruidPullStrategy.cpp')
            with open(typo, 'w', encoding='utf-8') as handle:
                handle.write(text.replace('"growl"', '"growll"'))
            names = [n for n, _ in sa.direct_cast_names(typo, 'x')]
        self.assertIn('growll', names)
        self.assertNotIn('growll', self.snapshot['druid'])

    def test_a_talent_label_without_a_spell_id_does_not_resolve(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, 'snap.csv')
            with open(path, 'w', encoding='utf-8') as handle:
                handle.write('class,name,spell_ids,sources,min_level\nmage,frostbolt,,talent,\nmage,fireball,133;143,line,\n')
            snapshot = sa.load_snapshot(path)
        self.assertNotIn('frostbolt', snapshot['mage'])
        self.assertIn('fireball', snapshot['mage'])

    def test_a_name_missing_from_the_snapshot_fails(self):
        trimmed = {k: dict(v) for k, v in self.snapshot.items()}
        del trimmed['mage']['frostbolt']
        result = sa.audit('mage', snapshot=trimmed)
        self.assertIn('frostbolt', result['classes']['mage']['unknown'])
        self.assertTrue(sa.failures(result))

    def test_allow_rows_need_reasons_and_go_stale(self):
        allow = sa.load_allow()
        self.assertTrue(all(reason.strip() for reason in allow.values()))
        result = sa.audit(snapshot=self.snapshot, allow={**allow, ('mage', 'frostbolt'): 'not needed'})
        self.assertIn(('mage', 'frostbolt'), result['stale'])
        self.assertTrue(any('no longer needed' in line for line in sa.failures(result)))

    def test_without_the_allow_list_known_gaps_are_reported(self):
        result = sa.audit(snapshot=self.snapshot, allow={})
        unknown = {name for data in result['classes'].values() for name in data['unknown']}
        self.assertIn('master strike', unknown)  # a Turtle-only action

    def test_allow_rows_without_a_reason_are_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, 'allow.csv')
            with open(path, 'w', encoding='utf-8') as handle:
                handle.write('class,name,reason\nmage,frostbolt,\n')
            with self.assertRaises(SystemExit):
                sa.load_allow(path)


if __name__ == '__main__':
    unittest.main()
