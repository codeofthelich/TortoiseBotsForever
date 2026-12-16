#!/usr/bin/env python3
"""Wiring pins for a bot answering a duel challenge.

The bot session receives no duel packet, so the host reads the core's own Player::duel state: the accept/decline
answer is sent for every bot on every pass (not only a free bot with capital errands on), and the bot attacks its
duel opponent once the countdown has put the duel in progress. The level gate is AiPlayerbot.BotAcceptDuelMinimumLevel
from aiplayerbot.conf, the file the engine reads (not worldserver.conf through sConfigMgr).

Run: python3 -m unittest forever/tools/test_duel_response_wiring.py
"""
import os
import re
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))


def read(relative):
    with open(os.path.join(ROOT, relative), encoding="utf-8") as f:
        return f.read()


MGR = "forever/src/TbBotMgr.cpp"
ERRANDS = "forever/src/host/TbHostCapitalErrands.cpp"
ERRANDS_H = "forever/src/host/TbHostCapitalErrands.h"
BRAIN = "forever/src/host/TbEngineBrain.cpp"
POLICY = "ai/playerbot/policy/world/CapitalErrandPolicy.h"


class EveryBotAnswers(unittest.TestCase):
    def test_the_response_tick_runs_outside_the_free_bot_errand_guard(self):
        text = read(MGR)
        start = text.index("void BotMgr::Update(uint32 diff)")
        call = text.index("tbhost::errands::TickDuelResponse(me);", start)
        guard = text.index("if (freePool && _capitalErrandsEnabled && !orderOwnsBot)", call)
        # The call is at the lambda's own level, not inside the free-bot guard's block.
        line = text[text.rfind("\n", 0, call) + 1:call]
        self.assertEqual(line, " " * 8, "TickDuelResponse is nested deeper than the per-bot body")
        self.assertLess(call, guard)
        body = text[guard:guard + 200]
        self.assertIn("tbhost::errands::TickCapitalErrands(me, diff);", body)

    def test_the_response_tick_is_declared(self):
        self.assertIn("void TickDuelResponse(Player* bot);", read(ERRANDS_H))
        self.assertIn("void TickDuelResponse(Player* bot)\n{", read(ERRANDS))


class AnyChallenger(unittest.TestCase):
    def test_the_answer_does_not_require_the_challenger_to_be_a_bot(self):
        text = read(ERRANDS)
        self.assertNotIn("initiatorIsBot", text)

    def test_the_master_exemption_uses_a_real_player_master(self):
        text = read(ERRANDS)
        block = text[text.index("void RespondToDuel"):text.index("void ScanForBotDuel")]
        self.assertIn("mgr.MasterOf(bot->GetGUID())", block)
        self.assertIn("!master->GetSession()->IsBot()", block)
        self.assertIn("ShouldAcceptBotDuel(", block)

    def test_the_rule_is_the_tb_health_or_master_test(self):
        text = read(POLICY)
        start = text.index("inline bool ShouldAcceptBotDuel(")
        body = text[start:text.index("\n}", start)]
        self.assertIn("challengerIsMaster || botHealthPct >= 90", body)
        self.assertNotIn("botIsFreeBot", body)


class AcceptedDuelIsFought(unittest.TestCase):
    def test_the_in_progress_duel_is_attacked_and_logged_once(self):
        text = read(ERRANDS)
        block = text[text.index("void RespondToDuel"):text.index("void ScanForBotDuel")]
        self.assertIn("DUEL_STATE_IN_PROGRESS", block)
        self.assertIn("bot->Attack(bot->duel->Opponent, true);", block)
        self.assertIn('"[W2] duel-fight bot={} opponent={}"', block)
        self.assertIn("st.duelFightLogged", block)


class LevelGateSource(unittest.TestCase):
    def test_the_key_is_read_from_the_engine_config(self):
        self.assertIn("sPlayerbotAIConfig.botAcceptDuelMinimumLevel", read(BRAIN))
        self.assertIn("uint32 DuelMinimumLevel()", read(BRAIN))

    def test_the_host_no_longer_reads_the_key_from_worldserver_conf(self):
        text = read(MGR)
        self.assertNotIn("BotAcceptDuelMinimumLevel", text)
        self.assertNotRegex(text, r"_botAcceptDuelMinLevel")


