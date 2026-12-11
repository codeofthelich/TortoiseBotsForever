"""#1116: a live Gnomeregan mine (AvoidAoePolicy.h kProximityMines) holds native follow and the chase fallback like a keep-out row
(on the bot's own floor), and the stand-pull walk is judged by the path the leash's own MOVE_PATHFINDING walk takes, not only its
straight line. The pure rules are in tools/test_avoid_aoe_policy.cpp; these pins keep the glue the policy cannot see."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
MOVEMENT = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
REACH = (ROOT / "ai/playerbot/strategy/actions/ReachTargetActions.cpp").read_text()
KEEPOUT = (ROOT / "ai/playerbot/policy/loot/CreatureAuraKeepoutPolicy.h").read_text()
AVOID = (ROOT / "ai/playerbot/AvoidAoePolicy.h").read_text()


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class MineFollowChaseWiringTest(unittest.TestCase):
    def test_hold_outside_keepout_uses_the_mine_row(self):
        fn = body(MOVEMENT, "bool MovementAction::HoldOutsideKeepout(")
        self.assertIn("FindProximityMine(unit->GetMapId(), unit->GetEntry())", fn)
        self.assertIn("ProximityMineKeepoutRowAt(*mine, unit->GetCombatReach(), bot->GetCombatReach(),", fn)
        self.assertIn("ProximityMineHoldDz(unit->GetPositionZ(), bot->GetPositionZ(), gz)", fn)
        # The goal's height reaches the hold from both callers: follow and chase pass the target's z.
        self.assertIn("HoldOutsideKeepout(slotX, slotY, target->GetPositionZ(), target->GetPositionX(), target->GetPositionY(),", MOVEMENT)
        self.assertIn("HoldOutsideKeepout(gx, gy, target->GetPositionZ(), gx, gy, keepoutChaseEngaged, CHASE_MOTION_TYPE,", MOVEMENT)
        # Judged on the trigger's own terms, exactly as GenericTriggers.cpp registers the mine's hazard.
        self.assertIn("ProximityMineAvoidedBy(true, sServerFacade.IsAlive(unit), sServerFacade.IsHostileTo(unit, bot),", fn)
        self.assertIn("PlayerbotAI::IsTank(bot), bot->IsInCombat(), armed, armingLeftMs, mineLeadMs)", fn)
        # The listed rows keep their own gate; the mine row bypasses it and skips the tank-chase test (never tank-exempt).
        applies = fn.index("if (!CreatureAuraKeepoutApplies(true, row, true, true, guid == explicitTarget))")
        tank = fn.index("if (tankChase && CreatureAuraChaseExempt(*row, true))")
        self.assertLess(applies, tank)
        self.assertLess(tank, fn.index("PlanCreatureAuraFollow("))

    def test_chase_hold_does_not_skip_a_mine_map_for_a_tank(self):
        fn = body(MOVEMENT, "bool MovementAction::HoldChaseOutsideKeepout(")
        self.assertIn("!ProximityMineMapListed(bot->GetMapId())", fn)
        self.assertIn("inline bool ProximityMineMapListed", AVOID)

    def test_the_mine_row_is_the_ring_and_never_tank_exempt(self):
        fn = body(KEEPOUT, "inline CreatureAuraKeepout ProximityMineKeepoutRow(", "\n    }\n")
        # #1133: the hold's ring is the reach-aware one the step-out uses, never the reach-free trigger plus margin.
        self.assertIn("float const ring = ProximityMineRingYd(mine, mineReach, botReach);", fn)
        self.assertNotIn("ProximityMineRingYd(mine),", fn)

    def test_stand_pull_walk_is_judged_by_its_path(self):
        fn = body(REACH, "bool ai::StandPullWalkEntersMineRing(")
        self.assertIn("PathEntersAoeHazard", fn)
        # The leash's own MOVE_PATHFINDING walk: one CalculatePath, its GetPath() as-is (it already starts at the bot).
        self.assertIn("PathGenerator path(bot)", fn)
        self.assertIn("path.CalculatePath(x, y, z, false)", fn)
        self.assertIn("PATHFIND_NOPATH", fn)
        self.assertIn("path.GetPath()", fn)
        self.assertNotIn("GetPathTo(", fn)
        # The scan reaches the farthest path point, so a mine on a detour is found.
        self.assertIn("ai::ProximityMineScanYd(mine, farYd)", fn)
        self.assertIn("inline bool PathEntersAoeHazard", AVOID)

    def test_the_mine_row_slice_is_taken_at_the_bots_height(self):
        fn = body(KEEPOUT, "inline bool ProximityMineKeepoutRowAt(", "\n    }\n")
        self.assertIn("if (off >= ring)", fn)
        self.assertIn("std::sqrt(ring * ring - off * off)", fn)


if __name__ == "__main__":
    unittest.main()
