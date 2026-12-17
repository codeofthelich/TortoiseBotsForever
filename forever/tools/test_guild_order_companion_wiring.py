#!/usr/bin/env python3
"""Wiring pins for a party bot on a guild order: the host catch-up must not drag it back to the player.

Live (farm orders, r3): a pool bot invited into the player's party and given a farm order never left the player.
Its farm travel was lent and the dashboard showed `travel_purpose=farm zone`, but the host's convenience catch-up
(a bound bot over 100 yd away and out of sight for 10 s is teleported next to its master) yanked it home every
30 s, so `travel_dist` oscillated and never fell. These pins prove:

  * the catch-up chain asks the pure gate (TbHostCatchUpPure.h) with the bot's open-order state, before the
    teleport and before the cooldown branch, so a bot on a farm/deliver/buy order is left to walk its trip;
  * only the same-map catch-up stands down: a bot on another map still gets the host teleport;
  * a companion's follow row is still lifted for the trip and put back once the row ends (RestoreLiftedFollow in
    TickBotOrder), which is what returns it to normal following;
  * the gate is core-free and its truth table is exercised by forever/tools/test_host_catch_up.cpp.

Run: python3 -m unittest forever/tools/test_guild_order_companion_wiring.py
"""
import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
PURE = "forever/src/host/TbHostCatchUpPure.h"
MGR = "forever/src/TbBotMgr.cpp"
FARM = "forever/src/host/TbHostGuildOrderFarm.cpp"
ORDERS = "forever/src/host/TbHostGuildOrders.cpp"
PURE_TEST = ROOT / "forever/tools/test_host_catch_up.cpp"


def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")


def func(text, signature):
    """The text of the function whose definition line contains `signature` (up to its closing brace)."""
    i = text.index(signature)
    j = text.index("{", i)
    depth = 0
    for k in range(j, len(text)):
        if text[k] == "{":
            depth += 1
        elif text[k] == "}":
            depth -= 1
            if depth == 0:
                return text[i:k + 1]
    raise AssertionError(signature)


class SourcePins(unittest.TestCase):
    def test_the_gate_stands_the_catch_up_down(self):
        think = func(read(MGR), "void BotMgr::Think(")
        self.assertIn('#include "host/TbHostCatchUpPure.h"', read(MGR))
        gate = "tbhost::catchup::CatchUpMayPullBot(sameMap, tbhost::guild_orders::HasOpenOrder(me->GetGUID().GetCounter()))"
        self.assertIn(gate, think, "the catch-up does not ask whether the bot is walking an order")
        # Same-map only, and asked after the near/in-sight cases but before the cooldown and the teleport.
        self.assertLess(think.index(gate), think.index("bot.catchUpCooldownMs > 0"), "the order gate must come first")
        self.assertLess(think.index(gate), think.index("me->TeleportTo(landing)"),
                        "the gate must guard the teleport")
        self.assertIn("bool const far = sameMap && !me->IsWithinDist(master, 100.0f);", think)
        # The teleport itself stays: another map still needs the host reunion.
        self.assertIn("me->TeleportTo(landing)", think)

    def test_the_gate_is_core_free_and_same_map_only(self):
        pure = read(PURE)
        self.assertNotIn('#include "', pure, "the gate must not include a core header")
        self.assertIn("inline bool CatchUpMayPullBot(bool sameMap, bool hasOpenOrder)", pure)
        self.assertIn("return !sameMap || !hasOpenOrder;", pure)

    def test_a_companion_still_lifts_and_restores_follow(self):
        farm = read(FARM)
        lend = func(farm, "bool LendTripMovementLocked(Player* bot, PlayerbotAI* ai)")
        self.assertIn('ai->ChangeStrategy("-follow", BotState::BOT_STATE_NON_COMBAT);', lend)
        restore = func(farm, "void RestoreLiftedFollow(Player* bot)")
        self.assertIn("tbhost::guild_orders::FindOrder(botGuidLow)", restore)
        self.assertIn('ai->ChangeStrategy("+follow", BotState::BOT_STATE_NON_COMBAT);', restore)
        tick = func(read(ORDERS), "void TickBotOrder(Player* bot)")
        self.assertIn("tbhost::guild_order_farm::RestoreLiftedFollow(bot);", tick)
        # The restore sits before the "is this row working" return, or a finished row never gets follow back.
        self.assertLess(tick.index("RestoreLiftedFollow(bot);"), tick.index("if (!IsOrderWorking(botGuidLow))"))

    def test_the_gate_builds_and_passes_its_truth_table(self):
        gxx = shutil.which("g++")
        if not gxx:
            self.skipTest("no g++ on PATH")
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp) / "test_host_catch_up"
            build = subprocess.run(
                [gxx, "-std=c++17", "-O1", "-Wall", "-Wextra", "-I" + str(ROOT),
                 str(PURE_TEST), "-o", str(exe)],
                cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            ran = subprocess.run([str(exe)], cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn("PASS: test_host_catch_up", ran.stdout)


if __name__ == "__main__":
    unittest.main()
