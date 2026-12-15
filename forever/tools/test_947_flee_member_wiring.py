"""#947 pinned where the glue lives (a host file with a Player cannot be a standalone test).

Maraudon step 13: a hit healer ran 27 yd to a spot 16.6 yd from a skipped pack, inside its wake range, and the pack joined the fight. The
run's pull hold also let the healer go while the tank was still walking in, and the freed healer trailed the tank off the stand.

(a) The pull healer's hold is let go for reach or sight only once the pull has landed: a living attacker of the tank within its melee range
    (the core's IsWithinMeleeRange), not the tank's own combat (it starts at the tag, the farthest point).
(b) MovementAction::Flee does not send a hit bot to a group member when the way there (PoolFleePathWakes along the navmesh path, the line when there is none) or the spot MoveNear lands
    on (MoveNear's veto argument) wakes an unpulled pack (IdleMobVeto::Wakes), the veto the step-away and the lead-trail flee use; the flee
    then goes on to the step-away. Every group in a dungeon or raid map, not only a run's.
The kill-target half of the issue is #954 (PackSafeKillPolicy); this change does not touch it.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
ORDERS = (ROOT / "forever/src/host/TbOrders.cpp").read_text()
POLICY = (ROOT / "runtime/DungeonRunPolicy.h").read_text()
MOVEMENT = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
REACH = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.h").read_text()
LIQUID_H = (ROOT / "forever/src/host/run/TbRunLiquid.h").read_text()
LIQUID_CPP = (ROOT / "forever/src/host/run/TbRunLiquid.cpp").read_text()
RUN_ORDERS = (ROOT / "forever/src/host/run/TbRunOrders.cpp").read_text()


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class Flee947WiringTest(unittest.TestCase):
    def test_held_healer_is_kept_until_the_pull_lands(self):
        supervise = body(ORDERS, "void SuperviseRunPullHealer(Player* bot, PlayerbotAI* ai)", "\n}\n")
        self.assertIn("DungeonRun::PullHoldHealerKeep(yd, sight, pullLanded)", supervise)
        self.assertIn("tank->getAttackers()", supervise)
        self.assertIn("tank->IsWithinMeleeRange(attacker)", supervise)
        self.assertNotIn("IsInCombat()", supervise)
        self.assertNotIn("PullHoldHealerStillHeld(", supervise)
        keep = body(POLICY, "TB_RUN_FN bool PullHoldHealerKeep(", "\n}\n")
        self.assertIn("!pullLanded ||", keep)

    def test_flee_to_a_member_refuses_a_way_or_spot_that_wakes_a_pack(self):
        flee = body(MOVEMENT, "bool MovementAction::Flee(Unit *target)", "// Back off the way the group came")
        walk = flee.index("ai::PoolFleePathWakes(")
        self.assertIn("getPathStepFrom(WorldPosition(bot), bot)", flee[:walk])
        near = flee.index("succeeded = MoveNear(fleeTarget, sPlayerbotAIConfig.contactDistance, memberVeto);")
        self.assertLess(walk, near)
        self.assertIn("fleeTarget = nullptr;", flee[walk:near])
        self.assertIn("instanceMap->IsDungeon()", flee[:near])
        # r2: the path check is throttled after a refusal, sleepers are picked by the walk's length, the path is read to the member.
        self.assertIn("ai::PoolFleeMemberBackedOff(fleeMovement.memberFleeRefusedMs, nowMs, fleeMovement.memberFleeRefusedKey,", flee[:walk])
        self.assertEqual(flee.count("fleeTarget && instanceMap && instanceMap->IsDungeon()"), 1)   # one block: the backoff and the veto
        self.assertIn("memberVeto->Saturated() ||", flee[:near])
        self.assertIn("fleeMovement.memberFleeRefusedMs = nowMs ? nowMs : 1;", flee[walk:near])
        self.assertIn("ai::PoolFleeWalkLength(pathPoints,", flee[:walk])
        self.assertLess(flee.index("ai::PoolFleeWalkLength("), flee.index("memberVetoStore.emplace("))
        self.assertIn("memberFleeRefusedMs", (ROOT / "ai/playerbot/strategy/values/LastMovementValue.h").read_text())
        flee_mgr = (ROOT / "ai/playerbot/FleeManager.cpp").read_text()
        self.assertIn("truncated = PoolFleeKeepNearest(relevant,", flee_mgr)   # the 16 nearest are kept; Saturated() only when a relevant one was cut
        self.assertLess(flee_mgr.index("PoolFleeMobInReach(toBot, radius, stepLength)"), flee_mgr.index("PoolFleeKeepNearest(relevant,"))
        move_near = body(MOVEMENT, "bool MovementAction::MoveNear(WorldObject* target, float distance, IdleMobVeto const* veto, bool supportWalkRouteGuard)", "\n}\n")
        self.assertIn("veto && veto->Wakes(x, y)", move_near)
        self.assertLess(move_near.index("veto->Wakes(x, y)"), move_near.index("MoveTo(target->GetMapId(), x, y, z, false, false, false, false, nullptr, supportWalkRouteGuard)"))

    def test_rest_refusal_in_combat_is_named(self):
        # mara-9: a rest refused for a bot still in combat is named, so the policy sends it again shortly (kRestCombatRetryMs).
        for cond in ("self", "member", "attackers"):
            self.assertIn('return "fail:rest-in-combat:%s";' % cond, ORDERS)
        self.assertIn('answer.find("rest-in-combat")', POLICY)
        self.assertIn("kRestCombatRetryMs", POLICY)

    def test_runner_is_not_chased_into_a_damaging_liquid(self):
        # mara-10: the tank chased two fleeing units into a damaging pool; the chase stops at the liquid's edge.
        veto = REACH.index("ai::DecideRunnerChaseAt(bot, target, AttackersValue::IsRunningMob(target), exitX, exitY, exitZ, dryExit)")
        block = REACH[veto - 300:veto + 1400]
        self.assertNotIn("unreachable targets", block)                      # nothing is remembered: judged afresh every tick
        self.assertIn("ai::RunnerChase::WalkOut", block)                    # a bot in the liquid walks out, it does not stop there
        self.assertIn("ai->StopMoving()", block)
        self.assertIn("DropAttackTarget()", block)
        # before the chase distances are worked out, i.e. before any move
        self.assertLess(veto, REACH.index("const float preferredDist = RangedApproachStopDistance(range);"))
        damaging = body(MOVEMENT, "static bool RunDamagingLiquidAt(", "\n}\n")
        self.assertIn("!RunSwimWaterOfData(data)", damaging)               # the run's swim rule: damageSpell / magma / dark water, one read
        self.assertIn("ai::LiquidPresentAt(static_cast<uint32>(status), data.level, z)", damaging)   # the status bits, not equality
        chase = body(MOVEMENT, "ai::RunnerChase ai::DecideRunnerChaseAt(", "\n}\n")
        self.assertIn("RunDamagingLiquidAt(terrain, x, y, z)", chase)
        self.assertIn("ai::FindDryExitPoint(", chase)
        self.assertIn("MapLineOfSight(map, eyeX, eyeY, eyeZ, x, y, z + kExitSightHeightYd)", chase)   # line of sight from the bot to the exit
        # the exit point is kept while the bot stays wet: used when usable, set on a search, dropped when dry or none found
        self.assertIn("ai::DryExitCacheUsable(cache, nowMs,", chase)
        self.assertIn("ai::DryExitCacheSet(cache,", chase)
        self.assertIn("ai::DryExitCacheDrop(cache)", chase)
        self.assertIn("ai::RunnerChase ai::RunnerChaseNow(", MOVEMENT)                      # the decision alone, for the pick
        self.assertIn("ai::DryExitCache dryExit;", REACH)                                    # one cache per bot (the action is per bot)
        now = body(MOVEMENT, "ai::RunnerChase ai::RunnerChaseNow(", "\n}\n")
        self.assertIn("ai::DecideRunnerChase(true,", now)                   # the one pure decision (tools/test_runner_liquid_policy.cpp)
        self.assertNotIn("LookAhead", now)
        self.assertNotIn("LookAhead", chase)                                # nothing past the runner is read

    def test_the_runner_pick_skips_a_vetoed_runner(self):
        # liquid r2: FinishRunnerTarget picked the runner at the pool's edge every tick, the reach action stopped the bot and dropped the
        # target, and the next pick took it again: attack, stop, drop, and a mob on the healer was never picked.
        dps = (ROOT / "ai/playerbot/strategy/values/DpsTargetValue.cpp").read_text()
        finish = dps[dps.index("Unit* FinishRunnerTarget("):]
        finish = finish[:finish.index("\n    }\n}")]
        self.assertIn("facts.chaseVetoed = RunnerNotPicked(ai, bot, unit);", finish)
        self.assertEqual(dps.count("RunnerNotPicked(ai, ai->GetBot(), attacker)"), 3)   # the three DPS tournaments
        self.assertIn("!RunnerNotPicked(ai, bot, tankTarget)", dps)                      # the tank assist
        helper = body(MOVEMENT, "bool ai::RunnerNotPicked(", "\n}\n")
        self.assertIn("ai::RangedApproachInPosition(", helper)                            # a ranged bot in position is not vetoed
        self.assertIn("bot->IsWithinMeleeRange(unit)", helper)                            # nor a melee bot in melee range and sight
        self.assertIn("ai::RunnerChaseNow(bot, unit)", helper)
        # liquid r3: the tank's own pick skips such a runner too (it re-picked it every tick and built no threat on its other mobs)
        tank = (ROOT / "ai/playerbot/strategy/values/TankTargetValue.cpp").read_text()
        smart = tank[tank.index("class FindTankTargetSmartStrategy"):]
        smart = smart[:smart.index("bool IsBetter(")]
        self.assertIn("::ai::RunnerNotPicked(ai, bot, attacker)", smart)
        self.assertLess(smart.index("::ai::RunnerNotPicked("), smart.index("if (!result || IsBetter(attacker, result))"))
        self.assertIn("if (rti && ::ai::RunnerNotPicked(ai, bot, rti))", tank)                    # a marked runner is no pick either

    def test_a_refused_or_missing_walk_out_is_held_for_a_second(self):
        # liquid r3: a bot in the pool whose walk-out was refused (or had no exit) searched the whole ring again on every tick.
        chase = body(MOVEMENT, "ai::RunnerChase ai::DecideRunnerChaseAt(", "\n}\n")
        self.assertIn("ai::DryExitCacheNoneHeld(cache, nowMs)", chase)
        self.assertIn("ai::DryExitCacheHoldNone(cache, nowMs)", chase)                      # no exit found
        self.assertLess(chase.index("DryExitCacheNoneHeld"), chase.index("ai::FindDryExitPoint("))
        self.assertIn("ai::DryExitCacheHoldNone(dryExit,", REACH)                            # the walk-out was refused

    def test_a_wet_start_is_no_liquid_refusal_for_a_run_move(self):
        # mara-10: the lead stood in the pool, so "crosses or ends in liquid" refused every move out of it. The wade rule allows the
        # refused samples as the prefix from the origin; the executor, the move-direct line and the log read the one rule.
        self.assertIn("struct WadePrefix", LIQUID_H)
        self.assertIn("prefix.Sample(way, px, py, pz);", LIQUID_H)
        self.assertIn("return out.prefix.Refused();", LIQUID_CPP)
        self.assertIn("check.wadeTrace.prefix.Refused()", RUN_ORDERS)
        self.assertIn("check.swimTrace.startPrefixOk = true;", RUN_ORDERS)      # the swim mode reads the same way out
        self.assertIn("swimTrace.startPrefixOk = true;", RUN_ORDERS[RUN_ORDERS.index("liquid::SwimState swimTrace;\n        swimTrace") :])
        self.assertNotIn("check.wadeTrace.refused", RUN_ORDERS)

    def test_the_run_leads_a_party_out_of_a_damaging_liquid_first(self):
        tick = body(POLICY, "inline bool LiquidExitTick(", "\n}\n")
        self.assertIn("PointDamagingLiquid(&f, f.leadX, f.leadY, f.leadZ)", tick)
        self.assertIn("EnterPhase(r, Phase::Begin)", tick)
        self.assertIn("if (LiquidExitTick(r, f, dt, order))", POLICY)
        self.assertLess(POLICY.index("if (LiquidExitTick(r, f, dt, order))"), POLICY.index("    NoteLeadPath(r, f);\n    if (FactStep(r) == s)"))


if __name__ == "__main__":
    unittest.main()
