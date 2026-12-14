"""Melee facing wiring: any bot auto-attacking in melee turns in place at a target behind it.

Root cause it pins: only TankPaladinStrategy had "not facing target" -> "set facing", so warrior/druid tanks and
melee DPS kept their back to a mob after a sidestep or rear move. The row now lives in ClassStrategy (the base
of every class rotation, so hunter close mode and casters swinging out of mana get it too, not only melee kits),
the trigger gates on an armed melee swing on a live current target in melee reach and throttles turns, and tank
face away turns the tank toward its target when the sidestep launches.

The pure rules are in ai/playerbot/policy/combat/MeleeFacingPolicy.h and tools/test_melee_facing_policy.cpp
(compiled and run here when g++ is available).

Run: python3 -m unittest tools/test_melee_facing_wiring.py
"""
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
CLASS = (ROOT / "ai/playerbot/strategy/generic/ClassStrategy.cpp").read_text()
MELEE = (ROOT / "ai/playerbot/strategy/generic/MeleeCombatStrategy.cpp").read_text()
PALADIN = (ROOT / "ai/playerbot/strategy/paladin/TankPaladinStrategy.cpp").read_text()
TRIGGERS_H = (ROOT / "ai/playerbot/strategy/triggers/GenericTriggers.h").read_text()
TRIGGERS_CPP = (ROOT / "ai/playerbot/strategy/triggers/GenericTriggers.cpp").read_text()
MOVEMENT_H = (ROOT / "ai/playerbot/strategy/actions/MovementActions.h").read_text()
MOVEMENT_CPP = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
FACTORY = (ROOT / "forever/src/slice/SliceAiFactory.cpp").read_text()
DOCS = (ROOT / "docs/developers/bot-mechanics.md").read_text()
POLICY_TEST = ROOT / "tools/test_melee_facing_policy.cpp"


def body(text, signature):
    """The brace-matched body that follows `signature` in `text`."""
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
    raise AssertionError("unbalanced braces after %s" % signature)


