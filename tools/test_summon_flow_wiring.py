"""Wiring pins for the summon flow: the packets a bot session keeps, the core handlers that answer them, and the hooks that
feed the service. The decisions themselves are pure and tested in tools/test_summon_conditions.cpp,
tools/test_summon_spot_policy.cpp and tools/test_summon_point_policy.cpp.

Run: python3 -m unittest tools/test_summon_flow_wiring.py
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text()


class SummonFlowWiring(unittest.TestCase):
    def setUp(self):
        self.session = read("forever/src/TbBotSession.cpp")
        self.flow = read("forever/src/host/TbHostSummonFlow.cpp")
        self.service = read("forever/src/host/TbHostSummon.cpp")
        self.botmgr = read("forever/src/TbBotMgr.cpp")
        self.scripts = read("forever/src/TbScripts.cpp")
        self.cmd = read("forever/src/host/player/TbPlayerCmd.cpp")
        self.brain = read("forever/src/host/TbEngineBrain.cpp")

    def test_the_bot_session_keeps_a_summon_request_and_a_party_invite(self):
        self.assertIn("SMSG_SUMMON_REQUEST", self.session)
        self.assertIn("SMSG_PARTY_INVITE", self.session)
        self.assertIn("_summonSink.load(", self.session)
        self.assertIn("bool BotSession::TakeSummonRequest(", self.session)
        self.assertIn("bool BotSession::TakeGroupInvite(", self.session)

    def test_the_engine_lifetime_opens_and_closes_the_sink(self):
        self.assertIn("SetSummonSink(true)", self.brain)
        self.assertIn("SetSummonSink(false)", self.brain)

    def test_the_answers_go_through_the_cores_own_handlers(self):
        # The summon accept is Player::SummonIfPossible, the call CMSG_SUMMON_RESPONSE reaches; the invite answer is the
        # core's PartyInviteResponse handler (Group::AddMember / Player::UninviteFromGroup).
        self.assertIn("bot->SummonIfPossible(answer);", self.flow)
        self.assertIn("HandlePartyInviteResponseOpcode(response);", self.flow)
        self.assertIn("response.Accept = accept;", self.flow)
        # The client handler's own gate for a summon: alive and out of combat.
        self.assertIn("bot->IsAlive() && !bot->IsInCombat()", self.flow)

    def test_the_invite_binds_the_inviter_and_may_summon_on_the_accept(self):
        self.assertIn("BotMgr::Instance().SetMaster(bot->GetGUID(), inviter->GetGUID());", self.flow)
        self.assertIn("sPlayerbotAIConfig.ownedBotSummonWhenGroup", self.flow)
        for key in ("ownedBotSummonAllowInCombat", "ownedBotSummonAllowMasterDead", "ownedBotSummonAllowBotDead",
                    "ownedBotSummonRevive", "ownedBotSummonRepair", "ownedBotSummonCooldown"):
            self.assertIn("sPlayerbotAIConfig." + key, self.flow,
                "the invite-accept summon must read the condition dial " + key)
        self.assertIn("RequestGroupSummon(inviter, bot, conditions)", self.flow)

    def test_the_host_hooks_feed_the_flow(self):
        self.assertIn("tbhost::summon::OnPacket(session, packet);", self.scripts)
        self.assertIn("tbhost::summon::Tick(diff);", self.botmgr)
        self.assertIn("tbhost::summon::TickBot(me);", self.botmgr)
        self.assertIn("PlayerConvenience::Instance().Update(diffMs);", self.flow)

    def test_the_bot_summon_command_uses_the_service_and_keeps_its_ownership_rule(self):
        summon = self.cmd[self.cmd.index("bool HandleSummon("):]
        summon = summon[:summon.index("\n}\n")]
        self.assertIn("DecideSummon(caller, facts, inCallersParty)", summon,
            "`.bot summon` keeps its own ownership rule")
        self.assertIn("RequestGroupSummon(player, bot, conditions, /*requireMaster*/ false,", summon,
            "`.bot summon` applies the condition dials through the one service")
        self.assertIn("dials.allowInCombat = sPlayerbotAIConfig.ownedBotSummonAllowInCombat;", summon)
        self.assertIn("StampSummon(caller, bot->GetGUID().GetCounter(), nowMs);", summon,
            "the documented wait stays the command's own stamp")

    def test_the_service_requires_the_master_binding_for_the_engine_paths(self):
        self.assertIn("if (requireMaster && BotMgr::Instance().MasterOf(bot->GetGUID()) != requester->GetGUID())",
            self.service)
        self.assertIn("RequestSummon(master, bot)", read("ai/playerbot/PlayerbotAI.cpp"))

    def test_the_service_reads_the_condition_plan(self):
        self.assertIn("PlanSummon(facts, conditions)", self.service)
        self.assertIn("bot->ResurrectPlayer(1.0f, false);", self.service)
        self.assertIn("bot->DurabilityRepairAll(false, 0.0f, false);", self.service)
        self.assertIn("engine::FollowMaster(bot, master);", self.service)
        self.assertIn("engine::AnchorBotAt(bot, state.destMap", self.service)

    def test_the_click_routes_read_the_donor_switches(self):
        self.assertIn("sPlayerbotAIConfig.nonGmFreeSummon", self.flow)
        self.assertIn("sPlayerbotAIConfig.summonAtInnkeepersEnabled", self.flow)
        self.assertIn("GAMEOBJECT_TYPE_MEETINGSTONE", self.flow)
        self.assertIn("GAMEOBJECT_TYPE_RITUAL", self.flow)
        self.assertIn("BotsOfMaster(player->GetGUID())", self.flow,
            "only the clicking player's own bots answer a summoning object")
        self.assertIn("CheckHearthstone(", self.flow)


if __name__ == "__main__":
    unittest.main()
