#!/usr/bin/env python3
"""Wiring pins for native lift ride recovery after an AI/action rebuild."""
import os
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
TRAVEL = open(os.path.join(ROOT, "ai/playerbot/strategy/actions/MoveToTravelTargetAction.cpp"), encoding="utf-8").read()


class MesaLiftRecoveryWiring(unittest.TestCase):
    def test_riding_trigger_recovers_state_first(self):
        fn = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::RidingLift("):TRAVEL.index("bool MoveToTravelTargetAction::FollowViaLift(")]
        self.assertIn("move->RecoverLiftRide();", fn)
        self.assertLess(fn.index("move->RecoverLiftRide();"), fn.index("return move->IsRidingLift();"))

    def test_recovery_preserves_the_intended_landing(self):
        fn = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::RecoverLiftRide()"):]
        fn = fn[:fn.index("bool MoveToTravelTargetAction::ContinueMesaLiftRide()")]
        self.assertIn("rideBoardZ = ai::LiftLevelZ(car, !rideToTop);", fn)
        self.assertIn("rideGoal = dest;", fn)

    def test_dropped_passenger_is_not_a_displaced_bot(self):
        fn = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::ContinueMesaLiftRide()"):]
        fn = fn[:fn.index("bool MoveToTravelTargetAction::RidingLift(")]
        self.assertIn("atStationLevel", fn)
        self.assertIn("aborted:displaced:", fn)


if __name__ == "__main__":
    unittest.main()
