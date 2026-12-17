"""The fight tether's glue (#1049): FightTetherPolicy.h holds the rules (tools/test_fight_tether_policy.cpp); these pins keep what the
policy cannot see: the run read is bot-only and fight-only, the member walk back goes after the stand-pull leash in the same tick and fires
every time (no count), the reach actions, the DPS pick, the hunter's kite and the flee all ask the tether."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ORDERS = (ROOT / "forever/src/host/TbOrders.cpp").read_text()
RUN_ORDERS = (ROOT / "forever/src/host/run/TbRunOrders.cpp").read_text()
REACH_CPP = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.cpp").read_text()
REACH_H = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.h").read_text()
POLICY = (ROOT / "ai/playerbot/policy/combat/FightTetherPolicy.h").read_text()
RUN = (ROOT / "forever/src/host/run/TbRun.cpp").read_text()
DPS = (ROOT / "ai/playerbot/strategy/values/DpsTargetValue.cpp").read_text()
HUNTER = (ROOT / "ai/playerbot/strategy/hunter/HunterActions.cpp").read_text()
MOVE = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
CONFIG = (ROOT / "ai/playerbot/PlayerbotAIConfig.cpp").read_text()


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class FightTetherWiringTest(unittest.TestCase):
    def test_key_is_read_and_defaults_to_30(self):
        self.assertIn('config.GetFloatDefault("AiPlayerbot.DungeonRunFightTetherYd", 30.0f)', CONFIG)

    def test_run_read_is_bot_only_and_fight_only(self):
        fn = body(RUN, "bool FightTetherOfMember(Player* member, ai::FightTether& out)")
        self.assertIn("limit <= 0.0f", fn)                       # the key off: nothing is tethered
        self.assertIn("run.state != State::Running", fn)
        # the rules themselves (the tank, a player-led run, the revive bring, the running back, the LOS hold, a tactic's or a
        # breath's move, a real player in the party, no lead on the map, the fight): FightTetherRunApplies, and its cases.
        self.assertIn("ai::FightTetherRunApplies(facts)", fn)
        self.assertIn("DungeonRun::StandLeashFor(rec->run)", fn)

    def test_run_read_checks_cheap_exclusions_before_movement_ownership(self):
        # A member the run already holds off (the tank, a player-led run, the revive bring, a running back, a LOS pull's hold) is
        # never asked for its AI or scanned for a boss tactic, and the breath check (it clears stale movement state) is asked only
        # when no tactic owns the move: the read's short circuits, in the order they had before the rules moved into the policy.
        fn = body(RUN, "bool FightTetherOfMember(Player* member, ai::FightTether& out)")
        excluded = fn.index("if (facts.isLead || facts.playerLed || facts.reviveBring || facts.runningBack || facts.losKeepsHold)")
        get_ai = fn.index("PlayerbotAIStorage::Instance().GetAI(member)")
        tactics = fn.index("BossMovementOwnedByTactics(memberAi, member)")
        owned = fn.index("if (facts.tacticsOwnMove)")
        breath = fn.index("SurfacingForBreath(memberAi)")
        self.assertLess(excluded, get_ai)
        self.assertLess(get_ai, tactics)
        self.assertLess(tactics, owned)
        self.assertLess(owned, breath)

    def test_tether_walk_goes_after_the_leash_in_the_same_tick(self):
        fn = body(ORDERS, "void BeforeEngineTick(Player* bot, PlayerbotAI* ai)")
        leash = fn.index("bool const leashWalked = SuperviseStandLeash(bot, ai);")
        tether = fn.index("SuperviseFightTether(bot, ai, leashWalked);")
        self.assertLess(leash, tether)
        sup = body(ORDERS, "void SuperviseFightTether(Player* bot, PlayerbotAI* ai, bool leashWalked)")
        self.assertLess(sup.index("leashWalked"), sup.index("FightTetherSupervise"))
        self.assertLess(sup.index("FightTetherSupervise"), sup.index("MovePointCompat("))

    def test_walk_back_has_no_count_only_a_throttle(self):
        # the throttle (one walk per member per kFightTetherWalkBackMs, no count) and the backoff are the gate's, tested in the
        # policy test; the glue only asks it.
        fn = body(REACH_CPP, "bool ai::FightTetherSupervise(")
        self.assertIn("FightTetherSuperviseGate(", fn)
        self.assertNotIn("lastWalk", fn)

    def test_reach_actions_ask_the_tether_after_the_leash(self):
        self.assertEqual(REACH_H.count("FightTetherReachHeld(ai, bot, GetTarget(),"), 2)
        for call in ("sPlayerbotAIConfig.meleeDistance))", "range))"):
            self.assertIn("FightTetherReachHeld(ai, bot, GetTarget(), " + call, REACH_H)
        melee = REACH_H.index("StandPullLeashVerdict(ai, bot, GetTarget(), sPlayerbotAIConfig.meleeDistance")
        self.assertLess(melee, REACH_H.index("FightTetherReachHeld(ai, bot, GetTarget(), sPlayerbotAIConfig.meleeDistance"))

    def test_held_reach_ends_only_its_own_chase(self):
        fn = body(REACH_CPP, "bool ai::FightTetherReachHeld(")
        self.assertIn("CHASE_MOTION_TYPE && sServerFacade.GetChaseTarget(bot) == target", fn)

    def test_dps_pick_skips_units_past_the_bound(self):
        fn = body(DPS, "bool HeldDpsTarget(PlayerbotAI* ai, Player* bot, Unit* unit)")
        self.assertIn("ai::FightTetherHoldsTarget(ai, bot, unit, -1.0f)", fn)

    def test_hunter_kite_and_flee_land_inside_the_bound(self):
        kite = body(HUNTER, "bool HunterStepOutAction::Execute(Event& event)")
        self.assertIn("ai::FightTetherAllowsPoint(ai, bot, cand.getX(), cand.getY(), cand.getZ())", kite)
        flee = body(MOVE, "bool MovementAction::FleeStepAway(Unit* target, float distance)")
        self.assertIn("ai::FightTetherAllowsPoint(ai, bot, cand.getX(), cand.getY(), cand.getZ())", flee)

    def test_read_is_dungeon_only_and_never_the_tank(self):
        fn = body(REACH_CPP, "bool ReadFightTether(PlayerbotAI* ai, Player* bot, ai::FightTether& tether, ai::FightTetherMember& m)")
        self.assertIn("map->IsDungeon()", fn)
        self.assertIn("PlayerbotAI::IsTank(bot, true)", fn)
        self.assertIn("dungeonRunFightTetherYd <= 0.0f", fn)

    def test_anchor_is_the_stand_only_while_the_leash_holds_it(self):
        fn = body(RUN, "bool FightTetherOfMember(Player* member, ai::FightTether& out)")
        # a released hold or a fight-back emergency split past the roam edge: the tank goes to the pack, the ranged follow it
        # (the rule and its cases: FightTetherAnchorIsStand).
        self.assertIn("ai::FightTetherAnchorIsStand(leash.on, leash.tankReleased, leash.fightBackSplit)", fn)
        run_policy = (ROOT / "runtime/DungeonRunPolicy.h").read_text()
        self.assertIn("l.fightBackSplit = fightBackSplit;", body(run_policy, "TB_RUN_FN ai::StandPullLeash StandLeashFor("))
        # a fight-back stand pull holds the healer to the fight point only while its hold is live on the leash's step and the
        # tank is still on the stand's side (the rule and its cases: FightTetherHealerToAnchor).
        self.assertIn("DungeonRun::StandLeashFightBack(rec->run)", fn)
        self.assertIn("ai::FightTetherHealerToAnchor(leash.on, leash.membersSuspended, leash.tankReleased,", fn)
        self.assertIn("rec->run.standHoldReleased", fn)
        self.assertIn("sPlayerbotAIConfig.dungeonRunStandPullLeash && rec->run.standHoldStep == rec->run.standLeashStep", fn)
        self.assertIn("DungeonRun::StandLeashTankOnStandSide(rec->run,", fn)
        # kPlanFlagStandPullFightBack: the member retreat keeps combat state in the fight (placement come: no AI reset) and
        # keeps combat `stay` so the stay trigger executes the walk mid-fight; the run's hold lift leaves it in the fight.
        walk = body(RUN_ORDERS, "OrderAnswer DoWalk(")
        self.assertIn("DungeonRun::StandFightBackRetreatWalk(", walk)
        self.assertIn("batch.Back().placed = retreat;", walk)
        self.assertIn("batch.Back().keepCombatStay = retreat;", walk)
        self.assertIn("batch.Back().retreatRunId = ctx.runRec->runId;", walk)
        self.assertIn("batch.Back().retreatStep = ctx.runRec->run.step;", walk)
        self.assertIn("batch.Back().retreatGen = DungeonRun::StandFightBackRetreatToken(ctx.runRec->run);", walk)
        lift = body(ORDERS, "void LiftRunHoldInFight(")
        self.assertIn("DungeonRun::StandFightBackRetreatKeepsHold(", lift)
        self.assertIn("hold.spec.keepCombatStay = o.keepCombatStay;", ORDERS)
        self.assertIn("hold.spec.retreatGen = o.retreatGen;", ORDERS)
        self.assertIn("FightBackRetreatLiveFor(bot, order)", ORDERS)
        self.assertIn("RunHoldRetreatExcluded(hold.spec.keepCombatStay, hold.spec.retreatGen)", ORDERS)
        tick = body(ORDERS, "void BeforeEngineTick(Player* bot, PlayerbotAI* ai)", "// #313 (b)")
        self.assertLess(tick.index("SuperviseStandReturnHold(bot, ai);"), tick.index("SuperviseFightBackRetreatHold(bot, ai);"))
        self.assertLess(tick.index("SuperviseFightBackRetreatHold(bot, ai);"), tick.index("LiftRunHoldInFight(bot, ai);"))
        sup = body(ORDERS, "void SuperviseFightBackRetreatHold(Player* bot, PlayerbotAI* ai)")
        self.assertIn("run::SuperviseRetreatHold(", sup)
        self.assertIn("ai->LiftRunHold(true);", sup)
        ret = body(ORDERS, "void SuperviseStandReturnHold(Player* bot, PlayerbotAI* ai)")
        self.assertIn("StandReturnMoveLiveFor(bot, found->second.standReturnToken)", ret)
        self.assertIn("ai->StopMoving();", ret)
        self.assertIn("ai->SetRunHoldActive(true);", ret)
        self.assertIn("DungeonRun::StandReturnMoveToken", RUN_ORDERS)
        self.assertIn("DungeonRun::IsStandReturnOrder", RUN_ORDERS)
        self.assertIn("DungeonRun::StandReturnMoveLive", ORDERS)

    def test_walk_back_goes_direct_without_headway_and_leaves_the_walked_unit_alone(self):
        sup = body(REACH_CPP, "bool ai::FightTetherSupervise(")
        self.assertIn("FightTetherWalkDirect(", sup)
        hold = body(REACH_CPP, "bool ai::FightTetherHoldsTarget(")
        self.assertIn("FightTetherTargetHeld(", hold)
        # a unit it can shoot where it stands (in range and in sight) is no reason to move: the hold does not apply to it
        self.assertIn("ShootableFromHere(ai, bot, target, m, reachYd)", hold)
        helper = body(REACH_CPP, "bool ShootableFromHere(", "\n}\n")
        self.assertIn("bot->GetDistance(target) <= reach && bot->IsWithinLOSInMap(target)", helper)
        self.assertNotIn("holdUntilMs", REACH_CPP)

    def test_reach_firing_point_is_asked_and_refused_outside_the_bound(self):
        fn = body(REACH_H, "bool MoveIntoRangeAlongPath(Unit* target, float distance)", "\n        }\n")
        ask = fn.index("FightTetherAllowsPoint(ai, bot, destination.getX()")
        self.assertIn("!sServerFacade.IsFriendlyTo(bot, target)", fn[ask - 120:ask])   # heal movement is left alone
        self.assertLess(ask, fn.index('"move_reach"'))
        self.assertIn("FightTetherNoteRefusedReach(ai, bot, target);\n                return true;", fn)

    def test_headway_is_measured_to_the_reference_the_walk_heads_for(self):
        # The distance's reference (the living tank for a healer, the anchor otherwise) and the headway count are the policy's
        # (FightTetherHeadwayDist, case 6); the glue only asks it.
        sup = body(REACH_CPP, "bool ai::FightTetherSupervise(")
        self.assertIn("FightTetherHeadwayDist(tether, m)", sup)
        self.assertNotIn("FightTetherDist(m.x, m.y, m.z, tether.ax, tether.ay, tether.az)", sup)

    def test_both_leash_walks_ask_the_one_walk_allowed_check(self):
        # #1083's mine-ring check is asked at the same one gate (PartyWalkAllowed), by both party walks.
        self.assertIn("bool PartyWalkAllowed(PlayerbotAI* ai, float wx, float wy, float wz)", ORDERS)
        leash = body(ORDERS, "bool SuperviseStandLeash(Player* bot, PlayerbotAI* ai)")
        tether = body(ORDERS, "void SuperviseFightTether(Player* bot, PlayerbotAI* ai, bool leashWalked)")
        for fn in (leash, tether):
            self.assertLess(fn.index("PartyWalkAllowed(ai, wx, wy, wz)"), fn.index("MovePointCompat("))

    def test_the_leash_walk_gives_way_to_a_keepout_ring(self):
        # #1088 r3 (Maraudon orange step 285): the party's leash walks are refused on an end point inside a creature keep-out ring
        # (the pulled sludge pack sat on the stand), and the decision is the policy's, with the toggle read at the call site.
        walk = body(ORDERS, "bool PartyWalkAllowed(PlayerbotAI* ai, float wx, float wy, float wz)")
        self.assertIn("sPlayerbotAIConfig.avoidCreatureAuras", walk)
        self.assertIn("ai::StandLeashHoldsMember(ai, bot)", walk)               # the clear radius is the stand pull's ...
        self.assertIn("ai::StandLeashEndKeepout(ai, wx, wy, wz)", walk)        # ... everyone else keeps the plain ring
        # #1088 r4 (with #1083): the same gate asks the live proximity mine's ring (the leash's one check, exported in the reach
        # header), so a leash walk re-picked by its own sight fallback is refused too.
        self.assertIn("ai::StandPullWalkEntersMineRing(bot, wx, wy, wz)", walk)
        verdict = body(REACH_CPP, "int ai::StandPullLeashVerdict(")
        held = verdict.index("facts.bx : wx")
        self.assertIn("StandPullRingVerdict(verdict, sPlayerbotAIConfig.avoidCreatureAuras, endRinged)", verdict)
        self.assertLess(held, verdict.index("StandPullRingVerdict("))          # the hold reads where the member stands ...
        self.assertIn("StandLeashEndRinged(ai, here ? facts.bx : wx", verdict)   # ... the walks read the point they head for
        self.assertIn("return 0;", verdict[verdict.index("StandPullRingVerdict("):])  # Free: the member is released
        # The walk-back is still asked before any point move, and the ring check needs no timer of its own.
        for fn in (verdict, walk):
            for word in ("backoff", "retryMs", "RingBackoff"):
                self.assertNotIn(word, fn)
        # The tether's ring veto comes after the point is known and the headway is counted, and before the target hold: a blocked
        # point is a walk that makes no headway (the direct walk and the backoff still engage), but it must not hold a target for a
        # move that never happens.
        sup = body(REACH_CPP, "bool ai::FightTetherSupervise(")
        ring = sup.index("ai::StandLeashEndKeepout(ai, wx, wy, wz)")
        self.assertLess(sup.index("FightTetherNoteWalkHeadway("), ring)
        self.assertLess(ring, sup.index("FightTetherHoldTarget("))

    def test_a_tether_walk_into_a_live_mine_ring_is_refused(self):
        # #1088 r4 (with #1083): the tether's veto carries the leash's own live-mine-ring check on the same line as the keep-out
        # ring, on the final point, after the walk's headway is counted and before the target hold: a walk that crosses a mine's
        # ring is refused and sets no 8 s target hold.
        sup = body(REACH_CPP, "bool ai::FightTetherSupervise(")
        veto = sup.index("StandPullWalkEntersMineRing(bot, wx, wy, wz)")
        self.assertIn("ai::StandLeashEndKeepout(ai, wx, wy, wz)) ||", sup[veto - 200:veto])
        self.assertIn("return false;", sup[veto:veto + 80])
        self.assertLess(sup.index("FightTetherNoteWalkHeadway("), veto)
        self.assertLess(veto, sup.index("FightTetherHoldTarget("))
        # One check, declared once: the reach header for the engine side, the host's own declaration for PartyWalkAllowed.
        self.assertIn("bool StandPullWalkEntersMineRing(Player* bot, float x, float y, float z);", REACH_H)
        self.assertIn("namespace ai { bool StandPullWalkEntersMineRing(Player* bot, float x, float y, float z); }", ORDERS)

    def test_a_firing_point_outside_the_bound_steps_back_inside_it(self):
        # #1088 r3: a winding path can hold an in-range, in-sight stretch inside the bound before the corner that the chosen
        # firing point lies beyond. The walk steps back to the nearest accepted point inside the bound before the target is held.
        fn = body(REACH_H, "bool MoveIntoRangeAlongPath(Unit* target, float distance)", "\n        }\n")
        step = fn.index("StepBackToAcceptedPoint(points, choice.point, goal, stop, seesTarget")
        veto = fn.index("FightTetherNoteRefusedReach(ai, bot, target);")
        self.assertLess(step, veto)
        self.assertIn("idlePacks.data(), idlePacks.size(), insideBound)", fn[step:veto])
        self.assertIn("if (inside.valid)", fn[step:veto])
        self.assertIn("FightTetherAllowsPoint(ai, bot, point.x, point.y, point.z)", fn[:step])   # the bound predicate
        self.assertLess(fn.index("FightTetherAllowsPoint(ai, bot, choice.point.x"), step)        # asked on the choice first

    def test_walk_back_waits_for_hazard_avoidance(self):
        sup = body(REACH_CPP, "bool ai::FightTetherSupervise(")
        self.assertLess(sup.index("FightTetherWalkBack("), sup.index("FightTetherHazardNear(ai, bot, wx, wy, wz"))
        self.assertLess(sup.index("bool const hazardNear = FightTetherHazardNear("), sup.index("FightTetherNoteWalkHeadway("))
        helper = body(REACH_CPP, "bool FightTetherHazardNear(")
        self.assertIn('"hazards"', helper)
        self.assertIn("here.distance(hazard.first) <= hazard.second", helper)      # the member's own feet ...
        self.assertIn("end.distance(hazard.first) <= hazard.second", helper)      # ... and the walk's end
        self.assertIn("atMember = true;", helper)                                 # the two are told apart
        self.assertNotIn("sPlayerbotAIConfig", helper)                            # no key of its own: the tether's read gates it
        # A hazard-blocked point still counts in the headway (the direct walk and the backoff engage): the veto comes after the
        # count, like the ring's, and before the target hold.
        self.assertLess(sup.index("FightTetherNoteWalkHeadway("), sup.index("if (hazardNear)"))
        self.assertLess(sup.index("if (hazardNear)"), sup.index("FightTetherHoldTarget("))

    def test_a_walk_under_way_is_rechecked_and_stopped_before_a_new_ring(self):
        # #1116 f2 (follow-up of #1116): the send-time ring check is asked again while the walk runs, and a ring that appeared on
        # it stops the walk. The table is per thread, keyed by the bot's guid, and bounded like the leash tables.
        fn = body(ORDERS, "void RecheckGuardedPartyWalk(Player* bot, PlayerbotAI* ai)")
        self.assertIn("PlanGuardedWalkRecheck(", fn)
        self.assertIn("mm.GetDestination(", fn)
        self.assertIn("PartyWalkAllowed(ai, rec.x, rec.y, rec.z)", fn)
        # A root or a cast makes the core StopMoving during the point move and GetDestination return false; the record is kept and
        # made due, so the first tick after the root ends asks the gate before the core's own re-path is walked far.
        hold = fn.index("case ai::GuardedWalkRecheck::Hold:")
        wait = fn.index("case ai::GuardedWalkRecheck::Wait:", hold)
        self.assertIn("rec.checkMs = now - ai::kGuardedWalkRecheckMs;", fn[hold:wait])
        self.assertNotIn("walks.erase", fn[hold:wait])
        # The leash point's height is a blend and the core snaps the destination to the ground: only the flat distance is compared.
        self.assertIn("ai::GuardedWalkFlatOffYd(dx, dy, rec.x, rec.y), now - rec.checkMs", fn)
        self.assertNotIn("offZ", fn)
        stop = fn.index("if (PartyWalkAllowed(ai, rec.x, rec.y, rec.z))")
        self.assertIn("mm.Clear();", fn[stop:])
        self.assertIn("mm.Clear(MOTION_SLOT_DEFAULT);", fn[stop:])
        self.assertIn("mm.MoveIdle();", fn[stop:])
        tick = body(ORDERS, "void BeforeEngineTick(Player* bot, PlayerbotAI* ai)")
        self.assertLess(tick.index("RecheckGuardedPartyWalk(bot, ai);"), tick.index("bool const leashWalked = SuperviseStandLeash(bot, ai);"))
        leash = body(ORDERS, "bool SuperviseStandLeash(Player* bot, PlayerbotAI* ai)")
        self.assertLess(leash.index("MovePointCompat("), leash.index("RecordGuardedPartyWalk("))
        tether = body(ORDERS, "void SuperviseFightTether(Player* bot, PlayerbotAI* ai, bool leashWalked)")
        self.assertLess(tether.index("MovePointCompat("), tether.index("RecordGuardedPartyWalk("))
        self.assertIn("thread_local std::unordered_map<uint64, GuardedWalk>", ORDERS)
        self.assertIn("TortoiseBots::guid::Key(bot->GetGUID())", ORDERS)
        self.assertIn("if (walks.size() > 4096)", ORDERS)

    def test_a_hazard_at_the_walks_end_shortens_it_and_one_at_the_feet_does_not_walk(self):
        # #1141: a fire on the tank's spot held a far healer from healing. When only the walk's end is covered, the walk stops at the
        # hazard's edge on the member's side (the policy's FightTetherHazardShortPoint, tested in the policy test); at the member's
        # own feet hazard avoidance comes first: no walk, as before.
        self.assertIn("inline bool FightTetherHazardShortPoint(", POLICY)
        self.assertEqual(REACH_CPP.count("FightTetherHazardShortPoint("), 1)     # one caller: the hazard sweep
        sup = body(REACH_CPP, "bool ai::FightTetherSupervise(")
        self.assertLess(sup.index("if (!ReadFightTether(ai, bot, tether, m))"), sup.index("ShortenOutOfHazards("))
        self.assertIn("if (hazardAtMember || !ShortenOutOfHazards(ai, bot, tether, m, wx, wy, wz)", sup)
        shorten = sup.index("ShortenOutOfHazards(ai, bot, tether, m, wx, wy, wz")
        # The ring and live-mine veto runs on the shortened point, and the target hold only after a walk is really made.
        for later in ("ai::StandLeashEndKeepout(ai, wx, wy, wz)", "StandPullWalkEntersMineRing(bot, wx, wy, wz)",
                      "FightTetherHoldTarget("):
            self.assertLess(shorten, sup.index(later))
        # Every hazard covering the end proposes its own edge, and a point still covered by any hazard is passed over: two fires
        # on the way do not make the outcome depend on the order they are read in.
        helper = body(REACH_CPP, "bool ShortenOutOfHazards(", "\n}\n")
        self.assertIn("end.distance(hazard.first) > hazard.second", helper)      # only hazards covering the end propose a point
        self.assertIn("ai::FightTetherHazardShortPoint(tether, m, wx, wy, wz", helper)
        self.assertIn("point.distance(other.first) <= other.second", helper)     # checked against every hazard ...
        self.assertIn("FightTetherSegmentDistance(bot->GetPositionX()", helper)  # ... and so is the way to the point
        self.assertIn("if (blocked)", helper)
        self.assertIn("wx = ox;", helper)
        self.assertNotIn("sPlayerbotAIConfig", helper)

    def test_the_pick_stops_where_the_walk_stops_and_melee_keeps_the_bound(self):
        # #1141: a pick at bound + reach was picked, the walk refused it and the unit was held 8 s. The pick uses the walk back's own
        # edge for ranged and healer members; a melee member's walk is the chase's, to the bound itself.
        fn = body(POLICY, "inline bool FightTetherMayReach(", "\n    }\n")
        self.assertIn("std::max(1.0f, bound - kFightTetherEdgeMarginYd)", fn)
        self.assertIn("m.role == FightTetherRole::Melee ? bound :", fn)
        self.assertIn("std::max(0.0f, reachYd)", fn)
        walk = body(POLICY, "inline bool FightTetherWalkBack(", "\n    }\n")
        self.assertIn("std::max(1.0f, bound - kFightTetherEdgeMarginYd)", walk)  # the edge the pick follows

    def test_the_chase_fallback_asks_the_tether_before_it_chases(self):
        # #1141: the core chase at the end of MoveIntoRange was the one walk no tether check covered.
        fn = body(REACH_H, "virtual bool MoveIntoRange(Unit* target, float distance)", "\n        }\n")
        self.assertEqual(fn.count("ChaseTo("), 1)
        self.assertLess(fn.index("FightTetherReachHeld(ai, bot, target, range)"), fn.index("ChaseTo(target, distance"))
        # The hold is asked with the full reach (the pick's measure), not the chase's stop distance.
        self.assertNotIn("FightTetherReachHeld(ai, bot, target, distance)", fn)
        # Only a hostile chase: a healer's walk to its patient is not held by the hostile pick's envelope.
        self.assertIn("if (!sServerFacade.IsFriendlyTo(bot, target))", fn)
        # And the chase's own end for a far or out-of-sight unit is that unit's spot (ChaseTo hands it to a walk there). The bound is
        # asked first and the sight ray only for a spot outside it: with the tether off the chase pays no second ray.
        self.assertLess(fn.index("FightTetherAllowsPoint(ai, bot, target->GetPositionX()"),
                        fn.index("IsWithinLOSInMap(target"))
        self.assertLess(fn.index("FightTetherReachHeld(ai, bot, target, range)"),
                        fn.index("FightTetherAllowsPoint(ai, bot, target->GetPositionX()"))
        self.assertIn("botPosition.distance(targetPosition) > sPlayerbotAIConfig.sightDistance", fn)  # ChaseTo's own measure
        self.assertIn("!bot->IsWithinLOSInMap(target, LINEOFSIGHT_ALL_CHECKS)", fn)
        hold = body(REACH_CPP, "bool ai::FightTetherHoldsTarget(")
        self.assertLess(hold.index("if (!ReadFightTether("), hold.index("FightTetherMayReach("))

    def test_both_keys_off_leave_every_new_path_unreached(self):
        # Both keys off (AiPlayerbot.DungeonRunFightTetherYd = 0, AiPlayerbot.AvoidCreatureAuras = 0) must stay a no-op: the read
        # returns before any tether rule runs, and none of the three changes reads AutoCc or StandPullPreCc.
        read = body(REACH_CPP, "bool ReadFightTether(PlayerbotAI* ai, Player* bot, ai::FightTether& tether, ai::FightTetherMember& m)")
        self.assertIn("sPlayerbotAIConfig.dungeonRunFightTetherYd <= 0.0f", read)
        self.assertNotIn("avoidCreatureAuras", read)
        sup = body(REACH_CPP, "bool ai::FightTetherSupervise(")
        fn = body(REACH_H, "virtual bool MoveIntoRange(Unit* target, float distance)", "\n        }\n")
        self.assertNotIn("avoidCreatureAuras", fn)
        for text in (sup, fn, body(POLICY, "inline bool FightTetherMayReach(", "\n    }\n"),
                     body(POLICY, "inline bool FightTetherHazardShortPoint(", "\n    }\n")):
            for key in ("dungeonRunAutoCc", "dungeonRunStandPullPreCc"):
                self.assertNotIn(key, text)

    def test_policy_test_exists(self):
        self.assertTrue((ROOT / "tools/test_fight_tether_policy.cpp").exists())


if __name__ == "__main__":
    unittest.main()
