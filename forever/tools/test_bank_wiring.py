#!/usr/bin/env python3
"""Wiring pins for issue #617: the `bank` and `gbank`/`gb` whisper words.

The decisions are tested standalone by tools/test_bank_policy.cpp. These pins cover what that test cannot see without a
server: the claim runs in the chat hook before the inbox, the guild word goes through the host order bank seam without
walking, the owner-or-GM tier is the same one the engine uses, and the two pages list the words.
"""
import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SRC = ROOT / "forever/src"
CHAT = SRC / "host/chat/TbChatIn.cpp"
HOST = SRC / "host/TbHostBank.cpp"
HOST_HEADER = SRC / "host/TbHostBank.h"
PURE = SRC / "host/TbBankPure.h"
ORDERS = SRC / "host/TbHostGuildOrders.cpp"
ORDERS_HEADER = SRC / "host/TbHostGuildOrders.h"
QUEUES_HEADER = SRC / "host/TbHostGuildOrderQueues.h"
TEST = ROOT / "tools/test_bank_policy.cpp"
WHISPERS = ROOT / "docs/play/commands/whispers.md"
GUILD_ORDERS = ROOT / "docs/play/guild-orders.md"
GUARD = "#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1"


def text(path):
    return path.read_text()


def guarded(source, needle, span=1200):
    at = source.find(needle)
    if at < 0:
        return False
    before = source.rfind(GUARD, 0, at)
    if before < 0 or at - before > span:
        return False
    return source.find("#endif", at) > at


class BankWiring(unittest.TestCase):
    def test_claim_runs_in_both_chat_forms_and_hear(self):
        chat = text(CHAT)
        self.assertTrue(guarded(chat, '#include "host/TbHostBank.h"'))
        # whisper, party, and the `.tb hear` manual test
        self.assertEqual(chat.count("tbhost::bank::HandleChat("), 3)
        whisper = chat.index("tbhost::bank::HandleChat(")
        self.assertLess(whisper, chat.index("Consider(receiver", whisper))
        party = chat.index("tbhost::bank::HandleChat(", whisper + 1)
        self.assertLess(party, chat.index("Consider(member", party))
        self.assertTrue(guarded(chat, "tbhost::bank::HandleChat", span=4000))

    def test_host_is_core_free_header_and_slice_only_body(self):
        self.assertIn("class Player;", text(HOST_HEADER))
        self.assertNotIn("#include \"", text(HOST_HEADER))
        pure = text(PURE)
        self.assertNotIn('#include "', pure)          # core-free, so the standalone g++ test proves the rules

    def test_owner_or_gm_tier_is_the_engines(self):
        host = text(HOST)
        self.assertIn("ai->IsBotOwnerOrGm(*sender)", host)
        self.assertIn("bc::Parse", host)
        self.assertIn("bc::JudgeGate", host)

    def test_guild_word_uses_the_host_order_bank_seam(self):
        host = text(HOST)
        self.assertIn("RunGuildBankVisit(bot)", host)
        orders = text(ORDERS)
        self.assertIn("GuildBankVisit RunGuildBankVisit(Player* bot)", orders)
        visit = orders[orders.index("GuildBankVisit RunGuildBankVisit(Player* bot)"):]
        visit = visit[:visit.index("\n} // namespace guild_orders")]
        self.assertIn("RunGuildBankRefundAt(", visit)
        self.assertIn("ResumeBankerLeg(", visit)
        self.assertIn("Delivery().Deliver(", visit)
        self.assertIn("GetGameObjectIfCanInteractWith(", visit)      # the gate before any bank call
        self.assertNotIn("MovePoint(", visit)                       # the word never walks the bot
        self.assertNotIn("MoveTo(", visit)
        self.assertIn("struct GuildBankVisit", text(ORDERS_HEADER))
        self.assertIn("RefundRun RunGuildBankRefundAt", text(QUEUES_HEADER))

    def test_pages_list_the_words_and_drop_the_not_answered_row(self):
        whispers = text(WHISPERS)
        self.assertIn("<a id=\"banking\"></a>", whispers)
        self.assertIn("| `bank` / `bank ?` / `bank list`", whispers)
        self.assertIn("| `gbank` / `gb`", whispers)
        not_answered = whispers[whispers.index("## Not on ForeverCore yet"):]
        self.assertNotIn("`bank`", not_answered)
        self.assertNotIn("`gbank`", not_answered)
        self.assertIn("gbank", text(GUILD_ORDERS))

    def test_personal_bank_buys_only_the_free_first_tab(self):
        host = text(HOST)
        self.assertIn("EnsureCharacterBankTab", text(HOST_HEADER))
        self.assertIn("bot->GrantClassicFreeBankTab()", host)
        self.assertIn("EnsureCharacterBankTab(bot, banker.usable)", host)
        self.assertNotIn("HandleBuyBankTab", host)      # never a paid tab through the purchase handler
        errands = text(SRC / "host/TbHostCapitalErrands.cpp")
        self.assertIn("tbhost::bank::EnsureCharacterBankTab(bot, banker)", errands)
        self.assertIn("free first tab", text(WHISPERS))

    def test_standalone_test_includes_the_rules(self):
        self.assertTrue(TEST.exists())
        self.assertIn('#include "forever/src/host/TbBankPure.h"', text(TEST))

    def test_compiled_host_word_runs_against_the_fake_core(self):
        # Runs the real host file over the fake world: the live run's exact Stormwind staging (bot on the guild
        # master, bank tellers 47/50/55 yd away) must refuse with the distance, and a bot beside a teller must list,
        # deposit and withdraw. This is the case a live run cannot set up reliably.
        gxx = shutil.which("g++")
        if not gxx:
            self.skipTest("no g++")
        with tempfile.TemporaryDirectory(prefix="bank-host-") as tmp:
            exe = os.path.join(tmp, "test_bank_host")
            cmd = [
                gxx, "-std=c++17", "-O1", "-Wall", "-Wextra",
                "-I", str(ROOT / "forever" / "tools" / "bank_fakes"),
                "-I", str(SRC),
                "-I", str(ROOT),
                str(ROOT / "forever" / "tools" / "test_bank_host.cpp"),
                str(SRC / "host" / "TbHostBank.cpp"),
                "-o", exe,
            ]
            built = subprocess.run(cmd, capture_output=True, text=True, timeout=180)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertTrue(ran.stdout.startswith("all "), ran.stdout)

    def test_addon_command_bridge_reaches_the_bank_claim(self):
        # The manager's `command <bot> bank ...` rides the existing `command` passthrough: it dispatches the `.bot
        # command` proxy, whose line enters chatin::Hear, which runs the bank claim before the inbox.
        verbs = text(SRC / "host/TbAddonVerbs.cpp")
        self.assertIn('addon::RegisterVerb("command", &HandleCommand)', verbs)
        self.assertIn('RunVerb("command", requester, args)', verbs)
        proxy = text(SRC / "host/player/TbPlayerCmd.cpp")
        self.assertIn("chatin::Hear(bot, player, chatin::KindWhisper, request.words)", proxy)
        self.assertIn("command <bot> bank", text(ROOT / "docs/play/commands/addon.md"))


if __name__ == "__main__":
    unittest.main()
