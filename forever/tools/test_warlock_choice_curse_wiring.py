#!/usr/bin/env python3
"""One curse mapping: the saved `.bot choice curse` order, a new one and the manual alias cast the same spell.

Forever merged Curse of Shadow into Curse of the Elements. `.bot choice` and the addon validate a new
word by asking the bot's book for `ChoiceSpell(kind, word)`, so the shared resolver must give "shadow"
the merged curse. The curse rows read the saved word too, and they must not carry a second mapping:
`OrderedCurseFor` resolves through the same `ChoiceSpell`, so an order saved as "shadow" before the
merge still casts Curse of the Elements.

The manual `curse shadow` strategy is the same player order: it registers the Elements trigger and
action, so every gate that lifts the automatic curse rules for `curse elements` must lift them for the
alias as well. `CurseElementsOrdered` is the one answer the trigger and the cast share, so a saved
choice selects the same spread target on both sides, and an accepted order replaces the bot's own
running curse instead of waiting for it to expire.

The order works in both directions (Elements to Weakness and back) because the slot guard asks whether
this exact cast is the player's order, and the debuff cap lets that ordered cast through only when it
replaces the caster's own curse in place (the count stays flat).

One order per slot: the core keeps one Curse and one Bane slot per warlock, so a saved order and a
manual row that name two curses in the same slot are two orders for one aura. The saved order wins,
and the trigger gate, the slot guard and the cap exception all ask that one resolution, so the stale
row cannot swap the aura back every cast.

    python3 forever/tools/test_warlock_choice_curse_wiring.py
"""
import os
import re
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
TRIGGERS = 'ai/playerbot/strategy/warlock/WarlockTriggers.cpp'
TRIGGER_HEADER = 'ai/playerbot/strategy/warlock/WarlockTriggers.h'
ACTIONS = 'ai/playerbot/strategy/warlock/WarlockActions.h'
ORDER = 'ai/playerbot/strategy/warlock/WarlockCurseOrder.h'
POLICY = 'runtime/policy/class/WarlockCurseSlotPolicy.h'
GENERIC_HEADER = 'ai/playerbot/strategy/triggers/GenericTriggers.h'
GENERIC_SOURCE = 'ai/playerbot/strategy/triggers/GenericTriggers.cpp'


def read(rel):
    with open(os.path.join(ROOT, rel), encoding='utf-8') as f:
        return f.read()


def function(text, signature, end="\n}\n"):
    start = text.index(signature)
    return text[start:text.index(end, start)]


def klass(text, signature):
    start = text.index(signature)
    return text[start:text.index('\n    };\n', start)]


