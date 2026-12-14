"""An idle party member joins its party's fight.

Live evidence: in Dire Maul North a mage stood idle at full health and mana 4 yd from its fighting
healer for 132 s; the reaction engine's fast path skipped every pass because the bot had no follow
motion, nobody on it and no missing resources, so "combat start" (the group-wide "has attackers")
never ran; the same shape in Dire Maul West kept the tank out of the fight on a body pull.

This test pins the wiring that closes that fast path:
  - ReactionEngine::HasReactionWork asks GroupFightReactionPass with IsGroupMemberNearInCombat(),
    after the own-attackers clause and before the follow-motion clause,
  - "combat start" is still registered in ClassStrategy::InitReactionTriggers (the reason the pass
    is needed),
  - PlayerbotAI::IsGroupMemberNearInCombat still skips member == bot (the bot is counted among the
    group members it walks).

Run:
  python3 tools/test_reaction_group_fight_wiring.py
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
REACTION_ENGINE = (ROOT / "ai/playerbot/strategy/ReactionEngine.cpp").read_text()
CLASS_STRATEGY = (ROOT / "ai/playerbot/strategy/generic/ClassStrategy.cpp").read_text()
PLAYERBOT_AI = (ROOT / "ai/playerbot/PlayerbotAI.cpp").read_text()

HAS_REACTION_WORK_BODY = "bool ReactionEngine::HasReactionWork()"
INIT_REACTION_TRIGGERS_BODY = "void ClassStrategy::InitReactionTriggers("
GROUP_MEMBER_NEAR_BODY = "bool PlayerbotAI::IsGroupMemberNearInCombat()"


def block(text, name):
    """The braces-matched body of the first definition of `name`."""
    start = text.index(name)
    open_at = text.index("{", start)
    depth = 0
    for i in range(open_at, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[open_at:i + 1]
    raise AssertionError("unbalanced body of " + name)


class ReactionGroupFightWiringTest(unittest.TestCase):
    def setUp(self):
        self.has_work = block(REACTION_ENGINE, HAS_REACTION_WORK_BODY)

    def test_the_reaction_work_gate_asks_the_group_fight_rule(self):
        self.assertIn("GroupFightReactionPass(", self.has_work)
        self.assertIn("IsGroupMemberNearInCombat()", self.has_work)

    def test_the_group_fight_clause_sits_between_own_attackers_and_follow(self):
        attackers = self.has_work.index("getAttackers().empty()")
        group_fight = self.has_work.index("GroupFightReactionPass(")
        follow = self.has_work.index("FOLLOW_MOTION_TYPE")
        self.assertLess(attackers, group_fight)
        self.assertLess(group_fight, follow)
        clause = self.has_work[group_fight:follow]
        self.assertIn("IsGroupMemberNearInCombat()", clause)

    def test_combat_start_is_still_a_reaction_trigger(self):
        triggers = block(CLASS_STRATEGY, INIT_REACTION_TRIGGERS_BODY)
        self.assertIn('"combat start"', triggers)

    def test_the_group_scan_skips_the_bot_itself(self):
        helper = block(PLAYERBOT_AI, GROUP_MEMBER_NEAR_BODY)
        self.assertIn("member == bot", helper)


if __name__ == "__main__":
    unittest.main()
