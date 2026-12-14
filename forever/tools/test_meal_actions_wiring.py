#!/usr/bin/env python3
"""Wiring pins for DrinkAction/EatAction ration checks.

A bot with no usable drink/food in its bags and no item cheat must not queue
the meal action: Execute returns false before casting, and the engine does not
retry a real-player-master bot's failure, so the old behaviour looped a failing
action every tick. isUseful now refuses the action when the inventory item
list (the same filtered bag lookup Execute uses) is empty unless the item
cheat supplies the aura.

Run:
  python3 forever/tools/test_meal_actions_wiring.py
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SOURCE = ROOT / "ai/playerbot/strategy/actions/UseItemAction.h"


def function_body(text, marker):
    start = text.index(marker)
    brace = text.index("{", start)
    depth = 0
    for pos in range(brace, len(text)):
        if text[pos] == "{":
            depth += 1
        elif text[pos] == "}":
            depth -= 1
            if depth == 0:
                return text[brace:pos + 1]
    raise AssertionError("unbalanced braces for " + marker)


class MealActionWiring(unittest.TestCase):
    def test_drink_and_eat_useful_require_bag_item_or_cheat(self):
        text = SOURCE.read_text(encoding="utf-8")
        for cls, next_cls in (("class DrinkAction", "class EatAction"),
                              ("class EatAction", None)):
            block = text[text.index(cls):]
            if next_cls:
                block = block[:block.index(next_cls)]
            body = function_body(block, "bool isUseful() override")
            self.assertIn("!ai->HasCheat(BotCheatMask::item)", body, cls)
            self.assertIn('AI_VALUE2(std::list<Item*>, "inventory items", name).empty()', body, cls)
            seated = ("HasSeatedMeal(true)" if cls == "class DrinkAction" else "HasSeatedMeal(false)")
            self.assertIn("bot->IsSitState() && ai->" + seated, body, cls)
            self.assertLess(body.index(seated), body.index("inventory items"), cls)

    def test_execute_still_checks_the_same_inventory_list(self):
        text = SOURCE.read_text(encoding="utf-8")
        for cls, next_cls in (("class DrinkAction", "class EatAction"),
                              ("class EatAction", None)):
            block = text[text.index(cls):]
            if next_cls:
                block = block[:block.index(next_cls)]
            body = function_body(block, "bool Execute(Event& event) override")
            seated = ("HasSeatedMeal(true)" if cls == "class DrinkAction" else "HasSeatedMeal(false)")
            self.assertIn("bot->IsSitState() && ai->" + seated, body, cls)
            self.assertIn('AI_VALUE2(std::list<Item*>, "inventory items", name).empty()', body, cls)


if __name__ == "__main__":
    unittest.main()
