"""The stand-pull leash's glue (#945 r5/r6): the per-tick walk back (TbOrders.cpp SuperviseStandLeash) and the sight reads in
ReachTargetActions.cpp. The pure rules are in tools/test_dungeon_run_policy.cpp; these pins keep the guards the policy cannot see:
nobody is walked mid-cast, a healer is not walked out of reach or sight of the tank, and a walk (or a hold of a defence unit) needs
a point that sees the member's target."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ORDERS = (ROOT / "forever/src/host/TbOrders.cpp").read_text()
REACH = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.cpp").read_text()
REACH_H = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.h").read_text()
STRATEGY = (ROOT / "ai/playerbot/strategy/generic/CombatStrategy.cpp").read_text()
WAIT_ACTION = (ROOT / "ai/playerbot/strategy/actions/WaitForAttackAction.cpp").read_text()
POLICY = (ROOT / "ai/playerbot/policy/combat/StandPullLeashPolicy.h").read_text()
RUN = (ROOT / "forever/src/host/run/TbRun.cpp").read_text()
PLAN_H = (ROOT / "forever/src/host/run/TbRunPlan.h").read_text()
RUN_POLICY = (ROOT / "runtime/DungeonRunPolicy.h").read_text()
FACTS = (ROOT / "forever/src/host/run/TbRunFacts.cpp").read_text()
FACTS_H = (ROOT / "forever/src/host/run/TbRunFacts.h").read_text()
FACTS_PURE = (ROOT / "forever/src/host/run/TbRunFactsPure.h").read_text()
PULL_AGGRO = (ROOT / "ai/playerbot/PullAggroEstimatePolicy.h").read_text()


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class StandPullLeashWiringTest(unittest.TestCase):
    def test_supervise_guards_cast_before_the_walk(self):
        fn = body(ORDERS, "bool SuperviseStandLeash(Player* bot, PlayerbotAI* ai)")
        cast = fn.index("bot->IsNonMeleeSpellCast(false, false, true)")
        call = fn.index("ai::StandPullLeashSupervise(ai, bot, wx, wy, wz)")
        move = fn.index("MovePointCompat(", call)  # the walk back (the ring step-out before it is its own)
        self.assertLess(cast, call)  # every member, not only healers, and before the throttle stamps
        self.assertLess(call, move)

    def test_healer_guard_reads_range_and_sight_of_the_tank(self):
        fn = body(ORDERS, "bool SuperviseStandLeash(Player* bot, PlayerbotAI* ai)")
        heal = fn.index("PlayerbotAI::IsHeal(bot, true)")
        self.assertIn('ai->GetRange("spell")', fn[heal:])
        self.assertIn("IsInLineOfSightCompat(", fn[heal:])
        self.assertLess(heal, fn.index("MovePointCompat(", heal))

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
        self.assertIn("if (StandPullTankHeld(ai, bot, target, leash, facts))", fn)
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
        self.assertIn("l.tankReleased = r.standLeashReleased;", body(RUN_POLICY, "TB_RUN_FN ai::StandPullLeash StandLeashFor("))
        self.assertIn("l.membersSuspended =", body(RUN_POLICY, "TB_RUN_FN ai::StandPullLeash StandLeashFor("))
        bridge = body(RUN, "bool StandLeashOfMember(")
        self.assertIn("out = leash;", bridge)
        self.assertNotRegex(bridge, r"fightMs\s*=")
        self.assertIn("bool StandLeashOfMember(Player* member, ai::StandPullLeash& leash,", PLAN_H)
        callers = [REACH[i:i + 200] for i in range(len(REACH)) if REACH.startswith("StandLeashOfMember(", i)]
        self.assertEqual(len(callers), 5)  # the member verdict, the tank's chase end, the supervision, the pull window's leash read, the move policy's read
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

    def test_the_idle_pack_fact_is_read_before_the_reach_asks(self):
        # fu/snare-target: a walk that ends inside an idle pack's waking range wakes the pack. The tank and a melee member set
        # facts.targetNearIdlePack from the same read before either reach is asked; a ranged member is not asked at all (it
        # shoots from the edge), and the tank's call carries the AI it reads the world through.
        helper = body(REACH, "bool StandPullTankHeld(", "\n}\n")
        self.assertIn("bool StandPullTankHeld(PlayerbotAI* ai, Player* bot,", helper)
        self.assertLess(helper.index("facts.targetNearIdlePack = StandPullTargetNearIdlePackRead(ai, bot, target,"),
                        helper.index("ai::StandPullTankReach(leash, facts)"))
        member = body(REACH, "int ai::StandPullLeashVerdict(", "\n}\n")
        read = member.index("facts.targetNearIdlePack = StandPullTargetNearIdlePackRead(ai, bot, target,")
        self.assertLess(member.index("if (facts.melee)"), read)
        self.assertLess(read, member.index("StandPullLeashReach(leash, facts, wx, wy, wz)"))
        # The tank asks the read at every distance: a target inside the chase edge is no safe approach by itself, the idle unit
        # can stand just outside the edge and the walk's first yards are already in its waking range.
        self.assertIn("if (leash.on)\n        facts.targetNearIdlePack = StandPullTargetNearIdlePackRead(ai, bot, target,", helper)
        self.assertNotIn("kStandPullChaseYd", helper)
        # ... and so does a melee member: the same walk, the same waking range.
        self.assertIn("if (facts.melee)\n        facts.targetNearIdlePack = StandPullTargetNearIdlePackRead(ai, bot, target, reachYd);",
                      member)
        self.assertNotIn("kStandPullChaseYd", member[member.index("if (facts.melee)"):read])
        # The give-up release holds it with a tank the pack still holds: the policy's suspended branch says so.
        reach_rule = body(POLICY, "inline StandPullReach StandPullLeashReach(", "\n    }\n")
        self.assertIn("if (l.membersSuspended)", reach_rule)
        self.assertIn("l.suspendedByRelease && r.melee && r.targetNearIdlePack", reach_rule)
        self.assertLess(reach_rule.index("if (l.membersSuspended)"), reach_rule.index("l.suspendedByRelease && r.melee"))
        # ... and the release is not the give-up alone: the stand hold's routine release suspends the members too (tankReleased is
        # false there), so StandLeashFor tells which suspension it is (the roam and a sight pull free every member).
        bridge_for = body(RUN_POLICY, "TB_RUN_FN ai::StandPullLeash StandLeashFor(", "\n}\n")
        self.assertIn("l.suspendedByRelease = l.membersSuspended && (routineRelease || fightBackSplit || r.standLeashReleased);", bridge_for)
        self.assertIn("bool const routineRelease = holdReleased && !r.standHoldEmergency;", bridge_for)
        # the read is the support walk's own list and asks every unit but the target itself
        self.assertIn('GetValue<std::list<ObjectGuid>>("possible targets no los")',
                      body(REACH, "bool StandPullTargetNearIdlePackRead("))
        self.assertIn("if (guid == target->GetGUID())", body(REACH, "bool StandPullTargetNearIdlePackRead("))
        # No fixed number of units is read: the one covering the target need not come first (the same rule the route scan keeps).
        scan = body(REACH, "bool StandPullTargetNearIdlePackRead(")
        self.assertNotIn("count >=", scan)
        self.assertNotIn("packs[", scan)
        # Only a creature the core wakes by proximity has a waking range: hostile to the member, aggressive, not neutral to all.
        radius = body(REACH, "static float StandPullIdlePackRadius(", "\n}\n")
        self.assertIn("!sServerFacade.IsHostileTo(unit, bot)", radius)
        self.assertIn("!creature->HasReactState(REACT_AGGRESSIVE) || creature->IsNeutralToAll()", radius)

    def test_the_idle_pack_margin_is_the_bots_reach(self):
        # A walk stops at the bot's own reach from the unit, so that reach (never less than the 1 yd floor) is the pack's margin.
        fn = body(POLICY, "inline bool StandPullTargetNearIdlePack(", "\n    }\n")
        self.assertIn("reachYd > kStandPullIdlePackMarginYd ? reachYd : kStandPullIdlePackMarginYd", fn)
        self.assertIn("packs[p].radius + margin", fn)
        read = body(REACH, "bool StandPullTargetNearIdlePackRead(")
        self.assertIn("ai::StandPullTargetNearIdlePack(tx, ty, tz, &pack, 1, reachYd)", read)
        # The tank walks at the core's own melee range (not the config's walk spacing); a member at the reach its own walk ends at.
        tank = body(REACH, "bool StandPullTankHeld(", "\n}\n")
        self.assertIn("float const meleeRange = bot->GetMeleeRange(target);", tank)
        self.assertIn("StandPullTargetNearIdlePackRead(ai, bot, target, meleeRange, &blocker)", tank)
        self.assertIn("facts.tankReaches = bot->IsWithinMeleeRange(target);", tank)
        member = body(REACH, "int ai::StandPullLeashVerdict(", "\n}\n")
        self.assertIn("StandPullTargetNearIdlePackRead(ai, bot, target, reachYd)", member)

    def test_a_paused_run_keeps_the_stand_fights_leash(self):
        # Codex r3 high 1: the pause the tank's stalled hold asks for stops the run's walks, not the party's fight. The leash's host
        # reads take a paused run whose leash is armed for its step (StandLeashLive); every other state holds nothing, and the reads
        # that are no idle-pack guard (the chase veto, the fight tether) keep their own pause rule.
        live = body(RUN, "bool StandLeashLive(RunRec const& rec)", "\n}\n")
        self.assertIn("rec.run.state == State::Running", live)
        self.assertIn("rec.run.state == State::Paused && rec.run.standLeashOn && rec.run.standLeashStep == rec.run.step", live)
        for fn in ("bool StandLeashOfMember(", "bool StandLeashLeadOfMember("):
            self.assertIn("!StandLeashLive(*rec)", body(RUN, fn, "\n}\n"))
        bridge = body(RUN_POLICY, "TB_RUN_FN ai::StandPullLeash StandLeashFor(", "\n}\n")
        self.assertIn("(r.state != State::Running && r.state != State::Paused)", bridge)
        # The chase veto and the fight tether are not the idle pack's guard: their pause behaviour is unchanged.
        veto = body(RUN_POLICY, "TB_RUN_FN ai::StandChaseVeto StandChaseVetoFor(", "\n}\n")
        self.assertIn("if (r.state != State::Running ||", veto)
        self.assertIn("rec->run.state != State::Running", body(RUN, "bool FightTetherOfMember(", "\n}\n"))

    def test_a_stalled_give_up_pauses_the_run_naming_the_distance(self):
        # The idle-pack hold outlives the tank's 20 s give-up, so the hold is reported and the run pauses with the unit's distance:
        # a party shot at from past an idle pack is never left silent.
        helper = body(REACH, "bool StandPullTankHeld(", "\n}\n")
        self.assertLess(helper.index("ai::StandPullTankReach(leash, facts)"),
                        helper.index("ai::StandPullHoldStallsPull(leash, facts, stalledYd)"))
        self.assertIn("TortoiseBots::run::NoteStandPullHold(bot, target, blocker);", helper)
        stall = body(POLICY, "inline bool StandPullHoldStallsPull(", "\n    }\n")
        self.assertIn("!l.on || !r.targetNearIdlePack", stall)  # the give-up clock, not the release latch, is the evidence
        self.assertNotIn("l.tankReleased", stall)
        self.assertIn("if (r.tankReaches)", stall)
        self.assertNotIn("kStandPullChaseYd", stall)  # the distance from the stand is no condition
        self.assertIn("l.giveUpMs < kStandPullTankGiveUpMs", stall)
        self.assertIn("yd = StandPullLeashDistance(r.tx, r.ty, r.tz, l.x, l.y, l.z);", stall)
        # The evidence is current: the tank's reach is not asked for a unit it already stands in reach of, so the glue hands the
        # core's own melee read over, and the give-up's clock is reset by damage even after its release.
        tank_held = body(REACH, "bool StandPullTankHeld(", "\n}\n")
        self.assertIn("float const meleeRange = bot->GetMeleeRange(target);", tank_held)
        self.assertIn("facts.tankReaches = bot->IsWithinMeleeRange(target);", tank_held)
        self.assertIn("facts.bx = bot->GetPositionX();", tank_held)
        away = body(RUN_POLICY, "inline void StandLeashAwayTick(", "\n}\n")
        # The clock runs for a unit at the stand that nothing hurts: the tank can be held off it by an idle pack too.
        self.assertIn("bool const atEdge = nearest <= ai::kStandPullChaseYd;", away)
        self.assertIn("if (atEdge)\n    {\n        // A unit at the stand is no give-up while the party hurts it", away)
        self.assertIn("if (r.standLeashReleased || atEdge)", away)  # at the stand only the clock runs, never the release
        self.assertLess(away.index("if (hurt || r.standLeashReleased)"),
                        away.index("if (r.standLeashReleased || atEdge)"))
        self.assertLess(away.index("if (hurt)", away.index("else if")),
                        away.index("if (r.standLeashReleased || atEdge)"))
        self.assertIn("r.standLeashAwayMs = std::min(r.standLeashAwayMs + dt, ai::kStandPullTankGiveUpMs);", away)
        self.assertIn("l.giveUpMs = r.standLeashAwayMs;", body(RUN_POLICY, "TB_RUN_FN ai::StandPullLeash StandLeashFor(", "\n}\n"))
        # The note only appends to its queue (the map thread never writes the run table); the world tick puts it on the run and the
        # run's own tick decides it after refreshing the fight's evidence (test_a_queued_stall_is_decided_on_the_ticks_refreshed_evidence).
        self.assertIn("void NoteStandPullHold(Player* tank, Unit* target, ObjectGuid const& blocker);", PLAN_H)
        queue = body(RUN, "void NoteStandPullHold(Player* tank, Unit* target, ObjectGuid const& blocker)")
        self.assertIn("StandPullHoldNoteMutex()", queue)
        self.assertIn("note.target = target->GetGUID();", queue)
        self.assertIn("note.blocker = blocker;", queue)
        self.assertIn("notes.push_back(note);", queue)
        drain = body(RUN, "void DrainStandPullHoldNotes()")
        self.assertIn("rec->run.state != DungeonRun::State::Running || !rec->run.standLeashOn", drain)
        self.assertIn("rec->leader != note.tank && !rec->bound.count(note.tank)", drain)
        self.assertIn("rec->standHoldStall.target = note.target;", drain)
        self.assertIn("rec->standHoldStall.blocker = note.blocker;", drain)
        act = body(RUN, "bool ActOnStandPullHoldStall(RunRec& rec, DungeonRun::Facts const& facts)")
        self.assertIn('"held: target stands by an idle pack ("', act)
        self.assertIn('" yd off the stand). Pull it away from the pack, then .bot run resume"', act)
        update = body(RUN, "void Update(uint32 diffMs)")
        self.assertLess(update.index("DrainInterruptNotes();"), update.index("DrainStandPullHoldNotes();"))

    def test_party_attackers_carry_their_real_health(self):
        # #949 review L1: the give-up's hp sum reads them.
        self.assertIn("u.health = attacker->GetHealth();", FACTS)

    def test_supervision_ends_a_tank_chase_past_the_edge(self):
        # #949 dme-9 review: a chase the tank already runs (it stays in melee reach, so its reach never asks again) ends too.
        fn = body(REACH, "bool ai::StandPullLeashSupervise(")
        tank = fn.index("PlayerbotAI::IsTank(bot, true)")
        self.assertLess(tank, fn.index("StandPullLeashWalkBack("))
        self.assertIn("StandPullTankHeld(ai, bot, chased", fn[tank:fn.index("StandPullLeashWalkBack(")])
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
        store = body(RUN_POLICY, "TB_RUN_FN void KeepChaseOwnSpawns(", "\n}\n")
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
        tick = body(RUN, "playerLed ? PlayerLed::Tick(run, rec.pl, facts, anchor, dt) : DungeonRun::Tick(run, facts, dt);",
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
        keep = body(RUN_POLICY, "TB_RUN_FN void KeepChaseFightStarted(", "\n}\n")
        self.assertIn("if (f.anyInCombat)", keep)
        self.assertIn("r.standChaseFightStep = r.step;", keep)
        veto = body(RUN_POLICY, "TB_RUN_FN ai::StandChaseVeto StandChaseVetoFor(", "\n}\n")
        self.assertIn("r.standChaseFightStep != r.step", veto)
        self.assertNotIn("standLeashFought", veto)  # the marker outlives the leash it armed the veto with
        reset = body(RUN_POLICY, "TB_RUN_FN void ResetStep(", "\n}\n")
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

    def test_the_avoid_trigger_scan_passes_an_owned_ring_and_keeps_looking(self):
        # Codex r2: a creature keep-out ring a stand pull's leash owns is passed over, not returned as the hazard, so a mine or a
        # spin further down the list still moves the member. The order rule is the pure predicate the plan tests pin in both orders.
        move = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
        sensor = body(move, "bool AvoidAoeAction::AvoidTriggerNpc(", "\n}\n")
        # The cheap flags come first: the leash read runs only for a member in the fight that is not the tank.
        owned = sensor.index("bot->IsInCombat() && !PlayerbotAI::IsTank(bot, true) && ai::StandLeashHoldsMember(ai, bot)")
        self.assertIn("continue;", sensor[owned:sensor.index("keepoutSource = guid;", owned)])
        self.assertLess(owned, sensor.index("keepoutSource = guid;"))  # passed over, never returned as the hazard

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


class PullWindowWiringTest(unittest.TestCase):
    """dmn-r9c (DMN step 11, round 1): under an active stand-pull leash the pull window's safe-distance walk is off for every
    member but the run's lead bot, and a healer's heals and support pass the wait while its damage waits (the exemption sits in
    the action multiplier, so ShouldWait stays true)."""

    def test_safe_distance_trigger_asks_the_leash_last(self):
        trig = (ROOT / "ai/playerbot/strategy/triggers/RangeTriggers.h").read_text()
        fn = body(trig, "class WaitForAttackSafeDistanceTrigger", "\n    };\n")
        asked = fn.index("StandPullSafeDistanceWalkOffFor(ai, bot)")
        self.assertGreater(asked, fn.index("distanceToTarget"))
        self.assertIn("return !StandPullSafeDistanceWalkOffFor(ai, bot);", fn)

    def test_should_wait_keeps_the_wait_for_every_action(self):
        fn = body(STRATEGY, "bool WaitForAttackStrategy::ShouldWait(PlayerbotAI* ai)")
        self.assertNotIn("StandPull", fn)  # the healer exemption is the multiplier's; a healer's damage still waits

    def test_multiplier_passes_only_heals_support_and_their_walk(self):
        fn = body(STRATEGY, "float WaitForAttackMultiplier::GetValue(Action* action)")
        asked = fn.index("StandPullHealerPassesWaitFor(ai, ai->GetBot())")
        # The cheap pull-window and leash read is asked first: the healer-support classification (up to seven
        # dynamic_casts) runs only inside a pull window.
        self.assertGreater(fn.index("IsStandPullHealerSupport(action, ai->GetBot())"), asked)
        self.assertLess(asked, fn.index("WaitForAttackStrategy::ShouldWait(ai) ? 0.0f : 1.0f"))
        self.assertIn("return 1.0f;", fn[asked:asked + 120])
        kind = body(STRATEGY, "bool IsStandPullHealerSupport(Action* action, Player* bot)", "\n}\n")
        for allowed in ("CastHealingSpellAction", "CurePartyMemberAction", "BuffOnPartyAction",
                        "GreaterBuffOnPartyAction", "CastProtectSpellAction", "ReachPartyMemberToHealAction"):
            self.assertIn("dynamic_cast<%s*>" % allowed, kind)
        # The party buffs and protection casts queue "reach spell" (CastBuffSpellAction): that walk passes only toward a friendly
        # party member, never toward an enemy (the leashed reach would let it approach the pack).
        self.assertIn("dynamic_cast<ReachSpellAction*>(action)", kind)
        self.assertIn("action->GetTarget()", kind)
        self.assertIn("sServerFacade.IsFriendlyTo(bot, target)", kind)
        self.assertIn("StandPullLeashVerdict(ai, bot, GetTarget(), range,", REACH_H)
        # Judgement and the melee weave are plain casts/attacks: no generic cast allowance may slip them through.
        paladin = (ROOT / "ai/playerbot/strategy/paladin/PaladinActions.h").read_text()
        self.assertIn("class CastJudgementAction : public CastMeleeDebuffSpellAction", paladin)
        self.assertNotIn("CastMeleeDebuffSpellAction", kind)  # Judgement stays waited
        self.assertNotIn("AttackAction", kind)                 # the melee swing stays waited
        self.assertNotIn("dynamic_cast<CastSpellAction*>", kind)
        self.assertNotIn("CastMeleeSpellAction", kind)
        self.assertNotIn("CureSpellAction", kind)  # the self-cure, not a party dispel

    def test_a_queued_safe_distance_walk_rechecks_the_hold(self):
        fn = body(WAIT_ACTION, "bool WaitForAttackKeepSafeDistanceAction::Execute(Event& event)")
        guard = fn.index("StandPullSafeDistanceWalkOffFor(ai, bot)")
        self.assertLess(guard, fn.index("MoveTo("))
        self.assertIn("return false;", fn[guard:guard + 70])

    def test_idle_pack_guard_reads_every_unit_of_the_read(self):
        # No cap on the read: the creature standing on the route need not come first, so a fixed number of packs read per call
        # would approve the walk with the seventeenth still on it.
        scan = body(REACH, "void StandLeashScanIdlePacks(")
        self.assertNotIn("packs[", scan)
        self.assertIn("for (ObjectGuid const& guid : ", scan)
        self.assertIn("ai::StandPullSupportWalkPassesIdlePack(points.data(), points.size(),", scan)
        self.assertIn("ai::StandPullWalkPoint{point.getX(), point.getY(), point.getZ()}", scan)  # the reach is 3D
        self.assertIn("radius + slackYd, unit->GetPositionZ()", scan)
        self.assertIn('"possible targets no los"', scan)   # around a corner the pack has no sight line yet
        self.assertIn("crosses = true;\n            return;", scan)  # the first unit that blocks ends the scan, never a count
        packs = body(REACH, "static float StandPullIdlePackRadius(", "\n}\n")
        self.assertIn("unit->GetVictim()", packs)           # idle: nobody has pulled it
        self.assertIn("creature->GetAttackDistance(bot)", packs)
        # The range is the core's own waking range, never the attack distance alone: CanStartAttack measures edge to edge (its
        # combat distance and both bodies' reaches on top of GetAttackDistance), so the smaller read approved a walked-in pack.
        self.assertIn("ai::AggroWakeRangeYd(creature->GetAttackDistance(bot), creature->m_CombatDistance, "
                      "creature->GetCombatReach(),", packs)
        self.assertIn("bot->GetCombatReach());", packs)
        veto = body(REACH, "bool ai::StandLeashRouteVetoed(")
        self.assertIn("StandLeashRouteHeld(leash, f)", veto)  # the policy decides, the glue only reads the world
        un = body(REACH, "bool ai::StandLeashRouteUnstated(")
        self.assertIn("f.routeStated = false;", un)
        self.assertIn("StandLeashRouteHeld(leash, f)", un)
        # The reach's own chase of a friendly target is no walk the guard can read: a point move under the leash.
        chase = REACH_H[REACH_H.index("virtual bool MoveIntoRange(Unit* target, float distance)"):
                        REACH_H.index("// Inside a dungeon the core's chase generator refuses")]
        self.assertLess(chase.index("StandLeashFriendlyChase(ai, bot, target, leashX, leashY, leashZ)"),
                        chase.index("return ChaseTo(target, distance,"))
        self.assertIn("case StandLeashChase::Held: return false;", chase)
        self.assertIn("case StandLeashChase::Point: return MoveTo(target->GetMapId(), leashX, leashY, leashZ);", chase)

    def test_idle_pack_range_is_the_waking_range_the_core_uses(self):
        # Codex r1 high: the core wakes a creature edge to edge (CanStartAttack: GetAttackDistance plus its own combat distance,
        # and IsWithinDistInMap adds both bodies' combat reaches), so a range read from GetAttackDistance alone stopped short of
        # what the pack really wakes on.
        helper = body(PULL_AGGRO, "inline float AggroWakeRangeYd(", "\n    }\n")
        self.assertIn("return attackDistanceYd + std::max(combatDistanceYd, 0.0f) + std::max(creatureReachYd, 0.0f) +", helper)
        self.assertIn("std::max(unitReachYd, 0.0f);", helper)
        self.assertIn("if (attackDistanceYd <= 0.0f)\n            return 0.0f;", helper)   # never by proximity: no range to keep
        # The approach walk's own idle-pack step-back reads the same helper, off the live creature (never a fixed radius).
        self.assertIn("ai::AggroWakeRangeYd(creature->GetAttackDistance(bot), creature->m_CombatDistance,", REACH_H)
        self.assertIn("creature->GetCombatReach(), bot->GetCombatReach());", REACH_H)

    def test_support_walk_is_checked_on_the_route_it_walks(self):
        # The walk is checked on the points its dispatch launches - resolved, hazard-rewritten, trimmed and height-clamped - not on a
        # prefix of the path the reach looked at: on a switchback an earlier waypoint is as close to the patient as the chosen casting
        # segment, so a prefix can skip the bends the walk really takes.
        move = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
        dispatch = body(move, "bool MovementAction::DispatchMovement(", "\n}\n")
        self.assertIn("DispatchMovement(movePath, generatePath, masterWalking, exactPath, supportWalkRouteGuard,", move)
        guard = dispatch.rindex("if (supportWalkRouteGuard)\n    {\n        std::vector<WorldPosition> walkedRoute;")
        self.assertGreater(guard, dispatch.index("std::size_t const airAt"))          # after the rewrites
        point_path = dispatch.index("std::vector<G3D::Vector3> pointPath =")
        self.assertGreater(guard, point_path)
        self.assertGreater(guard, dispatch.index("bot->UpdateAllowedPositionZ(p.x, p.y, p.z);"))
        launch = dispatch.index("mm.Add(new DispatchedPathPointGenerator(path.back().GetMapId(), pointPath.back().x")
        self.assertLess(guard, launch)
        self.assertLess(guard, dispatch.index("init.MovebyPath(pointPath);"))
        block = dispatch[guard:launch]
        self.assertIn("ai::StandLeashRouteVetoed(ai, bot, exactRoute ? ai::StandLeashSource::Hazard : leashSource, walkedRoute)", block)
        self.assertIn("MOVE_FAIL_SUPPORT_WALK_PACK", block)
        self.assertIn("walkedRoute.push_back(botPos);", block)                       # the member's own start first: the step-away rule
        self.assertIn("for (G3D::Vector3 const& p : pointPath)", block)              # the launched points ...
        self.assertIn("WorldPosition(bot->GetMapId(), p.x, p.y, p.z)", block)        # ... at their launched heights
        self.assertIn("walkedRoute.size() < 2 ||", block)                            # no route, no walk
        self.assertNotIn("walkedRoute.insert(walkedRoute.end(), path.begin(), path.end());", dispatch)
        single = dispatch[dispatch.index("if (singlePointMove)"):guard]
        self.assertIn("MOVE_FAIL_SUPPORT_WALK_PACK", single)                         # a lone point states no route
        self.assertIn("ai::StandLeashRouteUnstated(", single)                        # ... which is no walk only with an idle unit in the read
        self.assertIn("!detailedMove && !supportWalkRouteGuard", move)               # no hop around the checked route
        # The reach hands nothing to the guard: the move funnel asks the policy for every source.
        path = REACH_H[REACH_H.index("bool MoveIntoRangeAlongPath(Unit* target, float distance)"):
                       REACH_H.index("bool MoveIntoRangeUnderHover(")]
        self.assertNotIn("StandLeashRouteVetoed", path)
        self.assertNotIn("StandPullHealerPassesWaitFor", path)
        self.assertIn('"move_reach");', path)
        self.assertIn("return MoveNear(target, chaseDist);", REACH_H)
        # The ledge step-down launches a raw two-leg spline ahead of any reach route: both legs are checked before the launch.
        ledge = body(move, "bool MovementAction::StepDownOffLedge(Unit* target)")
        veto = ledge.index("ai::StandLeashRouteVetoed(ai, bot, leashSource, route, leashOrderedTarget)")
        self.assertLess(veto, ledge.index("init.Launch()"))
        legs = ledge[ledge.index("std::vector<WorldPosition> route;"):veto]
        self.assertIn("choice.edge.x", legs)   # the raw spline's edge leg
        self.assertIn("choice.point.x", legs)  # and its landing leg

    def test_route_flags_keep_their_positions(self):
        # exactRoute is the old fourth argument: a caller that still passes it positionally must bind it there, never to
        # supportWalkRouteGuard, so the support-walk flag stays last and defaults off.
        header = (ROOT / "ai/playerbot/strategy/actions/MovementActions.h").read_text()
        self.assertIn("bool DispatchMovement(TravelPath movePath, bool generatePath, bool masterWalking, "
                      "bool exactRoute = false, bool supportWalkRouteGuard = false, bool travelDispatch = false);", header)
        move = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
        self.assertEqual(move.count("DispatchMovement("), 2)  # the definition and MoveTo2's one call
        self.assertIn("DispatchMovement(movePath, generatePath, masterWalking, exactPath, supportWalkRouteGuard,", move)

    def test_swim_handoff_runs_the_support_route_guard(self):
        # Codex r6: a support walk in water could hand its move to the swim hand-off, which launched its own spline (or let
        # the core re-path) without ever asking the idle-pack guard. Every hand-off route now passes the same guard, and a hand-off
        # the core would re-path after the check is refused.
        move = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
        call = "SwimHandoff(startPos, endPos, movePath, lastMove, packHold, ignoreEnemyTargets, supportWalkRouteGuard)"
        self.assertEqual(move.count(call), 2)  # both MoveTo2 hand-off points (the kept route and the collapsed one)
        swim = body(move, "MovementAction::SwimHandoffResult MovementAction::SwimHandoff(")
        self.assertIn("bool supportWalkRouteGuard)", swim)
        helper = body(move, "static bool SwimHandoffSupportWalkVetoed(")
        self.assertIn("ai::StandLeashRouteVetoed(ai, bot, source, walkedRoute)", helper)
        self.assertIn("walkedRoute.size() < 2 ||", helper)  # no route, no walk (the dispatch's own rule)
        # Codex r8: the core replaces the first vertex with the swimmer's actual position, so the route starts at that 3D position and a
        # first waypoint on the same ground spot is that vertex (never the leg's start at the waypoint's own height).
        self.assertIn("walkedRoute.push_back(botPos);", helper)
        self.assertNotIn("sqDistance2d(botPos) > 1.0f", helper)
        self.assertIn("ai::StandLeashHandoffFirstIsStart(botPos.getX(), botPos.getY(), line[i].getX(), line[i].getY())", helper)
        self.assertLess(helper.index("walkedRoute.push_back(botPos);"), helper.index("walkedRoute.push_back(line[i]);"))
        self.assertIn("SwimHandoffSupportWalkVetoed(ai, bot, supportWalkRouteGuard, leadLine, leashSource)", swim)
        self.assertIn("SwimHandoffSupportWalkVetoed(ai, bot, supportWalkRouteGuard, linePoints, leashSource)", swim)
        self.assertLess(swim.index("SwimHandoffSupportWalkVetoed(ai, bot, supportWalkRouteGuard, leadLine, leashSource)"),
                        swim.index("init.MovebyPath(pointPath);"))
        self.assertLess(swim.index("SwimHandoffSupportWalkVetoed(ai, bot, supportWalkRouteGuard, linePoints, leashSource)"),
                        swim.index("mm.MovePoint(endPos.GetMapId()"))
        # The core's own re-path (0x81/0x11 MovePoint) has no route to check, so it takes the unstated-route rule: a guarded hand-off is
        # refused only while an idle pack stands in the member's read (test_dungeon_run_policy.cpp covers both read states). An empty read
        # is nothing to wake, and refusing it stranded a leashed healer in the water with the nearby packs long cleared.
        self.assertIn("if (kind == ai::SwimHandoff::CoreLine && f.coreType != ai::kPathTypeNormal)", swim)
        self.assertIn("if (supportWalkRouteGuard && ai::StandLeashRouteUnstated(ai, bot, leashSource))", swim)
        self.assertIn('"support walk route not checked"', swim)
        self.assertEqual(swim.count("lastMove.moveFailReason = MOVE_FAIL_SUPPORT_WALK_PACK;"), 3)
        # Both launches record the spline they launched as the guarded route object.
        self.assertEqual(swim.count("ai::StandLeashRouteRemember(bot, leashSource);"), 2)

    def test_glue_reads_the_leash_and_the_roles(self):
        helper = body(REACH, "static bool StandPullPullWindowLeash(", "\n}\n")
        self.assertIn("TortoiseBots::run::StandLeashOfMember(bot, leash, tankFighting, tankTarget)", helper)
        walk = body(REACH, "bool ai::StandPullSafeDistanceWalkOffFor(")
        self.assertIn("ai->HasPullWindow()", walk)  # ShouldWait runs per candidate action: no run read outside a window
        self.assertIn("StandPullSafeDistanceWalkOff(leash, tankFighting, TortoiseBots::run::StandLeashLeadOfMember(bot))", walk)
        self.assertNotIn("IsTank", walk)  # the leash's tank is the run's lead bot, not the tank role
        heal = body(REACH, "bool ai::StandPullHealerPassesWaitFor(")
        self.assertIn("StandPullHealerPassesWait(leash, tankFighting, PlayerbotAI::IsHeal(bot, true),", heal)
        self.assertIn("StandPullPullWindowLeash(bot, leash, tankFighting)", heal)

    def test_the_leash_tank_is_the_run_lead_bot(self):
        self.assertIn("bool StandLeashLeadOfMember(Player* member)", PLAN_H)
        fn = body(RUN, "bool StandLeashLeadOfMember(Player* member)", "\n}\n")
        self.assertIn("return rec->leader == guid;", fn)
        self.assertIn("if (!DungeonRun::StandLeashFor(rec->run).on)", fn)  # the run StandLeashOfMember selects


class StandLeashPolicyWiringTest(unittest.TestCase):
    """dmn-r10: ONE stand-leash movement policy (StandPullLeashPolicy.h StandLeashJudgeMove) that every movement source of a member asks,
    with the window from the pull order until the pack is in melee at the stand. The table of every source x phase is in
    tools/test_dungeon_run_policy.cpp; these pins keep each source wired to it."""
    MOVE = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
    MOVE_H = (ROOT / "ai/playerbot/strategy/actions/MovementActions.h").read_text()
    FOLLOW = (ROOT / "ai/playerbot/strategy/actions/FollowActions.cpp").read_text()
    MAGE = (ROOT / "ai/playerbot/strategy/mage/MageActions.cpp").read_text()
    ATTACK = (ROOT / "ai/playerbot/strategy/actions/AttackAction.cpp").read_text()
    GENERIC = (ROOT / "ai/playerbot/strategy/actions/GenericActions.cpp").read_text()
    PULL = (ROOT / "ai/playerbot/strategy/triggers/PullTriggers.cpp").read_text()

    def test_every_source_has_a_row_in_the_policy(self):
        enum = body(POLICY, "enum class StandLeashSource : std::uint8_t", "};")
        for name in ("SupportWalk", "HostileReach", "PointMove", "SwimHandoff", "Follow", "Flee", "Blink", "PetCommand",
                     "SafeDistance", "LeashWalk", "Hazard"):
            self.assertIn(name + ",", enum)
        self.assertIn("constexpr std::size_t kStandLeashSourceCount = 11;", POLICY)
        fn = body(POLICY, "inline StandLeashMoveVerdict StandLeashJudgeMove(")
        self.assertIn("StandLeashRouteHeld(l, f)", fn)
        self.assertLess(fn.index("StandLeashRouteHeld(l, f)"), fn.index("StandPullLeashLimitYd(l, f.melee)"))
        # The window: from the pull order to the pack in melee at the stand; abandoned (the lead dead / off / released) is Off.
        phase = body(POLICY, "inline StandLeashPhase StandLeashPhaseOf(")
        self.assertIn("!l.on || l.membersSuspended || !tankFighting", phase)
        self.assertIn("l.packArrived", phase)
        self.assertNotIn("Pull" + "WindowMs", phase)  # not the pull window's own clock

    def test_the_run_latches_the_arrival_and_resets_it_with_the_leash(self):
        self.assertIn("r.standLeashArrived = true;", RUN_POLICY)
        self.assertEqual(RUN_POLICY.count("r.standLeashArrived = false;"), 3)  # ResetStep, ClearStandLeash, ArmStandLeash
        clear = body(RUN_POLICY, "inline void ClearStandLeash(Run& r)")
        self.assertIn("r.standLeashArrived = false;", clear)
        self.assertIn("ClearStandLeash(r);", body(RUN_POLICY, "inline void ArmStandLeash("))  # off-stand arm drops it
        self.assertIn("auto drop = [&]() { ClearStandLeash(r); };", body(RUN_POLICY, "inline void StandLeashTick("))
        fn = body(RUN_POLICY, "TB_RUN_FN ai::StandPullLeash StandLeashFor(const Run& r)")
        self.assertIn("l.packArrived = r.standLeashArrived;", fn)
        away = body(RUN_POLICY, "inline void StandLeashAwayTick(")
        # The chase-edge read feeds both the arrival latch and the damage-gated reset (an unhurt unit at the stand is no
        # progress), so it is hoisted into atEdge; the arrival latch still follows it.
        self.assertIn("bool const atEdge = nearest <= ai::kStandPullChaseYd;", away)
        self.assertLess(away.index("bool const atEdge = nearest <= ai::kStandPullChaseYd;"),
                        away.index("r.standLeashArrived = true;"))

    def test_move_funnel_asks_the_policy_for_destination_and_route(self):
        fn = body(self.MOVE, "bool MovementAction::MoveTo2(const WorldPosition& endPosRequested,", "\n}\n")
        self.assertIn("WorldPosition endPos(endPosRequested);", fn)
        ask = fn.index("ai::StandLeashJudgeDestination(ai, bot, leashRow,")
        self.assertLess(ask, fn.index("UpdateMovementState();"))   # before anything is resolved or dispatched
        self.assertIn("exactRoute ? ai::StandLeashSource::Hazard : leashSource", fn)  # a mine step-out is a hazard step
        self.assertIn("lastMove.moveFailReason = MOVE_FAIL_STAND_LEASH;", fn)
        self.assertIn("endPos = WorldPosition(endPos.GetMapId(), leashVerdict.x, leashVerdict.y, leashVerdict.z);", fn)
        self.assertIn("supportWalkRouteGuard = supportWalkRouteGuard || ai::StandLeashRouteGuardOn(ai, bot, leashRow);", fn)
        self.assertIn("MOVE_FAIL_STAND_LEASH = 17", (ROOT / "ai/playerbot/strategy/values/LastMovementValue.h").read_text())

    def test_named_sources(self):
        flee = body(self.MOVE, "bool MovementAction::Flee(Unit *target)", "\n{")
        self.assertIn("LeashSourceScope const leashScope(*this, ai::StandLeashSource::Flee);",
                      self.MOVE[self.MOVE.index("bool MovementAction::Flee(Unit *target)"):][:400])
        follow = self.MOVE[self.MOVE.index("bool MovementAction::Follow(Unit* target, float distance, float angle)"):][:300]
        self.assertIn("LeashSourceScope const leashScope(*this, ai::StandLeashSource::Follow);", follow)
        avoid = self.MOVE[self.MOVE.index("bool AvoidAoeAction::Execute(Event& event)"):][:300]
        self.assertIn("LeashSourceScope const leashScope(*this, ai::StandLeashSource::Hazard);", avoid)
        self.assertIn("LeashSourceScope const leashScope(*this, StandLeashSource::SafeDistance);", WAIT_ACTION)
        self.assertIn("leashScope(*this, isFriend ? StandLeashSource::SupportWalk : StandLeashSource::HostileReach);", REACH_H)
        self.assertEqual(REACH_H.count("LeashSourceScope const leashScope(*this, StandLeashSource::HostileReach);"), 2)  # the leash's own edge moves
        self.assertIn("StandLeashSource leashSource = StandLeashSource::PointMove;", self.MOVE_H)  # no unnamed source: the default is a point move

    def test_follow_family_is_asked_once_at_the_action(self):
        fn = body(self.FOLLOW, "bool FollowAction::Execute(Event& event)", "\n}\n")
        ask = fn.index("StandLeashJudgeDestination(ai, bot, StandLeashSource::Follow,")
        self.assertLess(ask, fn.index("FollowOwnerSteps(followTarget, moved)"))  # every follow path below it
        self.assertIn("if (leashVerdict.move == StandLeashMove::Hold)\n            return false;", fn)
        self.assertIn("return MoveTo(bot->GetMapId(), leashVerdict.x, leashVerdict.y, leashVerdict.z);", fn)

    def test_friendly_walk_is_a_point_move_under_the_leash(self):
        glue = body(REACH, "ai::StandLeashChase ai::StandLeashFriendlyChase(")
        self.assertIn("StandLeashSource::SupportWalk", glue)
        self.assertIn("StandLeashChase::Held", glue)
        self.assertIn("StandLeashChase::Point", glue)
        self.assertIn("StandLeashChase::Free", glue)  # no leash: the core chase as before
        # The old rule is gone: the leash verdict still returns "not leashed" for a friendly target, because the funnel asks now.
        verdict = body(REACH, "int ai::StandPullLeashVerdict(")
        self.assertIn("sServerFacade.IsFriendlyTo(bot, target))\n        return 0;", verdict)

    def test_flee_blink_and_pet_commands_are_asked(self):
        blink = body(self.MAGE, "bool CastBlinkAction::isUseful()")
        self.assertIn("StandLeashBlinkHeld(ai, bot, heading, 20.0f)", blink)
        self.assertIn("dynamic_cast<CastBlinkBackAction*>(this)", blink)
        self.assertIn("bot->GetAbsoluteAngle(threat) + M_PI_F", blink)  # the kite's blink goes away from the threat
        pet = body(self.ATTACK, "bool AttackAction::CanPetAttack(")
        self.assertIn("StandLeashPetHeld(ai, bot, target)", pet)
        self.assertLess(pet.index("StandLeashPetHeld(ai, bot, target)"), pet.index("WaitForAttackStrategy::ShouldWait(ai)"))
        recall = body(self.GENERIC, "void ai::StandLeashPetSupervise(")
        self.assertIn("StandLeashPetHeld(ai, bot, victim)", recall)
        self.assertIn("COMMAND_FOLLOW", recall)
        self.assertIn("ai::StandLeashPetSupervise(ai, bot);", body(ORDERS, "void BeforeEngineTick(Player* bot, PlayerbotAI* ai)", "\n}\n"))

    def test_the_pull_window_lasts_until_the_pack_arrives(self):
        fn = body(self.PULL, "bool PullHoldExpiredTrigger::IsActive()", "\n}\n")
        keep = fn.index("ai::StandLeashKeepsJoinDelayFor(ai, bot)")
        self.assertGreater(keep, fn.index("if (!ai->HasPullWindow())"))
        self.assertLess(keep, fn.index("ai->HasEngagePullWindow()"))
        glue = body(REACH, "bool ai::StandLeashKeepsJoinDelayFor(")
        self.assertIn("StandLeashKeepsJoinDelay(leash, tankFighting, isLead)", glue)

    def test_guarded_route_is_one_object_dispatched_unchanged(self):
        dispatch = body(self.MOVE, "bool MovementAction::DispatchMovement(", "\n}\n")
        launch = dispatch.index("init.Launch();\n    // dmn-r10")
        self.assertIn("ai::StandLeashRouteRemember(bot, exactRoute ? ai::StandLeashSource::Hazard : leashSource);", dispatch[launch:launch + 900])
        remember = body(REACH, "void ai::StandLeashRouteRemember(Player* bot, StandLeashSource source)")
        self.assertIn("record.source = source;", remember)
        self.assertIn("bot->movespline->GetId()", remember)
        sup = body(REACH, "void ai::StandLeashRouteSupervise(PlayerbotAI* ai, Player* bot)")
        self.assertIn("StandLeashRouteRecheck(phase, bot->movespline->Finalized(), current == it->second.splineId, it->second.source, moveAlive)", sup)
        self.assertIn("case StandLeashRouteCheck::Judge:", sup)
        self.assertIn("StandLeashRouteVetoed(ai, bot, StandLeashSource::PointMove, route)", sup)   # the same guard
        self.assertIn("route.emplace_back(bot);", sup)                       # the member's own start first
        self.assertIn("_currentSplineIdx()", sup)                            # what is left of the replacement spline
        self.assertIn("mm.MoveIdle();", sup)
        self.assertIn("bot->StopMoving();", sup)                             # a replacement that fails the guard is stopped
        self.assertLess(sup.index("mm.MoveIdle();"), sup.index("routes.erase(it);\n    sLog"))
        tick = body(ORDERS, "void BeforeEngineTick(Player* bot, PlayerbotAI* ai)", "\n}\n")
        self.assertLess(tick.index("ai::StandLeashRouteSupervise(ai, bot);"), tick.index("SuperviseStandLeash(bot, ai);"))
        self.assertGreater(tick.index("ai::StandLeashRouteSupervise(ai, bot);"), tick.index("RecheckGuardedPartyWalk(bot, ai);"))


    def test_emergency_release_is_never_held_by_the_window(self):
        # Codex r9 high: the window keeps the join delay (the timer, the cap, "tank-first"), never the party's defence.
        fn = body(self.PULL, "bool PullHoldExpiredTrigger::IsActive()", "\n}\n")
        self.assertNotIn("if (ai::StandLeashKeepsJoinDelayFor(ai, bot))\n        return false;", fn)
        self.assertIn("bool const standKeeps = ai::StandLeashKeepsJoinDelayFor(ai, bot);", fn)
        add = fn.index('ai->SetPullReleaseReason("party-add");')
        self.assertLess(add, fn.index("standKeeps &&"))                 # an add on a party member releases before anything the window holds
        self.assertIn("!standKeeps && ai->PullWindowExpired(", fn)       # only the timer waits
        self.assertIn("reason != nullptr && standKeeps && !ai::StandLeashReleaseIsEmergency(reason)", fn)
        self.assertLess(fn.index("ai::PullLeadReleaseReason(facts)"), fn.index("StandLeashReleaseIsEmergency(reason)"))

    def test_hazard_step_out_ends_the_guarded_route_record(self):
        # Codex r9 high: a hazard escape replaces the guarded walk; the record holds its source and the supervision forgets it.
        dispatch = body(self.MOVE, "bool MovementAction::DispatchMovement(", "\n}\n")
        self.assertIn("== ai::StandLeashSource::Hazard && ai::StandLeashHoldsMember(ai, bot)", dispatch)
        self.assertIn("recordedSource == StandLeashSource::Hazard", POLICY)
        self.assertIn("it->second.source", body(REACH, "void ai::StandLeashRouteSupervise(PlayerbotAI* ai, Player* bot)"))

    def test_core_chase_has_one_structural_gate(self):
        # Codex r10 high: a core chase (MoveChase) plans and re-plans its own route; no start-time check reads it. ONE gate sits in front of
        # every branch of ChaseTo that starts or keeps a chase generator, and the per-tick supervision ends a chase that runs anyway.
        chase = body(self.MOVE, "bool MovementAction::ChaseTo(WorldObject* obj, float distance, float angle)", "\n}\n")
        gate = chase.index("StandLeashCoreChaseHeld(ai, bot, chaseX, chaseY, chaseZ)")
        self.assertEqual(chase.count("StandLeashCoreChaseHeld("), 1)
        # the gate's route is the offset the core pathfinds to, computed only for a leashed member (Codex r19)
        self.assertIn("if (ai::StandLeashHoldsMember(ai, bot))", chase)
        self.assertIn("obj->GetNearPoint(bot, chaseX, chaseY, chaseZ, distance, obj->ToAbsoluteAngle(angle));", chase)
        self.assertLess(chase.index("obj->GetNearPoint("), gate)
        # every branch that starts, keeps or re-targets a chase, spline or jump is behind the gate (the far branch before it is a MoveTo,
        # guarded by MoveTo2's own judge)
        for branch in ("HoldChaseOutOfMagma(", "init.MovebyPath(pointsArray);", "mm.MoveChase((Unit*)obj);", "mm.MoveChase((Unit*)obj, distance, angle);",
                       'DoSpecificAction("jump::chase"',
                       "if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE)\n    {\n        if (!bot->IsStopped()"):
            self.assertIn(branch, chase, branch)
            self.assertGreater(chase.index(branch), gate, branch)
        far = chase.index("return MoveTo(targetPosition.GetMapId(), farX, farY, farZ);")
        self.assertLess(far, gate)
        # no other site in the guarded actions starts a core chase: the only MoveChase calls are ChaseTo's two and the magma ring chase's two
        # (which ChaseTo reaches only behind the gate)
        import re
        for name in ("MovementActions.cpp", "ReachTargetActions.cpp", "ReachTargetActions.h", "AttackAction.cpp", "FollowActions.cpp"):
            text = (ROOT / "ai/playerbot/strategy/actions" / name).read_text()
            calls = len(re.findall(r"\bmm\.MoveChase\(|GetMotionMaster\(\)->MoveChase\(", text))
            self.assertEqual(calls, {"MovementActions.cpp": 4}.get(name, 0), name)
        magma = body(self.MOVE, "bool MovementAction::HoldMeleeChaseOutOfMagma(")
        self.assertIn("mm.MoveChase(chased, offset, chaseAngle)", magma)
        self.assertEqual(self.MOVE.count("HoldChaseOutOfMagma(obj, distance, angle)"), 1)   # ChaseTo is its only caller

    def test_guarded_chase_walks_the_checked_route_not_a_core_chase(self):
        fn = body(self.MOVE, "bool MovementAction::StandLeashGuardedChase(WorldObject* obj, float distance, StandLeashSource source)", "\n}\n")
        self.assertNotIn("MoveChase", fn)
        self.assertIn("LeashSourceScope const leashScope(*this, source);", fn)   # the caller's source judge (hostile reach / follow)
        self.assertIn("false, false, false, false, nullptr, true);", fn)                                  # supportWalkRouteGuard
        self.assertLess(fn.index("CHASE_MOTION_TYPE"), fn.index("MoveTo(obj->GetMapId()"))                        # a running chase ends first
        self.assertIn("mm.MoveIdle();", fn)
        gate = body(REACH, "bool ai::StandLeashCoreChaseHeld(PlayerbotAI* ai, Player* bot, float endX, float endY, float endZ)", "\n}\n")
        self.assertIn("StandLeashScanIdlePacks(ai, bot, &route, f.idlePackInRead, f.routeCrossesIdlePack, kStandLeashChaseSlackYd)", gate)
        # Codex r19: the route ends at the move's own end point, never at the target's position
        self.assertIn("WorldPosition const to(bot->GetMapId(), endX, endY, endZ);", gate)
        self.assertIn("from.GetPathTo(to, bot)", gate)

    def test_supervision_ends_any_core_chase_each_tick(self):
        sup = body(REACH, "void ai::StandLeashRouteSupervise(PlayerbotAI* ai, Player* bot)")
        chase = sup.index("generator == CHASE_MOTION_TYPE || generator == FOLLOW_MOTION_TYPE")
        self.assertLess(chase, sup.index("auto const it = routes.find("))      # before the record lookup: a chase has no record
        end = sup[chase:sup.index("auto& routes = StandLeashRoutes();")]
        for call in ("chaseMm.Clear();", "chaseMm.Clear(MOTION_SLOT_DEFAULT);", "chaseMm.MoveIdle();", "bot->StopMoving();"):
            self.assertIn(call, end)
        # A follow or chase the bot re-issues every tick is ended, and said, every tick: the line is throttled per member (5 s).
        self.assertIn(">= 5000", end)
        self.assertIn("endsLogMs", end)
        self.assertLess(end.index("endsLogMs"), end.index('sLog.outString("TortoiseBots: a core %s of %s ends during the stand pull"'))

    def test_a_refused_walk_leaves_the_active_cast_alone(self):
        # Codex r10 medium: the guarded walk's cast interrupt waits for the dispatch to launch; a refused walk returns without it.
        fn = body(self.MOVE, "bool MovementAction::MoveTo2(", "\n}\n")
        before = fn.index("if (!supportWalkRouteGuard && bot->IsNonMeleeSpellCast(true, false, true))")
        dispatch = fn.index("if (!DispatchMovement(movePath, generatePath, masterWalking, exactPath, supportWalkRouteGuard,")
        after = fn.index("if (supportWalkRouteGuard && bot == mover && bot->IsNonMeleeSpellCast(true, false, true))")
        refused = fn.index("return false; // nowhere to go", dispatch)
        self.assertLess(before, dispatch)
        self.assertGreater(after, refused)                  # the guarded interrupt comes only after the dispatch refusal returned
        self.assertEqual(fn.count("ai->InterruptSpell(false, site,"), 2)   # one site per path: never both

    def test_native_follow_is_gated_and_supervised_like_the_chase(self):
        # Codex r11 high 1 / Opus F4: the native follow plans its own route too.
        follow = body(self.MOVE, "bool MovementAction::Follow(Unit* target, float distance, float angle)", "\n}\n")
        gate = follow.index("if (ai::StandLeashCoreChaseHeld(ai, bot, slotX, slotY, slotZ))")
        # Codex r19: the gate asks the route to the follow slot the core walks to, not to the target's position
        self.assertIn("StandLeashFollowDestination(target, bot, distance, angle, slotX, slotY, slotZ)", follow)
        self.assertLess(follow.index("StandLeashFollowDestination("), gate)
        self.assertLess(gate, follow.index("mm.MoveFollow(target, distance, ChaseAngle(angle));"))
        self.assertLess(gate, follow.index("GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE"))   # a running follow ends too
        sup = body(REACH, "void ai::StandLeashRouteSupervise(PlayerbotAI* ai, Player* bot)")
        self.assertIn("generator == FOLLOW_MOTION_TYPE && generated", sup)
        self.assertIn("StandLeashJudgeDestination(ai, bot, StandLeashSource::Follow", sup)    # a follow out of the edge ends too

    def test_patrol_recheck_reads_the_same_spline_on_a_cadence(self):
        # Codex r11 high 2: a patrol that walks into a later segment after the launch.
        sup = body(REACH, "void ai::StandLeashRouteSupervise(PlayerbotAI* ai, Player* bot)")
        keep = sup.index("case StandLeashRouteCheck::Keep:")
        self.assertIn("< kStandLeashRouteRecheckMs", sup[keep:keep + 500])
        self.assertIn("break;", sup[keep:keep + 700])                      # due: falls through to the route judge
        self.assertLess(keep, sup.index("route.emplace_back(bot);"))
        # Codex r18: remembering a launch is not inspecting it: the record is due at once, and the clock starts only after a read passed
        self.assertIn("record.checkedMs = WorldTimer::getMSTime() - kStandLeashRouteRecheckMs;", body(REACH, "void ai::StandLeashRouteRemember("))
        self.assertLess(sup.index("StandLeashRouteVetoed(ai, bot, StandLeashSource::PointMove, route)"),
                        sup.index("it->second.checkedMs = WorldTimer::getMSTime();"))
        self.assertNotIn("it->second.checkedMs = WorldTimer::getMSTime();\n            break;", sup)

    def test_idle_pack_excludes_crowd_controlled_and_engaged_units(self):
        # Opus F1
        fn = body(REACH, "static float StandPullIdlePackRadius(")
        self.assertIn("ai::StandLeashUnitIsIdle(unit->GetVictim() != nullptr, unit->IsInCombat(), false, creature->IsInEvadeMode())", fn)
        self.assertIn("FindNonCcTargetStrategy::IsCrowdControlled(ai, unit)", fn)
        # N3: the cheap reads come before the aura lookups
        self.assertLess(fn.index("unit->IsInCombat()"), fn.index("FindNonCcTargetStrategy::IsCrowdControlled"))

    def test_pack_that_stops_short_ends_the_window(self):
        # Opus F3, Codex r12 medium: every engaged unit is tracked on its own; the window ends only when ALL of them are stopped.
        fn = body(RUN_POLICY, "inline void StandLeashAwayTick(Run& r, const Facts& f, std::uint32_t dt)")
        self.assertIn("ai::StandLeashPackStoppedTick(moved, p.seen, p.stoppedMs, dt)", fn)   # Codex r14: its own movement, not its distance
        self.assertIn("if (!ai::StandLeashUnitSettled(d, stopped))\n                allSettled = false;", fn)
        # Codex r13: the first arrival does not end the window while another engaged unit is not settled
        self.assertIn("if (f.engagedRead && (!haveEngaged || allSettled))", fn)
        # The stop-short branch sits behind the hoisted chase-edge read; an unhurt unit at the stand keeps the give-up clock.
        stop = fn.index("else if (f.engagedRead && haveEngaged && allSettled && !r.standLeashArrived)")
        self.assertGreater(stop, fn.index("bool const atEdge = nearest <= ai::kStandPullChaseYd;"))
        hurt = fn.index("if (hurt)", stop)
        self.assertLess(stop, hurt)
        self.assertIn("r.standLeashArrived = true;", fn[stop:stop + 200])
        self.assertNotIn("return;", fn[stop:hurt])   # the tank give-up clock below still runs
        # ... and damage answers the give-up there, before its release check: the clock is reset by it (the stall's giveUpMs).
        self.assertLess(hurt, fn.index("if (r.standLeashReleased || atEdge)", hurt))

    def test_guarded_chase_reach_is_not_counted_twice(self):
        # Opus N1: GetDistance is an edge distance already.
        fn = body(self.MOVE, "bool MovementAction::StandLeashGuardedChase(", "\n}\n")
        self.assertIn("bot->IsWithinMeleeRange(chasedUnit)", fn)
        self.assertNotIn("reach = ", fn)
        self.assertNotIn("<= reach", fn)

    def test_follow_edge_rule_is_inside_follow_and_chase_read_is_throttled(self):
        # Opus N2, N3
        follow = body(self.MOVE, "bool MovementAction::Follow(Unit* target, float distance, float angle)", "\n}\n")
        edge = follow.index("StandLeashJudgeDestination(ai, bot, StandLeashSource::Follow,")
        self.assertLess(edge, follow.index("StandLeashCoreChaseHeld(ai, bot, slotX, slotY, slotZ)"))
        sup = body(REACH, "void ai::StandLeashRouteSupervise(PlayerbotAI* ai, Player* bot)")
        self.assertIn("StandLeashHoldsMember(ai, bot)) // a stand pull is a dungeon's", sup)
        self.assertIn("read.splineId != splineId", sup)                        # a new spline (a re-plan) is read at once
        self.assertIn("nowMs - read.readMs >= kStandLeashChaseReadMs", sup)    # the clock is the unchanged spline's
        held = body(REACH, "bool ai::StandLeashCoreChaseHeld(PlayerbotAI* ai, Player* bot, float endX, float endY, float endZ)", "\n}\n")
        self.assertIn("from.GetPathTo(to, bot)", held)                       # Codex r12 high: the navmesh route, not the straight line
        self.assertLess(held.index("if (!f.idlePackInRead)"), held.index("GetPathTo"))   # no path computed without an idle unit

    def test_a_ringed_destination_is_clamped_not_freed(self):
        # Codex r19 high: a ringed end point freed the walk from the leash (the policy returned Allow), so a leashed member could walk
        # INTO a damage ring past the stand's edge. The glue hands the policy the rings of its read; the policy clamps the end point out
        # of them (the ring's edge + kStandLeashRingClearYd) and still bounds it by the stand, and an edge point inside a ring is no walk.
        fn = body(POLICY, "inline StandLeashMoveVerdict StandLeashJudgeMove(")
        self.assertIn("if (f.endPointRinged && !StandLeashRingClampPoint(f.dx, f.dy, f.rings, f.ringCount, tx, ty))", fn)
        self.assertIn("StandLeashInRing(v.x, v.y, f.rings, f.ringCount)", fn)
        self.assertNotIn("if (f.endPointRinged)\n            return v;", POLICY)
        facts = body(POLICY, "struct StandLeashMoveFacts", "};")
        self.assertIn("StandLeashRingUnit const* rings", facts)
        self.assertIn("std::size_t ringCount", facts)
        glue = body(REACH, "ai::StandLeashMoveVerdict ai::StandLeashJudgeDestination(", "\n}\n")
        self.assertIn("StandLeashEndRinged(ai, x, y, z, &rings)", glue)
        self.assertIn("f.endPointRinged = true;", glue)
        self.assertNotIn("verdict.move != StandLeashMove::Allow", glue)   # the ring read is no longer only for a held move
        ringed = body(REACH, "bool ai::StandLeashEndRinged(PlayerbotAI* ai, float x, float y, float z, std::vector<StandLeashRingUnit>* rings)")
        self.assertIn("*rings = units;", ringed)   # the clamp needs the rings the read can place

    def test_the_ring_list_outlives_the_judge_call(self):
        # Codex r20 high: the glue kept the ring vector inside the read's block and stored its data() in the facts, so the judge read
        # freed storage for any ringed destination. The judge now takes the vector itself (bound for the whole call), and the glue's
        # vector is declared before the read's block and never hands out a pointer.
        glue = body(REACH, "ai::StandLeashMoveVerdict ai::StandLeashJudgeDestination(", "\n}\n")
        self.assertLess(glue.index("std::vector<StandLeashRingUnit> rings;"), glue.index("if (source != StandLeashSource::Hazard"))
        self.assertIn("StandLeashMoveVerdict const v = StandLeashJudgeMove(leash, f, rings);", glue)
        self.assertNotIn("rings.data()", glue)
        self.assertIn("inline StandLeashMoveVerdict StandLeashJudgeMove(StandPullLeash const& l, StandLeashMoveFacts const& f,\n        std::vector<StandLeashRingUnit> const& rings)", POLICY)
        self.assertIn("withRings.rings = rings.data();", POLICY)
        self.assertIn("return StandLeashJudgeMove(l, withRings);", POLICY)   # the overload is the call; no pointer escapes the call

    def test_the_projected_edge_point_is_asked_against_the_rings(self):
        # Codex r20 high: the stand's projected edge point was only asked against the rings when the requested end point was itself
        # ringed. A clear destination 18 yd out projected to 5 yd, inside a ring 8 yd out that the destination was clear of. The
        # projection is asked for every destination: no walk ends inside a ring, and no point that satisfies both is invented.
        fn = body(POLICY, "inline StandLeashMoveVerdict StandLeashJudgeMove(")
        self.assertNotIn("if (f.endPointRinged && StandLeashInRing", fn)
        self.assertIn("if (StandLeashInRing(v.x, v.y, f.rings, f.ringCount))\n            return hold();", fn)
        # the rings are read for every destination, not only a ringed one
        glue = body(REACH, "ai::StandLeashMoveVerdict ai::StandLeashJudgeDestination(", "\n}\n")
        self.assertNotIn("if (StandLeashEndRinged(ai, x, y, z, &rings))\n        {\n            f.rings", glue)
        self.assertLess(glue.index("if (ai::StandLeashEndRinged(ai, x, y, z, &rings))"),
                        glue.index("StandLeashJudgeMove(leash, f, rings)"))

    def test_a_substituted_edge_point_is_asked_the_snapshot_check(self):
        # Codex r21 high: the clamp knows only the rings of the nearby read, and the end point's own verdict came from the snapshot-aware
        # check too, which knows rings that list lacks. The projected point went out after the local check alone, so a walk could be
        # shortened onto a ring the snapshot knew (an already-engaged source stops no dispatch: the route guard only reads idle packs).
        glue = body(REACH, "ai::StandLeashMoveVerdict ai::StandLeashJudgeDestination(", "\n}\n")
        check = glue.index("if (v.move == StandLeashMove::ToEdge && ai::StandLeashEndRinged(ai, v.x, v.y, v.z))")
        self.assertLess(check, glue.index("return v;"))
        self.assertIn("held.move = StandLeashMove::Hold;", glue[check:])
        ringed = body(REACH, "bool ai::StandLeashEndRinged(PlayerbotAI* ai, float x, float y, float z, std::vector<StandLeashRingUnit>* rings)")
        self.assertIn("PossibleTriggersValue::EndPointRinged(ai, x, y, z, nullptr, false)", ringed)   # the snapshot-aware half

    def test_the_follow_edge_rule_asks_the_formation_slot(self):
        # Codex r21 high: a follow walks to its formation slot (the target's near point), but the edge rule and the supervision asked the
        # followed unit's own position: a leader standing inside the stand passed its follower a slot past the edge with both checks clear.
        follow = body(self.MOVE, "bool MovementAction::Follow(Unit* target, float distance, float angle)", "\n}\n")
        slot = follow.index("StandLeashFollowDestination(target, bot, distance, angle, slotX, slotY, slotZ)")
        judge = follow.index("StandLeashJudgeDestination(ai, bot, StandLeashSource::Follow, slotX, slotY, slotZ)")
        self.assertLess(slot, judge)   # the slot is known before it is judged
        self.assertLess(judge, follow.index("return MoveTo(bot->GetMapId(), followVerdict.x"))
        self.assertNotIn("StandLeashSource::Follow,\n            target->GetPositionX()", follow)
        sup = body(REACH, "void ai::StandLeashRouteSupervise(PlayerbotAI* ai, Player* bot)")
        self.assertLess(sup.index("StandLeashSplineEnd(bot, endX, endY, endZ)"),
                        sup.index("StandLeashJudgeDestination(ai, bot, StandLeashSource::Follow,"))
        self.assertIn("hasEnd ? endX : generated->GetPositionX()", sup)   # a finished spline has no end: the target answers then
        helper = body(REACH, "static bool StandLeashSplineEnd(Player* bot, float& x, float& y, float& z)", "\n}\n")
        self.assertIn("if (!bot || bot->movespline->Finalized())", helper)
        self.assertIn("spline.getPoint(last)", helper)

    def test_native_movement_is_gated_on_the_route_it_walks(self):
        # Codex r19 high: the gate and the supervision asked a path to the TARGET. A follow walks to its formation slot and a chase to
        # its offset; the gate takes that end point, and after a replan the supervision reads the spline the generator launched.
        follow = body(self.MOVE, "bool MovementAction::Follow(Unit* target, float distance, float angle)", "\n}\n")
        self.assertIn("StandLeashFollowDestination(target, bot, distance, angle, slotX, slotY, slotZ)", follow)
        slot = body(self.MOVE, "static void StandLeashFollowDestination(", "\n}\n")
        self.assertIn("target->GetNearPoint(bot, x, y, z, distance, target->ToAbsoluteAngle(tAngle));", slot)
        self.assertIn("chaseAngle.IsAngleOkay(curAngle)", slot)   # the core's own angle choice
        self.assertIn("target->GetRelativeAngle(bot)", slot)
        sup = body(REACH, "void ai::StandLeashRouteSupervise(PlayerbotAI* ai, Player* bot)")
        self.assertIn("StandLeashLaunchedSplineHeld(ai, bot,", sup)
        self.assertNotIn("StandLeashCoreChaseHeld(ai, bot, generated)", sup)
        self.assertIn("generator == FOLLOW_MOTION_TYPE ? StandLeashSource::Follow : StandLeashSource::HostileReach", sup)

    def test_emergency_release_frees_only_the_tank(self):
        # Maraudon orange step 286: members keep the stand-edge leash when the tank hold is lifted by an emergency.
        leash = body(RUN_POLICY, "TB_RUN_FN ai::StandPullLeash StandLeashFor(const Run& r)")
        self.assertIn("bool const holdReleased = r.standHoldReleased && r.standHoldStep == r.standLeashStep;", leash)
        self.assertIn("routineRelease || fightBackSplit || ((r.standLeashRoamMs > 0 || r.standLeashReleased) && !tankFreedByEmergency)", leash)
        self.assertIn("LosPullKeepsHold(r);", leash)
        # dmn-full2b: only a fight-back row past the roam edge is split off the leash by an emergency release
        self.assertIn("bool const fightBackSplit = tankFreedByEmergency && r.standLeashRoamMs > 0 && leashRow &&", leash)
        self.assertIn("bool const tankFreedByEmergency = holdReleased && r.standHoldEmergency;", leash)
        tick = body(RUN_POLICY, "inline void StandLeashTick(Run& r, const Facts& f, std::uint32_t dt)")
        self.assertIn("!(r.standHoldReleased && r.standHoldEmergency && r.standHoldStep == r.standLeashStep)", tick)

    def test_ledge_step_spline_is_recorded_for_the_patrol_recheck(self):
        # Codex r14 medium
        fn = body(self.MOVE, "bool MovementAction::StepDownOffLedge(Unit* target)", "\n}\n")
        launch = fn.index("init.Launch();")
        self.assertIn("if (ai::StandLeashRouteGuardOn(ai, bot, leashSource))\n        ai::StandLeashRouteRemember(bot, leashSource);", fn[launch:launch + 600])

    def test_host_walk_backs_take_the_idle_pack_guard(self):
        # Codex r15 high 1: the leash's and the tether's walk backs are guarded walks.
        for start in ("bool SuperviseStandLeash(Player* bot, PlayerbotAI* ai)", "void SuperviseFightTether(Player* bot, PlayerbotAI* ai, bool leashWalked)"):
            fn = body(ORDERS, start, "\n}\n")
            veto = fn.index("ai::StandLeashWalkBackVetoed(ai, bot, wx, wy, wz)")
            self.assertLess(veto, fn.index("MovePointCompat("))
            remember = fn.index("ai::StandLeashWalkBackRemember(ai, bot)")
            self.assertLess(fn.index("MovePointCompat(", veto), remember)
            # Codex r18: the launched route is read first (a failing one holds the member in place), and only then is the walk recorded
            self.assertLess(remember, fn.index("RecordGuardedPartyWalk(bot, wx, wy, wz);", remember))
            self.assertIn("if (!ai::StandLeashWalkBackRemember(ai, bot))", fn)
        glue = body(REACH, "bool ai::StandLeashWalkBackVetoed(PlayerbotAI* ai, Player* bot, float x, float y, float z)", "\n}\n")
        self.assertIn("from.GetPathTo(to, bot)", glue)
        self.assertIn("StandLeashRouteVetoed(ai, bot, StandLeashSource::LeashWalk, route)", glue)

    def test_paused_point_move_keeps_its_guard_record(self):
        # Codex r15 high 2: a rooted / casting member's point generator resumes with a new spline: the record outlives the finalized one.
        sup = body(REACH, "void ai::StandLeashRouteSupervise(PlayerbotAI* ai, Player* bot)")
        self.assertIn("GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE;", sup)
        self.assertIn("bot->movespline->Finalized() || WorldTimer::getMSTime() - it->second.checkedMs < kStandLeashRouteRecheckMs", sup)
        self.assertIn("return moveAlive ? StandLeashRouteCheck::Keep : StandLeashRouteCheck::Forget;", POLICY)

    def test_single_point_walks_are_recorded_like_splines(self):
        # Codex r16 medium: both successful launches of a single-point walk are recorded for the supervision.
        dispatch = body(self.MOVE, "bool MovementAction::DispatchMovement(", "\n}\n")
        single = dispatch[dispatch.index("if (singlePointMove)\n    {"):dispatch.index("bool const hazardRewrote")]
        self.assertEqual(single.count("ai::StandLeashRouteRemember(bot, exactRoute ? ai::StandLeashSource::Hazard : leashSource);"), 2)
        self.assertLess(single.index("mm.MovePoint("), single.index("StandLeashRouteRemember"))
        self.assertLess(single.index("WalkChecked(movePosition"), single.rindex("StandLeashRouteRemember"))

    def test_run_code_branch_carries_no_plan_sql(self):
        # Codex r16 high: dungeon plan rows belong to the dungeon branches (plan/dire_maul_north owns the Dire Maul North plan
        # SQL). A live bundle carries them (live/plans-all) while the run-code work owns none of its own, so every Dire Maul
        # North plan migration the tree carries is one the plan side registered in forever/sql/README.md.
        readme = (ROOT / "forever/sql/README.md").read_text()
        for path in sorted((ROOT / "forever/sql/world").glob("2026_12_*dire_maul_north*")):
            self.assertIn(path.name, readme, path.name + " is plan-row SQL the run-code work does not own")

    def test_only_emergency_releases_keep_the_members_and_a_partial_read_never_latches(self):
        # Codex r17: the hold's cause is recorded; the timeout and the distance are routine.
        hold = body(RUN_POLICY, "inline void StandTankHoldTick(", "\n}\n") if "inline void StandTankHoldTick(" in RUN_POLICY else RUN_POLICY
        em = hold.index("bool const emergency = !why.empty();")
        self.assertLess(em, hold.index('why = "the fight has run "'))
        self.assertLess(hold.index('why = "the tank is " + Num(away)'), hold.index("r.standHoldEmergency = emergency;"))
        away = body(RUN_POLICY, "inline void StandLeashAwayTick(Run& r, const Facts& f, std::uint32_t dt)")
        self.assertIn("if (f.engagedRead && (!haveEngaged || allSettled))", away)
        self.assertIn("if (f.engagedRead && haveEngaged && allSettled && !r.standLeashArrived)", away)

    def test_ringed_pack_intercept_and_member_ring_clear(self):
        # Maraudon orange step 286: the tank meets a keep-out-row pack in front of the stand; leashed members keep keep-out + 2 yd.
        hold = body(RUN_POLICY, "inline void StandTankHoldTick(Run& r, const Facts& f, std::uint32_t dt)")
        self.assertIn("StandHoldTargetPoint(r, f, *st, hx, hy, hz);", hold)
        self.assertIn("r.standHoldWalkOrder = WalkOrder(f.carrier, hx, hy, hz);", hold)
        self.assertIn("if (holdAway <= kHoldReturnYd)", hold)
        pick = body(RUN_POLICY, "inline bool StandHoldTargetPoint(Run& r, const Facts& f, const PlanStep& st, float& x, float& y, float& z)")
        self.assertIn("ai::FindCreatureAuraKeepout(r.plan->map, u.entry)", pick)
        self.assertIn("ai::StandHoldInterceptPoint(", pick)
        self.assertIn("r.standHoldInterceptOn = true;", pick)
        pol = (ROOT / "ai/playerbot/policy/combat/StandPullLeashPolicy.h").read_text()
        self.assertIn("constexpr float kStandLeashRingClearYd = 2.0f;", pol)
        self.assertIn("constexpr float kStandHoldInterceptYd = 10.0f;", pol)
        glue = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.cpp").read_text()
        end = body(glue, "bool ai::StandLeashEndRinged(PlayerbotAI* ai, float x, float y, float z, std::vector<StandLeashRingUnit>* rings)")
        self.assertIn("PossibleTriggersValue::EndPointRinged(ai, x, y, z, nullptr, false)", end)
        self.assertIn("StandLeashInRing(x, y, units)", end)
        # every leash ring check goes through it (the reach verdict, the destination's end point, the point substituted for it)
        self.assertEqual(glue.count("ai::StandLeashEndRinged(ai,"), 3)
        step = body(glue, "bool ai::StandLeashRingStepOut(PlayerbotAI* ai, Player* bot, float& wx, float& wy, float& wz)")
        self.assertIn("StandLeashFacts(ai, bot, ai::StandLeashSource::PointMove, leash, facts)", step)
        self.assertIn("StandLeashIdlePacksOf(ai, bot, idle)", step)
        self.assertIn("StandLeashRingStepOutPoint(", step)
        orders = (ROOT / "forever/src/host/TbOrders.cpp").read_text()
        sup = body(orders, "bool SuperviseStandLeash(Player* bot, PlayerbotAI* ai)")
        self.assertLess(sup.index("ai::StandLeashRingStepOut(ai, bot, wx, wy, wz)"), sup.index("ai::StandPullLeashSupervise(ai, bot, wx, wy, wz)"))
        walk = body(orders, "bool PartyWalkAllowed(PlayerbotAI* ai, float wx, float wy, float wz)")
        self.assertIn("leashed ? ai::StandLeashEndRinged(ai, wx, wy, wz) : ai::StandLeashEndKeepout(ai, wx, wy, wz)", walk)

    def test_the_ring_clear_margin_is_the_stand_pulls(self):
        # The +2 yd clear radius answers the pack whose auras overlap the stand; a walk of a member no stand pull holds keeps the
        # row's own radius (a refusal outside a pull cost the tether its walk for no aura at the point).
        walk = body(ORDERS, "bool PartyWalkAllowed(PlayerbotAI* ai, float wx, float wy, float wz)")
        self.assertIn("bool const leashed = ai::StandLeashHoldsMember(ai, bot);", walk)
        self.assertIn(": ai::StandLeashEndKeepout(ai, wx, wy, wz)", walk)
        keep = body(REACH, "bool ai::StandLeashEndKeepout(PlayerbotAI* ai, float x, float y, float z)", "\n}\n")
        self.assertIn("PossibleTriggersValue::EndPointRinged(ai, x, y, z, nullptr, false)", keep)
        self.assertNotIn("StandLeashInRing", keep)                      # the clear radius is not this check
        tether = body(REACH, "bool ai::FightTetherSupervise(")
        self.assertIn("ai::StandLeashEndKeepout(ai, wx, wy, wz)", tether)
        self.assertNotIn("ai::StandLeashEndRinged(ai, wx, wy, wz)", tether)

    def test_the_ring_step_out_point_needs_the_mesh_and_sight(self):
        # The step-out pushes answer a 2D point; the member walks to it, so every candidate the search would take must stand on the
        # loaded mesh, on a floor near its own height, and in its sight. The search is handed the member's read and asks it of each
        # heading, so a point that fails is passed over for another instead of leaving the member in the aura.
        step = body(REACH, "bool ai::StandLeashRingStepOut(PlayerbotAI* ai, Player* bot, float& wx, float& wy, float& wz)", "\n}\n")
        self.assertIn("point.isMmapLoaded(bot->GetInstanceId())", step)
        self.assertIn("std::fabs(groundZ - bot->GetPositionZ()) > kStandLeashStepOutDropYd", step)
        self.assertIn("IsInLineOfSightCompat(bot->GetMap()", step)
        self.assertIn("z = groundZ;", step)                              # the read reports the floor it found
        self.assertIn("units, idle, walkable, ox, oy, outZ)", step)
        self.assertIn("wz = outZ;", step)                                # the walk goes to the floor the read found
        self.assertTrue(step[step.index("groundZ"):].count("return false;") >= 3)
        take = body(POLICY, "inline bool StandLeashRingStepOutPoint(", "\n    }\n")
        self.assertIn("return walk(px, py, pz);", take)                  # the read is the last test of every candidate
        self.assertIn("if (!takeable(qx, qy, qz))", take)                # ... and it is asked on every heading
        self.assertIn("takeable(px, py, pz)", take)                      # ... not only on the pushed-out point

    def test_the_ring_step_out_search_is_throttled_before_it_runs(self):
        # The search can make 16 headings x 40 steps of mmap-height and line-of-sight reads; with no walkable landing a member would
        # run it every tick. The step clock is read and stamped before the search, so an attempt (found or not) is made at most once
        # per kStandPullWalkBackMs.
        step = body(REACH, "bool ai::StandLeashRingStepOut(PlayerbotAI* ai, Player* bot, float& wx, float& wy, float& wz)", "\n}\n")
        search = step.index("StandLeashRingStepOutPoint(")
        self.assertLess(step.index("now - last->second < kStandPullWalkBackMs"), search)
        self.assertLess(step.index("lastStep[key] = now;"), search)      # every attempt stamps, not only a found point
        self.assertLess(search, step.index("wx = ox;"))
        self.assertEqual(step.count("lastStep[key] = now;"), 1)

    def test_guarded_follow_walks_to_the_formation_slot(self):
        # The native follow is refused while a pack sits on its line; the walk that takes its place went to the point on the member's
        # side of the target, so a member already within the follow distance on the wrong side never took its slot and still read as
        # arrived. It walks to the slot now, and a refused route is a hold.
        follow = body(self.MOVE, "bool MovementAction::Follow(Unit* target, float distance, float angle)", "\n}\n")
        gate = follow.index("StandLeashCoreChaseHeld(ai, bot, slotX, slotY, slotZ)")
        self.assertIn("return StandLeashGuardedFollow(slotX, slotY, slotZ);", follow[gate:])
        self.assertNotIn("StandLeashGuardedChase(target, distance, StandLeashSource::Follow)", follow)
        fn = body(self.MOVE, "bool MovementAction::StandLeashGuardedFollow(float slotX, float slotY, float slotZ)", "\n}\n")
        self.assertIn("bot->GetPositionX() - slotX", fn)                # arrival is measured at the slot
        self.assertIn("kStandLeashFollowSlotYd", fn)
        self.assertIn("LeashSourceScope const leashScope(*this, StandLeashSource::Follow);", fn)
        self.assertIn("false, false, false, false, nullptr, true);", fn)      # the guarded route
        self.assertLess(fn.index("CHASE_MOTION_TYPE"), fn.index("MoveTo(bot->GetMapId()"))
        self.assertNotIn("return moved;", fn)                           # a refused route holds the member
        self.assertLess(fn.index("bool const moved ="), fn.index("return true; // the slot is this member's goal"))

    def test_launched_walk_back_route_is_read_before_it_is_trusted_and_the_ordered_target_is_no_ring(self):
        # Codex r18 high 1 and 2.
        rem = body(REACH, "bool ai::StandLeashWalkBackRemember(PlayerbotAI* ai, Player* bot)")
        self.assertIn("StandLeashLaunchedSplineHeld(ai, bot, StandLeashSource::LeashWalk)", rem)
        self.assertLess(rem.index("StandLeashRouteRemember(bot, StandLeashSource::LeashWalk);"), rem.index("StandLeashLaunchedSplineHeld("))
        self.assertIn("mm.MoveIdle();", rem)                                      # a failing route holds the member in place
        self.assertIn("return false;", rem[rem.index("MoveIdle"):])
        units = body(REACH, "static void StandLeashRingUnitsOf(PlayerbotAI* ai, std::vector<ai::StandLeashRingUnit>& out)")
        self.assertIn('GetValue<ObjectGuid>("explicit attack target")', units)
        self.assertIn("unit->GetGUID() == explicitTarget", units)

    def test_a_paused_run_ends_the_stand_leash_with_its_fight(self):
        # r4 review high 1: the policy tick does not run while paused, so nothing ended the kept leash. The paused branch reads the
        # lead bot and the party's combat and ends it exactly where the running tick would, before any pause watcher.
        tick = body(RUN, "void TickRun(RunRec& rec, uint32 nowMs)")
        paused = tick[tick.index("// ---- paused: only the pauses that end by themselves are watched ----"):]
        call = paused.index("DungeonRun::StandLeashPausedTick(")
        self.assertLess(paused.index("h3::ReleaseLosPullHold(rec.runId);"), call)
        self.assertLess(call, paused.index("run.leadOffMapPaused"))
        self.assertIn("lead && lead->IsInWorld() && !lead->IsBeingTeleported()", paused[:call])
        self.assertIn("PartyInCombat(rec), dt);", paused[call:call + 400])
        end = body(RUN_POLICY, "TB_RUN_FN void StandLeashPausedTick(", "\n}\n")
        self.assertIn("if (r.standLeashStep != r.step || !leadAlive)", end)
        self.assertIn("if (r.standLeashFought)", end)
        self.assertIn("drop(); // the fight it was armed for is over", end)
        self.assertIn("r.standLeashWaitMs > kPullNoFightMs", end)
        # ... and the paused run itself still reads the leash while it stands (StandLeashFor): that is what the paused tick ends.
        self.assertIn("(r.state != State::Running && r.state != State::Paused)",
                      body(RUN_POLICY, "TB_RUN_FN ai::StandPullLeash StandLeashFor("))

    def test_a_queued_stall_is_decided_on_the_ticks_refreshed_evidence(self):
        # r4 review high 3: the queue no longer pauses; the run's own tick decides the report after the policy refreshed the leash's
        # clocks with that tick's damage and engaged units.
        drain = body(RUN, "void DrainStandPullHoldNotes()")
        self.assertNotIn("DungeonRun::Pause", drain)
        self.assertIn("rec->standHoldStall.read = true;", drain)
        self.assertIn("rec->standHoldStall.step = rec->run.step;", drain)
        self.assertIn("rec->standHoldStall.stepPass = rec->run.stepPass;", drain)
        tick = body(RUN, "void TickRun(RunRec& rec, uint32 nowMs)")
        call = tick.index("if (ActOnStandPullHoldStall(rec, facts))")
        self.assertLess(tick.index("DungeonRun::Tick(run, facts, dt)"), call)
        self.assertLess(tick.index("DecisionCaptureService::Instance().AfterTick(captureKey, run, order);"), call)
        self.assertIn("Observe(rec, nowMs, &facts);", tick[call:call + 200])
        act = body(RUN, "bool ActOnStandPullHoldStall(RunRec& rec, DungeonRun::Facts const& facts)")
        self.assertLess(act.index("!facts.anyInCombat"), act.index("DungeonRun::StandLeashFor(run)"))
        self.assertIn("report.step != run.step || report.stepPass != run.stepPass", act)
        self.assertIn("ai::StandPullHoldStallStill(leash, true, tank->IsWithinMeleeRange(target), true)", act)
        self.assertLess(act.index("ObjectAccessor::GetUnit("), act.index("StandPullHoldStallStill("))
        self.assertIn("DungeonRun::Pause(run,", act)
        # The report names the unit the reach held, and the policy's re-read is the stall's own conditions on the tick's numbers.
        tank = body(REACH, "bool StandPullTankHeld(", "\n}\n")
        self.assertIn("TortoiseBots::run::NoteStandPullHold(bot, target, blocker);", tank)
        still = body(POLICY, "inline bool StandPullHoldStallStill(", "\n    }\n")
        self.assertIn("l.giveUpMs < kStandPullTankGiveUpMs", still)
        self.assertIn("if (!targetAlive || tankReaches || !packStill)", still)

    def test_a_departing_patrol_leaves_no_stale_pause(self):
        # The report carries the idle unit that held the walk, and the deciding tick reads it again: its own state and the unit's
        # coverage are current, so a patrol that walked off pauses nothing.
        act = body(RUN, "bool ActOnStandPullHoldStall(RunRec& rec, DungeonRun::Facts const& facts)")
        self.assertIn("StandPullBlockerStill(tank, report.blocker, target)", act)
        blocker = body(RUN, "bool StandPullBlockerStill(")
        self.assertIn("ObjectAccessor::GetUnit(*tank, blockerGuid)", blocker)
        self.assertIn("HasReactState(REACT_AGGRESSIVE)", blocker)
        self.assertIn("StandLeashUnitIsIdle(", blocker)
        self.assertIn("AggroWakeRangeYd(", blocker)
        self.assertIn("StandPullHoldPackStill(qualifies, fromBlocker, wake, tank->GetMeleeRange(target))", blocker)
        still = body(POLICY, "inline bool StandPullHoldPackStill(", "\n    }\n")
        self.assertIn("packQualifies", still)
        self.assertIn("targetFromPackYd <= wakeYd + margin", still)
        self.assertIn("void NoteStandPullHold(Player* tank, Unit* target, ObjectGuid const& blocker);", PLAN_H)

    def test_a_player_order_executes_under_the_leash(self):
        # Player control first: the reach read and the chase supervision let an explicit player/GM order through, while the party's
        # own reaches keep the leash. The run's own orders carry its automated mark, so they do not win.
        verdict = body(REACH, "int ai::StandPullLeashVerdict(", "\n}\n")
        self.assertIn("if (StandPullPlayerOrdered(ai, target))", verdict)
        self.assertLess(verdict.index("StandPullPlayerOrdered(ai, target)"), verdict.index("StandChaseVetoHeld"))
        sup = body(REACH, "bool ai::StandPullLeashSupervise(")
        self.assertIn("if (StandPullPlayerOrdered(ai, chased))", sup)
        self.assertIn("!StandPullPlayerOrdered(ai, chased)", sup)
        self.assertIn("if (target && StandPullPlayerOrdered(ai, target))", sup)
        order = body(REACH, "bool ai::StandPullPlayerOrdered(PlayerbotAI* ai, ObjectGuid const& target)")
        self.assertIn('GetValue<ObjectGuid>("explicit attack target")', order)
        self.assertIn('GetValue<ObjectGuid>("automated attack target")', order)
        self.assertIn("ai::StandPullPlayerOrder(", order)
        rule = body(POLICY, "inline bool StandPullPlayerOrder(", "\n    }\n")
        self.assertIn("explicitTarget == target && explicitTarget != automatedTarget", rule)
        # The run's own attack orders carry its mark (the command commit clears it first), so only a player's/GM's order is exempt.
        self.assertIn("MarkRunAttackTarget(ai, o.fromRun, unit);", ORDERS)
        # The run's kill_first focus orders commit the same explicit target through `attack rti target`; they mark it too, or a
        # focused bot counts as a player order and escapes the tank hold, walk-back and chase veto.
        focusStart = ORDERS.index('if (o.verb == "focus")')
        focus = ORDERS[focusStart:ORDERS.index('if (o.verb == "rest")', focusStart)]
        self.assertIn("MarkRunAttackTarget(ai, o.fromRun, o.unit);", focus)
        self.assertLess(focus.index('act("attack rti target"'),
                        focus.index("MarkRunAttackTarget(ai, o.fromRun, o.unit);"))
        mark = body(ORDERS, "void MarkRunAttackTarget(")
        self.assertIn('GetValue<ObjectGuid>("automated attack target")', mark)
        self.assertIn("mark->Set(unit);", mark)

    def test_player_order_carries_through_chase_and_route_supervision(self):
        # Player control first: a player's attack order on a unit across an idle pack must walk and chase as if no leash held,
        # while the run's own order keeps the leash (its automated mark makes the two orders distinguishable).
        reach = self.MOVE = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
        header = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.h").read_text()
        reach_h = body(header, "bool Execute(Event& event) override", "MoveIntoRange(Unit* target, float distance)")
        self.assertIn("StandPullPlayerOrdered(ai, target->GetGUID())", reach_h)
        self.assertIn("LeashOrderScope const leashOrderScope(*this, orderedTarget);", reach_h)
        self.assertLess(reach_h.index("LeashOrderScope const leashOrderScope"), reach_h.index("StepDownOffLedge(target)"))
        self.assertLess(reach_h.index("LeashOrderScope const leashOrderScope"), reach_h.index("MoveIntoRange(target, chaseDist)"))
        # ChaseTo carries the target identity: the core chase is not gated or rewritten for the player's ordered unit.
        chase = body(reach, "bool MovementAction::ChaseTo(WorldObject* obj, float distance, float angle)", "\n}\n")
        self.assertIn("StandPullPlayerOrdered(ai, orderedUnit->GetGUID())", chase)
        self.assertIn("LeashOrderScope const leashOrderScope(*this, orderedTarget);", chase)
        self.assertIn("!playerOrdered && ai::StandLeashCoreChaseHeld(ai, bot, chaseX, chaseY, chaseZ)", chase)
        # MoveTo2 hands every move the served target: the policy answers Allow, and the route guard is off for it.
        move = body(reach, "bool MovementAction::MoveTo2(const WorldPosition& endPosRequested,", "\n}\n")
        self.assertIn("bool const playerOrdered = ai::StandPullPlayerOrdered(ai, leashOrderedTarget);", move)
        self.assertIn("StandLeashJudgeDestination(ai, bot, leashRow, endPos.getX(), endPos.getY(), endPos.getZ(), leashOrderedTarget)", move)
        self.assertIn("if (playerOrdered)\n        supportWalkRouteGuard = false;\n    else\n        supportWalkRouteGuard = supportWalkRouteGuard || ai::StandLeashRouteGuardOn(ai, bot, leashRow);", move)
        # Launches forget the guarded point-move record the player's move replaced, so supervision does not judge it later.
        dispatch = body(reach, "bool MovementAction::DispatchMovement(", "\n}\n")
        self.assertIn("if (ai::StandPullPlayerOrdered(ai, leashOrderedTarget))\n                ai::StandLeashRouteForget(bot);", dispatch)
        self.assertIn("if (ai::StandPullPlayerOrdered(ai, leashOrderedTarget))\n        ai::StandLeashRouteForget(bot);", dispatch)
        forget = body(REACH, "void ai::StandLeashRouteForget(Player* bot)")
        self.assertIn("StandLeashRoutes().erase(TortoiseBots::guid::Key(bot->GetGUID()))", forget)
        # Route supervision clears the chase only for the run's chase: a player-ordered core chase is left running.
        sup = body(REACH, "void ai::StandLeashRouteSupervise(PlayerbotAI* ai, Player* bot)")
        ordered = sup.index("if (generator == CHASE_MOTION_TYPE && generated && StandPullPlayerOrdered(ai, generated))")
        self.assertIn("StandLeashRouteForget(bot);", sup[ordered:ordered + 250])
        self.assertLess(ordered, sup.index("StandLeashLaunchedSplineHeld("))
        # The policy itself exempts the route and destination of that move.
        self.assertIn("f.playerOrdered = !servedTarget.IsEmpty() && ai::StandPullPlayerOrdered(ai, servedTarget);",
                      body(REACH, "bool StandLeashFacts(PlayerbotAI* ai, Player* bot, ai::StandLeashSource source, ai::StandPullLeash& leash,"))
        self.assertIn("f.playerOrdered", body(POLICY, "inline bool StandLeashRouteHeld(", "\n    }\n"))
        self.assertIn("f.playerOrdered", body(POLICY, "inline StandLeashMoveVerdict StandLeashJudgeMove("))

    def test_a_release_ends_the_melee_chase_already_under_way(self):
        # r4 review high 2: the release's hold is asked for a new reach only. The supervision reads the chase itself, before any
        # walk-back, and ends it where a new walk would be held; every other suspension frees the member.
        sup = body(REACH, "bool ai::StandPullLeashSupervise(")
        call = sup.index("ai::StandPullReleaseChaseHeld(leash, reach.tankFighting, reach.melee,")
        self.assertLess(sup.index('GetValue<Unit*>("current target")'), call)
        self.assertLess(call, sup.index("StandPullLeashWalkBack(leash, facts, wx, wy, wz)"))
        chase = sup[call:sup.index("StandPullLeashWalkBack(leash, facts, wx, wy, wz)")]
        self.assertIn("mm.Clear();", chase)
        self.assertIn("mm.MoveIdle();", chase)
        self.assertIn("return false;", chase)
        self.assertIn("StandPullTargetNearIdlePackRead(ai, bot, chased, sPlayerbotAIConfig.meleeDistance)", chase)
        held = body(POLICY, "inline bool StandPullReleaseChaseHeld(", "\n    }\n")
        self.assertIn("l.membersSuspended && l.suspendedByRelease", held)
        self.assertIn("melee && targetNearIdlePack", held)


if __name__ == "__main__":
    unittest.main()
