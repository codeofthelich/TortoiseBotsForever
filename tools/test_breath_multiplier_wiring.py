#!/usr/bin/env python3
"""Wiring pin: a stealthed (or prowling) bot comes up for breath (bfd-full-1500).

Blackfathom Deeps, 2026-12-09: the rogue Bfrog drowned twice while stealthed. The breath watch (ai::SurfaceForBreath)
ordered "surface for breath" every tick, but the stealth allow-lists zeroed it
("Multiplier stealthed made action surface for breath useless"), and the wait-for-attack multiplier zeroed it too;
only PassiveMultiplier let it through. These checks pin "surface for breath" inside each multiplier's allow-list
expression itself -- the operator form, so the one-line comment beside it can never pass on its own.
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def function_body(text, signature_regex):
    m = re.search(signature_regex, text)
    assert m, f"function not found: {signature_regex}"
    brace = text.index("{", m.end())
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace:i + 1]
    raise AssertionError("unbalanced braces")


class BreathMultiplierWiringTest(unittest.TestCase):
    def test_rogue_stealth_allows_surface_for_breath(self):
        src = (ROOT / "ai/playerbot/strategy/rogue/RogueStrategy.cpp").read_text()
        body = function_body(src, r"float GetValue\(Action\* action\) override")
        self.assertIn('(actionName == "surface for breath") ||', body)

    def test_prowling_druid_allows_surface_for_breath(self):
        src = (ROOT / "ai/playerbot/strategy/druid/DpsFeralDruidStrategy.cpp").read_text()
        body = function_body(src, r"float GetValue\(Action\* action\) override")
        self.assertIn('(actionName == "surface for breath") ||', body)

    def test_wait_for_attack_allows_surface_for_breath(self):
        src = (ROOT / "ai/playerbot/strategy/generic/CombatStrategy.cpp").read_text()
        body = function_body(src, r"float WaitForAttackMultiplier::GetValue\(Action\* action\)")
        self.assertIn('(actionName != "surface for breath") &&', body)

    def test_passive_multiplier_allows_surface_for_breath(self):
        src = (ROOT / "ai/playerbot/strategy/PassiveMultiplier.cpp").read_text()
        body = function_body(src, r"PassiveMultiplier::PassiveMultiplier\(PlayerbotAI\* ai\)")
        self.assertIn('allowedActions.push_back("surface for breath");', body)


if __name__ == "__main__":
    unittest.main()
