"""The stand-pull leash's glue (#945 r5/r6): the per-tick walk back (TbOrders.cpp SuperviseStandLeash) and the sight reads in
ReachTargetActions.cpp. The pure rules are in tools/test_dungeon_run_policy.cpp; these pins keep the guards the policy cannot see:
nobody is walked mid-cast, a healer is not walked out of reach or sight of the tank, and a walk (or a hold of a defence unit) needs
a point that sees the member's target."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ORDERS = (ROOT / "forever/src/host/TbOrders.cpp").read_text()
REACH = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.cpp").read_text()
POLICY = (ROOT / "ai/playerbot/policy/combat/StandPullLeashPolicy.h").read_text()
RUN = (ROOT / "forever/src/host/run/TbRun.cpp").read_text()
PLAN_H = (ROOT / "forever/src/host/run/TbRunPlan.h").read_text()
RUN_POLICY = (ROOT / "runtime/DungeonRunPolicy.h").read_text()
FACTS = (ROOT / "forever/src/host/run/TbRunFacts.cpp").read_text()
FACTS_H = (ROOT / "forever/src/host/run/TbRunFacts.h").read_text()
FACTS_PURE = (ROOT / "forever/src/host/run/TbRunFactsPure.h").read_text()


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class StandPullLeashWiringTest(unittest.TestCase):
    def test_supervise_guards_cast_before_the_walk(self):
        fn = body(ORDERS, "bool SuperviseStandLeash(Player* bot, PlayerbotAI* ai)")
        cast = fn.index("bot->IsNonMeleeSpellCast(false, false, true)")
        call = fn.index("ai::StandPullLeashSupervise(ai, bot, wx, wy, wz)")
        move = fn.index("MovePointCompat(")
        self.assertLess(cast, call)  # every member, not only healers, and before the throttle stamps
        self.assertLess(call, move)

    def test_healer_guard_reads_range_and_sight_of_the_tank(self):
        fn = body(ORDERS, "bool SuperviseStandLeash(Player* bot, PlayerbotAI* ai)")
        heal = fn.index("PlayerbotAI::IsHeal(bot, true)")
        self.assertIn('ai->GetRange("spell")', fn[heal:])
        self.assertIn("IsInLineOfSightCompat(", fn[heal:])
        self.assertLess(heal, fn.index("MovePointCompat("))

    def test_engine_tick_runs_the_supervision(self):
        fn = body(ORDERS, "void BeforeEngineTick(Player* bot, PlayerbotAI* ai)", "\n}\n")
        self.assertIn("SuperviseStandLeash(bot, ai);", fn)

    def test_walk_back_needs_a_point_that_sees_the_target(self):
        fn = body(REACH, "bool ai::StandPullLeashSupervise(")
        self.assertIn("StandPullPointSees(bot, target, wx, wy, wz)", fn)
        self.assertIn("facts.pointSees = false;", fn)
        self.assertIn("if (s.hasTarget && !s.pointSees)", POLICY)

    def test_walk_back_takes_its_throttle_slot_before_the_sight_ray(self):
        # #949 r6 L1: a member whose walk-back point is blind must not cast a ray every engine tick.
        fn = body(REACH, "bool ai::StandPullLeashSupervise(")
        self.assertLess(fn.index("lastWalk[key] = now;"), fn.index("StandPullPointSees(bot, target, wx, wy, wz)"))

    def test_walk_back_stays_where_the_point_is_out_of_range_of_a_defence_unit(self):
        # #949 r6 L2: the policy's last word is the range of the walk-back point from a unit that attacks the party.
        fn = body(POLICY, "inline bool StandPullLeashWalkBack(", "\n    }\n")
        self.assertIn("StandPullLeashDistance(wx, wy, wz, r.tx, r.ty, r.tz) > r.reachYd", fn)

    def test_tank_reach_is_held_by_the_leash(self):
        # #949 dme-9: the tank is no longer exempt from the leash's reach hook: its own rule (StandPullTankReach) decides.
        fn = body(REACH, "int ai::StandPullLeashVerdict(")
        # The direction: held (true) is the hook's 1, free is 0. Flipping either end would hold nothing / everything.
        # fu-holdleash: the stand hold answers first, then a sweeping hold's own leash (HoldTankHeld) in the same direction.
        self.assertIn("if (StandPullTankHeld(bot, target, leash, facts))", fn)
        self.assertIn("return HoldTankHeld(bot, target) ? 1 : 0;", fn)
        self.assertLess(fn.index("StandPullTankHeld("), fn.index("return HoldTankHeld(bot, target) ? 1 : 0;"))
        self.assertLess(fn.index("StandLeashOfMember("), fn.index("StandPullTankHeld("))
        helper = body(REACH, "bool StandPullTankHeld(", "\n}\n")
        self.assertRegex(helper, r"if \(ai::StandPullTankReach\(leash, facts\) == ai::StandPullReach::Free\)\s*return false;")
        self.assertTrue(helper.rstrip().endswith("return true;"))  # past the Free check the tank is held
        self.assertIn("victimOwner != bot", helper)  # a unit on the tank itself is not 'hitting another member'

    def test_the_whole_leash_reaches_the_member_reads(self):
        # #949 review H1: the run's give-up (tankReleased) and the members' suspension are fields of the leash the run builds
        # (StandLeashFor); the bridge hands the leash whole to every reader, never field by field (a copy of x/y/z/fightMs alone
        # left the release in the run: it logged `hold released` while the tank kept holding).
        self.assertIn("l.tankReleased = r.standLeashReleased;", body(RUN_POLICY, "inline ai::StandPullLeash StandLeashFor("))
        self.assertIn("l.membersSuspended =", body(RUN_POLICY, "inline ai::StandPullLeash StandLeashFor("))
        bridge = body(RUN, "bool StandLeashOfMember(")
        self.assertIn("out = leash;", bridge)
        self.assertNotRegex(bridge, r"fightMs\s*=")
        self.assertIn("bool StandLeashOfMember(Player* member, ai::StandPullLeash& leash,", PLAN_H)
        callers = [REACH[i:i + 200] for i in range(len(REACH)) if REACH.startswith("StandLeashOfMember(", i)]
        self.assertEqual(len(callers), 3)  # the member verdict, the tank's chase end, the supervision
        for call in callers:
            self.assertRegex(call, r"StandLeashOfMember\(bot, (leash|tankLeash), ")
        # the tank's own reach reads the release from that leash, and the members' rules read the suspension from it
        self.assertIn("l.tankReleased", body(POLICY, "inline StandPullReach StandPullTankReach(", "\n    }\n"))
        self.assertIn("l.membersSuspended", body(POLICY, "inline StandPullReach StandPullLeashReach(", "\n    }\n"))
        self.assertIn("l.membersSuspended", body(POLICY, "inline bool StandPullLeashWalkBack(", "\n    }\n"))

    def test_the_tank_reads_the_fleeing_state_of_its_target(self):
        # #949 review M3: a runner is the tank's to go after.
        helper = body(REACH, "bool StandPullTankHeld(", "\n}\n")
        self.assertIn("facts.fleeing = TortoiseBots::run::UnitIsFleeing(target);", helper)
        self.assertLess(helper.index("facts.fleeing ="), helper.index("StandPullTankReach("))
        self.assertIn("return IsFleeingMob(unit);", body(FACTS, "bool UnitIsFleeing(Unit* unit)"))

    def test_party_attackers_carry_their_real_health(self):
        # #949 review L1: the give-up's hp sum reads them.
        self.assertIn("u.health = attacker->GetHealth();", FACTS)

    def test_supervision_ends_a_tank_chase_past_the_edge(self):
        # #949 dme-9 review: a chase the tank already runs (it stays in melee reach, so its reach never asks again) ends too.
        fn = body(REACH, "bool ai::StandPullLeashSupervise(")
        tank = fn.index("PlayerbotAI::IsTank(bot, true)")
        self.assertLess(tank, fn.index("StandPullLeashWalkBack("))
        self.assertIn("StandPullTankHeld(bot, chased", fn[tank:fn.index("StandPullLeashWalkBack(")])
        self.assertIn("return false;", fn[tank:fn.index("StandPullLeashWalkBack(")])  # the tank is still never walked

    def test_defence_hold_needs_a_point_that_sees_the_unit(self):
        fn = body(REACH, "int ai::StandPullLeashVerdict(")
        self.assertIn("StandPullPointSees(bot, target,", fn)
        self.assertIn("facts.pointSees = false;", fn)
        self.assertIn("!r.pointSees", POLICY)

    def test_the_tank_chase_veto_sits_before_the_leash_read(self):
        # #1203: the veto must outlive the leash (in the Gnomeregan evidence the leash was already gone), so both of the tank's
        # read points ask it before StandLeashOfMember.
        verdict = body(REACH, "int ai::StandPullLeashVerdict(")
        self.assertIn("if (tank && StandChaseVetoHeld(bot, target))", verdict)
        self.assertLess(verdict.index("StandChaseVetoHeld(bot, target)"), verdict.index("StandLeashOfMember("))
        supervise = body(REACH, "bool ai::StandPullLeashSupervise(")
        self.assertLess(supervise.index("StandChaseVetoHeld(bot, chased)"), supervise.index("StandLeashOfMember("))
        self.assertLess(supervise.index("if (chased && "), supervise.index("StandChaseVetoHeld(bot, chased)"))

    def test_the_chase_veto_issues_no_move(self):
        # #1203: a refusal only: no walk, no attack, no order, and the chase stop is StandPullTankHeld's own.
        fn = body(REACH, "bool StandChaseVetoHeld(", "\n}\n")
        for gone in ("MoveTo(", "MovePoint", "Attack(", "DoOrder", "BotOrder"):
            self.assertNotIn(gone, fn)
        for line in ("mm.Clear();", "mm.Clear(MOTION_SLOT_DEFAULT);", "mm.MoveIdle();"):
            self.assertIn(line, fn)
        self.assertIn("[BOT] stand-chase-veto", fn)
        self.assertIn(">= 5000", fn)

    def test_the_host_veto_read_is_the_leads_and_the_key_first(self):
        # #1203: one key (key 0 = this veto off too, no new key), only the lead bot's record (a bound member gets false).
        fn = body(RUN, "bool StandChaseVetoOfMember(")
        self.assertLess(fn.index("sPlayerbotAIConfig.dungeonRunStandPullLeash"), fn.index("rec->leader"))
        self.assertIn("rec->leader != guid", fn)
        self.assertIn("DungeonRun::StandChaseVetoFor(rec->run)", fn)
        self.assertIn("out = ai::StandChaseVeto();", fn)
        self.assertIn("bool StandChaseVetoOfMember(Player* member, Unit* target, ai::StandChaseVeto& out);", PLAN_H)

    def test_the_veto_never_holds_a_reach_toward_the_rows_own_units(self):
        # #1517 r2: the row's own spawns are the pack read's (StandPullOwnSpawnIds -> Facts -> Run), and the target is judged
        # with them: the tank must reach its own pack, the veto keeps the next packs only.
        fn = body(RUN, "bool StandChaseVetoOfMember(")
        self.assertIn("creature->GetSpawnId()", fn)
        self.assertIn("creature->GetFormation()", fn)
        self.assertIn("group->GetLeaderSpawnId()", fn)
        self.assertIn("rec->chaseRowOwn.count(target->GetGUID())", fn)
        self.assertIn("DungeonRun::StandChaseVetoedUnit(veto, rec->run, spawnId, formationSpawnId, rowSurvivor,", fn)
        self.assertIn("DungeonRun::KeepChaseOwnSpawns(rec.run, f);", FACTS)
        store = body(RUN_POLICY, "inline void KeepChaseOwnSpawns(", "\n}\n")
        self.assertIn("r.standChaseOwnSpawns = std::move(f.standPullOwnSpawns);", store)
        self.assertIn("r.standChaseOwnFormations = std::move(f.standPullOwnFormations);", store)
        self.assertIn("r.standChaseOwnStep = r.step;", store)
        own = body(RUN_POLICY, "inline bool StandChaseVetoOwnUnit(", "\n}\n")
        self.assertIn("if (rowSurvivor)", own)
        self.assertIn("r.standChaseOwnStep != r.step", own)
        self.assertIn("r.standChaseOwnSpawns.end(), spawnId", own)
        self.assertIn("r.standChaseOwnFormations.end(), formationSpawnId", own)

    def test_the_chase_veto_spares_the_rows_own_records(self):
        # #1517 r4/r5/r6: both of the row's own records (stepOwnFought, the units its fight took, and joinerPack, the pack its
        # pull took) are handles; the host publishes all of them as full guids for the map threads (no unit state read, no
        # lookup budget), once per facts read and again after the policy tick that adds to them, so a target either record
        # names is never vetoed.
        fn = body(FACTS, "void ReadStep(Ctx& c, Facts& f)", "\n}\n")
        self.assertIn("PublishChaseRowOwn(*c.rec);", fn)
        self.assertNotIn("chaseRowOwn.insert", fn)  # the state read decides nothing
        publish = body(FACTS, "void PublishChaseRowOwn(RunRec& rec)", "\n}\n")
        self.assertIn("facts::FillChaseRowOwn(rec.run,", publish)
        self.assertIn("ResolveHandle(leader, handle, out)", publish)
        fill = body(FACTS_PURE, "void FillChaseRowOwn(", "\n}\n")
        self.assertIn("for (std::uint64_t handle : r.stepOwnFought)", fill)
        self.assertIn("for (std::uint64_t handle : r.joinerPack)", fill)
        self.assertNotIn("kStepFightLookups", fill)
        self.assertNotIn("OwnUnitState", fill)
        tick = body(RUN, "std::string const order = playerLed ? PlayerLed::Tick(run, rec.pl, facts, anchor, dt) : DungeonRun::Tick(run, facts, dt);",
                    "ApplyCombatDrops(rec, facts, nowMs);")
        self.assertIn("PublishChaseRowOwn(rec);", tick)  # after the only writer that adds to the record
        self.assertIn("void PublishChaseRowOwn(RunRec& rec);", FACTS_H)
        self.assertIn("chaseRowOwn;", (ROOT / "forever/src/host/run/TbRun.h").read_text())
        verdict = body(REACH, "bool StandChaseVetoHeld(", "\n}\n")
        self.assertIn("TortoiseBots::run::StandChaseVetoOfMember(bot, target, veto)", verdict)

    def test_the_chase_veto_waits_for_the_rows_fight(self):
        # #1517 r6: the bound is a fight's. Before the row's fight has begun the run's own records are empty, so the veto
        # would refuse the tank the approach to the row's ordered pull: it is off until the party is in the fight on this step.
        fn = body(FACTS, "bool ReadFacts(RunRec& rec, uint32 nowMs, DungeonRun::Facts& f, FactsReport* report)", "\n}\n")
        self.assertIn("DungeonRun::KeepChaseFightStarted(rec.run, f);", fn)
        keep = body(RUN_POLICY, "inline void KeepChaseFightStarted(", "\n}\n")
        self.assertIn("if (f.anyInCombat)", keep)
        self.assertIn("r.standChaseFightStep = r.step;", keep)
        veto = body(RUN_POLICY, "inline ai::StandChaseVeto StandChaseVetoFor(", "\n}\n")
        self.assertIn("r.standChaseFightStep != r.step", veto)
        self.assertNotIn("standLeashFought", veto)  # the marker outlives the leash it armed the veto with
        reset = body(RUN_POLICY, "inline void ResetStep(", "\n}\n")
        self.assertIn("r.standChaseFightStep = static_cast<std::size_t>(-1);", reset)

    def test_sight_helper_uses_the_compat_line_of_sight(self):
        fn = body(REACH, "bool StandPullPointSees(", "\n}\n")
        self.assertIn("IsInLineOfSightCompat(bot->GetMap()", fn)


class ProximityMineWiringTest(unittest.TestCase):
    """#1080: Gnomeregan's Dark Iron Land Mine (AvoidAoePolicy.h kProximityMines): the avoid-aoe sensor steps members out of its
    ring, a landing never lands in another mine's ring, and the stand-pull leash never walks a member into a live mine's ring."""

    def test_leash_walk_back_stays_out_of_a_live_mine_ring(self):
        fn = body(REACH, "bool ai::StandPullLeashSupervise(")
        stamp = fn.index("lastWalk[key] = now;")
        ring = fn.index("StandPullWalkEntersMineRing(bot, wx, wy, wz)")
        self.assertLess(stamp, ring)  # one scan per member per throttle window
        self.assertLess(ring, fn.index("StandPullPointSees(bot, target, wx, wy, wz)"))
        self.assertIn("return false;", fn[ring:ring + 120])

    def test_leash_reach_walk_is_held_at_a_mine_ring(self):
        fn = body(REACH, "int ai::StandPullLeashVerdict(")
        stamp = fn.index("lastMove[key] = now;")
        ring = fn.index("StandPullWalkEntersMineRing(bot, wx, wy, wz)")
        self.assertLess(stamp, ring)
        self.assertIn("return 1;", fn[ring:ring + 120])  # held: no walk this window
        self.assertLess(ring, fn.index("return 2;"))

    def test_ring_helper_reads_live_hostile_mines_of_the_listed_entries_only(self):
        fn = body(REACH, "bool ai::StandPullWalkEntersMineRing(", "\n}\n")
        self.assertIn("sPlayerbotAIConfig.avoidCreatureAuras", fn)
        self.assertIn("for (ai::ProximityMine const& mine : ai::kProximityMines)", fn)
        self.assertIn("mine.mapId != bot->GetMapId()", fn)
        self.assertIn("GetCreatureListWithEntryInGrid(found, mine.entry, scan)", fn)
        self.assertIn("!unit->IsAlive() || !sServerFacade.IsHostileTo(unit, bot)", fn)
        # #1116: the leash's own MOVE_PATHFINDING path is judged (one CalculatePath, its GetPath() as-is, a straight line
        # when the navmesh finds none), so a mine on a detour is found.
        self.assertIn("PathGenerator path(bot)", fn)
        self.assertIn("path.CalculatePath(x, y, z, false)", fn)
        self.assertIn("PATHFIND_NOPATH", fn)
        self.assertIn("ai::PathEntersAoeHazard(", fn)
        self.assertIn("ai::ProximityMineScanYd(mine, farYd)", fn)

    def test_sensor_lists_the_mine_and_steps_members_out(self):
        values = (ROOT / "ai/playerbot/strategy/values/PossibleTargetsValue.cpp").read_text()
        accept = body(values, "bool PossibleTriggersValue::AcceptUnit(Unit* unit)", "\n}\n")
        self.assertIn("FindProximityMine(unit->GetMapId(), unit->GetEntry())", accept)
        self.assertIn("sPlayerbotAIConfig.avoidCreatureAuras", accept)
        move = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
        sensor = body(move, "bool AvoidAoeAction::AvoidTriggerNpc(", "\n}\n")
        mine = sensor.index("FindProximityMine(unit->GetMapId(), unit->GetEntry())")
        self.assertLess(mine, sensor.index("bool const selectable"))
        self.assertIn("ProximityMineAvoidedBy(sPlayerbotAIConfig.avoidCreatureAuras, true, sServerFacade.IsHostileTo(unit, bot),", sensor)
        self.assertIn("PlayerbotAI::IsTank(bot), bot->IsInCombat(), armed, armingLeftMs,", sensor)
        self.assertIn("std::uint32_t const leadMs = ProximityMineLeadTimeMs(circle.radius, bot->GetSpeed(MOVE_RUN));", sensor)
        self.assertIn("armed, armingLeftMs, leadMs))", sensor)
        self.assertIn("InsideAoeHazard(circle,", sensor)

    def test_a_live_mine_is_a_movement_hazard_for_the_roles_that_avoid_it(self):
        # Codex review of #1083: a melee bot that stepped out must not be chased back into the ring.
        trig = (ROOT / "ai/playerbot/strategy/triggers/GenericTriggers.cpp").read_text()
        fn = body(trig, "bool AoeThreatNearbyTrigger::IsActive()", "\n}\n")
        mine = fn.index("FindProximityMine(listed->GetMapId(), listed->GetEntry())")
        self.assertLess(mine, fn.index("CreatureAuraKeepout const* row = PossibleTriggersValue::KeepoutFor(ai->GetUnit(guid));"))
        block = fn[mine:fn.index("CreatureAuraKeepout const* row = PossibleTriggersValue::KeepoutFor(ai->GetUnit(guid));")]
        self.assertIn("ProximityMineAvoidedBy(true, sServerFacade.IsAlive(listed), sServerFacade.IsHostileTo(listed, bot),", block)
        self.assertIn("float const hazardYd = ProximityMineHazardYd(*mine, listed->GetCombatReach(), bot->GetCombatReach());", block)
        self.assertIn("ProximityMineLeadTimeMs(ringYd, bot->GetSpeed(MOVE_RUN))))", block)
        # the ring is not registered while the bot stands inside the radius it is registered with: that would clip
        # its own step-out (ClipPath), and the tighter detonation ring would leave a one-yard band that stalls moves
        self.assertIn("if (InsideAoeHazard(hazardRing, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()))", block)
        self.assertIn("AoeHazardCircle const hazardRing{", block)
        self.assertIn("Hazard hazard(guid, kCreatureAuraHazardSeconds, hazardYd);", block)
        self.assertIn("continue;", block)

    def test_landings_clear_every_mine_ring_and_ignore_mines_as_unpulled_hostiles(self):
        move = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
        fn = body(move, "bool AvoidAoeAction::StrafeToSafety(", "\n}\n")
        self.assertIn("damagingHazards.push_back(ProximityMineCircle(", fn)
        # a mine's escape is scored on its route (both the ordered and the widened landing pick), never on the
        # straight line, and the straight-line bend veto is gone: a corridor corner outside the ring is fine
        self.assertEqual(fn.count("mineRouteExitYd(route)"), 2)
        # the exit may not cross another damaging circle: the exact dispatch skips the hazard rewrite
        self.assertIn("ai::RouteEntersAoeHazard(hazard, points)", fn)
        self.assertNotIn("WalkCrossesAoeCentre(", fn)
        self.assertIn("hazardIsMine = true;", body(move, "bool AvoidAoeAction::AvoidTriggerNpc(", "\n}\n"))
        # its own scan, wide enough for the widest landing: the cached 15 yd trigger list does not reach it (Codex review of #1083)
        self.assertIn("GetCreatureListWithEntryInGrid(found, mine.entry, ProximityMineScanYd(mine, kWidestAoeStepYd))", fn)
        self.assertLess(fn.index("damagingHazards.push_back(ProximityMineCircle("), fn.index("LandingInsideHazard(damagingHazards"))
        unpulled = fn[fn.index("bool nearUnpulled = false;"):fn.index("if (nearUnpulled)")]
        self.assertIn("FindProximityMine(unit->GetMapId(), unit->GetEntry())", unpulled)

    def test_mine_step_out_dispatches_the_route_it_scored(self):
        # Codex review of #1134 H1: passing only the landing let the dispatcher substitute a cached last path or re-plan
        # (hazard rewrite) / clip a different route. Both picks hand the scored route to MoveTo2.
        move = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
        fn = body(move, "bool AvoidAoeAction::StrafeToSafety(", "\n}\n")
        self.assertIn("MoveTo2(out, false, IsReaction(), false, true, nullptr, nullptr, &route)", fn)
        self.assertIn("nullptr, nullptr, &landingRoutes[pick])", fn)  # the widened pick's landing route
        # a lead-budget exit that does not exist falls back to the shortest clean one instead of standing still
        self.assertIn("MoveTo2(bestMineOut, false, IsReaction(), false, true, nullptr, nullptr, &bestMineRoute)", fn)
        mto2 = body(move, "bool MovementAction::MoveTo2(", "\n}\n")
        exact = mto2.index("if (exactPath)")
        self.assertLess(exact, mto2.index("ResolveMovePath(startPos, endPos, mover, lastMove)"))
        self.assertIn("movePath.addPath(*exactRoute);", mto2)
        # no shortcut, no clip, no swim hand-off over it
        self.assertIn("if (!exactPath && !bot->GetTransport())", mto2)
        self.assertIn("if (!exactPath)\n        movePath.ClipPath(ai, mover, ignoreEnemyTargets, packHold);", mto2)
        dispatch = body(move, "bool MovementAction::DispatchMovement(", "\n}\n")
        # no hazard rewrite and no stored-leg replay over it either
        self.assertIn("bool const hazardRewrote = exactRoute ? false : GeneratePathAvoidingHazards(path);", dispatch)
        self.assertIn("if (!exactRoute && !hazardRewrote && ai::RouteReplayApplies(", dispatch)


if __name__ == "__main__":
    unittest.main()