class SetupBotsDoNotDuel(unittest.TestCase):
    def test_the_gate_is_the_three_setup_memberships(self):
        policy = read(POLICY)
        self.assertIn("inline bool BotsMayDuel(", policy)
        self.assertIn("!(groupedWithRealPlayer || commandedByRealPlayer || inRun)", policy)

    def test_the_host_reads_the_group_the_master_and_the_run(self):
        text = read(ERRANDS)
        self.assertIn("bool GroupHasRealPlayer(", text)
        self.assertIn("bool HasRealPlayerMaster(", text)
        self.assertIn("TortoiseBots::run::BotInRunningRun(bot)", text)
        # A bot challenge to a setup bot is declined; a real player's challenge still uses the health/master rules.
        respond = text[text.index("void RespondToDuel"):text.index("void ScanForBotDuel")]
        self.assertIn("BotsMayDuel(", respond)
        self.assertIn("challengerIsBot", respond)
        self.assertIn("bool const pairMayDuel = !challengerIsBot || TortoiseBots::world::BotPairMayDuel(SameGroup(bot, initiator),", respond)
        self.assertIn("accept = pairMayDuel && duelWilling && ShouldAcceptBotDuel(", respond)
        # A setup bot does not challenge, and is not challenged.
        scan = text[text.index("void ScanForBotDuel"):text.index("uint32_t AhSellableItemCount")]
        self.assertEqual(scan.count("BotMayDuel("), 3, "the scan must gate the challenger and the target")
        self.assertIn("BotPairMayDuel(SameGroup(bot, target), BotMayDuel(bot), BotMayDuel(target))", scan)


class DuelPercentShare(unittest.TestCase):
    """TortoiseBots.World.DuelPercent limits bot-vs-bot duels to a share of free bots."""

    def test_the_config_key_is_read_and_clamped_with_default_25(self):
        mgr = read(MGR)
        self.assertIn('TortoiseBots.World.DuelPercent", 25', mgr)
        self.assertIn("std::clamp<int32>(sConfigMgr->GetIntDefault(\"TortoiseBots.World.DuelPercent\", 25), 0, 100)", mgr)
        self.assertIn("uint32 DuelPercent() const", read("forever/src/TbBotMgr.h"))
        conf = read("forever/conf/tortoisebots.conf.dist")
        self.assertIn("TortoiseBots.World.DuelPercent = 25", conf)
        self.assertNotIn("CapitalErrands.DuelPercent", conf)

    def test_the_duel_tick_runs_globally_not_inside_capital_errands(self):
        hdr = read(ERRANDS_H)
        self.assertIn("void TickBotDuel(Player* bot);", hdr)
        mgr = read(MGR)
        self.assertIn("if (freePool && !orderOwnsBot)\n            tbhost::errands::TickBotDuel(me);", mgr)
        errands = read(ERRANDS)
        capital = errands[errands.index("void TickCapitalErrands"):errands.index("bool HasActiveErrand")]
        self.assertNotIn("ScanForBotDuel", capital)
        duel = errands[errands.index("void TickBotDuel"):errands.index("void TickDuelResponse")]
        self.assertIn("ScanForBotDuel(bot, States()[bot->GetGUID()]", duel)

    def test_both_challenger_and_target_must_be_willing(self):
        text = read(ERRANDS)
        scan = text[text.index("void ScanForBotDuel"):text.index("uint32_t AhSellableItemCount")]
        self.assertIn("if (!DuelWilling(bot, st))\n        return;", scan)
        self.assertIn("if (!DuelWilling(target, targetState))\n            continue;", scan)
        self.assertIn("urand(0, 99)", text)
        self.assertIn("each bot keeps one roll", read("forever/conf/tortoisebots.conf.dist").lower())

    def test_only_bot_challengers_are_gated(self):
        text = read(ERRANDS)
        respond = text[text.index("void RespondToDuel"):text.index("void ScanForBotDuel")]
        self.assertIn("bool const duelWilling = !challengerIsBot ||", respond)
        self.assertIn("bool const accept = pairMayDuel && duelWilling && ShouldAcceptBotDuel(", respond)

    def test_policy_rule(self):
        policy = read(POLICY)
        start = policy.index("inline bool DuelBotWilling(")
        body = policy[start:policy.index("\n}", start)]
        self.assertIn("duelPercent > 0", body)
        self.assertIn("duelPercent >= 100 || rollPercent < duelPercent", body)

    def test_initiation_keeps_the_open_order_guard(self):
        text = read(ERRANDS)
        duel = text[text.index("void TickBotDuel"):text.index("void TickDuelResponse")]
        self.assertIn("tbhost::guild_orders::HasOpenOrder(bot->GetGUID().GetCounter())", duel)

    def test_a_guild_order_cancel_keeps_the_duel_roll(self):
        text = read(ERRANDS)
        start = text.index("void CancelBotCapitalErrands")
        cancel = text[start:text.index("\n}\n", start)]
        self.assertIn("itr->second.duelRoll = duelRoll;", cancel)
        self.assertIn("itr->second.duelRollSet = duelRollSet;", cancel)
        self.assertIn("States().erase(botGuid)", text[text.index("void ClearBotCapitalErrands"):text.index("void CancelBotCapitalErrands")])
        self.assertIn("void CancelBotCapitalErrands(ObjectGuid const& botGuid);", read(ERRANDS_H))
        self.assertIn("tbhost::errands::CancelBotCapitalErrands(guid);", read(MGR))


