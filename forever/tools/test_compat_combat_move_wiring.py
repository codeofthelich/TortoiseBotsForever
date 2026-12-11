#!/usr/bin/env python3
"""Wiring pins for the combat and movement compat shims that now do the real thing.

The core calls cannot run without a server, so the pins are on the source and on the generated slice registry:

  1 item spell charges: the legacy slot index selects the ItemEffectEntry and the item answers its charges; the row
    stays for the icon half only
  3 the near-teleport ack interrupts the top generator through MotionMaster::InterruptOnTeleport; the heartbeat half
    still counts
  4 a bot jump is one MoveJump spline; the 1.12 stop and land packets are gone; the feature
    row is gone and the chat `jump` action and trigger come from the generator, not from editing the generated file

Run:
  python3 -m unittest forever/tools/test_compat_combat_move_wiring.py
  python3 forever/tools/test_compat_combat_move_wiring.py --mutate   # must FAIL (exit non-zero)
"""
import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


def read(rel):
    return (ROOT / rel).read_text()


COMPAT = read("forever/src/host/TbUnported.h")
FEATURES = read("ai/playerbot/UnportedFeatures.h")
UNPORTED = read("forever/docs/UNPORTED.md")
MOVEMENT = read("ai/playerbot/strategy/actions/MovementActions.cpp")
PLAYERBOT_AI = read("ai/playerbot/PlayerbotAI.cpp")
GENERATOR = read("forever/tools/slice_gen_context.py")
SLICE_CONTEXT = read("forever/src/slice/SliceAiObjectContext.cpp")


def function_body(text, signature):
    """The text from `signature` to the next line that closes the function."""
    start = text.index(signature)
    end = text.index("\n}\n", start)
    return text[start:end]


def check_item_charges(compat, features, unported):
    body = function_body(compat, "inline int32 ItemSpellChargesCompat(")
    for needle in ("item->GetEffects()", "effect->LegacySlotIndex == index", "item->GetSpellCharges(effect)"):
        if needle not in body:
            raise AssertionError("the item-charge helper misses " + needle)
    if "Unported(" in body:
        raise AssertionError("the item-charge helper still counts an unported feature")
    if "spell data (icon ids)" not in features or "spell data (icon ids)" not in unported:
        raise AssertionError("the icon half of the spell-data row is gone")


def check_movement_interrupt(compat, features, unported):
    if ("inline void InterruptCurrentMovementCompat(Player* bot) { bot->GetMotionMaster()->InterruptOnTeleport(); }"
            not in compat):
        raise AssertionError("the near-teleport interrupt is not the core's InterruptOnTeleport")
    heartbeat = function_body(compat, "inline void SendHeartBeatCompat(")
    if "Feature::MovementInterrupt" not in heartbeat:
        raise AssertionError("the heartbeat half is counted as real")
    if "movement heartbeat" not in features or "movement heartbeat" not in unported:
        raise AssertionError("the movement row no longer names the heartbeat half only")


def check_jump(movement, playerbot_ai, features, unported):
    if "Feature::JumpFall" in movement or "Feature::JumpFall" in playerbot_ai:
        raise AssertionError("a jump call site still counts the unported feature")
    for text in (movement,):
        if "UnportedBlockResultCompat(tbcompat::Feature::JumpFall" in text:
            raise AssertionError("DoJump still runs through the unported block wrapper")
    if "X(JumpFall" in features or "| jump, fall and knockback |" in unported:
        raise AssertionError("the ported jump/fall feature still has a row")
    if "MoveJump(EVENT_JUMP, landing.ToPosition(), airTime, {}, apex" not in movement:
        raise AssertionError("DoJump does not launch a core jump spline")
    if "ai::JumpArc::SplineDurationMs(timeToLand)" not in movement:
        raise AssertionError("DoJump launches the spline by speed, not by the landing's flight time")
    dojump = function_body(movement, "bool JumpAction::DoJump(")
    if "MoveJump(EVENT_JUMP" not in dojump:
        raise AssertionError("the jump spline is not in DoJump")
    landing = playerbot_ai[playerbot_ai.index("// normal landing"):]
    landing = landing[:landing.index("bot->StopMoving();")]
    landing_code = re.sub(r"//[^\n]*", "", landing)
    for packet in ("MSG_MOVE_STOP", "MSG_MOVE_FALL_LAND"):
        if packet in landing_code:
            raise AssertionError("legacy landing packet %s still present" % packet)
    if "bot->SetFallInformation(0, 0.0f)" not in landing:
        raise AssertionError("the landing no longer clears the fall start")


