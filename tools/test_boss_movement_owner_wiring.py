"""Wiring of the boss movement owner rule (ai/playerbot/BossMovementOwnerPolicy.h).

The order itself is tested in tools/test_boss_movement_owner.cpp; these checks pin that every boss-tactics mover
asks the same owner in its trigger and in its action, that the claims come from the movers' own finders, that the
gather claim survives arrival, that the caster reach asks the owner instead of the bare seat, and that the rule is
off unless one of its movers' keys is on.

Run: python3 -m unittest tools.test_boss_movement_owner_wiring
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SLICE = (ROOT / "forever/src/slice/SliceBossTactics.cpp").read_text()
REACH = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.h").read_text()
STAND_H = (ROOT / "ai/playerbot/BossTacticsStand.h").read_text()
POLICY = (ROOT / "ai/playerbot/BossMovementOwnerPolicy.h").read_text()


def body(text, signature):
    start = text.index(signature)
    return text[start:text.index("\n}\n", start)]


class BossMovementOwnerWiring(unittest.TestCase):
    MOVERS = {
        "bool BossTacticsTankPostTrigger::IsActive()": "BossMover::TankPost",
        "bool BossTacticsTankPostAction::Execute(": "BossMover::TankPost",
        "bool BossTacticsTankPostHealerTrigger::IsActive()": "BossMover::DutyHealer",
        "bool BossTacticsTankPostHealerAction::Execute(": "BossMover::DutyHealer",
        "bool BossTacticsSeekTrigger::IsActive()": "BossMover::Gather",
        "bool BossTacticsSeekAction::isUseful()": "BossMover::Gather",
        "bool BossTacticsSeekAction::Execute(": "BossMover::Gather",
        "bool BossTacticsStandTrigger::IsActive()": "BossMover::Stand",
        "bool BossTacticsStandAction::Execute(": "BossMover::Stand",
        "bool BossTacticsSpreadSlotTrigger::IsActive()": "BossMover::Spread",
        "bool BossTacticsSpreadSlotAction::isUseful()": "BossMover::Spread",
        "bool BossTacticsSpreadSlotAction::Execute(": "BossMover::Spread",
    }

    def test_every_mover_asks_the_owner_in_trigger_and_action(self):
        for signature, mover in self.MOVERS.items():
            with self.subTest(signature):
                self.assertIn("MoverYields(ai,bot,%s)" % mover, body(SLICE, signature))

    def test_the_gather_claim_finds_the_cloud_on_the_grid(self):
        read = body(SLICE, "SeekTask FindBossSeekRead(")
        self.assertIn("BossSeekCloud(ai,bot,row->spellId,", read)
        self.assertNotIn("bot->GetDynObject(", read)

    def test_a_settled_tank_post_hold_gives_the_tick_back(self):
        # Codex final review of 4b60f34b6: the walk guard skips a relaunch only while the spline runs, so a tank on its
        # spot launched a zero-length move every tick and the success ended the turn. Dev returned false on a repeat.
        action = body(SLICE, "bool BossTacticsTankPostAction::Execute(")
        settled = action.index("if (TankPostHoldSettled(task.step,std::sqrt(bot->GetExactDist2dSq(task.x,task.y)))) return false;")
        self.assertLess(settled, action.index("return WalkGuarded(task.x,task.y,task.z,nullptr);"))

    def test_survival_movers_never_yield(self):
        for signature in ("bool BossTacticsFreezeTrigger::IsActive()", "bool BossTacticsFleeTrigger::IsActive()",
                          "bool BossTacticsFleeAction::Execute(", "bool BossTacticsAvoidCastAction::Execute(",
                          "bool BossTacticsStepBehindAction::Execute("):
            with self.subTest(signature):
                self.assertNotIn("MoverYields(", body(SLICE, signature))

    def test_claims_come_from_the_movers_own_finders(self):
        claims = body(SLICE, "BossMoverClaims ReadBossMoverClaims(")
        for read in ("FreezeAuraOnBot(ai,bot,fight)", "FleeRowClaims(ai,bot,fight)", "FindBossCastDanger(ai,bot,fight)",
                     "FindBossFrontDanger(ai,bot,fight)", "FindBossTankPost(ai,bot,fight).valid",
                     "FindTankPostHealDuty(ai,bot).holder", "FindBossSeekRead(ai,bot,true).valid",
                     "FindBossStand(ai,bot)", "KillPickOutOfSeatReach(ai,bot,fight,seat)", "NearestGroupMember(ai,bot,yd)"):
            self.assertIn(read, claims)
        # In the policy's order, so the read can stop at the first claim.
        order = [claims.index(k) for k in ("c.survival=", "c.tankPost=", "c.dutyHealer=", "c.gather=",
                                           "c.killPickReach=", "c.stand=", "c.spread=")]
        self.assertEqual(order, sorted(order))

    def test_flee_claim_keeps_the_triggers_refusals(self):
        flee = body(SLICE, "bool FleeRowClaims(")
        self.assertIn("ActiveFleeRow(ai,bot,fight)", flee)
        self.assertIn("row->mode==TacticMode::ToTank", flee)
        self.assertIn("tank && tank!=bot && tank->IsAlive() && tank->GetMapId()==bot->GetMapId()", flee)
        self.assertIn("FleeClaims(row!=nullptr,toTank,PlayerbotAI::IsTank(bot),tankUsable)", flee)

    def test_the_hold_follows_the_owner(self):
        hold = body(SLICE, "float BossTacticsSeekHoldMultiplier::GetValue(")
        self.assertLess(hold.index("if (OwnershipOn())"), hold.index("return BossSeeking(ai,bot)"))
        self.assertIn("dynamic_cast<BossTacticsStepBehindAction*>(action)", hold)
        self.assertIn("BossMoverHoldsAction(BossMovementOwnerOf(ai,bot),dynamic_cast<MovementAction*>(action)!=nullptr,seek,", hold)
        self.assertIn("bool const targetPick=dynamic_cast<AttackAction*>(action)!=nullptr;", hold)
        self.assertIn("survival,targetPick)?0.0f:1.0f;", hold)

    def test_ground_hazard_escapes_are_never_held(self):
        hold = body(SLICE, "float BossTacticsSeekHoldMultiplier::GetValue(")
        self.assertIn("dynamic_cast<AvoidAoeAction*>(action)", hold)
        self.assertIn("dynamic_cast<FleeFromAreaAction*>(action)", hold)

    def test_a_failed_step_behind_rests_the_front_claim(self):
        step = body(SLICE, "bool BossTacticsStepBehindAction::Execute(")
        park = 'GetValue<time_t>("manual time",kFrontStepFailedPark)'
        self.assertIn(park + "->Set(time(nullptr)+kEscapeRestSec);", step)
        self.assertLess(step.rindex('Note(bot,"behind",boss);return true;'), step.index(park))
        claims = body(SLICE, "BossMoverClaims ReadBossMoverClaims(")
        self.assertIn("EscapeClaims(FindBossFrontDanger(ai,bot,fight)!=nullptr,", claims)
        self.assertIn("EscapeClaims(FindBossCastDanger(ai,bot,fight).caster!=nullptr,", claims)
        self.assertIn('GetValue<time_t>("manual time",kAvoidCastFailedPark)->Get()>time(nullptr)', claims)
        self.assertIn(park + "->Get()>time(nullptr)", claims)

    def test_a_refused_kill_pick_does_not_claim(self):
        pick = body(SLICE, "bool KillPickOutOfSeatReach(")
        self.assertIn("CollectDamagingDynObjHazards(ai,bot,rings,true);", pick)
        self.assertIn("InsideAoeHazard(ring,unit->GetPositionX(),unit->GetPositionY(),unit->GetPositionZ())", pick)
        self.assertIn("bool const targetListed=target && KillFirstListed(fight,target) && !refused(target);", pick)
        self.assertIn("bool const pickPending=pick && pick!=target && !refused(pick);", pick)

    def test_the_gather_claim_survives_arrival(self):
        seek = body(SLICE, "SeekTask FindBossSeekRead(")
        self.assertIn("if (!claimOnly && dist<=row->param) continue;", seek)
        self.assertIn("if (!claimOnly && dist<=radius) continue;", seek)
        self.assertIn("return FindBossSeekRead(ai,bot,false);", body(SLICE, "SeekTask FindBossSeek(PlayerbotAI* ai,Player* bot)"))

    def test_the_spread_claim_has_the_walkers_eligibility(self):
        # #538: the spread walker takes the row's join set (BossSpreadJoinsBot); the claim reads the same predicate, so it
        # never holds a melee bot, a left-out healer or a seeker the walker refuses.
        claims = body(SLICE, "BossMoverClaims ReadBossMoverClaims(")
        self.assertIn("c.spread=BossSpreadSlotApplies(BossSpreadJoinsBot(ai,bot),BossSeeking(ai,bot),", claims)
        self.assertIn("NearestGroupMember(ai,bot,yd)", claims)
        for sig in ("bool BossTacticsSpreadSlotAction::isUseful(", "bool BossTacticsSpreadSlotTrigger::IsActive("):
            self.assertIn("BossSpreadSlotApplies(BossSpreadJoinsBot(ai,bot),BossSeeking(ai,bot),", body(SLICE, sig), sig)

    def test_kill_pick_reach_is_measured_from_the_seat(self):
        pick = body(SLICE, "bool KillPickOutOfSeatReach(")
        self.assertIn("std::hypot(seat.x-unit->GetPositionX(),seat.y-unit->GetPositionY())", pick)
        self.assertIn("FindBossKillFirst(ai,bot,fight)", pick)
        self.assertIn("KillPickReachClaims(seat.valid,targetListed,targetListed?seatTo(target):0.0f,reach) ||", pick)
        self.assertIn("KillPickReachClaims(seat.valid,pickPending,pickPending?seatTo(pick):0.0f,reach)", pick)
        self.assertNotIn("bot->GetDistance", pick)  # never from where the bot stands
        self.assertNotIn("bot->GetExactDist", pick)

    def test_the_caster_reach_asks_the_owner(self):
        spell = REACH[REACH.index("class ReachSpellAction"):]
        spell = spell[:spell.index("\n    };\n")]
        self.assertIn("if (BossSeatVetoesReach(ai, bot))", spell)
        self.assertNotIn("FindBossStand(ai, bot).valid", spell)
        self.assertIn("bool BossSeatVetoesReach(PlayerbotAI* ai, Player* bot);", STAND_H)
        veto = body(SLICE, "bool BossSeatVetoesReach(")
        self.assertIn("if (!seatValid || !OwnershipOn()) return seatValid;", veto)  # rule off: the seat alone
        self.assertIn("SeatVetoesReach(seatValid,BossMovementOwnerOf(ai,bot))", veto)
        # The heal reach keeps the plain seat veto (a walk to a patient is no kill pick), except for a post healer (#537).
        heal = REACH[REACH.index("class ReachPartyMemberToHealAction"):]
        self.assertIn("if (FindBossStand(ai, bot).valid && !BossHealerHeldOnPost(ai, bot))", heal[:heal.index("isUseful")])
        self.assertIn("FindTankPostHealDuty(ai,bot).holder!=nullptr", body(SLICE, "bool BossHealerHeldOnPost("))
        self.assertNotIn("strategy/actions/BossTacticsActions.h", REACH)  # include cycle via ChangeStrategyAction.h

    def test_off_keys_leave_every_mover_unchanged(self):
        on = body(SLICE, "bool OwnershipOn()")
        for key in ("dungeonRunTankPost,", "dungeonRunTankPostHealers", "dungeonRunSeekAura", "dungeonRunBossSpread",
                    "dungeonRunAuraTactics"):
            self.assertIn(key, on)
        owner = body(SLICE, "BossMover BossMovementOwnerOf(PlayerbotAI* ai,Player* bot)\n{")
        self.assertIn("if (!ai || !bot || !OwnershipOn() || !Ready(ai,bot)) return BossMover::None;", owner)
        self.assertIn("return tankPost || tankPostHealers || seekAura || bossSpread || auraTactics;", POLICY)

    def test_owner_is_read_once_per_tick(self):
        owner = body(SLICE, "BossMover BossMovementOwnerOf(PlayerbotAI* ai,Player* bot)\n{")
        self.assertIn("if (!ScanScopeOpen()) return BossMovementOwner(ReadBossMoverClaims(ai,bot));", owner)
        self.assertIn("ownerMemo.Get(ai,bot,scanScopeEpoch,", owner)
        self.assertRegex(SLICE, r"thread_local TickMemo<BossMover> ownerMemo;")

    def test_the_post_grid_search_runs_once_per_tick(self):
        # #727 review: the claim, the trigger and the action each called the 200 yd grid search.
        post = body(SLICE, "BossTankPost FindBossTankPost(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)\n{")
        self.assertIn("static thread_local TickMemo<BossTankPost> memo;", post)
        # Review round 1: reuse only inside the open scan scope, keyed on its epoch (no Unit* across updates).
        self.assertIn("if (!ai || !bot || !ScanScopeOpen()) return FindBossTankPostRead(ai,bot,fight);", post)
        self.assertIn("memo.Get(ai,bot,scanScopeEpoch,[&]{ return FindBossTankPostRead(ai,bot,fight); })", post)
        self.assertNotIn("UpdateTick()", post)
        self.assertIn("if (!cache.depth++) { ++scanScopeEpoch;", SLICE)
        read = body(SLICE, "static BossTankPost FindBossTankPostRead(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)\n{")
        self.assertIn("Cell::VisitGridObjects(bot,searcher,kTankPostSearchYd);", read)
        self.assertEqual(SLICE.count("FindBossTankPostRead(ai,bot,fight)"), 2)  # the memo and the guard only

    def test_the_caster_reach_asks_before_moving(self):
        # #727 review (high): the base Execute stops the spline, steps off a ledge or walks to a friend before
        # MoveIntoRange, so the owner is asked in isUseful and Execute, with the reach's own target.
        spell = REACH[REACH.index("class ReachSpellAction"):]
        spell = spell[:spell.index("\n    };\n")]
        useful = spell[spell.index("bool isUseful() override"):spell.index("bool Execute(Event& event) override")]
        execute = spell[spell.index("bool Execute(Event& event) override"):spell.index("bool MoveIntoRange(")]
        self.assertLess(useful.index("BossOwnerHoldsCasterReach(ai, bot, GetTarget())"), useful.index("ReachTargetAction::isUseful()"))
        self.assertLess(execute.index("BossOwnerHoldsCasterReach(ai, bot, GetTarget())"), execute.index("ReachTargetAction::Execute(event)"))
        hold = body(SLICE, "bool BossOwnerHoldsCasterReach(")
        self.assertIn("if (!ai || !bot || !OwnershipOn()) return false;", hold)  # keys off: the reach as before
        self.assertIn("FindBossKillFirst(ai,bot,fight)==target || KillFirstListed(fight,target)", hold)
        self.assertIn("return CasterReachHeld(owner,targetIsKillPick);", hold)
        self.assertIn("bool BossOwnerHoldsCasterReach(PlayerbotAI* ai, Player* bot, Unit* target);", STAND_H)

    def test_the_heal_reach_asks_before_moving(self):
        heal = REACH[REACH.index("class ReachPartyMemberToHealAction"):]
        heal = heal[:heal.index("\n    };\n")]
        execute = heal[heal.index("bool Execute(Event& event) override"):]
        self.assertLess(execute.index("BossOwnerHoldsHealReach(ai, bot, GetTarget())"), execute.index("ReachTargetAction::Execute(event)"))
        useful = heal[heal.index("virtual bool isUseful() override"):]
        self.assertLess(useful.index("BossOwnerHoldsHealReach(ai, bot, GetTarget())"), useful.index("ReachTargetAction::isUseful()"))
        hold = body(SLICE, "bool BossOwnerHoldsHealReach(")
        self.assertIn("if (!ai || !bot || !OwnershipOn()) return false;", hold)
        self.assertIn("target==duty.holder || (duty.unit && target==duty.unit)", hold)
        self.assertIn("return HealReachHeld(owner,targetIsDutyFocus);", hold)

    def test_a_refused_avoid_cast_rests_its_claim(self):
        avoid = body(SLICE, "bool BossTacticsAvoidCastAction::Execute(")
        park = 'GetValue<time_t>("manual time",kAvoidCastFailedPark)->Set(time(nullptr)+kEscapeRestSec);'
        self.assertIn("if (move.Busy()) return false;", avoid)
        self.assertIn(park, avoid)
        self.assertLess(avoid.index("if (move.Busy()) return false;"), avoid.index(park))

    def test_the_melee_reach_asks_before_moving(self):
        # Extra review of 17a75960e: AttackAction::Attack runs "reach melee" directly, past the multipliers.
        melee = REACH[REACH.index("class ReachMeleeAction"):]
        melee = melee[:melee.index("\n    };\n")]
        execute = melee[melee.index("bool Execute(Event& event) override"):]
        self.assertLess(execute.index("BossOwnerHoldsMeleeReach(ai, bot, GetTarget())"), execute.index("ReachTargetAction::Execute(event)"))
        useful = melee[melee.index("bool isUseful() override"):]
        self.assertLess(useful.index("BossOwnerHoldsMeleeReach(ai, bot, target)"), useful.index("ReachTargetAction::isUseful()"))
        hold = body(SLICE, "bool BossOwnerHoldsMeleeReach(")
        self.assertIn("if (!ai || !bot || !OwnershipOn()) return false;", hold)
        self.assertIn("return MeleeReachHeld(owner,targetIsKillPick);", hold)
        # The post tank and the seated bot keep the melee reach (#727 extra review of 664ed4c74: a melee seat is not a
        # melee spot; behaviour in tools/test_boss_movement_owner.cpp ASeatedMeleeStillClosesIn).
        self.assertIn("if (owner == BossMover::TankPost || owner == BossMover::Stand)\n            return false;", POLICY)

    def test_every_direct_reach_call_lands_on_a_guarded_reach(self):
        # The engine's multipliers do not run for DoSpecificAction; every direct call into a reach must be one whose
        # class asks the owner itself. "reach pull" is the tank's pre-pull (tanks never gather or take caster seats).
        import re
        guarded = {"reach spell", "reach melee"}
        allowed = guarded | {"reach pull"}
        found = []
        for path in list(ROOT.glob("ai/**/*.cpp")) + list(ROOT.glob("ai/**/*.h")) + list(ROOT.glob("forever/src/**/*.cpp")):
            text = path.read_text(errors="ignore")
            for call in re.findall(r"DoSpecificAction\(([^;]*?),", text):
                for name in re.findall(r'"(reach[^"]*)"', call, re.I):
                    found.append((path.name, name.lower()))
        self.assertTrue(found)
        for where, name in found:
            self.assertIn(name, allowed, "%s runs %r directly without an owner guard" % (where, name))
        for cls, call in (("class ReachSpellAction", "BossOwnerHoldsCasterReach("),
                          ("class ReachMeleeAction", "BossOwnerHoldsMeleeReach(")):
            part = REACH[REACH.index(cls):]
            self.assertIn(call, part[:part.index("\n    };\n")])

    def test_a_melee_seat_out_of_the_boss_melee_range_lets_go(self):
        # Sneed's Shredder (hypeer, #727 build): the rogue's melee seat lay out of reach, the melee reach (free under
        # Stand) walked it in and the stand walked it back: 99 `stand` lines. The seat itself now lets go.
        find = body(SLICE, "BossStandTarget FindBossStand(")
        self.assertIn("bot->IsWithinMeleeRangeAt(Position(seat.x,seat.y,seat.z),boss)", find)
        self.assertIn("ValidateStandSeat(role,seat.x,seat.y,seat.z,", find)
        self.assertLess(find.index("ValidateStandSeat("), find.index("if (!seat.valid) return {};"))

    def test_a_busy_step_behind_is_not_a_refused_flank(self):
        # #727 review: a cast or a running spline made both flanks "fail" and parked the frontal claim.
        step = body(SLICE, "bool BossTacticsStepBehindAction::Execute(")
        busy = "if (CheckedMove(ai).Busy()) return false;"
        self.assertIn(busy, step)
        self.assertLess(step.index(busy), step.index("for (float side:{1.f,-1.f})"))
        self.assertLess(step.index(busy), step.index('GetValue<time_t>("manual time",kFrontStepFailedPark)'))
        run = SLICE[SLICE.index("    bool Run(float x,float y,float z,Unit* facing=nullptr)"):]
        self.assertIn("if (Busy()) return false;", run[:run.index("\n    }\n")])

    def test_no_claim_reader_calls_back_into_the_owner(self):
        # The owner reads the finders; no finder may ask the owner, or the read would recurse.
        for signature in ("SeekTask FindBossSeekRead(", "BossStandTarget FindBossStand(PlayerbotAI* ai,Player* bot)",
                          "BossTankPost FindBossTankPost(", "TankPostHealDuty FindTankPostHealDuty(",
                          "BossMoverClaims ReadBossMoverClaims(", "bool KillPickOutOfSeatReach("):
            with self.subTest(signature):
                text = body(SLICE, signature)
                self.assertNotIn("MoverYields(", text)
                self.assertNotIn("BossMovementOwnerOf(", text)


if __name__ == "__main__":
    unittest.main()
