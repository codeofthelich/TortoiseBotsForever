#!/usr/bin/env python3
"""Wiring pins for the walking-path turn smoothing (PathTurnSmoothingPolicy.h)."""
import os
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
MOVEMENT = open(os.path.join(ROOT, "ai/playerbot/strategy/actions/MovementActions.cpp"), encoding="utf-8").read()


class PathTurnSmoothingWiring(unittest.TestCase):
    def test_policy_is_included(self):
        self.assertIn('#include "playerbot/policy/move/PathTurnSmoothingPolicy.h"', MOVEMENT)

    def test_ground_walks_are_smoothed(self):
        self.assertIn("SmoothGroundPathTurns(bot, points, walk ? bot->GetSpeed(MOVE_WALK) : bot->GetSpeed(MOVE_RUN));", MOVEMENT)
        self.assertIn("SmoothGroundPathTurns(bot, pointPath,", MOVEMENT)
        self.assertIn("bot->GetSpeed(MOVE_TURN_RATE)", MOVEMENT)
        self.assertIn("ai::RoundPathTurn(", MOVEMENT)
        self.assertIn('#include "playerbot/policy/move/NaturalWalkVariationPolicy.h"', MOVEMENT)
        self.assertIn("ai::VaryNaturalWalkPath(original, seed)", MOVEMENT)
        self.assertNotIn("ApplyTurnTestZigzag", MOVEMENT)

    def test_arcs_stay_on_the_navmesh_and_out_of_instances(self):
        helper = MOVEMENT[MOVEMENT.index("bool PathTurnPointOnMesh("):]
        helper = helper[:helper.index("bool MovementAction::isPossible()")]
        self.assertIn("map->IsDungeon() || bot->InBattleground()", helper)
        self.assertIn("ClosestCorrectPoint(", helper)
        # A rejected corner keeps the original waypoint instead of launching an off-mesh arc.
        self.assertIn("if (!ok)\n        {\n            smoothed.push_back(cur);", helper)


if __name__ == "__main__":
    unittest.main()