def check_registry(generator, context):
    for needle in ('"strategy": "follow jump, chase jump, rpg jump"', '"action": "jump"', '"trigger": "jump, random jump"'):
        if needle not in generator:
            raise AssertionError("the generator does not list the jump keys")
    for needle in ('creators["follow jump"] = [](PlayerbotAI* ai) { return new FollowJumpStrategy(ai); };',
                   'creators["chase jump"] = [](PlayerbotAI* ai) { return new ChaseJumpStrategy(ai); };',
                   'creators["rpg jump"] = [](PlayerbotAI* ai) { return new RpgJumpStrategy(ai); };',
                   'creators["jump"] = [](PlayerbotAI* ai) { return new JumpAction(ai); };',
                   'creators["jump"] = [](PlayerbotAI* ai) { return new ChatCommandTrigger(ai, "jump"); };',
                   'creators["random jump"] = [](PlayerbotAI* ai) { return new RandomJumpTrigger(ai); };'):
        if needle not in context:
            raise AssertionError("the generated slice registry misses " + needle)


def run_all(compat=COMPAT, features=FEATURES, unported=UNPORTED, movement=MOVEMENT,
            playerbot_ai=PLAYERBOT_AI, generator=GENERATOR, context=SLICE_CONTEXT):
    check_item_charges(compat, features, unported)
    check_movement_interrupt(compat, features, unported)
    check_jump(movement, playerbot_ai, features, unported)
    check_registry(generator, context)


def mutation_proofs():
    """Each (name, callable) must raise AssertionError on the mutated text: the pin is what keeps the fix in."""
    charges = COMPAT.replace("effect->LegacySlotIndex == index", "effect->ID == index")
    charges_counted = COMPAT.replace("return item->GetSpellCharges(effect);",
                                     "tbcompat::Unported(tbcompat::Feature::SpellData); return 0;")
    jump_packets = MOVEMENT.replace("Milliseconds(ai::JumpArc::SplineDurationMs(timeToLand))", "hSpeed")
    landing_packet = PLAYERBOT_AI.replace("SetFallInformationCompat(bot, 0.0f);",
                                          "MSG_MOVE_FALL_LAND; SetFallInformationCompat(bot, 0.0f);")
    registry = SLICE_CONTEXT.replace('            creators["follow jump"] = [](PlayerbotAI* ai) { return new FollowJumpStrategy(ai); };\n', "")
    return [
        ("charge effect index", lambda: check_item_charges(charges, FEATURES, UNPORTED)),
        ("charge counter", lambda: check_item_charges(charges_counted, FEATURES, UNPORTED)),
        ("jump spline", lambda: check_jump(jump_packets, PLAYERBOT_AI, FEATURES, UNPORTED)),
        ("landing guard", lambda: check_jump(MOVEMENT, PLAYERBOT_AI.replace("bot->SetFallInformation(0, 0.0f);", ""), FEATURES, UNPORTED)),
        ("jump registered", lambda: check_registry(GENERATOR, registry)),
    ]


class CompatCombatMoveWiring(unittest.TestCase):
    def test_all(self):
        run_all()

    def test_mutation_fails(self):
        for name, mutate in mutation_proofs():
            with self.assertRaises(AssertionError, msg=name):
                mutate()


if __name__ == "__main__":
    if "--mutate" in sys.argv:
        missed = []
        for name, mutate in mutation_proofs():
            try:
                mutate()
            except AssertionError:
                continue
            missed.append(name)
        if missed:
            print("missed mutations (a pin is gone): " + ", ".join(missed))
            sys.exit(0)
        print("all %d mutations caught" % len(mutation_proofs()))
        sys.exit(1)
    unittest.main()
