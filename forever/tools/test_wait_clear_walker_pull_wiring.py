"""Wiring pin for the wait_clear walker pull (#1043 f3, Maraudon orange).

A wait that holds only on its pull row's returning walker pulls it from where the party waits (WaitWalkerToPull, a hop
PullUnit(..., hop = true)) instead of sitting to its timeout. The policy's decision rests on the facts the glue fills in
WaitClearSpawns: the walker's sight (IsWithinLOSInMapCompat) and the count of other living hostiles beside it
(kWaitWalkerPackYd). This pins both reads to that function's body.

Run: python3 -m unittest forever/tools/test_wait_clear_walker_pull_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent


class WaitClearWalkerPullIsRead(unittest.TestCase):
    def test_the_glue_reads_the_walkers_sight_and_its_hostiles_beside_it(self):
        facts = (ROOT / "forever" / "src" / "host" / "run" / "TbRunFacts.cpp").read_text()
        at = facts.index("bool WaitClearSpawns(")
        body = facts[at:facts.index("bool LeadSees(", at)]
        self.assertIn("IsWithinLOSInMapCompat(", body)
        self.assertIn("kWaitWalkerPackYd", body)

    def test_the_policy_pulls_only_a_holding_walker_in_reach(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        at = policy.index("inline const PackSpawnFact* WaitWalkerToPull(")
        body = policy[at:policy.index("inline UnitFact WaitWalkerUnit(", at)]
        self.assertIn("WaitClearSpawnHolds(r, w)", body)
        self.assertIn("kWaitWalkerPullYd", body)


class WalkerPullFiresOnlyOnItsDecision(unittest.TestCase):
    def test_the_hop_pull_is_sent_only_on_a_fire_decision_that_read_the_area_this_tick(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        at = policy.index("WalkerPullDecision const d = WalkerPullDecide(in);")
        block = policy[at:policy.index("if (nearCount == 0 && spawnLeft == 0)\n                NextStep(r, \"no hostile left", at)]
        # The decision's area read is this tick's own count and combat flag.
        before = policy[policy.rindex("WalkerPullIn in;", 0, at):at]
        self.assertIn("in.waitSafe = nearCount == 0 && !f.anyInCombat &&", before)
        # The one PullUnit call of the walker pull sits under the Fire decision.
        self.assertEqual(block.count("PullUnit(r, f, u, order, nullptr, false, dt, true)"), 1)
        self.assertLess(block.index("d.act == WalkerPullAct::Fire)\n                    {"),
                        block.index("PullUnit(r, f, u, order"))
        # Abort and Pause end the attempt and take the wait's phase back.
        self.assertIn("d.act == WalkerPullAct::Abort || d.act == WalkerPullAct::Pause", block)
        self.assertIn("EnterPhase(r, Phase::Wait);", block)


class WalkerPullStaysOutsideTheDeadZone(unittest.TestCase):
    def test_the_glue_reads_the_dead_zone_and_the_policy_keeps_the_walker_past_it(self):
        facts = (ROOT / "forever" / "src" / "host" / "run" / "TbRunFacts.cpp").read_text()
        self.assertIn("f.waitWalkerShotMinYd = f.waitWalkerShotYd > 0.0f && pull ? pull->GetRangedOpeningMinRange() : 0.0f;", facts)
        pull = (ROOT / "ai" / "playerbot" / "strategy" / "generic" / "PullStrategy.cpp").read_text()
        at = pull.index("float PullStrategy::GetRangedOpeningMinRange() const")
        body = pull[at:pull.index("std::string PullStrategy::GetPreActionName", at)]
        self.assertIn("minRange > 0.0f ? minRange : 8.0f", body)
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        at = policy.index("inline const PackSpawnFact* WaitWalkerToPull(")
        body = policy[at:policy.index("inline UnitFact WaitWalkerUnit(", at)]
        self.assertIn("yd >= f.waitWalkerShotMinYd + kWaitWalkerMinMarginYd", body)
        self.assertIn("f.waitWalkerShotYd > kShotMarginYd", body)
        self.assertNotIn("leadShotYd", body)

    def test_a_walker_pull_that_drew_no_fight_is_no_ban(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        at = policy.index("inline void AwaitPull(Run& r)")
        body = policy[at:policy.index("// The row's units a pull or boss step still has open", at)]
        self.assertIn("r.pullGuid == r.waitWalkerOutGuid", body)
        self.assertIn("if (r.pullHop && !walkerPull)", body)
        self.assertIn("!walkerPull && it != r.pullTries.end()", body)
        self.assertIn("r.waitWalkerOutGuid = walker->guid;", policy)


class WalkerNeighborScanMustBeComplete(unittest.TestCase):
    def test_the_glue_marks_the_scan_read_only_over_loaded_grids(self):
        facts = (ROOT / "forever" / "src" / "host" / "run" / "TbRunFacts.cpp").read_text()
        at = facts.index("bool WaitClearSpawns(")
        body = facts[at:facts.index("bool LeadSees(", at)]
        self.assertIn("fact.neighborsRead = GridsLoadedAround(_c.map, fact.x, fact.y, DungeonRun::kWaitWalkerPackYd);", body)
        self.assertLess(body.index("fact.neighborsRead = GridsLoadedAround("), body.index("Cell::VisitAllObjects("))
        self.assertIn("if (fact.neighborsRead)", body)

    def test_the_policy_treats_an_unread_scan_as_not_safe(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        at = policy.index("inline const PackSpawnFact* WaitWalkerToPull(")
        body = policy[at:policy.index("inline UnitFact WaitWalkerUnit(", at)]
        self.assertIn("w.neighborsRead && w.othersNear == 0", body)
        self.assertIn("in.waitSafe = nearCount == 0 && !f.anyInCombat && (!walker || walker->neighborsRead);", policy)


class WalkerPullIsAStationaryShot(unittest.TestCase):
    """Lead decision (Codex r4 medium): the walker pull's order carries `stand`, and the pull actions check it before any
    movement, so a walker that closes in cancels the pull instead of sending the tank in."""

    def test_the_policy_sends_stand_only_for_the_walker_pull(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        self.assertIn('(r.pullStationary ? " stand" : "")', policy)
        at = policy.index("r.pullStationary = true;")
        self.assertLess(at, policy.index("PullUnit(r, f, u, order, nullptr, false, dt, true);", at))
        self.assertLess(policy.index("PullUnit(r, f, u, order, nullptr, false, dt, true);", at),
                        policy.index("r.pullStationary = false;", at))

    def test_the_order_option_reaches_the_pull_strategy(self):
        opening = (ROOT / "ai" / "playerbot" / "PullOpeningPolicy.h").read_text()
        self.assertIn('word == "stand"', opening)
        pure = (ROOT / "forever" / "src" / "host" / "run" / "TbRunOrdersPure.h").read_text()
        self.assertIn("if (option.stationary)", pure)
        orders = (ROOT / "forever" / "src" / "host" / "TbOrders.cpp").read_text()
        at = orders.index('if (o.verb == "pullback")')
        body = orders[at:orders.index('if (o.verb == "focus")', at)]
        self.assertLess(body.index("strategy->BeginCommand(true"), body.index("SetCommandStationary(option.stationary)"))
        self.assertLess(body.index("SetCommandStationary(option.stationary)"), body.index('act("pull my target"'))

    def test_both_pull_actions_check_the_flag_before_any_movement(self):
        actions = (ROOT / "ai" / "playerbot" / "strategy" / "actions" / "PullActions.cpp").read_text()
        at = actions.index("bool PullAction::Execute(Event& event)")
        body = actions[at:actions.index("bool PullAction::isPossible()", at)]
        check = body.index("strategy->IsCommandStationary() && strategy->StationaryShotBlocked(target)")
        self.assertIn("CancelStationaryPull();", body[check:check + 300])
        self.assertLess(check, body.index('DoSpecificAction("reach pull"'))
        self.assertLess(check, body.index("NotePullApproach("))
        reach = (ROOT / "ai" / "playerbot" / "strategy" / "actions" / "ReachTargetActions.h").read_text()
        at = reach.index("class ReachPullAction")
        body = reach[at:reach.index("bool MoveIntoRange(Unit* target, float distance) override", at)]
        check = body.index("if (strategy->IsCommandStationary())")
        self.assertIn("strategy->StationaryShotBlocked(target)", body[check:check + 200])
        self.assertLess(check, body.index("NotePullApproach("))
        self.assertLess(check, body.index("return ReachTargetAction::Execute(event);"))

    def test_the_block_reads_the_live_action_and_range(self):
        pull = (ROOT / "ai" / "playerbot" / "strategy" / "generic" / "PullStrategy.cpp").read_text()
        at = pull.index("bool PullStrategy::StationaryShotBlocked(Unit* target) const")
        body = pull[at:pull.index("float PullStrategy::GetRangedOpeningMinRange", at)]
        self.assertIn('GetPullActionName() == "reach pull"', body)
        self.assertIn("GetDistance(target) > GetRange()", body)


class ReviewRoundFixes(unittest.TestCase):
    """Opus review + Codex r5 on 09f68e498."""

    def test_1_a_stand_pull_cancels_when_it_cannot_see_the_target(self):
        pull = (ROOT / "ai" / "playerbot" / "strategy" / "generic" / "PullStrategy.cpp").read_text()
        at = pull.index("bool PullStrategy::StationaryShotBlocked(Unit* target) const")
        body = pull[at:pull.index("float PullStrategy::GetRangedOpeningMinRange", at)]
        self.assertIn("IsWithinLOSInMap(target, LINEOFSIGHT_ALL_CHECKS)", body)
        self.assertLess(body.index("IsWithinLOSInMap("), body.index("GetDistance(target) > GetRange()"))

    def test_2_the_walker_pull_has_its_own_counter(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        at = policy.index("std::uint32_t walkerOrder = r.waitWalkerPulls + 1;")
        body = policy[at:at + 1600]
        self.assertIn("r.pullStationary ? walkerOrder : r.pullTries[u.guid]", body)
        self.assertIn("if (!r.pullStationary && tries >= kMaxPullsPerTarget)", body)
        self.assertIn("if (!r.pullStationary)\n        ++tries;", body)

    def test_3_the_walker_reads_its_own_shot_fact(self):
        facts = (ROOT / "forever" / "src" / "host" / "run" / "TbRunFacts.cpp").read_text()
        at = facts.index("wait && wait->kind == ai::PlanStepKind::WaitClear && c.lead->IsAlive()")
        block = facts[at:facts.index("fx::AnswerShotStandUnread(f, rec.run.shotStandFor);", at)]
        self.assertIn("f.waitWalkerShotYd = fx::LeadShotYd(", block)
        self.assertNotIn("f.leadShotYd", block)

    def test_4_and_5_a_plain_pull_refuses_stand_and_never_inherits_it(self):
        orders = (ROOT / "forever" / "src" / "host" / "TbOrders.cpp").read_text()
        at = orders.index('if (o.verb == "pull")')
        body = orders[at:orders.index('if (o.verb == "pullback")', at)]
        self.assertIn("if (option.stationary)", body)
        self.assertIn('return "fail:pull-stand-needs-pullback";', body)
        self.assertIn("pullStrategy->SetCommandStationary(false);", body)
        self.assertIn("|| option.stationary)", orders)
        pure = (ROOT / "forever" / "src" / "host" / "run" / "TbRunOrdersPure.h").read_text()
        self.assertIn('(verb == "pull" && option.stationary)', pure)
        self.assertIn("(pullback also takes stand)", pure)
        lua = (ROOT / "forever" / "src" / "host" / "TbLuaBotsOrdersPure.h").read_text()
        self.assertIn("|| option.stationary)", lua)

    def test_6_the_walker_mark_is_dropped_outside_awaitpull(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        self.assertIn("if (r.phase != Phase::AwaitPull)\n                r.waitWalkerOutGuid = 0;", policy)


class ReviewRoundSix(unittest.TestCase):
    """Codex r6 on 67ce2c2eb."""

    def test_a_refused_walker_pull_never_leaves_the_walker_out(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        walker = policy.index('order.compare(order.size() - 6, 6, " stand") == 0')
        generic = policy.index("r.unreachable.insert(guid);", walker)
        self.assertNotIn("unreachable", policy[walker:policy.index("return;", walker)])
        self.assertLess(walker, generic)

    def test_the_wait_deadline_settles_an_outstanding_walker_pull(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        at = policy.index("r.phase == Phase::AwaitPull && r.waitWalkerOutGuid && r.guardWaitSaved &&")
        self.assertLess(at, policy.index("AwaitPull(r);", at))
        self.assertIn(">= s->timeoutS * 1000)", policy[at:at + 300])


class ReviewRoundSeven(unittest.TestCase):
    """Codex r7 on ee370a49."""

    def test_the_deadline_withdraws_the_pull_on_the_bot(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        at = policy.index("r.phase == Phase::AwaitPull && r.waitWalkerOutGuid && r.guardWaitSaved &&")
        block = policy[at:at + 1400]
        self.assertIn('order = "follow";', block)
        orders = (ROOT / "forever" / "src" / "host" / "TbOrders.cpp").read_text()
        follow = orders[orders.index('if (o.verb == "follow")'):orders.index('if (o.verb == "stay")')]
        self.assertIn("IsCommandStationary()", follow)
        self.assertIn("CancelStationaryPull();", follow)

    def test_the_reach_prerequisite_never_moves_a_stand_pull(self):
        reach = (ROOT / "ai" / "playerbot" / "strategy" / "actions" / "ReachTargetActions.h").read_text()
        at = reach.index("class ReachPullAction")
        body = reach[at:reach.index("bool MoveIntoRange(Unit* target, float distance) override", at)]
        stand = body.index("if (strategy->IsCommandStationary())")
        self.assertLess(stand, body.index("return ReachTargetAction::Execute(event);"))
        self.assertIn("return true;", body[stand:body.index("NotePullApproach(", stand)])


class ReviewRoundEight(unittest.TestCase):
    """Codex r8 on 8e7ae570c: a queued walker pull fires at its exact vetted walker or is dropped."""

    def test_the_executor_vets_the_exact_unit_before_the_pull(self):
        orders = (ROOT / "forever" / "src" / "host" / "TbOrders.cpp").read_text()
        at = orders.index('if (o.verb == "pullback")')
        body = orders[at:orders.index('if (o.verb == "focus")', at)]
        vet = body.index("run::WaitWalkerStillVetted(bot, ObjectAccessor::GetUnit(*bot, o.unit))")
        self.assertIn('return "fail:invalid-target";', body[vet:vet + 200])
        self.assertLess(vet, body.index("WriteStay("))
        self.assertLess(vet, body.index('act("pull my target"'))

    def test_the_vetting_repeats_the_policys_walker_rules(self):
        facts = (ROOT / "forever" / "src" / "host" / "run" / "TbRunFacts.cpp").read_text()
        at = facts.index("bool WaitWalkerStillVetted(Player* lead, Unit* walker)")
        body = facts[at:facts.index("bool ReadRunnerPacks(", at)]
        for word in ("IsAlive()", "IsHostileTo(", "IsInCombat()", "IsInEvadeMode()", "IsFleeingMob(", "kWaitWalkerPullYd",
                     "kWaitWalkerMinMarginYd", "kShotMarginYd", "kWaitGuardZYd", "IsWithinLOSInMapCompat(",
                     "GridsLoadedAround(map, x, y, DungeonRun::kWaitWalkerPackYd)", "Cell::VisitAllObjects("):
            self.assertIn(word, body)

    def test_the_typed_outcome_reaches_the_policy(self):
        pure = (ROOT / "forever" / "src" / "host" / "run" / "TbRunOrdersPure.h").read_text()
        self.assertIn('if (result == "fail:invalid-target")', pure)
        self.assertEqual(pure.count("FailureOf("), 3)


class ReviewRoundNine(unittest.TestCase):
    """Codex r9 on ee3af82f8 (round 10, the cap)."""

    def test_the_stay_of_a_bot_led_run_withdraws_the_stand_pull_too(self):
        orders = (ROOT / "forever" / "src" / "host" / "TbOrders.cpp").read_text()
        at = orders.index('if (o.verb == "stay")')
        stay = orders[at:orders.index("}", orders.index('act("stay chat shortcut"', at))]
        self.assertLess(stay.index("IsCommandStationary()"), stay.index('act("stay chat shortcut"'))
        self.assertIn("CancelStationaryPull();", stay)
        run_orders = (ROOT / "forever" / "src" / "host" / "run" / "TbRunOrders.cpp").read_text()
        self.assertIn('ctx.commander.IsEmpty()) ? "stay" : "follow"', run_orders)

    def test_the_pull_action_revets_the_walker_before_the_opener(self):
        actions = (ROOT / "ai" / "playerbot" / "strategy" / "actions" / "PullActions.cpp").read_text()
        at = actions.index("bool PullAction::Execute(Event& event)")
        body = actions[at:actions.index("bool PullAction::isPossible()", at)]
        vet = body.index("TortoiseBots::run::WaitWalkerStillVetted(bot, target)")
        self.assertIn("!strategy->HasPullActionCast()", body[vet - 200:vet])
        self.assertIn("CancelStationaryPull();", body[vet:vet + 120])
        self.assertLess(vet, body.index('DoSpecificAction("reach pull"'))
        self.assertLess(vet, body.index("DoSpecificAction(actionName, event, true)"))
        plan = (ROOT / "forever" / "src" / "host" / "run" / "TbRunPlan.h").read_text()
        self.assertIn("bool WaitWalkerStillVetted(Player* lead, Unit* walker);", plan)


if __name__ == "__main__":
    unittest.main()
