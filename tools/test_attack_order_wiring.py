"""Only explicit attack orders count "already attacking it" as done.

runtime/AttackOrderPolicy.h decides when an order on the bot's current victim
is already fulfilled. A success ends the engine tick, so automatic callers
must keep Unit::Attack's raw result: "melee" (relevance 5 on several tank and
dps strategies) succeeding every combat tick starved unstuck, return to stay
position and stay, and "razorgore engage" relies on the false as its victim
guard. The melee action instead goes USELESS while it already swings at its
target and faces it, so the tick falls through without "melee - FAILED" spam.
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ACTIONS = ROOT / "ai/playerbot/strategy/actions"
ATTACK = (ACTIONS / "AttackAction.cpp").read_text()
GENERIC = (ACTIONS / "GenericActions.cpp").read_text()


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class AttackOrderWiringTest(unittest.TestCase):
    def test_attack_accepts_current_victim_only_on_request(self):
        fn = body(ATTACK, "bool AttackAction::Attack(Player* requester, Unit* target, float maxDistance, bool acceptCurrentVictim)", "\n}\n")
        self.assertIn("const bool alreadyAttacking = acceptCurrentVictim && TortoiseBots::IsAlreadyAttackingTarget(", fn)
        header = (ACTIONS / "AttackAction.h").read_text()
        self.assertIn("bool Attack(Player* requester, Unit* target, float maxDistance = 0.0f, bool acceptCurrentVictim = false);", header)

    def test_only_explicit_orders_pass_true(self):
        calls = re.findall(r"Attack\(requester, [^)]*\)\)?", ATTACK)
        explicit = [c for c in calls if ", true)" in c]
        self.assertEqual(len(explicit), 3)
        mine = body(ATTACK, "bool AttackMyTargetAction::Execute(", "\n}\n")
        self.assertIn("Attack(requester, tgt, orderDistance, true)", mine)
        rti = body(ATTACK, "bool AttackRTITargetAction::Execute(", "\n}\n")
        # A player's attack order may carry the player's own target in the event ("tb order").
        self.assertIn("Attack(requester, unit, sPlayerbotAIConfig.reactDistance, true)", rti)
        self.assertIn("Attack(requester, rtiTarget, sPlayerbotAIConfig.reactDistance, true)", rti)
        self.assertIn("Attack(requester, unit, sPlayerbotAIConfig.reactDistance, true)", rti)
        for path in ACTIONS.glob("*.cpp"):
            if path.name == "AttackAction.cpp":
                continue
            self.assertNotRegex(path.read_text(), r"(?<![>.])\bAttack\(requester,[^;]*,\s*true\)", path.name)

    def test_melee_useless_while_swinging_and_facing(self):
        fn = body(GENERIC, "bool MeleeAction::isUseful()", "\n}\n")
        self.assertIn("bot->GetVictim() == target", fn)
        self.assertIn("TortoiseBots::IsAlreadyAttackingTarget(true, ArmsMeleeSwing(), bot->HasUnitState(UNIT_STATE_MELEE_ATTACKING))", fn)
        self.assertIn("isInFront(bot, target", fn)
        self.assertIn("return false;", fn)

    def test_solo_healer_arms_the_swing_and_the_offdps_kit_carries_the_fallback(self):
        # A healer in a party is hands-off; a solo healer must still be able to
        # damage a mob when every damage spell is refused, so its swing is
        # armed and the offdps kit keeps a melee row behind the spells.
        fn = body(ATTACK, "bool AttackAction::ArmsMeleeSwing()", "\n}\n")
        self.assertIn("TortoiseBots::HealerMayArmMeleeSwing(ai->IsHeal(bot), bot->GetGroup() != nullptr)", fn)
        policy = (ROOT / "runtime/AttackOrderPolicy.h").read_text()
        self.assertIn("inline bool HealerMayArmMeleeSwing(bool isHealer, bool inGroup)", policy)
        self.assertIn("return !isHealer || !inGroup;", policy)
        kit = (ROOT / "ai/playerbot/strategy/generic/ClassStrategy.cpp").read_text()
        offdps = body(kit, "void OffdpsStrategy::InitCombatTriggers(", "\n}\n")
        self.assertIn('"healer should attack"', offdps)
        self.assertIn('new NextAction("melee", ACTION_IDLE)', offdps)
        # A grouped healer's melee row must never point it at a mob.
        melee = body(GENERIC, "bool MeleeAction::isUseful()", "\n}\n")
        self.assertIn("TortoiseBots::HealerMayArmMeleeSwing(ai->IsHeal(bot), bot->GetGroup() != nullptr)", melee)
        # The solo fallback also walks itself in: no healer kit owns a melee
        # reach row, so arming the swing outside melee reach hit nothing.
        reach = body(GENERIC, "NextAction** MeleeAction::getPrerequisites()", "\n}\n")
        self.assertIn("TortoiseBots::HealerMayArmMeleeSwing(ai->IsHeal(bot), bot->GetGroup() != nullptr)", reach)
        self.assertIn('new NextAction("reach melee")', reach)
        self.assertIn("getPrerequisites() override", (ACTIONS / "GenericActions.h").read_text())

    def test_the_aura_gate_never_hides_the_distance_refusal(self):
        # A needs_aura target without its aura is refused, but the gate is its own `if` after the refusal chain: an
        # ordinary creature (no row, so no aura required) past the sight distance is still refused as too far while
        # the key is on. Chained as an `else if` it would swallow that refusal for every creature.
        fn = body(ATTACK, "bool AttackAction::IsTargetValid(", "\n}\n")
        self.assertIn("sPlayerbotAIConfig.dungeonRunAuraGatedTargets && target->IsCreature()", fn)
        self.assertNotIn("else if (sPlayerbotAIConfig.dungeonRunAuraGatedTargets", fn)
        self.assertLess(fn.index("is too far away"), fn.index("is immune to my damage without its aura"))
        self.assertIn("AuraGateRefuses(true, requiredAura, requiredAura != 0 && bot->HasAura(requiredAura))", fn)
        # The bot's own map and the target's entry are the row the gate reads.
        self.assertIn("GetBossTactics().RequiredAura(bot->GetMapId(), target->GetEntry())", fn)


if __name__ == "__main__":
    unittest.main()
