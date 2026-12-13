"""Dungeon-run rest rations wiring (maro-restcap-1209).

The pure rules are RunRestStocksRations and RunRestWants (forever/src/host/TbAutoFoodPure.h,
tools/test_field_kit_policy.cpp). This pins where they run: the `.tb order rest`
block stocks a run member from the vendor ration ladder before the drink/food
actions, so a commanded run party (no pool, free or hire path) carries water
and the rest drinks instead of regenerating. Only a live run counts (a retained
ended record is not), and only the line the member is short of is stocked.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ORDERS = (ROOT / "forever/src/host/TbOrders.cpp").read_text()


class RunRestRationsWiring(unittest.TestCase):
    def test_orders_includes_the_ration_ladder(self):
        self.assertIn('#include "host/TbAutoFood.h"', ORDERS)

    def test_the_rest_block_stocks_before_the_meal(self):
        start = ORDERS.index('if (o.verb == "rest")')
        block = ORDERS[start:ORDERS.index('act("drink"', start)]
        self.assertTrue(
            "RunRestStocksRations(autofood::Enabled(), inActiveRun, needMana, needHealth)" in block
            or "RunRestStocksRations(TortoiseBots::autofood::Enabled(), inActiveRun, needMana, needHealth)" in block)
        # A run that already ended is no run to stock for: the gate reads run::Ended on the record RunOf returns.
        self.assertIn("RunOf(bot)", block)
        self.assertIn("!run::Ended(*restRec)", block)
        self.assertIn("RunRestWants(needMana, needHealth)", block)
        self.assertIn('StockRations(bot, true, "dungeon-run rest", rations.food, rations.drink, false)', block)
        # A dead member is never stocked: the stock call sits after the dead check.
        self.assertLess(block.index('"fail:rest-dead"'), block.index('StockRations(bot, true, "dungeon-run rest"'))


class WaterStocksBeforeFood(unittest.TestCase):
    """Codex r2 (fu-waitunread-all): food must not take the last bag slot while water is missing."""

    def test_apply_stock_stocks_water_first_and_gates_food_on_it(self):
        src = (ROOT / "forever/src/host/TbAutoFood.cpp").read_text()
        start = src.index("uint32_t ApplyStock(")
        body = src[start:src.index("} // namespace\n", start)]
        drink_at = body.index("addedDrink = StockItem(")
        food_at = body.index("addedFood = StockItem(")
        self.assertLess(drink_at, food_at)
        self.assertIn("FoodMayStock(drink, manaUser,", body)

    def test_the_pure_rules_exist(self):
        pure = (ROOT / "forever/src/host/TbAutoFoodPure.h").read_text()
        self.assertIn("inline bool DrinkStocksFirst(", pure)
        self.assertIn("inline bool FoodMayStock(", pure)


if __name__ == "__main__":
    unittest.main()