class MeleeFacingWiringTest(unittest.TestCase):

    def test_class_strategy_carries_the_facing_row(self):
        init = body(CLASS, "void ClassStrategy::InitCombatTriggers(")
        self.assertRegex(
            init,
            re.compile(
                r'"not facing target"\s*,\s*'
                r'NextAction::array\(0,\s*new NextAction\("set facing", ACTION_NORMAL - 2\), NULL\)',
                re.DOTALL,
            ),
        )
        # The row lives in the base class rotation only: close and paladin rows
        # would queue the same action twice when those strategies are active.
        self.assertNotIn("not facing target", MELEE)
        self.assertNotIn("set facing", MELEE)
        self.assertNotIn("not facing target", PALADIN)
        self.assertNotIn("set facing", PALADIN)

    def test_class_rotations_call_the_base_triggers(self):
        # Hunter close mode, rogue and casters OOM keep this row through their
        # spec's class strategy, not through "close" or "ranged".
        for name, rel in (
            ("HunterStrategy", "ai/playerbot/strategy/hunter/HunterStrategy.cpp"),
            ("RogueStrategy", "ai/playerbot/strategy/rogue/RogueStrategy.cpp"),
            ("MageStrategy", "ai/playerbot/strategy/mage/MageStrategy.cpp"),
            ("PriestStrategy", "ai/playerbot/strategy/priest/PriestStrategy.cpp"),
            ("WarlockStrategy", "ai/playerbot/strategy/warlock/WarlockStrategy.cpp"),
            ("DruidStrategy", "ai/playerbot/strategy/druid/DruidStrategy.cpp"),
            ("PaladinStrategy", "ai/playerbot/strategy/paladin/PaladinStrategy.cpp"),
            ("ShamanStrategy", "ai/playerbot/strategy/shaman/ShamanStrategy.cpp"),
        ):
            text = (ROOT / rel).read_text()
            init = body(text, "void %s::InitCombatTriggers(" % name)
            self.assertIn("ClassStrategy::InitCombatTriggers(triggers);", init)

    def test_every_melee_kit_adds_close(self):
        # Every melee kit (warrior arms/fury/protection, druid bear/cat, paladin
        # protection/retribution, enhancement shaman, all rogue specs) must add
        # the generic "close" strategy for reach melee and the rest of close kit.
        add = body(FACTORY, "void AiFactory::AddDefaultCombatStrategies(")
        for kit in (
            '"protection", "tank assist", "pull", "pull back", "close", "tank face", "buff", "cc", "aoe", "boost"',
            '? "fury" : "arms", "dps assist", "close", "behind"',
            '"tank feral", "tank assist", "pull", "pull back", "close", "tank face"',
            '"dps feral", "dps assist", "close", "behind"',
            '"protection", "tank assist", "pull", "pull back", "close", "tank face", "cure"',
            '"retribution", "dps assist", "close", "behind"',
            '"enhancement", "dps assist", "close", "behind"',
            '"dps assist", "close", "behind", "cc"',
        ):
            self.assertIn(kit, add)

    def test_trigger_gates_melee_range_and_throttles(self):
        self.assertIn('#include "playerbot/policy/combat/MeleeFacingPolicy.h"', TRIGGERS_H)
        trigger_class = body(TRIGGERS_H, "class IsNotFacingTargetTrigger")
        self.assertIn("Event Check() override;", trigger_class)
        self.assertIn("melee_facing::Throttle turnThrottle;", trigger_class)

        check = body(TRIGGERS_CPP, "Event IsNotFacingTargetTrigger::Check()")
        self.assertIn("melee_facing::TurnDue(turnThrottle, now)", check)
        self.assertIn("melee_facing::NoteTurn(turnThrottle, now)", check)
        self.assertLess(check.index("melee_facing::TurnDue("), check.index("Trigger::Check()"))
        self.assertLess(check.index("Trigger::Check()"), check.index("melee_facing::NoteTurn("))

        active = body(TRIGGERS_CPP, "bool IsNotFacingTargetTrigger::IsActive()")
        self.assertIn('Unit* target = AI_VALUE(Unit*, "current target");', active)
        self.assertIn("sServerFacade.IsAlive(target)", active)
        self.assertIn("bot->IsWithinMeleeRange(target)", active)
        self.assertIn("bot->HasUnitState(UNIT_STATE_MELEE_ATTACKING)", active)
        self.assertIn("bot->GetVictim() == target", active)
        self.assertIn("bot->IsNonMeleeSpellCast(false)", active)
        self.assertIn("bot->GetCurrentSpell(CURRENT_CHANNELED_SPELL)", active)
        self.assertIn("bot->IsStopped()", active)
        self.assertIn("bot->movespline && !bot->movespline->Finalized()", active)
        self.assertIn("melee_facing::NeedsTurn(", active)
        self.assertIn('AI_VALUE2(bool, "facing", "current target")', active)

    def test_set_facing_turns_in_place_without_moving(self):
        self.assertIn('#include "playerbot/policy/combat/MeleeFacingPolicy.h"', MOVEMENT_H)
        useful = body(MOVEMENT_CPP, "bool SetFacingTargetAction::isUseful()")
        self.assertIn('Unit* target = AI_VALUE(Unit*, "current target");', useful)
        self.assertIn("sServerFacade.IsAlive(target)", useful)
        self.assertIn("bot->IsWithinMeleeRange(target)", useful)
        self.assertIn("bot->HasUnitState(UNIT_STATE_MELEE_ATTACKING)", useful)
        self.assertIn("bot->GetVictim() == target", useful)
        self.assertIn("bot->IsNonMeleeSpellCast(false)", useful)
        self.assertIn("bot->GetCurrentSpell(CURRENT_CHANNELED_SPELL)", useful)
        self.assertIn("bot->IsStopped()", useful)
        self.assertIn("bot->movespline && !bot->movespline->Finalized()", useful)
        self.assertIn("melee_facing::NeedsTurn(", useful)
        execute = body(MOVEMENT_CPP, "bool SetFacingTargetAction::Execute(Event& event)")
        self.assertIn("sServerFacade.SetFacingTo(bot, target, true);", execute)
        self.assertIn("bot->IsNonMeleeSpellCast(false)", execute)
        self.assertIn("bot->GetCurrentSpell(CURRENT_CHANNELED_SPELL)", execute)
        self.assertIn("!bot->IsStopped()", execute)
        self.assertIn("bot->movespline && !bot->movespline->Finalized()", execute)
        for movement in ("MoveTo(", "MoveChase(", "MoveFollow(", "MovePoint("):
            self.assertNotIn(movement, execute)

    def test_tank_face_away_turns_the_tank_to_its_target(self):
        execute = body(MOVEMENT_CPP, "bool TankFaceAwayAction::Execute(Event& event)")
        move = execute.index("if (MoveTo(bot->GetMapId(), x, y, z))")
        face = execute.index("sServerFacade.SetFacingTo(bot, snapshot.units[0]);")
        moved = execute.index("tankface::Moved(facingMemory, now, choice.side);")
        self.assertLess(move, face)
        self.assertLess(face, moved)

    def test_docs_say_the_tank_turns_to_face(self):
        self.assertIn("not facing target", DOCS)
        self.assertIn("set facing", DOCS)
        self.assertIn("ClassStrategy", DOCS)
        self.assertIn("hunter in its `close` mode", DOCS)
        self.assertIn("not casting or channeling", DOCS)
        self.assertIn("forced instant orientation", DOCS)
        self.assertIn("tank face away", DOCS)
        self.assertNotIn("does not itself rotate the tank", DOCS)

    @unittest.skipUnless(shutil.which("g++"), "g++ unavailable")
    def test_melee_facing_policy(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp) / "test_melee_facing_policy"
            subprocess.run(
                ["g++", "-std=c++17", "-Wall", "-Wextra", "-Werror", str(POLICY_TEST), "-o", str(exe)],
                check=True,
            )
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
