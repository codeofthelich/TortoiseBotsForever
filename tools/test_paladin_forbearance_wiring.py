"""Paladin emergency self-casts stand down under Forbearance (25771).

Divine Shield, Divine Protection and a self-cast Lay on Hands apply Forbearance,
and the core refuses the next self-cast while it is up with
SPELL_FAILED_CASTER_AURASTATE. Without a check the emergency rows kept probing
the bubble in a hard fight, and the bubble's own fallback (Divine Protection)
was refused the same way. The actions now stand down so the row falls through
to its heal instead of wasting the tick.

Run: python3 -m unittest tools/test_paladin_forbearance_wiring.py
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ACTIONS_H = ROOT / "ai/playerbot/strategy/paladin/PaladinActions.h"
ACTIONS_CPP = ROOT / "ai/playerbot/strategy/paladin/PaladinActions.cpp"


def method_body(text, signature):
    """Brace-matched body of the method that starts at `signature`."""
    start = text.index(signature)
    open_brace = text.index("{", start)
    depth = 0
    for i in range(open_brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[open_brace:i + 1]
    raise AssertionError("unbalanced braces in %s" % signature)


class PaladinForbearanceWiringTest(unittest.TestCase):
    def test_self_casts_stand_down_under_forbearance(self):
        cpp = ACTIONS_CPP.read_text(encoding="utf-8")
        for signature, base in (
            ("bool CastDivineShieldAction::isUseful()", "CastBuffSpellAction::isUseful()"),
            ("bool CastDivineProtectionAction::isUseful()", "CastBuffSpellAction::isUseful()"),
            ("bool CastLayOnHandsAction::isUseful()", "CastHealingSpellAction::isUseful()"),
        ):
            body = method_body(cpp, signature)
            guard = 'ai->HasAura("forbearance", bot)'
            self.assertIn(guard, body)
            self.assertIn(base, body)
            self.assertLess(body.index(guard), body.index(base))

    def test_gates_are_declared_on_the_actions(self):
        header = ACTIONS_H.read_text(encoding="utf-8")
        for cls in ("CastDivineShieldAction", "CastDivineProtectionAction", "CastLayOnHandsAction"):
            start = header.index("class %s" % cls)
            end = header.index("};", start)
            self.assertIn("bool isUseful() override;", header[start:end])


if __name__ == "__main__":
    unittest.main()