class WarlockChoiceCurse(unittest.TestCase):
    def test_the_saved_order_uses_the_shared_resolver(self):
        fn = function(read(ORDER), 'inline std::string OrderedCurseFor(PlayerbotAI* ai)')
        self.assertIn('ChoiceSpell(CHOICE_CURSE, stored)', fn)
        # A hand-rolled second mapping is what let a saved "shadow" and a new
        # "shadow" order disagree.
        self.assertNotIn('"curse of " +', fn)
        # A respec that does not know the ordered curse falls back to auto.
        self.assertIn('HasSpell(want)', fn)
        self.assertIn('if (want.empty())', fn)

    def test_the_manual_alias_is_the_same_player_order(self):
        policy = read(POLICY)
        elements = function(policy, 'WarlockCurseManualStrategies', '\n}')
        for name in ('"curse elements"', '"curse shadow"'):
            self.assertIn(name, elements, 'the manual-order table drops %s' % name)
        helper = function(read(ORDER), 'inline bool CurseElementsManual(PlayerbotAI* ai)')
        self.assertIn('CurseManualRowActive(ai, "curse of the elements")', helper)

    def test_both_manual_rows_answer_to_the_alias(self):
        trig = read(TRIGGERS)
        for signature in ('bool CurseOfTheElementsTrigger::IsActive()',
                          'bool CurseOfTheElementsOnAttackerTrigger::IsActive()'):
            body = function(trig, signature)
            # The manual alias is still passed to the row gate; the shared
            # resolution decides whether another saved order overrides it.
            self.assertIn('ChoiceCurseRowActive(ai, "curse of the elements", CurseElementsManual(ai))', body)
        main = function(trig, 'bool CurseOfTheElementsTrigger::IsActive()')
        self.assertIn('CurseElementsOrdered(ai)', main)
        # One spelling of the order: no site tests only the `curse elements` name.
        self.assertIsNone(re.search(r'HasStrategy\("curse elements"', trig))
        self.assertIsNone(re.search(r'HasStrategy\("curse elements"', read(ACTIONS)))

    def test_one_predicate_selects_the_spread_target(self):
        # A saved `shadow` order is not a combat strategy, so a trigger that
        # picked the ignored-health target while the cast did not would queue a
        # cast with no target. Both ask the same question.
        spread = function(read(TRIGGERS), 'Value<Unit*>* CurseOfTheElementsOnAttackerTrigger::GetTargetValue()')
        action = function(klass(read(ACTIONS), 'class CastCurseOfTheElementsOnAttackerAction'),
                          'std::string GetTargetName() override', '\n        }')
        for body in (spread, action):
            self.assertIn('CurseElementsOrdered(ai)', body)
            self.assertIn('"warlock spread attacker manual"', body)
            self.assertNotIn('OrderedCurseFor(ai) ==', body, 'a second saved-order test besides the shared one')
        helper = function(read(ORDER), 'inline bool CurseElementsOrdered(PlayerbotAI* ai)')
        self.assertIn('CurseCastPlayerOrdered(ai, "curse of the elements")', helper)

    def test_an_ordered_cast_replaces_the_running_curse_either_way(self):
        # The slot guard asks whether THIS cast is the player's order, so an
        # order can replace a curse it did not place (Elements to Weakness and
        # back); a class-level one-way exception cannot answer that.
        slot = klass(read(ACTIONS), 'class CastCurseSlotAction')
        guard = slot[slot.index('bool isUseful() override'):slot.index('bool Execute(Event& event) override')]
        self.assertIn('bool const playerOrdered = CurseCastPlayerOrdered(ai, GetSpellName());', guard)
        self.assertIn('ai->HasAura(curse, target, false, true)', guard)
        # A running curse that is itself an order for the same slot stays, so
        # two equal orders do not swap the aura every cast.
        self.assertIn('sameSlot && CurseCastPlayerOrdered(ai, curse)', guard)
        self.assertIn('WarlockCurseSwapsRunning', guard)
        self.assertNotIn('MayReplaceOwnCurse', read(ACTIONS))
        # Elements is one ordered curse among several; it gets no separate rule.
        ordered = klass(read(ACTIONS), 'class CastCurseOfTheElementsAction')
        self.assertNotIn('CurseElementsOrdered', ordered)
        # The shared predicate is the saved order OR the cast's own manual row.
        predicate = function(read(ORDER), 'inline bool CurseCastPlayerOrdered(PlayerbotAI* ai, std::string const& spell)')
        self.assertIn('WarlockCurseIsPlayerOrdered(OrderedCurseFor(ai), spell, CurseManualRowActive(ai, spell))',
                      predicate)

    def test_one_effective_order_per_slot(self):
        # A saved `.bot choice curse weakness` beside a stale `curse shadow`
        # row is two orders for one Curse slot. Without a resolution both
        # bypassed the running-curse guard and swapped the aura every cast;
        # every gate must ask the one resolution, which lets the saved order
        # win and stands the stale row down.
        resolve = function(read(POLICY), 'inline bool WarlockCurseIsPlayerOrdered(std::string const& orderedCurse')
        self.assertIn('if (orderedCurse == castCurse)', resolve)
        self.assertIn('return manualRow && WarlockCurseIsBane(orderedCurse) != WarlockCurseIsBane(castCurse);',
                      resolve)

        row_gate = function(read(TRIGGERS), 'bool ChoiceCurseRowActive(PlayerbotAI* ai, char const* row, bool manual)')
        self.assertIn('WarlockCurseIsPlayerOrdered(ordered, row, manual)', row_gate)
        snare = function(read(TRIGGERS), 'bool CurseOfExhaustionSnareTrigger::IsActive()')
        self.assertIn('CurseCastPlayerOrdered(ai, "curse of exhaustion")', snare)

        helper = function(read(ORDER), 'inline bool CurseCastPlayerOrdered(PlayerbotAI* ai, std::string const& spell)')
        self.assertIn('WarlockCurseIsPlayerOrdered(OrderedCurseFor(ai), spell, CurseManualRowActive(ai, spell))',
                      helper)
        cap = function(read(ORDER), 'inline bool CurseOrderReplacesOwnCurse')
        self.assertIn('CurseCastPlayerOrdered(ai, spell)', cap)

    def test_spread_rows_cast_only_the_effective_order(self):
        # A saved Doom order owns the Bane slot on every target. A stale
        # `curse agony` row used to queue Agony on an attacker the bot had
        # switched away from, replacing the Doom already there.
        spread = function(read(POLICY), 'inline bool WarlockCurseSpreadCasts(bool anyOrder, bool castPlayerOrdered)')
        self.assertIn('return !anyOrder || castPlayerOrdered;', spread)

        helper = function(read(ORDER), 'inline bool CurseSpreadCastAllowed(PlayerbotAI* ai')
        self.assertIn('!OrderedCurseFor(ai).empty()', helper)
        self.assertIn('CurseCastPlayerOrdered(ai, spell)', helper)

        trig = read(TRIGGERS)
        rows = (('curse of agony', 'CurseOfAgonyOnAttackerTrigger'),
                ('curse of doom', 'CurseOfDoomOnAttackerTrigger'),
                ('curse of recklessness', 'CurseOfRecklessnessOnAttackerTrigger'),
                ('curse of weakness', 'CurseOfWeaknessOnAttackerTrigger'),
                ('curse of tongues', 'CurseOfTonguesOnAttackerTrigger'))
        for spell, name in rows:
            body = function(trig, 'bool %s::IsActive()' % name)
            self.assertIn('ChoiceCurseRowActive(ai, "%s", CurseManualRowActive(ai, "%s"))' % (spell, spell), body)
            self.assertIn('DebuffOnAttackerTrigger::IsActive()', body)

        actions = read(ACTIONS)
        base = klass(actions, 'class CastCurseOnAttackerAction')
        self.assertIn('class CastCurseOnAttackerAction : public CastRangedDebuffSpellOnAttackerAction', base)
        self.assertIn('CurseSpreadCastAllowed(ai, GetSpellName())', base)
        self.assertIn('CastRangedDebuffSpellOnAttackerAction::isUseful()', base)
        for name in ('CastCurseOfAgonyOnAttackerAction', 'CastCurseOfDoomOnAttackerAction',
                     'CastCurseOfTheElementsOnAttackerAction', 'CastCurseOfRecklessnessOnAttackerAction',
                     'CastCurseOfWeaknessOnAttackerAction', 'CastCurseOfTonguesOnAttackerAction'):
            self.assertIn('class %s : public CastCurseOnAttackerAction' % name, actions,
                          '%s would still overwrite the order on a spread target' % name)

    def test_an_ordered_curse_goes_through_the_debuff_cap(self):
        # The trigger cap keeps new debuffs off a full target. An ordered curse
        # replaces this caster's own curse in the same slot, so the count stays
        # flat and the cast must go through; the automatic pick keeps the cap.
        base = function(read(GENERIC_HEADER), 'class DebuffTrigger', '\n    };')
        self.assertIn('virtual bool IgnoresDebuffCap() { return false; }', base)
        self.assertIn('!HasMaxDebuffs() || IgnoresDebuffCap()', read(GENERIC_SOURCE))

        policy = read(POLICY)
        replaces = function(policy, 'WarlockCurseReplacesAtCap')
        self.assertIn('return playerOrdered && ownCurseInSameSlot;', replaces)

        helper = function(read(ORDER), 'inline bool CurseOrderReplacesOwnCurse')
        self.assertIn('WarlockCurseReplacesAtCap(CurseCastPlayerOrdered(ai, spell),', helper)
        self.assertIn('HasMyCurseInSlot(ai, target, spell)', helper)

        header = read(TRIGGER_HEADER)
        hook = 'bool IgnoresDebuffCap() override { return CurseOrderReplacesOwnCurse(ai, spell, GetTarget()); }'
        self.assertIn('class WarlockCurseTrigger : public DebuffTrigger', header)
        self.assertIn(hook, klass(header, 'class WarlockCurseTrigger'))
        for name in ('ChoiceCurseTrigger', 'CurseOfAgonyTrigger', 'CurseOfDoomTrigger',
                     'CurseOfTheElementsTrigger', 'CurseOfRecklessnessTrigger',
                     'CurseOfWeaknessTrigger', 'CurseOfTonguesTrigger'):
            self.assertIn('class %s : public WarlockCurseTrigger' % name, header,
                          '%s would stay capped when the player ordered it' % name)
        # Exhaustion is a curse in a snare chassis, so it carries the hook itself.
        snare = klass(header, 'class CurseOfExhaustionSnareTrigger')
        self.assertIn(hook, snare)


if __name__ == '__main__':
    unittest.main(verbosity=2)
