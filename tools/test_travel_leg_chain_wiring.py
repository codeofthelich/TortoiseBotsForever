"""Travel leg chaining: the next leg dispatches in the same turn when the
current leg's spline is nearly finished.

Pins the wiring, not the math (the policy itself is tested in
tools/test_travel_leg_chain_policy.cpp):
- DispatchMovement wakes the next turn a margin BEFORE a spline leg ends
  (TRAVEL_LEG_CHAIN_REMAIN_MS), instead of after the leg time capped at
  MaxWaitForMove.
- The travel action stays useful at the spline tail (TravelLegChainDue) so
  Execute dispatches the next leg in the same turn; pure walk legs only,
  and a failed move (or a path with fewer than 2 points) never chains.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
TRAVEL = (ROOT / "ai/playerbot/strategy/actions/MoveToTravelTargetAction.cpp").read_text()
MOVEMENT = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
HEADER = (ROOT / "ai/playerbot/strategy/actions/MoveToTravelTargetAction.h").read_text()


class LegChainDispatchWiringTest(unittest.TestCase):
    def test_spline_leg_wakes_before_it_ends(self):
        fn = MOVEMENT[MOVEMENT.index("bool MovementAction::DispatchMovement("):]
        fn = fn[:fn.index("Unit* MovementAction::GetMover(")]
        self.assertIn("TRAVEL_LEG_CHAIN_REMAIN_MS", fn)
        self.assertIn("chainWait", fn)
        self.assertIn("WaitForReach(chainWait)", fn)


class LegChainTravelWiringTest(unittest.TestCase):
    def test_tail_check_runs_before_the_moving_gate(self):
        fn = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::isUseful()"):]
        tail = fn.index("TravelLegChainDue(ai, bot)")
        self.assertLess(tail, fn.index("if (bot->isMoving() && !legChainDue)"))
        # The old position-timestamp gate stopped protecting after 10 s (the value updates once a minute).
        self.assertNotIn("LastChangeDelay() < 10", fn)

    def test_chains_only_while_moving(self):
        fn = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::isUseful()"):]
        self.assertIn("bot->isMoving() && TravelLegChainDue(ai, bot)", fn)

    def test_pure_walk_only(self):
        helper = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::TravelLegChainDue("):]
        helper = helper[:helper.index("bool MoveToTravelTargetAction::TravelMoveMadeNoProgress()")]
        for guard in ("IsInCombat()", "IsInFlight()", "IsFlying()", "IsMounted()",
                      "IsBeingTeleported()", "GetTransport()", "InBattleground()",
                      "IsInWater()", "IsUnderWater()", "MOVEMENTFLAG_SWIMMING",
                      "IsDungeon()", "BOT_STATE_COMBAT"):
            self.assertIn(guard, helper)

    def test_failure_handling_untouched(self):
        helper = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::TravelLegChainDue("):]
        helper = helper[:helper.index("bool MoveToTravelTargetAction::TravelMoveMadeNoProgress()")]
        self.assertIn("moveFailReason != MOVE_FAIL_NONE", helper)
        self.assertIn("GetPath().size() < 2", helper)
        self.assertIn("IsWalkable()", helper)

    def test_own_spline_only(self):
        helper = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::TravelLegChainDue("):]
        helper = helper[:helper.index("bool MoveToTravelTargetAction::TravelMoveMadeNoProgress()")]
        self.assertIn("lastMove.splineId", helper)
        self.assertIn("spline.GetId() == lastMove.splineId", helper)
        self.assertIn("spline.timeRemaining()", helper)
        self.assertIn("TravelLegChainDecide", helper)
        # Ownership for chaining belongs to actual travel dispatches only.
        self.assertIn("lastMove.splineTravel", helper)
        movement = MOVEMENT[MOVEMENT.index("bool MovementAction::DispatchMovement("):]
        movement = movement[:movement.index("Unit* MovementAction::GetMover(")]
        self.assertIn("dispatchMove.splineId = bot->movespline->GetId()", movement)
        # Travel ownership follows the dispatch origin passed by MoveTo2, not the action type.
        self.assertIn("dispatchMove.splineTravel = travelDispatch;", movement)
        self.assertIn('std::strcmp(castCancelSite, "move_travel") == 0', MOVEMENT)
        self.assertIn("lastMove.splineId = bot->movespline->GetId();", MOVEMENT)
    def test_short_leg_never_chains(self):
        helper = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::TravelLegChainDue("):]
        helper = helper[:helper.index("bool MoveToTravelTargetAction::TravelMoveMadeNoProgress()")]
        self.assertIn("spline.Duration() <= 2 * TRAVEL_LEG_CHAIN_REMAIN_MS", helper)

    def test_short_leg_waits_for_its_walk(self):
        fn = MOVEMENT[MOVEMENT.index("bool MovementAction::DispatchMovement("):]
        fn = fn[:fn.index("Unit* MovementAction::GetMover(")]
        # The full short-leg wait applies to travel movements only; others keep the immediate wake.
        self.assertIn("travelDispatch ? size : 0.0f", fn)

    def test_replacement_order_interrupts_the_walking_leg(self):
        fn = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::isUseful()"):]
        self.assertIn("newTravelOrder", fn)
        self.assertIn("lastMove.travelDestSet", fn)
        self.assertIn("if (bot->isMoving() && !legChainDue && !newTravelOrder)", fn)
        # Only the travel leg being replaced may be interrupted, bound by its stamped spline id.
        self.assertIn("onTravelLeg", fn)
        execute = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::Execute("):]
        self.assertIn("lastMove.travelDestSet = true;", execute)
        # The recorded destination is the travel target itself, not the leg's staging point (e.g. a lift foot).
        self.assertIn("lastMove.travelDestMapId = location.GetMapId();", execute)

    def test_final_leg_does_not_chain_to_its_own_destination(self):
        helper = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::TravelLegChainDue("):]
        helper = helper[:helper.index("bool MoveToTravelTargetAction::TravelMoveMadeNoProgress()")]
        self.assertIn("spline.FinalDestination()", helper)

    def test_midwalk_diagnostic_only_beyond_the_chain_window(self):
        execute = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::Execute("):]
        self.assertIn("remainBefore > TRAVEL_LEG_CHAIN_REMAIN_MS", execute)

    def test_speed_change_pending_falls_through_to_the_core_relaunch(self):
        self.assertIn("!HasFlag(MOVEMENTGENERATOR_FLAG_SPEED_UPDATE_PENDING)", MOVEMENT)

    def test_helper_declared(self):
        self.assertIn("bool TravelLegChainDue(PlayerbotAI* ai, Player* bot);", HEADER)


if __name__ == "__main__":
    unittest.main()
