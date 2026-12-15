"""Wiring pins for ranged out-of-LOS spot search and hunter melee fallback.

The pure rules live in ai/playerbot/policy/combat/RangedApproachPolicy.h and
ai/playerbot/HunterSwitchPolicy.h (unit-tested in
tools/test_ranged_approach_policy.cpp and tools/test_hunter_switch_policy.cpp).
These pins prove the host code in ReachTargetActions.h, HunterTriggers.h,
HunterActions.cpp and LastMovementValue.h calls them.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
REACH_H = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.h").read_text()
LAST_MOVE_H = (ROOT / "ai/playerbot/strategy/values/LastMovementValue.h").read_text()
COMBAT_CPP = (ROOT / "ai/playerbot/strategy/actions/CombatActions.cpp").read_text()
H_TRIG_H = (ROOT / "ai/playerbot/strategy/hunter/HunterTriggers.h").read_text()
H_ACT_CPP = (ROOT / "ai/playerbot/strategy/hunter/HunterActions.cpp").read_text()


def body(text, start, end="\n    };"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class RangedLosWiringTest(unittest.TestCase):
    def test_last_movement_carries_ranged_los_search_state(self):
        self.assertIn("RangedLosSearchState rangedLosSearch;", LAST_MOVE_H)
        clear_fn = body(LAST_MOVE_H, "void clear()", "\n        }")
        self.assertNotIn("rangedLosSearch", clear_fn)

    def test_reach_waits_only_in_los_and_resets_when_visible(self):
        self.assertIn("RangedReachWaitsForTarget(target->m_movementInfo.HasMovementFlag(MOVEMENTFLAG_MASK_MOVING), onOurGroup, inLos)", REACH_H)
        self.assertIn("ResetRangedLosSearch(AI_VALUE(LastMovement&, \"last movement\").rangedLosSearch);", REACH_H)

    def test_move_into_range_runs_los_fallback_after_path_walk(self):
        move = body(REACH_H, "virtual bool MoveIntoRange(Unit* target, float distance)", "\n        }")
        self.assertIn("if (MoveIntoRangeToLos(target, distance))", move)
        self.assertLess(move.index("MoveIntoRangeAlongPath"), move.index("MoveIntoRangeToLos"))
        self.assertLess(move.index("MoveIntoRangeToLos"), move.index("ChaseTo"))

    def test_party_hunter_hold_does_not_freeze_dungeon_or_out_of_los(self):
        path_fn = body(REACH_H, "bool MoveIntoRangeAlongPath(Unit* target, float distance)",
                       "bool MoveIntoRangeUnderHover(")
        self.assertIn("if (partyHunter && !inDungeonGroup && startInSight)", path_fn)
        self.assertIn("RangedApproachPointOutsideMinRange(", path_fn)
        self.assertIn("RangedPathApproachFailCooldownActive(", path_fn)
        self.assertIn("RangedPathApproachOnCooldown(", path_fn)
        self.assertIn("NoteRangedPathApproachResult(", path_fn)

    def test_los_search_probes_navmesh_and_triggers_hunter_melee_fallback(self):
        los_fn = body(REACH_H, "bool MoveIntoRangeToLos(Unit* target, float distance)",
                      "\n        // True for reach actions")
        self.assertIn("DecideRangedLosStep(lm.rangedLosSearch", los_fn)
        self.assertIn("BuildRangedLosRingOffsets(", los_fn)
        self.assertIn("RangedLosCandidateInRange(", los_fn)
        self.assertIn("NoteRangedLosSearchResult(lm.rangedLosSearch", los_fn)
        self.assertIn("BeginHunterLosMeleeFallback(", los_fn)
        self.assertIn('"switch to melee"', los_fn)
        self.assertIn('"reach melee"', los_fn)
        self.assertIn("kRangedLosMaxCandidates", los_fn)
        self.assertIn("kRangedLosMaxPathChecks", los_fn)
        self.assertIn("foundSafe = true;", los_fn)
        self.assertLess(los_fn.index("ApproachPointClearOfPack"), los_fn.index("CanShootAndPathToLosCandidate"))
        self.assertIn("cand.getPathStepFrom(", body(REACH_H, "bool CanShootAndPathToLosCandidate(", "bool MoveIntoRangeToLos("))
        self.assertLess(los_fn.index("HunterKitDwellElapsed"), los_fn.index("BeginHunterLosMeleeFallback"))

    def test_switch_to_ranged_clears_los_fallback(self):
        switch_fn = body(COMBAT_CPP, "bool SwitchToRangedAction::Execute(Event &event)", "\n}\n")
        self.assertIn("ClearHunterLosMeleeFallback(", switch_fn)
        self.assertIn("ResetRangedLosSearch(", switch_fn)

    def test_hunter_triggers_and_step_out_wire_los_gates(self):
        dead_zone = body(H_TRIG_H, "class HunterDeadZoneStepOutTrigger", "\n    };")
        self.assertIn("IsWithinLOSInMap(target, LINEOFSIGHT_ALL_CHECKS)", dead_zone)
        to_melee = body(H_TRIG_H, "class SwitchToMeleeTrigger", "\n    };")
        self.assertIn("HunterLosMeleeFallbackActive(", to_melee)
        to_ranged = body(H_TRIG_H, "class SwitchToRangedTrigger", "\n    };")
        self.assertIn("HunterLosMeleeFallbackActive(", to_ranged)
        step_out = body(H_ACT_CPP, "bool HunterStepOutAction::Execute(Event& event)", "\n}\n")
        self.assertIn("target->IsWithinLOS(cand.getX(), cand.getY()", step_out)


if __name__ == "__main__":
    unittest.main()
