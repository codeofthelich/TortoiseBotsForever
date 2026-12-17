"""The stand pull's tank hold and line-of-sight pause (#1016, AiPlayerbot.DungeonRunStandPullLeash / DungeonRunStandPullLosPause): the
keys' defaults and their copy into the run's facts, the glue's sight answer (UnitFact::losKnown), the tank hold's place in the run's
tick and the host's lift (#846 LiftRunHoldInFight) that must not undo it. The pure rules are in tools/test_dungeon_run_policy.cpp."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
REACH = ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.cpp"
CONFIG = (ROOT / "ai/playerbot/PlayerbotAIConfig.cpp").read_text()
CONF_DIST = (ROOT / "forever/conf/aiplayerbot.conf.dist").read_text()
FACTS = (ROOT / "forever/src/host/run/TbRunFacts.cpp").read_text()
FACTS_PURE = (ROOT / "forever/src/host/run/TbRunFactsPure.h").read_text()
ORDERS = (ROOT / "forever/src/host/TbOrders.cpp").read_text()
RUN_ORDERS = (ROOT / "forever/src/host/run/TbRunOrders.cpp").read_text()
POLICY = (ROOT / "runtime/DungeonRunPolicy.h").read_text()
STAND_PULL = (ROOT / "ai/playerbot/policy/combat/StandPullLeashPolicy.h").read_text()


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class StandPullTankHoldWiringTest(unittest.TestCase):
    def test_the_leash_is_on_and_the_sight_pause_off_by_default_everywhere(self):
        for key, on in (("StandPullLosPause", False), ("StandPullLeash", True)):
            word = "true" if on else "false"
            self.assertIn(f'dungeonRun{key} = config.GetBoolDefault("AiPlayerbot.DungeonRun{key}", {word});', CONFIG)
            self.assertRegex(CONF_DIST, rf"(?m)^AiPlayerbot\.DungeonRun{key} = {1 if on else 0}$")

    def test_keys_reach_the_facts_every_tick(self):
        for member, key in (("standPullLosPause", "StandPullLosPause"), ("standPullLeash", "StandPullLeash")):
            self.assertIn(f"c.{member} = sPlayerbotAIConfig.dungeonRun{key};", FACTS)
            self.assertIn(f"f.{member} = c.{member};", FACTS_PURE)
            self.assertIn(f"bool {member} = {'true' if member == 'standPullLeash' else 'false'};", FACTS_PURE)  # the config struct's default is the key's

    def test_the_sight_answer_is_the_stands_and_marks_the_unit_as_asked(self):
        fn = body(FACTS_PURE, "inline std::size_t FillStandPullUnits(")
        self.assertIn("u.losStandKnown = wantLos && o.losStandRead;", fn)
        self.assertLess(fn.index("if (!o.read)"), fn.index("u.losStandKnown ="))  # an unresolved handle is no answer
        # the glue asks it from the stand's point (the plan's move row), not from the tank
        reader = FACTS[FACTS.index("DungeonRun::StandPullRowStand(rec.run)"):]
        reader = reader[:reader.index("StandPatrolsWanted")]
        self.assertIn("IsInLineOfSightCompat(c.lead->GetMap(), sightStand->x, sightStand->y, sightStand->z + 2.0f,", reader)

    def test_the_hold_ticks_after_the_leash_and_the_pull_arms_it(self):
        tick = POLICY[POLICY.index("inline std::string TickBody("):]
        self.assertLess(tick.index("StandLeashTick(r, f, dt);"), tick.index("StandTankHoldTick(r, f, dt);"))
        # the walk goes out after the body, never as an early return that skips the rest of the tick
        self.assertNotIn("if (StandTankHoldTick(", tick)
        after = POLICY.index("StandHoldWalkCommit(r, order);")
        self.assertLess(POLICY.index("order = TickBody(r, f, dt, lines, combatForRounds);"), after)
        pull = body(POLICY, "inline void PullUnit(", "\n}\n\n// The step's pull is out")
        self.assertLess(pull.index("ArmStandLeash(r, f,"), pull.index("ArmStandTankHold(r, f,"))
        self.assertIn("StandPullNoLosCheck(r, f, u, hop, body, dt, order)", pull)
        self.assertLess(pull.index("StandPullNoLosCheck("), pull.index("HoldForShot(r, f, u, dt, order, hop)"))
        self.assertLess(pull.index("StandPullNoLosCheck("), pull.index('order = body ? "pull "'))
        # #1057: the run walks the tank to the point the stand's sight needs itself, and only the pause is remembered: the sight is
        # read on every attempt, never skipped from an earlier one's answer (a deferred pull judged on the read that goes out).
        check = body(POLICY, "inline bool StandPullNoLosCheck(", "\n}\n\nTB_RUN_FN ai::StandPullLeash StandLeashFor(")
        self.assertIn("WalkTo(r, f, u.stepOffX, u.stepOffY, u.stepOffZ, false, dt, order, kStandPullStepOffArriveYd)", check)
        self.assertIn("if (r.standNoLosPaused.count(u.guid))", check)
        self.assertNotIn("standNoLosSeen.insert(u.guid).second)\n        return false", check)
        self.assertIn("bool const sighted = u.losLead && fromStand <= kStandPullStepOffYd;", check)

    def test_the_host_lift_keeps_the_stand_hold(self):
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        # asked through the pure lift rule (behaviour tested in tools/test_dungeon_run_policy.cpp), only for the lead bot of a run, and only
        # once the fight and the mob on a party member are known (the run lookup is not paid by every held bot on every tick)
        self.assertIn("run::RunHoldLiftedInFightForLead(true, isRunLead, runLive, leadInCombat, mobOnPartyMember,", lift)
        self.assertIn("isRunLead && DungeonRun::StandTankHoldKeeps(runRec->run)", lift)
        self.assertLess(lift.index("GroupMemberInCombat(bot)"), lift.index("RunOf(bot)"))

    def test_the_hold_is_kept_only_while_running_and_not_released(self):
        fn = body(POLICY, "TB_RUN_FN bool StandTankHoldKeeps(const Run& r)")
        for part in ("State::Running", "r.standHoldKeeps", "!r.standHoldReleased", "r.standHoldStep == r.step"):
            self.assertIn(part, fn)

    def test_the_walk_back_carries_the_holds_token_and_keeps_the_pull_handoff(self):
        # the walk the stand hold sent is tagged in DoWalk with the hold's token ...
        walk = body(RUN_ORDERS, "OrderAnswer DoWalk(")
        self.assertIn("order == ctx.runRec->run.standHoldSentWalk", walk)
        self.assertIn("batch.Back().standHoldToken = DungeonRun::StandHoldWalkToken(ctx.runRec->run);", walk)
        # ... and the host drops it at execution when the hold is no longer the run's live one, before it resets anything
        run = body(ORDERS, "std::string RunVerb(Player* bot, PlayerbotAI* ai, Order const& o)")
        self.assertIn("StandHoldWalkLiveFor(bot, o)", run)
        self.assertIn('return "fail:cancelled";', run[run.index("o.standHoldToken"):])
        self.assertLess(run.index("StandHoldWalkLiveFor(bot, o)"), run.index("ai->Reset();"))
        # the reset keeps the tank's pull handoff (current target, attack target, selection) for that walk only
        self.assertIn("keepHandoff = come.reset && o.standHoldToken && bot->IsInCombat()", run)
        self.assertLess(run.index("handoffTarget = "), run.index("ai->Reset();"))
        self.assertLess(run.index("ai->Reset();"), run.index("->Set(handoffTarget)"))
        self.assertIn("bot->SetSelection(handoffSelection)", run)
        self.assertIn("order.standHoldToken = spec.standHoldToken;", ORDERS)

    def test_the_nearest_left_unit_is_asked_for_the_stands_sight_too(self):
        fn = body(FACTS_PURE, "inline std::size_t FillStandPullUnits(")
        self.assertIn("asks.push_back(nearestLeft);", fn)
        # only the stand's sight is written for it: its patrol read and the tank's sight stay as the step read left them
        self.assertIn("if (!left)\n            u.losLead", fn)
        # #1028 put the patrol read and the lap it feeds in one guarded block: both stay as the step read left them.
        self.assertIn("if (!left)\n        {\n            u.patrols = o.ownWaypoint || o.followsWaypointLeader;\n"
                      "            u.cycleMs = o.cycleMs;", fn)

    def test_a_stale_stand_walk_neither_cancels_the_interrupt_nor_an_errand(self):
        # #1108: a queued stand walk whose hold is gone is dropped before Run, like a stale sight move: no interrupt, no errand, fail:cancelled.
        loop = body(ORDERS, "Order order = std::move(rec->second.queue.front());", "rec->second.ring.Push(")
        self.assertIn("staleHoldWalk", loop)
        self.assertIn('order.verb == "come" && order.standHoldToken != 0', loop)
        self.assertIn("!StandHoldWalkLiveFor(bot, order)", loop)
        # its dropped-interrupt expression answers 0 before any other order's pending interrupt is cancelled
        drop = loop[loop.index("droppedInterrupt"):]
        self.assertLess(drop.index("staleHoldWalk"), drop.index("tactics::CancelPendingInterrupt(bot)"))
        self.assertIn("staleSightMove || staleHoldWalk || staleRetreat || staleStandReturn ? 0", drop)
        # neither errand is cancelled for it
        for errand in ("tbhost::prof::CancelOrderErrand(bot)", "tbhost::ride::CancelOrderErrand(bot)"):
            self.assertIn("!staleHoldWalk", loop[loop.index(errand) - 120:loop.index(errand)])
        # it runs nothing and keeps the word the run's answer relies on
        self.assertIn('staleHoldWalk ? "fail:cancelled"', loop)
        # the verb dispatch itself still answers a stale walk through the same check
        run = body(ORDERS, "std::string RunVerb(Player* bot, PlayerbotAI* ai, Order const& o)")
        self.assertIn("StandHoldWalkLiveFor(bot, o)", run)
        self.assertIn('return "fail:cancelled";', run[run.index("o.standHoldToken"):])

    def test_the_stale_walk_check_is_the_holds_liveness_on_bot_s_run(self):
        fn = body(ORDERS, "bool StandHoldWalkLiveFor(Player* bot, Order const& o)")
        self.assertIn("run::RunRec* const holdRec = RunOf(bot);", fn)
        self.assertIn("holdRec->leader == bot->GetGUID()", fn)
        self.assertIn("DungeonRun::StandHoldWalkLive(holdRec->run, o.standHoldToken)", fn)

    def test_a_replaced_walk_is_settled_by_its_own_outcome(self):
        # #1108 follow-up: a stand walk a newer walk replaced is looked up by its own sequence's outcome, so its fail:cancelled still
        # reaches the hold; and the last walk outlives the hold (a late drop after the hold ended is no other order's refusal).
        late = body(RUN_ORDERS, "void TakeLateFailures(RunRec& rec,")
        self.assertIn("standHoldLastWalk", late)
        self.assertIn("h3::OrderOutcome(", late)
        cleared = body(POLICY, "inline void ClearStandTankHold(Run& r)\n{")
        self.assertNotIn("standHoldLastWalk", cleared)
        # a step change drops the hold but not its last walk: that walk may still be queued, and its late drop must settle as the stand's
        step_reset = body(POLICY, "TB_RUN_FN void ResetStep(Run& r)")
        self.assertNotIn("standHoldLastWalk", step_reset)

    def test_the_hold_leash_is_asked_in_both_tank_paths(self):
        # fu-holdleash: a sweeping hold's own leash on the tank, after the stand-pull hold in the tank's reach, and in the per-tick
        # supervision for a chase under way (a chase that started inside the edge ends once the unit is past it).
        reach = REACH.read_text()
        verdict = body(reach, "int ai::StandPullLeashVerdict(")
        self.assertIn("tank && HoldTankHeld(bot, target)", verdict)  # no stand pull to read
        self.assertLess(verdict.index("if (StandPullTankHeld(ai, bot, target, leash, facts))"),
                        verdict.index("return HoldTankHeld(bot, target) ? 1 : 0;"))
        supervise = body(reach, "bool ai::StandPullLeashSupervise(")
        self.assertIn("HoldTankHeld(bot, chased);", supervise)
        self.assertLess(supervise.index("StandPullTankHeld(ai, bot, chased"), supervise.index("HoldTankHeld(bot, chased);"))

    def test_the_hold_leash_reads_the_run_and_ends_only_its_own_chase(self):
        reach = REACH.read_text()
        held = body(reach, "bool HoldTankHeld(Player* bot, Unit* target)")
        self.assertIn("PlayerbotAI::IsTank(bot, true)", held)
        self.assertIn("run::HoldLeashOfTank(bot, leash)", held)
        self.assertIn("ai::HoldTankReach(leash,", held)
        self.assertIn("target->GetPositionZ())", held)  # no victim flag: the reach reads only the target's position
        self.assertNotIn("victimOwner", held)
        # the crew bound frees ANY target inside it (an idle unit the sweep picks, a taunted one), not only one on the crew.
        self.assertIn("if (l.crewYd > 0.0f && d <= l.crewYd)", STAND_PULL)
        self.assertNotIn("victimIsPartyOrFriendlyNpc", STAND_PULL)
        self.assertNotIn("victimIsPartyOrFriendlyNpc", held)
        # only a chase of THIS target under way ends: a dodge, a follow or a run walk is left alone.
        self.assertIn("mm.GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE", held)
        self.assertIn("sServerFacade.GetChaseTarget(bot) == target", held)
        self.assertIn("mm.Clear();", held)

    def test_stand_hold_recall_key_ships_off_and_reads_live(self):
        tb = (ROOT / "forever/conf/tortoisebots.conf.dist").read_text()
        self.assertRegex(tb, r"(?m)^TortoiseBots\.Run\.StandHoldRecallSec = 0$")
        block = tb[:tb.index("TortoiseBots.Run.StandHoldRecallSec = 0")]
        block = block[block.rindex("#    TortoiseBots.Run.StandHoldRecallSec"):]
        self.assertIn(".reload config", block)
        self.assertIn("next tick", block)
        loader = (ROOT / "forever/src/host/run/TbRunTuning.cpp").read_text()
        self.assertIn('SecondsOf("TortoiseBots.Run.StandHoldRecallSec", defaults.standHoldRecallMs, 0, 20, clamped)', loader)
        tuning = (ROOT / "runtime/DungeonRunTuning.h").read_text()
        self.assertIn("std::uint32_t standHoldRecallMs = 0;", tuning)

    def test_the_recall_walks_a_bot_member_in_the_empty_order_slot(self):
        hold = body(POLICY, "inline void StandTankHoldTick(Run& r, const Facts& f, std::uint32_t dt)")
        self.assertIn("kStandHoldRecallDz", POLICY)
        self.assertIn("Tuning().standHoldRecallMs > 0", hold)
        self.assertIn("f.players.empty()", hold)
        self.assertIn("WalkOrder(hitMember->name, st->x, st->y, st->z)", hold)
        self.assertIn('event.name = "stand-pull-member-recall";', POLICY)
        commit = body(POLICY, "inline void StandHoldRecallCommit(Run& r, std::string& order)")
        self.assertIn("if (!order.empty() || r.state != State::Running || !StandTankHoldKeeps(r))", commit)
        tick = POLICY[POLICY.index("inline std::string TickBody("):]
        self.assertLess(tick.index("StandHoldWalkCommit(r, order);"), POLICY.index("StandHoldRecallCommit(r, order);"))

    def test_every_recall_field_is_cleared_on_hold_clear_and_step_reset(self):
        fields = ("standHoldRecallMs", "standHoldRecallName", "standHoldRecallWalkMs", "standHoldRecallAwayYd",
            "standHoldRecallCount", "standHoldRecallOrder", "standHoldRecallWhy", "standHoldRecallSentWalk")
        cleared = body(POLICY, "inline void ClearStandTankHold(Run& r)\n{")
        step_reset = body(POLICY, "TB_RUN_FN void ResetStep(Run& r)")
        for f in fields:
            self.assertIn(f, cleared)
            self.assertIn(f, step_reset)

    def test_per_row_way_clearance_uses_the_row_value_and_never_widens(self):
        plan_policy = (ROOT / "ai/playerbot/DungeonPlanPolicy.h").read_text()
        self.assertIn("constexpr std::uint32_t kPlanFlagStandPullPathParam = 134217728;", plan_policy)
        helper = body(POLICY, "inline float StandPullPathClearYdOf(const PlanStep& s)")
        self.assertIn("std::min(static_cast<float>(s.param), kStandPullPathClearYd)", helper)
        gate = body(POLICY, "inline const UnitFact* PatrolStandPullGate(", "\n}\n\n")
        self.assertIn("float const pathClearYd = StandPullPathClearYdOf(s);", gate)
        self.assertIn("otherPathYd <= pathClearYd", gate)
        self.assertIn("StandPullOtherPatrol(r, f, *pick, clearYd, pathClearYd,", gate)
        self.assertIn("StandPullPathNeverClearLine(*other, rowMs, pathClearYd,", gate)
        self.assertNotIn("Num(kStandPullPathClearYd)", gate)
        other = body(POLICY, "inline const UnitFact* StandPullOtherPatrol(", "\n}\n")
        self.assertIn("float pathClearYd, float& path, bool& anyNearPath)", other)
        self.assertIn("py <= pathClearYd", other)
        way = body(POLICY, "inline bool StandPullWayHeld(", "\n}\n")
        self.assertIn("float const pathClearYd = StandPullPathClearYdOf(*s);", way)
        self.assertIn("Num(pathClearYd) + \" yd clear", way)
        pause = body(POLICY, "inline std::string StandPullPathNeverClearLine(", "\n}\n")
        self.assertIn("Num(pathClearYd)", pause)

    def test_stealth_bait_flag_and_wiring(self):
        plan_policy = (ROOT / "ai/playerbot/DungeonPlanPolicy.h").read_text()
        self.assertIn("constexpr std::uint32_t kPlanFlagStealthBait = 268435456;", plan_policy)
        self.assertIn("268435456 kPlanFlagStealthBait", plan_policy)
        mirror = (ROOT / "forever/tools/test_plan_rows_forever.py").read_text()
        self.assertIn("STEALTH_BAIT_FLAG = 268435456", mirror)
        for field in ("baitStep", "baitArrivedMs", "baitWaitMs"):
            self.assertIn(field, POLICY)
        step_reset = body(POLICY, "TB_RUN_FN void ResetStep(Run& r)")
        for field in ("baitStep", "baitArrivedMs", "baitWaitMs"):
            self.assertIn(field, step_reset)
        self.assertIn("StealthBaitTick(", POLICY)

    def test_stealth_bait_reads_are_bait_rows_only_and_need_a_complete_read(self):
        # Host: the distance to the point and the formation member scan are read on a bait row alone, members once per read.
        self.assertIn("bool const baitRow = DungeonRun::StealthBaitRow(&step);", FACTS)
        self.assertIn("if (baitRow && o.bodyAlive)", FACTS)
        self.assertIn("else if (baitRow && o.alive && group)", FACTS)
        self.assertIn("formationMembers(std::uint32_t(group->GetLeaderSpawnId()))", FACTS)
        # Host: an own spawn not read sets the unread flag the bait reads (no formation is dead on it).
        self.assertIn("f.standPullOwnUnread = f.standPullOwnUnread || anyUnread;", FACTS_PURE)
        # Policy: the flag is a Facts field, the death and the clock need a complete read, the engaged test joins by guid.
        self.assertIn("bool standPullOwnUnread = false;", POLICY)
        self.assertIn("if (!anyAlive && !f.standPullOwnUnread)", POLICY)
        self.assertIn("if (!f.standPullOwnRead.empty() && f.standPullOwnAlive.empty() && !f.standPullOwnUnread)", POLICY)
        self.assertIn("StealthBaitFormationOf(f, u.guid)", POLICY)

    def test_stealth_bait_is_the_row_team_only(self):
        fight = body(POLICY, "inline void FightStep(", "\n}\n")
        self.assertIn("if (StealthBaitRow(&s) && ai::StepForTeam(s, f.team))", fight)
        self.assertIn("holding the pull: ", fight)
        self.assertIn("bool const bait = StealthBaitRow(&s) && ai::StepForTeam(s, f.team)", POLICY)


if __name__ == "__main__":
    unittest.main()
