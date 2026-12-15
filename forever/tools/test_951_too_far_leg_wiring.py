#!/usr/bin/env python3
"""Wiring pins for #951: a run move refused `too-far` goes out in legs instead of pausing the run.

Blackfathom Deeps step 291: the lead bot stood 155 yd from the swim point, the run sent one `cmd move` to it, the command layer refused it
`too-far` (AiPlayerbot.ReactDistance 150) and the run paused. The policy had the leg rules (TooFarLegWanted / TooFarLegTaken) but the
ForeverCore glue never called them. The rules are pure (runtime/DungeonRunPolicy.h, tools/test_dungeon_run_policy.cpp); these checks pin
that the run tick offers every refused order to the leg code before it pauses, and that the leg code reads the lead bot's navmesh path and
the hostiles around it, tries the plan's own earlier points when the path's leg is refused, and pauses only after that.

Run: python3 -m unittest forever/tools/test_951_too_far_leg_wiring.py
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
RUN = ROOT / "forever" / "src" / "host" / "run"
POLICY = ROOT / "runtime" / "DungeonRunPolicy.h"


def text(path):
    return path.read_text()


def function_body(source, signature_regex):
    m = re.search(signature_regex, source)
    assert m, f"function not found: {signature_regex}"
    start = source.index("{", m.end())
    depth = 0
    for i in range(start, len(source)):
        if source[i] == "{":
            depth += 1
        elif source[i] == "}":
            depth -= 1
            if depth == 0:
                return source[start:i + 1]
    raise AssertionError("unbalanced braces")


class TooFarLegWiring(unittest.TestCase):
    def setUp(self):
        self.run = text(RUN / "TbRun.cpp")
        self.stands = text(RUN / "TbRunStands.cpp")
        self.policy = text(POLICY)

    def test_the_tick_offers_a_refused_order_to_the_leg_code_before_the_pause(self):
        tick = function_body(self.run, r"void TickRun\(RunRec& rec, uint32 nowMs\)\s*")
        taken = tick.index("TakeTooFarLeg(rec, lead, facts, order, answer.text, nowMs, legNote)")
        refused = tick.index("DungeonRun::OrderRefused(run, order, answer.text + legNote, &facts)")
        self.assertLess(taken, refused)
        # the refusal that pauses carries the leg code's note (why no leg went out)
        self.assertIn("StallDirectRefused(run, order, answer.text)", tick[:taken])

    def test_the_leg_code_asks_the_policy_and_reads_path_and_hostiles(self):
        body = function_body(self.run, r"bool TakeTooFarLeg\(RunRec& rec, Player\* lead,[^{]*")
        for needle in ("DungeonRun::TooFarLegWanted(run, order, answer)",
                       "DungeonRun::TooFarLegMaxYd(sPlayerbotAIConfig.reactDistance)",
                       "ReadTooFarLegWay(rec, maxYd, path, hostiles)",
                       "DungeonRun::TooFarLegPick(run, facts, path, hostiles, maxYd,",
                       "DungeonRun::TooFarLegRepeats(run, lx, ly, lz)",
                       "Issue(rec, DungeonRun::MoveOrder(lx, ly, lz, false), nowMs)",
                       "DungeonRun::TooFarLegTaken(run, facts, lx, ly, lz, leg.accepted, leg.text, fromPlan, swimLeg)",
                       "DungeonRun::NoteMovePathType(run, DungeonRun::MoveOrder(lx, ly, lz, false), leg.movePathType)"):
            self.assertIn(needle, body)
        # a refused path leg is retried once as the plan's own point (path cleared), a refused plan leg pauses
        self.assertIn("path.clear();", body)
        self.assertIn("if (fromPlan && !swimLeg)", body)

    def test_the_way_read_uses_a_complete_navmesh_path_only(self):
        body = function_body(self.stands, r"void ReadTooFarLegWay\([^{]*")
        self.assertIn("PathCalculateCompat(way,", body)
        self.assertIn("PATHFIND_NOPATH | PATHFIND_INCOMPLETE | PATHFIND_NOT_USING_PATH | PATHFIND_SHORTCUT", body)
        self.assertIn("HostileCreaturesAround(lead, maxYd + kHopPullYd, around)", body)

    def test_the_policy_pick_falls_back_to_the_plans_earlier_move_points(self):
        pick = function_body(self.policy, r"TB_RUN_FN bool TooFarLegPick\([^{]*")
        self.assertIn("PickSafeLeg(path, maxYd, hostiles, x, y, z)", pick)
        self.assertIn("PlanLegBack(r, f, hostiles, maxYd, x, y, z)", pick)
        back = function_body(self.policy, r"inline bool PlanLegBack\([^{]*")
        self.assertIn("s.kind != PlanStepKind::Move", back)
        self.assertIn("PointInLiquid(&f, s.x, s.y, s.z)", back)
        self.assertIn("r.walkGoalZ", back)
        self.assertIn("r.walkPlanLegs >= kMaxPlanLegs", pick)
        self.assertIn("r.plan->steps[i]", back)
        cap = function_body(self.policy, r"TB_RUN_FN float TooFarLegMaxYd\([^{]*")
        self.assertIn("reactDistance - 10.0f", cap)


if __name__ == "__main__":
    unittest.main()
