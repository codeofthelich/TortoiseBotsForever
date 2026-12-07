#!/usr/bin/env python3
"""Wiring pins for finished guild-order history (TBF rows).

The core cannot run here. These pin that the store keeps a replaced finished
row instead of overwriting it, that load reads both keys, and that the status
and addon list are built from the live rows plus the finished ones.
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
HOST = ROOT / "forever" / "src" / "host"
ORDERS = HOST / "TbHostGuildOrders.cpp"
ADDON = HOST / "TbAddonOrders.cpp"
MIGRATION = ROOT / "forever" / "sql" / "characters" / "2026_12_07_00_tb_guild_order_history.sql"


def read(path):
    return Path(path).read_text()


def block(source, start, end):
    return source[source.index(start):source.index(end, source.index(start))]


class GuildOrderHistoryWiring(unittest.TestCase):
    def test_load_splits_a_bot_into_live_and_finished_rows(self):
        orders = read(ORDERS)
        load = block(orders, "void LoadOrders()", "\n}\n")
        self.assertIn("LoadedOrderRows split = SplitLoadedOrderRows(std::move(loaded), now);", load)
        self.assertIn("s.finishedOrders = std::move(split.finished);", load)
        self.assertIn("for (OrderRecord const& stale : split.stale)", load)
        self.assertIn("OrderDeleteKeySql(stale.botGuidLow, stale.createdAt)", load)

    def test_a_give_keeps_the_finished_row_it_replaces(self):
        orders = read(ORDERS)
        give = block(orders, "bool GiveOrderImpl(OrderRecord record)", "\n// The bot's row goes")
        self.assertIn("if (RetainsFinishedRow(existing) && !FinishedRowExpired(existing, now))", give)
        self.assertIn("finishedReplaced = existing;", give)
        self.assertIn("if (replacedKey && !finishedReplaced)", give)
        self.assertIn("RememberFinishedLocked(s, *finishedReplaced);", give)

    def test_the_migration_widens_the_primary_key_once(self):
        sql = read(MIGRATION)
        self.assertIn("ADD PRIMARY KEY (`bot_guid`, `created_at`)", sql)
        self.assertIn("@tb_order_pk_cols = 1", sql)
        self.assertIn("'DO 0'", sql)

    def test_status_and_addon_rows_carry_history(self):
        orders = read(ORDERS)
        listing = block(orders, "std::vector<OrderRecord> ListOrdersForGuild(uint32_t guildId)",
            "\nnamespace\n{")
        self.assertIn("for (OrderRecord const& rec : s.finishedOrders)", listing)
        self.assertIn("ListedOrderRows(std::move(active), std::move(finished)", listing)

        addon = read(ADDON)
        send = block(addon, "void SendOrderList(Player* requester, std::uint32_t guildId)",
            "\n}\n")
        self.assertIn("tbhost::guild_orders::ListOrdersForGuild(guildId)", send)
        self.assertIn("for (OrderRecord const& order : orders)", send)


if __name__ == "__main__":
    unittest.main()
