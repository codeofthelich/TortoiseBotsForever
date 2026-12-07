#!/usr/bin/env python3
"""Wiring test for the guild-order money rules: guild bank gold follows the
giver's withdraw-gold right (stored on the row at creation), auction buys carry
a market/vendor price ceiling, COD mail is never an order's supply, and a
failed reassign restores the source row without touching the refund ledger.

Run:
  python3 -m unittest forever/tools/test_guild_order_money_wiring.py
  python3 forever/tools/test_guild_order_money_wiring.py --mutate   # must FAIL
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
MUTATE = False
ORDERS = "forever/src/host/TbHostGuildOrders.cpp"
REASSIGN = "forever/src/host/TbHostGuildOrderReassign.cpp"
TOWN = "forever/src/host/TbHostTown.cpp"
COLUMNS = "runtime/GuildOrderStoreColumns.h"
MIGRATION = "forever/sql/characters/2026_11_27_02_tb_guild_order_giver_withdraw.sql"


def read(rel):
    with open(os.path.join(ROOT, rel), "r", encoding="utf-8") as f:
        return f.read()


def body(text, signature):
    start = text.index(signature)
    end = text.index("\n}", start)
    return text[start:end]


def compile_and_run(test_source, extra_sources=(), includes=()):
    gxx = shutil.which("g++")
    if not gxx:
        raise unittest.SkipTest("no g++")
    with tempfile.TemporaryDirectory(prefix="guild-order-money-") as tmp:
        exe = os.path.join(tmp, "check")
        cmd = [gxx, "-std=c++17", "-O1", "-Wall", "-Wextra"]
        for inc in includes:
            cmd += ["-I", os.path.join(ROOT, inc)]
        cmd += [os.path.join(ROOT, test_source)]
        cmd += [os.path.join(ROOT, src) for src in extra_sources]
        cmd += ["-o", exe]
        built = subprocess.run(cmd, capture_output=True, text=True, timeout=180)
        if built.returncode != 0:
            return built.returncode, built.stdout + built.stderr
        ran = subprocess.run([exe], capture_output=True, text=True, timeout=60)
        return ran.returncode, ran.stdout + ran.stderr


class TestGuildOrderMoneyWiring(unittest.TestCase):
    def test_pure_money_rules_behave(self):
        code, out = compile_and_run("forever/tools/test_guild_order_money.cpp", includes=["."])
        self.assertEqual(code, 0, out)
        self.assertIn("PASS: test_guild_order_money", out)

    def test_reassign_rollback_behaves(self):
        code, out = compile_and_run(
            "forever/tools/test_guild_order_reassign.cpp",
            extra_sources=["forever/src/host/TbHostGuildOrderReassign.cpp"],
            includes=["forever/tools/guild_order_reassign_fakes", "forever/src", "."],
        )
        self.assertEqual(code, 0, out)
        self.assertIn("PASS: test_guild_order_reassign", out)

    def test_giver_right_is_stored_when_the_order_is_created(self):
        columns = read(COLUMNS)
        self.assertIn('"giver_can_withdraw"', columns)
        self.assertIn("ColGiverCanWithdraw", columns)
        orders = read(ORDERS)
        if MUTATE:
            orders = orders.replace("GiverMayDrawGuildGold", "AlwaysAllowed")
        self.assertIn("bool GiverMayDrawGuildGold(uint32_t guildId, uint32_t giverGuidLow)", orders)
        self.assertIn("GR_RIGHT_WITHDRAW_GOLD", orders)
        self.assertIn("fields[StoreColumns::ColGiverCanWithdraw].GetUInt32() != 0", orders)
        self.assertIn("record.giverCanWithdrawGold ? 1u : 0u", orders)
        # Chat `.tb guildorder create` and the addon order both record it.
        self.assertGreaterEqual(orders.count("GiverMayDrawGuildGold(rec.guildId, rec.giverGuidLow)"), 1)
        addon = read("forever/src/host/TbAddonOrders.cpp")
        self.assertIn("GiverMayDrawGuildGold(record.guildId, record.giverGuidLow)", addon)
        migration = read(MIGRATION)
        self.assertIn("giver_can_withdraw", migration)
        self.assertIn("information_schema.COLUMNS", migration)
        self.assertIn("DEFAULT ''0''", migration)

    def test_bank_gold_needs_the_stored_right_a_live_right_and_a_cap(self):
        orders = read(ORDERS)
        drawable = body(orders, "uint64_t GuildGoldDrawable(uint32_t botGuidLow, Player* bot) const")
        if MUTATE:
            drawable = drawable.replace("!row->hasGoldCap", "false")
        self.assertIn("row->giverCanWithdrawGold", drawable)
        self.assertIn("GiverStillMayDraw(*row)", drawable)
        self.assertIn("!row->hasGoldCap", drawable)
        self.assertIn("GuildGoldDrawableAmount", drawable)
        top_up = body(orders, "bool StepGuildGoldTopUp(")
        self.assertIn("GuildGoldFundsOrder", top_up)
        self.assertIn("row->giverCanWithdrawGold", top_up)
        self.assertIn("GiverStillMayDraw(*row)", top_up)
        self.assertIn("row->hasGoldCap", top_up)
        # The right is checked live at the banker step too, not only as stored.
        self.assertIn("bool GiverStillMayDraw(OrderRecord const& row)", orders)
        self.assertIn("GiverMayDrawGuildGold(row.guildId, row.giverGuidLow)", orders)

    def test_auction_buy_carries_a_price_ceiling(self):
        orders = read(ORDERS)
        if MUTATE:
            orders = orders.replace("PriceCeiling(l.itemId)", "0")
        self.assertIn("static uint64_t PriceCeiling(uint32_t itemId)", orders)
        self.assertIn("ai::AhComputeMaxUnitPrice(tbhost::ah::UnitValue(proto)", orders)
        # One filtered candidate list feeds both the probe and the buy, so the
        # ceiling cannot be enforced on one path and forgotten on the other.
        candidates = body(orders, "std::vector<AuctionListing> CandidatesFrom(")
        self.assertIn("PriceCeiling(l.itemId)", candidates)
        self.assertIn("CandidatesFrom(bot, botGuidLow, listings, 1, maxCopper, drawable)",
                      body(orders, "bool CanBuyOnAuction("))
        self.assertIn("CandidatesFrom(bot, botGuidLow, listings",
                      body(orders, "bool StepBuyOnAuction("))

    def test_cod_mail_is_never_an_orders_supply(self):
        town_h = read("forever/src/host/TbHostTown.h")
        self.assertIn("uint32_t cod = 0;", town_h)
        town = read(TOWN)
        self.assertIn("view.cod = m->COD;", town)
        orders = read(ORDERS)
        self.assertIn("MailOffersOrderItem", orders)
        has_mail = body(orders, "static bool HasMailWithItem(")
        collect = body(orders, "bool TryCollectMailItem(")
        self.assertIn("MailOffersOrderItem", has_mail)
        self.assertEqual(collect.count("MailOffersOrderItem"), 2)
        self.assertNotIn("if (mv.state == 2)\n                continue;", has_mail)

    def test_reassign_is_one_write(self):
        reassign = read(REASSIGN)
        orders = read(ORDERS)
        if MUTATE:
            reassign = reassign.replace("ForgetUnconfirmedMove(toBotGuidLow, fromBotGuidLow, children);", "")
        self.assertIn("OrderRefundStoreAvailable()", reassign)
        # The move is a single store call: the source's stub (when it holds
        # gold) and the destination land together, so a lost write cannot
        # leave the order on both bots or on neither.
        self.assertIn("MoveOrderRow(moved, sourceStub, fromBotGuidLow, original.createdAt, children)", reassign)
        self.assertNotIn("RestoreOrderRow", reassign)
        self.assertNotIn("GiveOrder(moved)", reassign)
        # The availability check runs before the move.
        self.assertLess(reassign.index("OrderRefundStoreAvailable()"),
                        reassign.index("MoveOrderRow(moved"))
        # One transaction writes the destination, the children and the
        # source's stub or delete, and only those keys are reconciled when the
        # read-back cannot answer.
        move_start = orders.index("MoveRowResult MoveOrderRow(")
        move = orders[move_start:orders.index("bool OrderRefundStoreAvailable()", move_start)]
        self.assertIn("TbCharStore::Transaction(statements)", move)
        self.assertIn("OrderUpsertSql(destination)", move)
        self.assertIn("OrderUpsertSql(child)", move)
        self.assertIn("OrderUpsertSql(*sourceStub)", move)
        self.assertIn("OrderDeleteKeySql(sourceBotGuidLow, sourceCreatedAt)", move)
        self.assertIn("ReconcileMoveRowsLocked(", move)
        self.assertIn("MoveRowResult::Unresolved", move)
        self.assertNotIn("LoadOrders();", move)
        # An unresolved move forgets the rows it touched and re-reads the
        # ledger, so no stale stub stays payable beside the table's copy.
        self.assertIn("ForgetUnconfirmedMove(toBotGuidLow, fromBotGuidLow, children);", reassign)
        self.assertIn("MoveRowResult::Unresolved", reassign)

    def test_order_rows_are_written_synchronously(self):
        orders = read(ORDERS)
        # A queued row write could land after a later direct one and undo a
        # move the store already confirmed.
        self.assertNotIn("CharacterDatabase.CommitTransaction", orders)
        self.assertIn("TbCharStore::Transaction(statements)", orders)

    def test_orders_of_deleted_bots_are_dropped_on_load(self):
        orders = read(ORDERS)
        load = orders[orders.index("void LoadOrders()"):]
        load = load[:load.index("\n}\n")]
        # A row whose bot is gone cannot run and cannot be cancelled by name:
        # the cache holds only live characters, so a miss drops the row from
        # both the store and the table after the read finished.
        self.assertIn("sCharacterCache->GetCharacterNameByGuid(", load)
        self.assertIn("orphans.push_back(record.botGuidLow);", load)
        self.assertIn("TbCharStore::Execute(OrderDeleteSql(botGuidLow));", load)
        self.assertLess(load.index("} while (result->NextRow());"),
                        load.index("TbCharStore::Execute(OrderDeleteSql(botGuidLow));"))

    def test_docs_name_the_giver_right(self):
        settings = read("docs/server/settings/guild-orders.md")
        supply = read("docs/developers/guild-supply.md")
        self.assertIn("withdraw-gold", settings)
        self.assertRegex(settings, r"giver|gave the order")
        self.assertIn("withdraw-gold", supply)

    def test_bank_gold_ships_on(self):
        cfg_cpp = read("ai/playerbot/PlayerbotAIConfig.cpp")
        if MUTATE:
            cfg_cpp = cfg_cpp.replace(
                'GetBoolDefault("AiPlayerbot.GuildOrderBankGold", true)',
                'GetBoolDefault("AiPlayerbot.GuildOrderBankGold", false)',
            )
        self.assertIn(
            'GetBoolDefault("AiPlayerbot.GuildOrderBankGold", true)', cfg_cpp,
            "PlayerbotAIConfig.cpp must default AiPlayerbot.GuildOrderBankGold to true",
        )
        self.assertNotIn(
            'GetBoolDefault("AiPlayerbot.GuildOrderBankGold", false)', cfg_cpp,
            "PlayerbotAIConfig.cpp must not default AiPlayerbot.GuildOrderBankGold to false",
        )

        conf = read("forever/conf/aiplayerbot.conf.dist")
        self.assertRegex(conf, r"(?m)^AiPlayerbot\.GuildOrderBankGold = 1$")

        keys_doc = read("docs/server/config-keys.md")
        self.assertIn("| `AiPlayerbot.GuildOrderBankGold` | `1` |", keys_doc)

        settings = read("docs/server/settings/guild-orders.md")
        self.assertRegex(
            settings,
            r"(?m)^\| \[`AiPlayerbot\.GuildOrderBankGold`\]\(#aiplayerbotguildorderbankgold\) \| `1` \|",
        )
        self.assertNotIn("Off by default; turn it on after your own live check.", settings)
        section = settings[settings.index("### `AiPlayerbot.GuildOrderBankGold`"):]
        self.assertIn("**Default:** `1`", section)
        self.assertIn("Off, orders spend only the bot's own gold.", section)

    def test_refused_bank_withdrawal_hands_the_buy_to_the_purse(self):
        orders = read(ORDERS)
        if MUTATE:
            orders = orders.replace("NoteGoldTopUpFailed(botGuidLow, auctionId);", "", 1)
        give_up = body(orders, "void GiveUpBankerLeg(")
        # A refused/empty bank is remembered for that listing and named on the
        # order, so the next tick does not walk back to the same banker.
        self.assertIn("NoteGoldTopUpFailed(botGuidLow, auctionId)", give_up)
        self.assertIn("OrderReason::BankDenied", give_up)
        # The give-up does not end the tick: the buy below it runs with the
        # bot's own gold instead of stalling on the bank.
        buy = body(orders, "bool StepBuyOnAuction(")
        self.assertLess(buy.index("GiveUpBankerLeg(botGuidLow"), buy.index("ReachCounter("))
        self.assertIn("StepGuildGoldTopUp(", buy)


if __name__ == "__main__":
    if "--mutate" in sys.argv:
        MUTATE = True
        sys.argv.remove("--mutate")
    unittest.main()