class SameGroupDoesNotDuel(unittest.TestCase):
    """#932: a bot-led `.tb party` has no real player, so #797's gate alone let its bots duel; the same group now never duels."""

    def test_the_pure_pair_rule_refuses_the_same_group(self):
        policy = read(POLICY)
        self.assertIn("inline bool BotPairMayDuel(bool sameGroup, bool firstMayDuel, bool secondMayDuel)", policy)
        self.assertIn("return !sameGroup && firstMayDuel && secondMayDuel;", policy)

    def test_the_host_checks_the_group_and_the_party_ends_duels(self):
        text = read(ERRANDS)
        self.assertIn("bool SameGroup(Player* a, Player* b)", text)
        party = read(os.path.join(os.path.dirname(ERRANDS), "TbPartyState.cpp"))
        self.assertIn("void EndGroupDuel(Player* bot)", party)
        self.assertIn("bot->DuelComplete(DUEL_INTERRUPTED);", party)
        end_group = party[party.index("void EndGroupDuel(Player* bot)"):]
        end_group = end_group[:end_group.index("\n}\n")]
        # The duel end must not drop every attacker or all PvE combat (CombatStop with no filter): only the pair's PvP reference ends.
        self.assertNotIn("CombatStop(", end_group)
        self.assertIn("EndDuelCombat(bot, opponent);", end_group)
        self.assertIn("EndDuelCombat(opponent, bot);", end_group)
        helper = party[party.index("static void EndDuelCombat(Player* self, Unit* other)"):]
        helper = helper[:helper.index("\n}\n")]
        self.assertIn("GetCombatManager().GetPvPCombatRefs()", helper)
        self.assertIn("pvpRefs.find(other->GetGUID())", helper)
        self.assertIn("it->second->EndCombat();", helper)
        self.assertIn("self->AttackStop();", helper)
        self.assertNotIn("CombatStop(", helper)
        # `.tb party` (after the join) sweeps every member of the formed group, not only the named ones, and not just the leader.
        handle_party = party[party.index("bool HandleParty"):]
        self.assertNotIn("EndGroupDuel(leader);", handle_party)
        self.assertIn("for (Group::MemberSlot const& slot : formed->GetMemberSlots())", handle_party)
        self.assertIn("if (Player* member = ObjectAccessor::FindPlayer(slot.guid))", handle_party)
        self.assertIn("EndGroupDuel(member);", handle_party)
        # The party teleport (before its in-combat check) still ends the group's duels.
        tele = read(os.path.join(os.path.dirname(ERRANDS), "TbH4.cpp"))
        self.assertIn("h3::EndGroupDuel(bot);", tele)
        self.assertLess(tele.index("h3::EndGroupDuel(bot);"), tele.index('code = "in-combat", text = CombatWithText(bot);'))


if __name__ == "__main__":
    unittest.main()
