"""Wiring pins for the held run lead's lift: a lead standing out of the fight lifts its run hold when a mob is on a party member,
engages an eligible attacker (a healer's attacker first, else the nearest) through the run's attack path, retries while the
party fights, and restores the hold once the fight is over."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ORDERS = (ROOT / "forever/src/host/TbOrders.cpp").read_text()
PURE = (ROOT / "forever/src/host/run/TbRunHoldPure.h").read_text()
POLICY = (ROOT / "runtime/DungeonRunPolicy.h").read_text()
REACH = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.cpp").read_text()


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class HeldLeadLiftWiringTest(unittest.TestCase):
    def test_the_lift_checks_the_lead_through_the_pure_rule_and_party_attackers(self):
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        self.assertIn("run::RunHoldLiftedInFightForLead(true, isRunLead, runLive, leadInCombat, mobOnPartyMember,", lift)
        self.assertIn("runRec->leader == bot->GetGUID()", lift)
        self.assertIn("MobsOnPartyMemberOf(bot)", lift)
        self.assertIn("run::RunHoldLiftedForLead(true, isRunLead, runLive, leadInCombat, mobOnPartyMember)", lift)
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
        self.assertIn("SameMapInstance(bot, member)", fn)
        self.assertIn("!member->IsInCombat()", fn)
        match = body(ORDERS, "bool PartyAttackerOnMember(Player* bot, Player* member, Unit* attacker)")
        for part in ("attacker && attacker->IsAlive()", "attacker->IsInCombat()", "attacker->GetVictim() == member",
                     "IsHostileTo(attacker)", "attacker->GetMap() == member->GetMap()"):
            self.assertIn(part, match)

    def test_the_lead_engages_when_it_has_no_victim(self):
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        engage = lift[lift.index("leadOutOfFight"):]
        self.assertIn("!hadVictim && EngagePartyAttackerForLead(bot, ai, picks)", engage)
        self.assertIn("leadEngageDone = engaged || hadVictim", lift)
        self.assertIn("leadEngageNextMs = NowMs() + kLeadEngageRetryMs", lift)
        attempt = body(ORDERS, "bool EngagePartyAttackerForLead(Player* bot, PlayerbotAI* ai, std::vector<PartyAttacker> const& picks)")
        self.assertIn("for (PartyAttacker const& pick : picks)", attempt)
        self.assertIn("RunAttackTarget(bot, ai, bot, pick.unit->GetGUID(), true, true)", attempt)
        self.assertIn("GetEntry()", attempt)
        self.assertIn("pick.victim->GetName()", attempt)
        self.assertIn('engaged ? "" : " (refused)"', attempt)
        # An autonomous lead engagement is marked run-issued like an ordered attack.
        self.assertIn("MarkRunAttackTarget(ai, true, pick.unit->GetGUID());", attempt)
        self.assertIn("return true;", attempt)
        pick = body(ORDERS, "std::vector<PartyAttacker> PickPartyAttackersForLead(Player* bot, PlayerbotAI* ai, run::RunRec const* runRec)")
        self.assertIn("PlayerbotAI::IsHeal(member, true)", pick)
        self.assertIn("bot->GetDistance(attacker)", pick)
        self.assertIn("PartyAttackerOnMember(bot, member, attacker) || !LeadAttackerEligible(bot, ai, attacker) ||", pick)
        self.assertIn("LeadAttackerReachBlocked(bot, ai, attacker)", pick)
        self.assertIn("DungeonRun::LeadEngageTargetAllowed(runRec->run, leadFacts, LeadEngageUnitFact(bot, member, attacker))", pick)
        self.assertIn("FillLeadEngageFacts(bot, leadFacts)", pick)
        self.assertIn("std::sort(picks.begin(), picks.end()", pick)
        self.assertIn("a.healer != b.healer", pick)
        self.assertIn("a.yd < b.yd", pick)
        eligible = body(ORDERS, "bool LeadAttackerEligible(Player* bot, PlayerbotAI* ai, Unit* attacker)")
        self.assertIn("attacker->IsCreature() && static_cast<Creature*>(attacker)->IsInEvadeMode()", eligible)
        self.assertIn("ai::AttackersValue::CharmedAllyOffLimits(attacker, bot)", eligible)
        self.assertIn("ai::CcGuard ccGuard(ai);", eligible)
        self.assertIn("if (ccGuard.IsHeldCcMark(attacker))", eligible)
        self.assertIn("TortoiseBots::i13::IsIgnored(bot, attacker->GetGUID())", eligible)
        self.assertIn("ai::PossibleAttackTargetsValue::IgnoredMobAttacksParty(attacker, bot)", eligible)
        self.assertIn("ai::PossibleAttackTargetsValue::IsPossibleTarget(attacker, bot, sPlayerbotAIConfig.sightDistance, false)", eligible)
        self.assertIn("bot->IsWithinLOSInMap(attacker)", eligible)
        self.assertIn("attacker->GetMap() != bot->GetMap()", eligible)

    def test_a_refused_or_unseen_pick_retries_bounded_while_the_party_fights(self):
        retry = body(ORDERS, "void RetryLiftedLeadEngagement(Player* bot, PlayerbotAI* ai)")
        for part in ("hold.lifted", "hold.leadEngageDone", "bot->IsInCombat()", "GroupMemberInCombat(bot)",
                     "ai->HasActiveMovementStrategy() || hold.epoch != ai->MovementEpoch()",
                     "run::Ended(*runRec)", "runRec->stopped", "DungeonRun::State::Done",
                     "run::RunLeadEngageLiftMatches(hold.engageRunId, runRec->runId, hold.engageStep, runRec->run.step)",
                     "bool const retreatOn = runRec && runRec->run.retreatOn;",
                     "bool const combatLetGo = hold.leadOutOfFight && anyInCombat && run::CombatLetGoFor(bot->GetGUID());",
                     "run::RunLeadEngageRetryAllowed(hold.leadOutOfFight, leadInCombat, anyInCombat, leadIdle, runLive, retreatOn,",
                     "combatLetGo, takenOver, hold.leadEngageTries, kLeadEngageMaxTries",
                     "hold.leadEngageTries, kLeadEngageMaxTries", "NowMs()", "hold.leadEngageNextMs",
                     "++hold.leadEngageTries", "std::vector<PartyAttacker> const picks = PickPartyAttackersForLead(bot, ai, runRec)",
                     "if (!picks.empty() && EngagePartyAttackerForLead(bot, ai, picks))", "hold.leadEngageDone = true"):
            self.assertIn(part, retry)
        tick_start = ORDERS.index("void BeforeEngineTick(Player* bot, PlayerbotAI* ai)")
        tick = ORDERS[tick_start:ORDERS.index("// #313 (b)", tick_start)]
        self.assertIn("LiftRunHoldInFight(bot, ai);", tick)
        self.assertIn("RetryLiftedLeadEngagement(bot, ai);", tick)
        self.assertIn("ResumeLiftedRunHold(bot, ai);", tick)
        self.assertLess(tick.index("LiftRunHoldInFight(bot, ai);"), tick.index("RetryLiftedLeadEngagement(bot, ai);"))
        self.assertLess(tick.index("RetryLiftedLeadEngagement(bot, ai);"), tick.index("ResumeLiftedRunHold(bot, ai);"))

    def test_the_pure_lead_rule_keeps_the_old_meaning_for_other_bots(self):
        self.assertIn("return runHold && inCombat && mobOnPartyMember;", PURE)
        self.assertIn("return runHold && mobOnPartyMember && (inCombat || (isRunLead && runLive));", PURE)
        self.assertIn("inline bool RunHoldLiftedInFightForLead(bool runHold, bool isRunLead, bool runLive, bool inCombat, bool mobOnPartyMember, bool standHoldKept)", PURE)
        self.assertIn("inline bool RunHoldKeptForRetreat(bool leadOutOfFight, bool retreatOn)", PURE)
        self.assertIn("inline bool RunLeadEngageLiftMatches(std::uint32_t liftRunId, std::uint32_t runId, std::size_t liftStep, std::size_t step)", PURE)
        self.assertIn("inline bool RunLeadEngageRetryAllowed(", PURE)
        self.assertIn("inline bool PartyMemberOnSameInstance(", PURE)

    def test_a_lead_lifted_out_of_the_fight_waits_for_the_party_s_fight_to_end(self):
        self.assertIn("bool leadOutOfFight = false;", ORDERS)
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        self.assertIn("bool const leadOutOfFight = !leadInCombat && isRunLead && runLive;", lift)
        self.assertIn("hold->second.lifted = true;", lift)
        self.assertIn("hold->second.leadOutOfFight = leadOutOfFight;", lift)
        self.assertIn("none.leadOutOfFight = leadOutOfFight;", lift)
        # The resume waits on the same party-fight read the lift used, before it drops or re-issues the hold.
        resume = body(ORDERS, "void ResumeLiftedRunHold(Player* bot, PlayerbotAI* ai)")
        gate = "found->second.lifted && found->second.leadOutOfFight && GroupMemberInCombat(bot)"
        self.assertIn(gate, resume)
        self.assertLess(resume.index(gate), resume.index("RunHolds().erase(found)"))
        self.assertLess(resume.index(gate), resume.index("h3::QueueOrder"))

    def test_the_leads_own_engagement_keeps_its_saved_epoch_and_keeps_default_off(self):
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        self.assertIn("run::RunHoldRestoresDefault(runActive, leadInCombat || leadOutOfFight)", lift)
        epoch = "hold->second.epoch = ai->MovementEpoch();"
        self.assertEqual(lift.count(epoch), 1)
        self.assertLess(lift.index("EngagePartyAttackerForLead(bot, ai, picks)"), lift.index(epoch))
        self.assertIn("hold->second.leadEngageDone = !leadOutOfFight;", lift)
        self.assertIn("none.leadEngageDone = !leadOutOfFight;", lift)

    def test_autonomous_defence_preserves_player_orders_and_the_ignore_list(self):
        attack = body(ORDERS, "bool RunAttackTarget(Player* bot, PlayerbotAI* ai, Player* owner, ObjectGuid unit, bool fromRun, bool autonomous = false)")
        guarded = attack[attack.index("if (!autonomous)"):attack.index("return AttackThroughMark")]
        for call in ("TortoiseBots::i13::NoteExplicitTarget(bot, unit);", "ai->DropQueuedMovementOrders();",
                     "ai->EndStayForOrder();"):
            self.assertIn(call, guarded)
            self.assertEqual(attack.count(call), 1)
        self.assertIn("if (!autonomous && fromRun && RunLeads().count(bot->GetGUID()))", attack)
        self.assertIn("AttackThroughMark(bot, ai, owner ? owner : bot, unit, \"attack rti target\")", attack)
        attempt = body(ORDERS, "bool EngagePartyAttackerForLead(Player* bot, PlayerbotAI* ai, std::vector<PartyAttacker> const& picks)")
        self.assertIn("RunAttackTarget(bot, ai, bot, pick.unit->GetGUID(), true, true)", attempt)

    def test_an_ended_or_stopped_run_does_not_send_its_former_lead_out_of_fight(self):
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        self.assertIn("bool const runLive = runRec && !run::Ended(*runRec) && !runRec->stopped && runRec->run.state != DungeonRun::State::Done;", lift)
        self.assertIn("bool const leadOutOfFight = !leadInCombat && isRunLead && runLive;", lift)
        self.assertIn("run::RunHoldLiftedForLead(true, isRunLead, runLive, leadInCombat, mobOnPartyMember)", lift)
        self.assertIn("run::RunHoldLiftedInFightForLead(true, isRunLead, runLive, leadInCombat, mobOnPartyMember,", lift)
        self.assertIn("bool const combatLetGo = (leadInCombat || leadOutOfFight) && run::CombatLetGoFor(bot->GetGUID());", lift)
        self.assertIn("if (isRunLead && runRec->run.state == DungeonRun::State::Running && DungeonRun::LosPullKeepsHold(runRec->run))", lift)

    def test_a_let_go_fight_keeps_the_lead_held_off_the_stand(self):
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        self.assertNotIn("inCombat && run::CombatLetGoFor", lift)
        self.assertIn("(leadInCombat || leadOutOfFight) && run::CombatLetGoFor(bot->GetGUID())", lift)
        self.assertLess(lift.index("CombatLetGoFor"), lift.index("RunHoldLiftedForLead(true"))
        self.assertLess(lift.index("CombatLetGoFor"), lift.index("EngagePartyAttackerForLead"))
        attempt = body(ORDERS, "bool EngagePartyAttackerForLead(Player* bot, PlayerbotAI* ai, std::vector<PartyAttacker> const& picks)")
        self.assertIn("if (!bot || run::CombatLetGoFor(bot->GetGUID()))", attempt)
        self.assertLess(attempt.index("run::CombatLetGoFor"), attempt.index("RunAttackTarget"))

    def test_a_direct_move_checks_its_stay_before_the_lift_can_take_it(self):
        marker = "bot->GetMotionMaster()->MovePoint(0, o.x, o.y, o.z, false);"
        i = ORDERS.index(marker)
        direct = ORDERS[i:ORDERS.index("fail:strategy-not-registered:stay", i) + len("fail:strategy-not-registered:stay") + 2]
        self.assertIn("bool const staying = ai->HasStrategy(\"stay\", BotState::BOT_STATE_NON_COMBAT);", direct)
        self.assertIn("if (staying)\n            NoteRunHold(bot, ai, o);", direct)
        self.assertLess(direct.index("bool const staying"), direct.index("NoteRunHold(bot, ai, o);"))
        self.assertIn("return staying ? \"ok\" : \"fail:strategy-not-registered:stay\";", direct)

    def test_group_scans_stay_on_the_leads_map_object_and_instance(self):
        same = body(ORDERS, "bool SameMapInstance(Player* bot, Player* member)")
        self.assertIn("run::PartyMemberOnSameInstance(member->IsAlive(), member->IsInWorld(),", same)
        self.assertIn("bot->GetMap() && member->GetMap() == bot->GetMap()", same)
        self.assertIn("member->GetInstanceId() == bot->GetInstanceId()", same)
        for start in ("bool GroupMemberInCombat(Player* bot)", "bool MobsOnPartyMemberOf(Player* bot)",
                      "std::vector<PartyAttacker> PickPartyAttackersForLead(Player* bot, PlayerbotAI* ai, run::RunRec const* runRec)"):
            fn = body(ORDERS, start)
            self.assertIn("SameMapInstance(bot, member)", fn)
            self.assertNotIn("GetMapId()", fn)
        self.assertIn("attacker->GetMap() == member->GetMap()",
                      body(ORDERS, "bool PartyAttackerOnMember(Player* bot, Player* member, Unit* attacker)"))
        self.assertIn("attacker->GetMap() != bot->GetMap()",
                      body(ORDERS, "bool LeadAttackerEligible(Player* bot, PlayerbotAI* ai, Unit* attacker)"))

    def test_the_retreat_in_progress_keeps_the_out_of_fight_lead_hold_and_stops_retries(self):
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        guard = "if (run::RunHoldKeptForRetreat(leadOutOfFight, runRec && runRec->run.retreatOn))"
        self.assertIn(guard, lift)
        self.assertLess(lift.index(guard), lift.index("RunHoldLiftedInFightForLead"))
        self.assertLess(lift.index(guard), lift.index("ai->LiftRunHold("))
        self.assertLess(lift.index(guard), lift.index("EngagePartyAttackerForLead"))
        # Both the retreat's first order and its resend place the hold through NoteRunHold, which re-runs the same guarded lift.
        note = body(ORDERS, "void NoteRunHold(Player* bot, PlayerbotAI* ai, Order const& o)")
        self.assertIn("RememberRunHold(bot, o);", note)
        self.assertIn("LiftRunHoldInFight(bot, ai);", note)
        retry = body(ORDERS, "void RetryLiftedLeadEngagement(Player* bot, PlayerbotAI* ai)")
        self.assertIn("bool const retreatOn = runRec && runRec->run.retreatOn;", retry)
        self.assertIn("run::RunLeadEngageRetryAllowed(hold.leadOutOfFight, leadInCombat, anyInCombat, leadIdle, runLive, retreatOn,", retry)

    def test_a_held_crowd_control_mark_is_not_ranked_or_dispatched(self):
        self.assertIn('#include "playerbot/strategy/values/TargetValue.h"', ORDERS)
        eligible = body(ORDERS, "bool LeadAttackerEligible(Player* bot, PlayerbotAI* ai, Unit* attacker)")
        self.assertIn("ai::CcGuard ccGuard(ai);", eligible)
        self.assertIn("if (ccGuard.IsHeldCcMark(attacker))", eligible)
        self.assertLess(eligible.index("IsHeldCcMark"), eligible.index("IsPossibleTarget"))
        pick = body(ORDERS, "std::vector<PartyAttacker> PickPartyAttackersForLead(Player* bot, PlayerbotAI* ai, run::RunRec const* runRec)")
        self.assertIn("LeadAttackerEligible(bot, ai, attacker)", pick)
        attempt = body(ORDERS, "bool EngagePartyAttackerForLead(Player* bot, PlayerbotAI* ai, std::vector<PartyAttacker> const& picks)")
        self.assertLess(ORDERS.index("if (ccGuard.IsHeldCcMark(attacker))"), ORDERS.index("bool LeadAttackerReachBlocked("))
        self.assertLess(ORDERS.index("bool LeadAttackerReachBlocked("), ORDERS.index("bool EngagePartyAttackerForLead(Player* bot, PlayerbotAI* ai, std::vector<PartyAttacker> const& picks)"))
        self.assertIn("for (PartyAttacker const& pick : picks)", attempt)

    def test_a_leash_held_attacker_out_of_reach_does_not_consume_the_engagement(self):
        pick = body(ORDERS, "std::vector<PartyAttacker> PickPartyAttackersForLead(Player* bot, PlayerbotAI* ai, run::RunRec const* runRec)")
        self.assertIn("LeadAttackerEligible(bot, ai, attacker) ||", pick)
        self.assertIn("LeadAttackerReachBlocked(bot, ai, attacker)", pick)
        blocked = body(ORDERS, "bool LeadAttackerReachBlocked(Player* bot, PlayerbotAI* ai, Unit* attacker)")
        self.assertIn('ai->HasStrategy("ranged", BotState::BOT_STATE_COMBAT)', blocked)
        self.assertIn('!ai->HasStrategy("close", BotState::BOT_STATE_COMBAT)', blocked)
        self.assertIn("bool const inReach = rangedKit ? bot->GetDistance(attacker) <= reachYd : bot->IsWithinMeleeRange(attacker);", blocked)
        self.assertLess(blocked.index("if (inReach)"), blocked.index("StandPullLeashHoldsTarget"))
        self.assertIn("run::StandLeashOfMember(bot, leash, tankFighting, tankTarget)", blocked)
        self.assertIn("StandPullLeashHoldsTarget(ai, bot, attacker, reachYd, standLeash, leash, tankFighting, tankTarget)", blocked)
        # The ranking read mirrors the reach's own policy without ending a chase or taking the walk throttle.
        helper = body(REACH, "bool ai::StandPullLeashHoldsTarget(", "\n}\n")
        self.assertIn("TortoiseBots::run::StandChaseVetoOfMember(bot, target, veto)", helper)
        self.assertIn("TortoiseBots::run::HoldLeashOfTank(bot, hold)", helper)
        self.assertIn("ai::HoldTankReach(hold,", helper)
        self.assertIn("StandPullTankReach(leash, facts)", helper)
        self.assertIn("StandPullLeashReach(leash, facts, wx, wy, wz)", helper)
        self.assertIn("StandPullPointSees(bot, target,", helper)
        self.assertIn("StandPullRingVerdict(verdict, sPlayerbotAIConfig.avoidCreatureAuras, endRinged)", helper)
        self.assertNotIn("lastMove", helper)
        self.assertNotIn("mm.Clear", helper)
        self.assertNotIn("StandChaseVetoHeld", helper)
        self.assertNotIn("StandPullTankHeld", helper)
        self.assertNotIn("HoldTankHeld", helper)

    def test_the_engagement_matches_the_lift_run_and_step_not_the_hold_s_placement_step(self):
        self.assertIn("uint32 engageRunId = 0;", ORDERS)
        self.assertIn("size_t engageStep = size_t(-1);", ORDERS)
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        self.assertIn("hold->second.engageRunId = runRec->runId;", lift)
        self.assertIn("hold->second.engageStep = runRec->run.step;", lift)
        self.assertIn("none.engageRunId = runRec->runId;", lift)
        self.assertIn("none.engageStep = runRec->run.step;", lift)
        retry = body(ORDERS, "void RetryLiftedLeadEngagement(Player* bot, PlayerbotAI* ai)")
        self.assertIn("run::RunLeadEngageLiftMatches(hold.engageRunId, runRec->runId, hold.engageStep, runRec->run.step)", retry)
        self.assertNotIn("runRec->run.step == hold.step", retry)
        resume = body(ORDERS, "void ResumeLiftedRunHold(Player* bot, PlayerbotAI* ai)")
        self.assertIn("hold.step, sameRun ? runRec->run.step : size_t(-1))", resume)

    def test_retries_recheck_a_fight_the_run_let_go(self):
        retry = body(ORDERS, "void RetryLiftedLeadEngagement(Player* bot, PlayerbotAI* ai)")
        self.assertIn("bool const combatLetGo = hold.leadOutOfFight && anyInCombat && run::CombatLetGoFor(bot->GetGUID());", retry)
        self.assertIn("RunLeadEngageRetryAllowed(hold.leadOutOfFight, leadInCombat, anyInCombat, leadIdle, runLive, retreatOn,\n            combatLetGo, takenOver,", retry)
        self.assertLess(retry.index("CombatLetGoFor"), retry.index("PickPartyAttackersForLead(bot, ai, runRec)"))
        self.assertLess(retry.index("PickPartyAttackersForLead(bot, ai, runRec)"), retry.index("EngagePartyAttackerForLead(bot, ai, picks)"))
        attempt = body(ORDERS, "bool EngagePartyAttackerForLead(Player* bot, PlayerbotAI* ai, std::vector<PartyAttacker> const& picks)")
        self.assertLess(attempt.index("CombatLetGoFor"), attempt.index("for (PartyAttacker const& pick : picks)"))

    def test_the_lift_is_gated_on_a_near_target_off_unpulled_plan_packs(self):
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        self.assertIn("std::vector<PartyAttacker> picks;", lift)
        self.assertIn("if (leadOutOfFight)", lift)
        self.assertIn("picks = PickPartyAttackersForLead(bot, ai, runRec);", lift)
        self.assertIn("if (picks.empty())\n            return;", lift)
        self.assertLess(lift.index("if (picks.empty())"), lift.index("ai->LiftRunHold("))
        self.assertLess(lift.index("if (picks.empty())"),
                        lift.index("run hold lifts (a mob is on a party member; the lead was out of the fight)"))
        pick = body(ORDERS, "std::vector<PartyAttacker> PickPartyAttackersForLead(Player* bot, PlayerbotAI* ai, run::RunRec const* runRec)")
        self.assertIn("DungeonRun::Facts leadFacts;", pick)
        self.assertIn("DungeonRun::LeadEngageTargetAllowed(runRec->run, leadFacts, LeadEngageUnitFact(bot, member, attacker))", pick)
        unit = body(ORDERS, "DungeonRun::UnitFact LeadEngageUnitFact(Player* bot, Player* victim, Unit* unit)")
        self.assertIn("if (victim)\n        u.victimBot = victim->GetName();", unit)
        facts = body(ORDERS, "void FillLeadEngageFacts(Player* bot, DungeonRun::Facts& facts)")
        self.assertIn("facts.leadAlive = bot && bot->IsAlive();", facts)
        self.assertIn("mf.name = member->GetName();", facts)
        self.assertIn("mf.yd = bot->GetDistance(member);", facts)
        self.assertIn("facts.members.push_back(mf);", facts)
        self.assertIn("PartyAttackerOnMember(bot, member, attacker)", facts)
        self.assertIn("facts.partyAttackers.push_back(u);", facts)
        self.assertIn("facts.engagedUnits.push_back(LeadEngageUnitFact(bot, nullptr, victim));", facts)
        self.assertIn("TB_RUN_FN bool LeadEngageTargetAllowed(const Run& r, const Facts& f, const UnitFact& u)", POLICY)
        self.assertIn("constexpr float kLeadEngageReachYd = kPullSkipOwnYd;", POLICY)
        self.assertIn("constexpr float kLeadEngageMeleeMemberYd = 25.0f;", POLICY)
        self.assertIn("LeadEngageMeleeOnNearMember(f, u)", POLICY)
        self.assertIn("UnpulledPlanGroupRefuses(r, f, u, false, true, false)", POLICY)
        self.assertIn("!nearLead && !LeadEngageMeleeOnNearMember(f, u)", POLICY)
        self.assertIn("return !UnpulledPlanGroupRefuses(r, f, u, true, false, true);", POLICY)
        self.assertNotIn("nearPoint", POLICY)


if __name__ == "__main__":
    unittest.main()
