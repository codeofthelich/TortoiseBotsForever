#!/usr/bin/env python3
"""Wiring pins for the ready check (TBF #355): the bot answers the core's party ready check and reports readiness.

The behaviour is TB's ReadyCheckAction, ported natively (no compat opcode layer): the core broadcasts
SMSG_READY_CHECK_STARTED to every member's session, the bot's session keeps it (forever/src/TbBotSession.cpp), the
engine's "ready check" trigger takes it through host/TbReadyCheck.h, and the action answers with
CMSG_READY_CHECK_RESPONSE through the core's own handler. With AiPlayerbot.ForceRebuffOnReadyCheck on, the incoming
check is reported and held while the bot tops up; the "force rebuff pending" trigger fires "ready reply", which answers
the exact held check by serial inside the core's 35-second check. The pure rule (checkers, thresholds, report line,
answer bits and the raised-start queue) is forever/src/host/TbReadyCheckPure.h, exercised by
test_ready_check_answer.cpp below; the defer/cap rule is ai/playerbot/ReadyRebuffPolicy.h, exercised by
tools/test_ready_rebuff_policy.cpp.

Run:
  python3 -m unittest forever/tools/test_ready_check_wiring.py
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "forever" / "src"
HOST = SRC / "host"
TOOLS = ROOT / "forever" / "tools"
PURE = HOST / "TbReadyCheckPure.h"
HDR = HOST / "TbReadyCheck.h"
IMPL = HOST / "TbReadyCheck.cpp"
SESSION_H = SRC / "TbBotSession.h"
SESSION_CPP = SRC / "TbBotSession.cpp"
LOOT_ROLL_HELPERS = HOST / "TbLootRollHelpers.h"
ACTION_H = ROOT / "ai" / "playerbot" / "strategy" / "actions" / "ReadyCheckAction.h"
ACTION_CPP = ROOT / "ai" / "playerbot" / "strategy" / "actions" / "ReadyCheckAction.cpp"
SLICE_LIST = ROOT / "forever" / "SLICE-W4.txt"
GEN = TOOLS / "slice_gen_context.py"
CTX = SRC / "slice" / "SliceAiObjectContext.cpp"
ADDON_PURE = HOST / "TbAddonActionsPure.h"
ADDON_CPP = HOST / "TbAddonActions.cpp"
UNIT = TOOLS / "test_ready_check_answer.cpp"
REBUFF_POLICY = ROOT / "ai" / "playerbot" / "ReadyRebuffPolicy.h"
REBUFF_UNIT = ROOT / "tools" / "test_ready_rebuff_policy.cpp"


def read(path):
    return Path(path).read_text()


class ReadyCheckWiring(unittest.TestCase):
    def setUp(self):
        self.pure = read(PURE)
        self.hdr = read(HDR)
        self.impl = read(IMPL)
        self.session_h = read(SESSION_H)
        self.session_cpp = read(SESSION_CPP)
        self.loot_roll = read(LOOT_ROLL_HELPERS)
        self.action = read(ACTION_CPP)
        self.ctx = read(CTX)
        self.gen = read(GEN)
        self.addon_pure = read(ADDON_PURE)
        self.addon_cpp = read(ADDON_CPP)
        self.policy = read(REBUFF_POLICY)

    # 1. The rule TB's checkers carry: its three thresholds, one flag per checker, the report line and the answer bits.
    def test_pure_rule_is_tb(self):
        for token in (
            "almostFullHealthPct = 90",
            "mediumHealthPct = 70",
            "sightYards = 60.0f",
            "kHealth",
            "kMana",
            "kDistance",
            "kPet",
            "kFood",
            "kWater",
            "kHealingPotion",
            "kManaPotion",
            "ColourOf",
            "ReportLine",
            "RequesterOf",
            "AnswerPayload",
        ):
            self.assertIn(token, self.pure, f"TbReadyCheckPure.h missing {token}")
        # TB's colours: above 75 green, above 50 yellow, else red.
        self.assertIn('percent > 75.0f', self.pure)
        self.assertIn('percent > 50.0f', self.pure)
        # The item scale TB used for the report (hp potions of 5, food and water of 20, mana potions of 5).
        self.assertIn('StockOf("Hp", f.healingPotions, 5)', self.pure)
        self.assertIn('StockOf("Food", f.food, 20)', self.pure)
        self.assertIn('StockOf("Mp", f.manaPotions, 5)', self.pure)
        self.assertIn('StockOf("Water", f.water, 20)', self.pure)
        # The answer bits: PartyIndex present in bit 7 and IsReady in bit 6 (the core's byte is filled MSB-first),
        # then the index byte.
        self.assertIn("0x80 | (ready ? 0x40 : 0x00)", self.pure)
        # The session's pending starts: one per group category, tested in the unit.
        self.assertIn("PendingStarts", self.pure)
        self.assertIn("MarkRaised", self.pure)
        self.assertIn("PeekDeferred", self.pure)
        self.assertIn("HasUnraised", self.pure)

    # 2. The answer packet is the core's own client packet path, not a hand-built server packet.
    def test_answer_goes_through_the_core(self):
        for token in (
            "AnswerPayload",
            "CMSG_READY_CHECK_RESPONSE",
            "ReadyCheckResponseClient",
            "HandleReadyCheckResponseOpcode",
            "group->IsReadyCheckStarted()",
            "GetGroupCategory()",
            "ReportLine",
            "Whisper",
        ):
            self.assertIn(token, self.impl, f"TbReadyCheck.cpp missing {token}")
        self.assertIn('#include "PartyPackets.h"', self.impl)
        # The byte layout is pinned to the core's reader and writer in the comments the reviewer follows.
        for cite in ("PartyPackets.cpp:433-439", "GroupHandler.cpp:614-622", "Group.cpp:1507-1529"):
            self.assertIn(cite, self.hdr + self.impl)

    # 3. The bot session keeps the packet the core sent it; the fields are read in the core writer's order.
    def test_session_captures_the_start(self):
        self.assertIn("struct ReadyCheckStart", self.session_h)
        self.assertIn("PeekReadyCheckStart", self.session_h)
        self.assertIn("ConsumeReadyCheckStart", self.session_h)
        self.assertIn("HasReadyCheckStart", self.session_h)
        self.assertIn("PendingStarts<ReadyCheckStart>", self.session_h)
        self.assertIn("SMSG_READY_CHECK_STARTED", self.session_cpp)
        self.assertIn("CaptureReadyCheckStart", self.session_cpp)
        # PartyIndex, PartyGUID, InitiatorGUID, Duration (int64): the writer's order, cited.
        self.assertIn("start.partyIndex >> start.party >> start.initiator >> start.durationMs", self.session_cpp)
        self.assertIn("PartyPackets.cpp:423-431", self.session_cpp)
        # The packet may arrive on any sending thread; the keep, the peek and the consume are locked.
        self.assertIn("std::lock_guard<std::mutex> lock(_readyCheckLock)", self.session_cpp)
        self.assertIn("_readyCheckLock", self.session_h)
        # A start stays held until its answer runs: the peek does not remove it.
        self.assertIn("_readyCheckStarts.Peek(out, serial)", self.session_cpp)
        self.assertIn("_readyCheckStarts.Drop(serial)", self.session_cpp)
        # The start is bound to the bot's membership: the core's own "party destroyed for this player" update (sent by
        # RemoveMember and Disband) drops that party's starts, so a start cannot answer a check the bot missed while it
        # was out of the group, even if it rejoins the same surviving group before the next poll.
        self.assertIn("SMSG_PARTY_UPDATE", self.session_cpp)
        self.assertIn("CapturePartyUpdate", self.session_cpp)
        self.assertIn("GROUP_FLAG_DESTROYED", self.session_cpp)
        self.assertIn("DropWhere", self.session_cpp)
        self.assertIn("_readyCheckStarts.DropCategory", self.session_cpp)
        # The held confirm: the session hands the start to the reply and the poll skips it.
        self.assertIn("PeekDeferredReadyCheckStart", self.session_h)
        self.assertIn("DeferReadyCheckStart", self.session_h)
        self.assertIn("_readyCheckStarts.MarkRaised(serial)", self.session_cpp)
        self.assertIn("_readyCheckStarts.PeekDeferred(out, serial)", self.session_cpp)
        self.assertIn("_readyCheckStarts.HasUnraised()", self.session_cpp)

    # 4. The trigger's poll raises one check per turn; the start stays held until its answer runs, so a check the
    #    engine queues behind another action cannot be lost when a second check is pushed.
    def test_poll_raises_the_engine_trigger(self):
        for token in (
            "namespace tbhost",
            "Poll(Player* bot, TriggerType& trigger)",
            "PeekReadyCheckStart(start, serial)",
            "ConsumeReadyCheckStart(serial)",
            "IsReadyCheckStarted()",
            "ExternalEvent(event, initiator)",
            "SMSG_READY_CHECK_STARTED",
            "FindConnectedPlayer",
            "GroupOf(bot, start.partyIndex)",
        ):
            self.assertIn(token, self.hdr, f"TbReadyCheck.h missing {token}")
        # The poll never removes the start it raises; only the answer consumes it, by serial.
        self.assertNotIn("TakeReadyCheckStart", self.hdr)
        self.assertIn("event << serial", self.hdr)
        # The check's own group category reaches the answer, so an instance party's check is answered too.
        self.assertIn("GetGroup(Optional<uint8>(uint8(partyIndex)))", self.hdr)
        # A start is answered only in the group it was sent for, and a finished or replaced check is dropped, not
        # answered late in whatever group the bot is in now.
        self.assertIn("group->GetGUID() != start.party", self.hdr)
        self.assertIn("IsMember(start.initiator)", self.hdr)
        self.assertIn("HasReadyCheckStart()", self.hdr)
        # The poll does not stop at a missing current group before it clears the session's start.
        self.assertNotIn("!bot->GetGroup()", self.hdr)
        # The action names the check from the core's own fields plus the session serial, and resolves the starter at
        # execution time (the event can wait in the queue while the bot changes party or the player logs out).
        self.assertIn("SMSG_READY_CHECK_STARTED", self.action)
        self.assertIn("packet >> check.partyIndex >> check.party >> check.initiator", self.action)
        self.assertIn("check.serial", self.action)
        self.assertIn("ObjectAccessor::FindConnectedPlayer(check.initiator)", self.action)
        # A manual order is answered for the player who gave it, not the bot's AI master: the event's owner first, the
        # master only as the fallback (a group leader may order a party member's bot); a core check keeps the
        # initiator the packet named.
        self.assertIn("RequesterOf(fromCore, initiator, event.GetOwner(), GetMaster(), bot)", self.action)
        # The answer refuses a stale event: the exact start must still be held, the party must be the one the check
        # was sent for and the check must still be running, or nothing is reported and nothing is answered.
        self.assertIn("ConsumeReadyCheckStart(check.serial)", self.impl)
        self.assertIn("group->GetGUID() != check.party", self.impl)
        self.assertIn("IsMember(requester->GetGUID())", self.impl)
        # A manual order retires the automatic answer waiting for the same check (one per group category), so the
        # queued event cannot vote a second time; the other category's check keeps waiting.
        self.assertIn("ConsumeReadyCheckCategory(uint8_t(group->GetGroupCategory()))", self.impl)
        self.assertIn("ConsumeReadyCheckCategory", self.session_h)
        self.assertIn('if (name == "ready check")', self.loot_roll)
        self.assertIn("tbhost::readycheck::Poll(bot, trigger)", self.loot_roll)

    # 5. The engine action is the one path: the trigger's action and `.bot action ready` both run it.
    def test_engine_action_and_registry(self):
        self.assertIn('creators["ready check"]', self.ctx)
        self.assertIn("new ReadyCheckAction(ai)", self.ctx)
        self.assertIn("new WorldPacketTrigger(ai, \"ready check\")", self.ctx)
        self.assertIn('"action": "ready check, ready reply"', self.gen)
        self.assertIn('"trigger": "ready check, force rebuff pending"', self.gen)
        # The deferred confirm: the reply action and the trigger that fires it are registered too.
        self.assertIn('creators["ready reply"]', self.ctx)
        self.assertIn("new ReadyReplyAction(ai)", self.ctx)
        self.assertIn('creators["force rebuff pending"]', self.ctx)
        self.assertIn("new ForceRebuffPendingTrigger(ai)", self.ctx)
        self.assertIn('"action": "ready check, ready reply"', self.gen)
        self.assertIn('"trigger": "ready check, force rebuff pending"', self.gen)
        self.assertIn("class ReadyReplyAction", read(ACTION_H))
        self.assertIn("ai/playerbot/strategy/actions/ReadyCheckAction.cpp", read(SLICE_LIST))
        for token in ("GetValue<uint8>(\"health\", \"self target\")", '"mana"', "item count",
                      '"food"', '"water"', '"healing potion"', '"mana potion"',
                      "sPlayerbotAIConfig.almostFullHealth", "sPlayerbotAIConfig.mediumHealth",
                      "sPlayerbotAIConfig.sightDistance", "GetHappinessState", "readycheck::FillRequester",
                      "readycheck::Answer"):
            self.assertIn(token, self.action, f"ReadyCheckAction.cpp missing {token}")
        self.assertIn("class ReadyCheckAction", read(ACTION_H))
        # The switch, the hold and the reply are the ported behaviour: a real check out of combat waits, a manual
        # order answers at once, and the reply answers the held start by serial.
        for token in ("ReadyRebuffShouldHold(sPlayerbotAIConfig.forceRebuffOnReadyCheck", "readycheck::Defer(bot, check)",
                      "readycheck::Report(bot, requester, facts)", "OpenTopOffWindow(context)",
                      "readycheck::Reply(bot, facts, ReadLimits())", "ReadyRebuffDue(anchor, time(0), isCasting)",
                      "force rebuff begin ms", "force rebuff buff pending"):
            self.assertIn(token, self.action, f"ReadyCheckAction.cpp missing {token}")
        self.assertIn("ReadyRebuffShouldHold", self.policy)
        self.assertIn("switchOn && !inCombat && fromCore", self.policy)

    # 6. `.bot action ready` and the addon's ready button reach that same action.
    def test_addon_and_player_paths(self):
        self.assertIn("if (intent == \"ready\")", self.addon_pure)
        self.assertIn("ExecKind::ReadyCheck", self.addon_pure)
        self.assertIn('"ready"', self.addon_pure.split("static std::vector<std::string> const intents")[1])
        self.assertNotIn("MSG_RAID_READY_CHECK", self.addon_pure)
        self.assertIn("readycheck::Run", self.addon_cpp)
        self.assertIn("ExecKind::ReadyCheck", self.addon_cpp)
        # Run goes through the engine's own action, so a manual word and a real check cannot drift.
        self.assertIn('DoSpecificAction("ready check"', self.impl)

    # 7. The rule reads nothing from the database and no world scan (the gate also runs the schema guard test).
    def test_no_database_or_grid_scan(self):
        for text in (self.pure, self.hdr, self.impl, self.action):
            for banned in ("SELECT ", "Query(", "CharacterDatabase", "WorldDatabase", "sObjectMgr",
                           "Cell::Visit", "VisitAllObjects", "GetCreatureListWithEntryInGrid"):
                self.assertNotIn(banned, text, f"ready check code must not use {banned}")

    # 8. The pure units build and pass.
    def test_pure_unit_builds_and_passes(self):
        build = tempfile.mkdtemp(prefix="ready-check-wiring-")
        for unit, marker in ((UNIT, "PASS: ready check answer"), (REBUFF_UNIT, "All TortoiseBots ready-rebuff defer tests passed.")):
            binary = os.path.join(build, os.path.basename(unit))
            subprocess.run(
                ["g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
                 "-I", str(ROOT), str(unit), "-o", binary],
                check=True, cwd=str(ROOT),
            )
            run = subprocess.run([binary], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn(marker, run.stdout)

    # 9. The named cases a reviewer looks for are in the unit.
    def test_unit_names_the_cases(self):
        unit = read(UNIT)
        for case in (
            "AlmostFullHealth",
            "mana at the line",
            "past sight range",
            "hunter without a pet",
            "no food is not ready",
            "no water is not ready for a mana user",
            "a dead bot is not ready",
            "TB's readiness report line",
            "index present (bit 7) + ready (bit 6)",
            "a requester on another map is not ready",
            "one per group category",
            "a second peek still sees the home check",
            "the replaced check's serial is stale",
            "the left party's start is dropped",
            "the automatic response queued for that same",
            "group category is retired with it",
            "the player who ordered the bot receives the report",
            "a core check whose initiator is gone reports to nobody",
            "the poll skips the raised start",
            "the reply sees the raised home check",
            "a fresh replacement waits for the engine",
        ):
            self.assertIn(case, unit, f"missing case {case}")


if __name__ == "__main__":
    unittest.main()
