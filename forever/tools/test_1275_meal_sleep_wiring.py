"""Wiring pins: a meal that never seats the bot does not stall its AI, a movement order wakes a sleeping bot, and a druid
kite-roots only a mob that hits the druid itself.

The rules are pure (ai/playerbot/policy/combat/MealSleepPolicy.h, ai/playerbot/policy/class/DruidRootsKitePolicy.h) and
tools/test_meal_sleep_policy.cpp / tools/test_druid_roots_kite_policy.cpp exercise them standalone. These pins prove the
live code reaches them.

Run: python3 -m unittest forever/tools/test_1275_meal_sleep_wiring.py
"""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
ENGINE = (ROOT / "ai/playerbot/PlayerbotAI.cpp").read_text()
ENGINE_H = (ROOT / "ai/playerbot/PlayerbotAI.h").read_text()
USE_CPP = (ROOT / "ai/playerbot/strategy/actions/UseItemAction.cpp").read_text()
USE_H = (ROOT / "ai/playerbot/strategy/actions/UseItemAction.h").read_text()
ORDERS = (ROOT / "forever/src/host/TbOrders.cpp").read_text()
DRUID = (ROOT / "ai/playerbot/strategy/druid/DruidTriggers.cpp").read_text()
PULL = (ROOT / "ai/playerbot/strategy/actions/PullActions.cpp").read_text()


def compile_and_run(source, binary):
    if shutil.which("g++") is None:
        raise unittest.SkipTest("no g++")
    built = subprocess.run(["g++", "-std=c++20", "-O1", "-Wall", "-Wextra", str(source), "-o", str(binary)],
                           capture_output=True, text=True, timeout=120)
    if built.returncode != 0:
        raise AssertionError("compile failed:\n" + built.stdout + built.stderr)
    return subprocess.run([str(binary)], capture_output=True, text=True, timeout=120)


class MealSleepWiring(unittest.TestCase):
    def test_pure_rules(self):
        build = pathlib.Path(tempfile.mkdtemp(prefix="tbf1275-"))
        try:
            for name in ("test_meal_sleep_policy", "test_druid_roots_kite_policy"):
                ran = compile_and_run(ROOT / "tools" / (name + ".cpp"), build / name)
                self.assertEqual(0, ran.returncode, ran.stdout + ran.stderr)
        finally:
            shutil.rmtree(build, ignore_errors=True)

    def test_every_meal_sleep_is_noted(self):
        self.assertIn("void NoteMealSleep(uint32 durationMs);", ENGINE_H)
        self.assertIn("if (IsFood(proto) || IsDrink(proto))\n                ai->NoteMealSleep(use.castDuration);", USE_CPP)
        # Drink and eat: seated keep-going, seated join, and the fresh cheat meal.
        self.assertEqual(4, USE_H.count("ai->NoteMealSleep(uint32(SitFor()));"))
        self.assertIn("ai->NoteMealSleep(uint32(drinkDuration));", USE_H)
        self.assertIn("ai->NoteMealSleep(uint32(eatDuration));", USE_H)

    def test_refused_cheat_meal_falls_back_or_does_not_sleep(self):
        for spell in ("24355", "24005"):
            self.assertIn("if (!ai->CastSpell(%s, bot) && !ai->AddAura(bot, %s))" % (spell, spell), USE_H)
        self.assertEqual(2, USE_H.count("bot->SetStandState(UNIT_STAND_STATE_STAND);\n"
                                        "                    SetDuration(sPlayerbotAIConfig.globalCoolDown);\n"
                                        "                    return false;"))

    def test_engine_ends_an_unseated_meal_sleep(self):
        self.assertIn('#include "playerbot/policy/combat/MealSleepPolicy.h"', ENGINE)
        self.assertIn("ai::MealSleepBroken(mealSleepSinceMs, mealSleepUntilMs, nowMs,\n"
                      "                         bot->IsSitState() && HasSeatedAura(bot))", ENGINE)
        self.assertIn("void ClearActionClock() { ResetAIInternalUpdateDelay(); mealSleepSinceMs = 0; }", ENGINE_H)

    def test_movement_order_wakes_the_bot(self):
        self.assertIn("if (ai::OrderWakesBot(o.verb) && (result == \"ok\" || result.compare(0, 7, \"pending\") == 0))", ORDERS)
        self.assertIn("if (ai::OrderStandsBot(o.verb) && bot->IsSitState() && !bot->IsInCombat())", ORDERS)
        self.assertIn("ai->ClearActionClock();\n    }", ORDERS)

    def test_a_players_chat_command_wakes_the_bot(self):
        self.assertIn("if (&fromPlayer != bot && fromPlayer.GetSession() && !fromPlayer.GetSession()->IsBot() && !isWaiting)", ENGINE)
        self.assertIn("if (ai::OrderStandsBot(verb) && bot->IsSitState() && !bot->IsInCombat())", ENGINE)

    def test_automatic_pull_needs_sight(self):
        self.assertIn("if (distance < bestDistance && bot->IsWithinLOSInMap(unit, LINEOFSIGHT_ALL_CHECKS))", PULL)

    def test_roots_kite_asks_who_the_mob_hits(self):
        self.assertIn("RootsKiteAllowed(target->GetVictim() == bot", DRUID)


if __name__ == "__main__":
    unittest.main()
