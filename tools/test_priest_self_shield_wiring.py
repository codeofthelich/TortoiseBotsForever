"""Discipline/holy priest self-shield wiring (arena sweep 2026-12-11).

A level 60 discipline priest won every even and +3 arena fight and lost most
fights with two mobs on it. The party heal ladder shields before the cast-time
heal, but the priest's own bands went straight to the heal; the only self
shield row sat at ACTION_HIGH, below every heal. These tests pin the self
ladder for both healer specs and keep the party ladder unchanged.

Run: python3 -m unittest tools/test_priest_self_shield_wiring.py
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
PRIEST = ROOT / "ai/playerbot/strategy/priest"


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


class PriestSelfShieldTest(unittest.TestCase):
    def check_healer(self, path, strategy):
        rows = combat_rows(path, strategy)
        self.assertTrue(has_action(rows, "critical health", "power word: shield",
                                   "ACTION_CRITICAL_HEAL + 1"))
        self.assertTrue(has_action(rows, "low health", "power word: shield",
                                   "ACTION_MEDIUM_HEAL + 4"))

    def test_discipline_shields_itself_first(self):
        self.check_healer(PRIEST / "DisciplinePriestStrategy.cpp",
                          "DisciplinePriestStrategy")

    def test_holy_shields_itself_first(self):
        self.check_healer(PRIEST / "HolyPriestStrategy.cpp", "HolyPriestStrategy")

    def test_discipline_party_ladder_is_unchanged(self):
        rows = combat_rows(PRIEST / "DisciplinePriestStrategy.cpp",
                           "DisciplinePriestStrategy")
        self.assertTrue(has_action(rows, "party member critical health",
                                   "power word: shield on party", "ACTION_CRITICAL_HEAL + 1"))
        self.assertTrue(has_action(rows, "party member low health",
                                   "power word: shield on party", "ACTION_MEDIUM_HEAL + 4"))


if __name__ == "__main__":
    unittest.main()
