"""An idle party member joins its party's fight.

Live evidence: in Dire Maul North a mage stood idle at full health and mana 4 yd from its fighting
healer for 132 s; the reaction engine's fast path skipped every pass because the bot had no follow
motion, nobody on it and no missing resources, so "combat start" (the group-wide "has attackers")
never ran; the same shape in Dire Maul West kept the tank out of the fight on a body pull.

This test pins the wiring that closes that fast path:
  - ReactionEngine::HasReactionWork asks GroupFightReactionPass with IsGroupMemberNearInCombat(),
    after the cheap scalar exits and before the boss-tactics block, calling the group walk only
    from a bot that is out of combat state and alive,
  - PlayerbotAI::IsGroupMemberNearInCombat also counts a member whose pet/guardian is in a real
    fight (the member itself can stand out of combat while its pet holds the aggro or takes hits
    while passive): the victim or incoming pet attacker must pass AttackersValue::IsValid for the
    member, and duels, players and friendlies never count; it still skips member == bot,
  - "combat start" is still registered in ClassStrategy::InitReactionTriggers (the reason the pass
    is needed).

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

    def test_the_group_fight_clause_sits_after_cheap_exits_before_boss_tactics(self):
        aura = self.has_work.index("HasReactionAuraWork(bot)")
        group_fight = self.has_work.index("GroupFightReactionPass(")
        boss = self.has_work.index("HasAvoidCastMap")
        self.assertLess(aura, group_fight)
        self.assertLess(group_fight, boss)
        clause = self.has_work[group_fight:boss]
        self.assertIn("IsGroupMemberNearInCombat()", clause)
        before_call = self.has_work[aura:group_fight]
        self.assertIn("inCombatState = ai->IsStateActive(BotState::BOT_STATE_COMBAT)", before_call)
        self.assertIn("alive = bot->IsAlive()", before_call)
        self.assertIn("if (!inCombatState && alive &&", before_call)

    def test_combat_start_is_still_a_reaction_trigger(self):
        triggers = block(CLASS_STRATEGY, INIT_REACTION_TRIGGERS_BODY)
        self.assertIn('"combat start"', triggers)

    def test_the_group_scan_counts_a_members_pet_or_guardian_in_combat(self):
        helper = block(PLAYERBOT_AI, GROUP_MEMBER_NEAR_BODY)
        self.assertIn("ForEachControlledUnit(member", helper)
        self.assertIn("controlled->IsPet()", helper)
        self.assertIn("UNIT_MASK_GUARDIAN", helper)
        self.assertIn("controlled->GetVictim()", helper)
        self.assertNotIn("controlled->getAttackers().empty()", helper)
        self.assertIn("sPlayerbotAIConfig.sightDistance", helper)
        # The member's own fight test must not skip the pet/guardian scan.
        member_check = helper.index("sServerFacade.IsInCombat(member)")
        pet_scan = helper.index("ForEachControlledUnit(member")
        self.assertLess(member_check, pet_scan)
        self.assertNotIn("continue", helper[member_check:pet_scan])

    def test_the_pet_fight_requires_a_hostile_target_the_attacker_list_validates(self):
        helper = block(PLAYERBOT_AI, GROUP_MEMBER_NEAR_BODY)
        self.assertIn("TortoiseBots::ControlledFightFacts facts;", helper)
        self.assertIn("TortoiseBots::ControlledTargetFacts t;", helper)
        self.assertIn("TortoiseBots::ControlledTargetCandidate(ownerInDuel, t)", helper)
        self.assertIn("AttackersValue::IsValid(target, member, bot)", helper)
        self.assertIn("TortoiseBots::ControlledTargetCounts(ownerInDuel, t)", helper)
        self.assertIn("TortoiseBots::ControlledFightCounts(facts)", helper)
        # Validity is only read for candidates (cheap exits before the attacker-list check).
        candidate = helper.index("ControlledTargetCandidate(ownerInDuel, t)")
        valid = helper.index("AttackersValue::IsValid(")
        counted = helper.index("ControlledTargetCounts(ownerInDuel, t)")
        self.assertLess(candidate, valid)
        self.assertLess(valid, counted)

    def test_the_pet_fight_excludes_duels_players_and_friendlies(self):
        helper = block(PLAYERBOT_AI, GROUP_MEMBER_NEAR_BODY)
        self.assertIn("member->duel && member->duel->Opponent", helper)
        self.assertIn("target->GetControllingPlayer() == duelOpponent", helper)
        self.assertIn("target->IsPlayer()", helper)
        self.assertIn("sServerFacade.IsFriendlyTo(bot, target)", helper)
        self.assertIn("bool const ownerInDuel = duelOpponent != nullptr;", helper)
        self.assertIn("t.isDuelOpponentSide =", helper)

    def test_a_passive_pet_under_attack_scans_its_incoming_attackers(self):
        helper = block(PLAYERBOT_AI, GROUP_MEMBER_NEAR_BODY)
        victim = helper.index("facts.victimCounts = targetCounts(controlled->GetVictim())")
        attackers = helper.index("if (!facts.victimCounts && facts.isPet)")
        loop = helper.index("for (Unit* attacker : controlled->getAttackers())")
        counted = helper.index("facts.attackerCounts = true;")
        self.assertLess(victim, attackers)
        self.assertLess(attackers, loop)
        self.assertLess(loop, counted)
        self.assertIn("targetCounts(attacker)", helper[loop:counted])

    def test_the_group_scan_skips_the_bot_itself(self):
        helper = block(PLAYERBOT_AI, GROUP_MEMBER_NEAR_BODY)
        self.assertIn("member == bot", helper)


if __name__ == "__main__":
    unittest.main()
