"""Wiring pins for the held run lead's lift: a lead standing out of the fight lifts its run hold when a mob is on a party member,
and engages the attacker (a healer's attacker first, else the nearest) through the run's attack path."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ORDERS = (ROOT / "forever/src/host/TbOrders.cpp").read_text()
PURE = (ROOT / "forever/src/host/run/TbRunHoldPure.h").read_text()


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class HeldLeadLiftWiringTest(unittest.TestCase):
    def test_the_lift_checks_the_lead_through_the_pure_rule_and_party_attackers(self):
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        self.assertIn("run::RunHoldLiftedInFightForLead(true, isRunLead, inCombat, mobOnPartyMember,", lift)
        self.assertIn("runRec->leader == bot->GetGUID()", lift)
        self.assertIn("MobsOnPartyMemberOf(bot)", lift)
        self.assertIn("run::RunHoldLiftedForLead(true, isRunLead, inCombat, mobOnPartyMember)", lift)
        self.assertIn("run hold lifts (a mob is on a party member; the lead was out of the fight)", lift)

    def test_the_group_combat_precheck_comes_before_the_run_lookup(self):
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        self.assertIn("GroupMemberInCombat(bot)", lift)
        self.assertLess(lift.index("GroupMemberInCombat(bot)"), lift.index("RunOf(bot)"))
        self.assertEqual(lift.count("RunOf(bot)"), 1)

    def test_the_lead_reads_each_member_s_core_attackers(self):
        fn = body(ORDERS, "bool MobsOnPartyMemberOf(Player* bot)")
        self.assertIn("member->getAttackers()", fn)
        self.assertIn("PartyAttackerOnMember(bot, member, attacker)", fn)
        self.assertIn("member->GetMapId() != bot->GetMapId()", fn)
        self.assertIn("!member->IsInCombat()", fn)
        match = body(ORDERS, "bool PartyAttackerOnMember(Player* bot, Player* member, Unit* attacker)")
        for part in ("attacker && attacker->IsAlive()", "attacker->IsInCombat()", "attacker->GetVictim() == member",
                     "IsHostileTo(attacker)"):
            self.assertIn(part, match)

    def test_the_lead_engages_when_it_has_no_victim(self):
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        engage = lift[lift.index("leadOutOfFight"):]
        self.assertIn("!bot->GetVictim()", engage)
        self.assertIn("PickPartyAttackerForLead(bot)", engage)
        self.assertIn("RunAttackTarget(bot, ai, bot,", engage)
        self.assertIn("GetEntry()", engage)
        self.assertIn("pick.victim->GetName()", engage)
        pick = body(ORDERS, "PartyAttacker PickPartyAttackerForLead(Player* bot)")
        self.assertIn("PlayerbotAI::IsHeal(member, true)", pick)
        self.assertIn("bot->GetDistance(attacker)", pick)
        attack = body(ORDERS, "bool RunAttackTarget(Player* bot, PlayerbotAI* ai, Player* owner, ObjectGuid unit, bool fromRun)")
        self.assertIn('AttackThroughMark(bot, ai, owner ? owner : bot, unit, "attack rti target")', attack)
        self.assertIn("TortoiseBots::i13::NoteExplicitTarget(bot, unit);", attack)

    def test_the_pure_lead_rule_keeps_the_old_meaning_for_other_bots(self):
        self.assertIn("return runHold && inCombat && mobOnPartyMember;", PURE)
        self.assertIn("return runHold && mobOnPartyMember && (inCombat || isRunLead);", PURE)
        self.assertIn("inline bool RunHoldLiftedInFightForLead(bool runHold, bool isRunLead, bool inCombat, bool mobOnPartyMember, bool standHoldKept)", PURE)


if __name__ == "__main__":
    unittest.main()
