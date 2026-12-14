"""Protection paladin emergency self-heal wiring (arena sweep 2026-12-11).

A level 60 protection paladin won every even and +3 arena fight and lost
three of its four fights with two mobs on it; the sweep logged no Holy Light, Flash of
Light or Lay on Hands cast in 12 fights. The spec had no self-heal rows of
its own, only the base Lay on Hands row. These tests pin the ladder and its
order against Lay on Hands and Templar's Bulwark.

Run: python3 -m unittest tools/test_protection_self_heal_wiring.py
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
PALADIN = ROOT / "ai/playerbot/strategy/paladin"


def combat_rows(path, strategy):
    """(trigger, [(action, relevance)]) for the strategy's combat triggers."""
    text = path.read_text()
    start = text.index(strategy + "::InitCombatTriggers")
    end = text.index(strategy + "::InitNonCombatTriggers")
    body = text[start:end]
    rows = []
    for match in re.finditer(r"TriggerNode\(", body):
        depth, i = 1, match.end()
        while depth and i < len(body):
            if body[i] == "(":
                depth += 1
            elif body[i] == ")":
                depth -= 1
            i += 1
        args = body[match.end():i - 1]
        trigger = re.search(r'"([^"]+)"', args).group(1)
        actions = [(a, r.strip()) for a, r in re.findall(
            r'NextAction\("([^"]+)",\s*([^()]*?(?:\([^)]*\))?)\s*\)', args)]
        rows.append((trigger, actions))
    return rows


def actions_for(rows, trigger):
    return [actions for t, actions in rows if t == trigger]


def has_action(rows, trigger, action, relevance):
    return any((action, relevance) in actions for actions in actions_for(rows, trigger))


class ProtectionSelfHealTest(unittest.TestCase):
    def setUp(self):
        self.rows = combat_rows(PALADIN / "ProtectionPaladinStrategy.cpp",
                                "ProtectionPaladinStrategy")

    def test_critical_row_bubbles_then_heals(self):
        # Order matters: the bubble is the fallback line for the heal, so it
        # is listed first inside the node.
        self.assertIn([("divine shield", "ACTION_EMERGENCY + 1"),
                       ("holy light", "ACTION_EMERGENCY")],
                      actions_for(self.rows, "critical health"))

    def test_low_band_casts_holy_light(self):
        self.assertTrue(has_action(self.rows, "low health", "holy light",
                                   "ACTION_MEDIUM_HEAL"))

    def test_bulwark_stays_below_the_heal_ladder(self):
        # Bulwark absorbs in the same band and applies Forbearance; it keeps
        # its own slot above the low-band heal.
        self.assertTrue(has_action(self.rows, "low health", "templar's bulwark",
                                   "ACTION_EMERGENCY - 1"))

    def test_lay_on_hands_stays_above_the_bubble(self):
        base = combat_rows(PALADIN / "PaladinStrategy.cpp", "PaladinStrategy")
        self.assertTrue(has_action(base, "critical health", "lay on hands",
                                   "ACTION_EMERGENCY + 2"))


if __name__ == "__main__":
    unittest.main()
