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
        self.assertIn("SmoothGroundPathTurns(bot, points);", MOVEMENT)
        self.assertIn("SmoothGroundPathTurns(bot, pointPath);", MOVEMENT)
        self.assertIn("ai::ChaikinCornerCut(", MOVEMENT)
        self.assertNotIn("ai::RoundPathTurn(", MOVEMENT)
        self.assertNotIn("ApplyTurnTestZigzag", MOVEMENT)
        self.assertNotIn("NaturalWalkVariation", MOVEMENT)

    def test_arcs_stay_on_the_navmesh_and_out_of_instances(self):
        helper = MOVEMENT[MOVEMENT.index("bool PathTurnPointOnMesh("):]
        helper = helper[:helper.index("bool MovementAction::isPossible()")]
        self.assertIn("map->IsDungeon() || bot->InBattleground()", helper)
        self.assertIn("ClosestCorrectPoint(", helper)
        # A rejected cut keeps the original waypoint instead of launching an off-mesh segment.
        self.assertIn("smoothed.push_back(cur);", helper)

    def test_combat_keeps_precise_paths(self):
        smooth = MOVEMENT[MOVEMENT.index("void SmoothGroundPathTurns("):MOVEMENT.index("bool MovementAction::isPossible()")]
        self.assertIn("bot->IsInCombat()", smooth)

    def test_modified_segments_are_validated_not_just_endpoints(self):
        helper = MOVEMENT[MOVEMENT.index("bool PathTurnPointOnMesh("):MOVEMENT.index("bool MovementAction::isPossible()")]
        self.assertIn("bool PathTurnSegmentOnMesh(", helper)
        self.assertIn("PathTurnSegmentOnMesh(bot, smoothed.back(), candidateIn)", helper)
        self.assertIn("PathTurnSegmentOnMesh(bot, candidateIn, candidateOut)", helper)
        self.assertIn("PathTurnSegmentOnMesh(bot, candidateOut, next)", helper)
        # Walkable road polygons pass the probe; launched points carry the mesh-corrected plan coordinates.
        self.assertIn("NAV_GROUND | NAV_ROAD", helper)
        self.assertIn("point.x = probe.getX();", helper)


if __name__ == "__main__":
    unittest.main()
