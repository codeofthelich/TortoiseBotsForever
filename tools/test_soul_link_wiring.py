#!/usr/bin/env python3
"""Wiring test: a Demonology warlock casts Soul Link (19028) on its demon.

Soul Link is a Demonology talent whose only target is the demon, and the warlock's own aura is the repeat-cast judge.
The row must exist in both engines: the non-combat upkeep links a fresh demon, and the combat row re-links one
resummoned mid-fight (Fel Domination, or a replacement after the pet died). The spell is 19028 in the Forever spell
audit and the preset build takes the talent.
"""
import csv
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ACTIONS = (ROOT / "ai/playerbot/strategy/warlock/WarlockActions.h").read_text(encoding="utf-8")
TRIGGERS_CPP = (ROOT / "ai/playerbot/strategy/warlock/WarlockTriggers.cpp").read_text(encoding="utf-8")
CONTEXT = (ROOT / "ai/playerbot/strategy/warlock/WarlockAiObjectContext.cpp").read_text(encoding="utf-8")
DEMONOLOGY = (ROOT / "ai/playerbot/strategy/warlock/DemonologyWarlockStrategy.cpp").read_text(encoding="utf-8")
SPELL_AUDIT = ROOT / "forever/data/spell-audit/class-spells.csv"
BUILD = ROOT / "forever/data/waterys/talent-builds.csv"


def strategy_body(name):
    start = DEMONOLOGY.index("void DemonologyWarlockBuffStrategy::" + name)
    end = DEMONOLOGY.index("\nvoid ", start + 1)
    return DEMONOLOGY[start:end]


class SoulLinkWiringTest(unittest.TestCase):
    def test_action_casts_on_the_demon_and_judges_the_aura(self):
        action = ACTIONS[ACTIONS.index("class CastSoulLinkAction"):ACTIONS.index("class CastSacrificeAction")]
        self.assertIn('CastSpellAction(ai, "soul link")', action)
        self.assertIn('GetTargetName() override { return "pet target"; }', action)
        self.assertIn('pet && pet->IsAlive()', action)
        self.assertIn('ai->HasAura("soul link", bot)', action)

    def test_trigger_reads_the_talent_spell_and_the_aura(self):
        body = TRIGGERS_CPP[TRIGGERS_CPP.index("bool SoulLinkTrigger::IsActive"):
                            TRIGGERS_CPP.index("std::string ai::OrderedPetWord")]
        self.assertIn("ai->HasSpell(19028)", body)
        self.assertIn("!ai->HasAura(19028, bot)", body)
        self.assertIn('AI_VALUE(Unit*, "pet target")', body)

    def test_registered_in_the_warlock_context(self):
        self.assertIn('creators["soul link"] = [](PlayerbotAI* ai) { return new SoulLinkTrigger(ai); };', CONTEXT)
        self.assertIn('creators["soul link"] = [](PlayerbotAI* ai) { return new CastSoulLinkAction(ai); };', CONTEXT)

    def test_demonology_buff_runs_it_in_and_out_of_combat(self):
        for name in ("InitCombatTriggers", "InitNonCombatTriggers"):
            body = strategy_body(name)
            self.assertIn('"soul link"', body, name)
            self.assertIn('NextAction("soul link"', body, name)

    def test_spell_and_talent_are_on_forever(self):
        with SPELL_AUDIT.open(encoding="utf-8", newline="") as fh:
            lines = (line for line in fh if not line.startswith("#"))
            rows = {row["name"]: row for row in csv.DictReader(lines) if row["class"] == "warlock"}
        self.assertIn("soul link", rows)
        self.assertEqual(rows["soul link"]["spell_ids"], "19028")
        with BUILD.open(encoding="utf-8", newline="") as fh:
            rows = list(csv.reader(fh))
        demonology = [row for row in rows if len(row) > 6 and row[1] == "warlock" and row[2] == "demonology"]
        self.assertTrue(demonology, "no Demonology preset row")
        self.assertTrue(any(row[6] == "Soul Link" for row in demonology), "Soul Link is not in the preset")


if __name__ == "__main__":
    unittest.main()
