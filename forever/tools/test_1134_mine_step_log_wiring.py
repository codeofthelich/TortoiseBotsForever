"""Wiring pins for #1134: the mine step-out and the tank hold write one line each.

The live Gnomeregan proof (#1133) could not tell whether the step-out ran: AvoidAoeAction had no log line on any path, so
"no mine text in the log" was expected either way. The rule is covered by the pure policy tests (tools/test_avoid_aoe_policy.cpp,
ProximityMineAvoidedBy) and these pins cover the glue no standalone test can run:

  * AvoidTriggerNpc keeps the mine it chose to leave (guid, armed state, arming time left, lead time, distance, ring) so
    Execute can log the decision it took;
  * Execute logs one [BOT] mine-step line per mine per 2 s, with the moved / last-resort / no-landing result the step ended in;
  * the hold continue (the avoid check refused) logs one [BOT] mine-hold line per mine per bot, pruned when the mine is gone
    and cleared when the fight ends.

Logging only: the pinned code paths are the ones the behaviour already took.

Run: python3 -m unittest forever/tools/test_1134_mine_step_log_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
MOVEMENT = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
HEADER = (ROOT / "ai/playerbot/strategy/actions/MovementActions.h").read_text()

MINE_STEP_FORMAT = ("[BOT] mine-step %s tank=%d combat=%d mine=%u armed=%d left=%d lead=%u "
                    "dist=%.1f ring=%.1f result=%s")
MINE_HOLD_FORMAT = "[BOT] mine-hold %s mine=%u dist=%.1f ring=%.1f"


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class MineStepLogWiring(unittest.TestCase):
    def setUp(self):
        self.trigger = body(MOVEMENT, "bool AvoidAoeAction::AvoidTriggerNpc(", "\nbool AvoidAoeAction::StrafeToSafety(")
        self.execute = body(MOVEMENT, "bool AvoidAoeAction::Execute(Event& event)", "\nvoid AvoidAoeAction::RecallPetFromHazard(")
        self.step_log = body(MOVEMENT, "void AvoidAoeAction::LogMineStep(", "\nvoid AvoidAoeAction::LogMineHold(")
        self.hold_log = body(MOVEMENT, "void AvoidAoeAction::LogMineHold(", "\nbool AvoidAoeAction::AvoidAuraWithDynamicObj(")

    def test_the_step_line_carries_every_decision_input(self):
        self.assertIn('"' + MINE_STEP_FORMAT + '"', self.step_log)
        # the arguments stand in the format's order: bot, tank, combat, mine guid low, armed, left, lead, dist, ring, result
        args = self.step_log[self.step_log.index(MINE_STEP_FORMAT) + len(MINE_STEP_FORMAT):]
        args = args[:args.index(");")]
        order = ["bot->GetName().c_str()", "PlayerbotAI::IsTank(bot) ? 1 : 0", "bot->IsInCombat() ? 1 : 0",
                 "hazardMine.GetCounter()", "hazardMineArmed ? 1 : 0", "int(hazardMineLeftMs)",
                 "hazardMineLeadMs", "hazardMineDist", "hazardMineRingYd", "result"]
        last = -1
        for arg in order:
            at = args.index(arg)
            self.assertGreater(at, last, f"{arg} out of the format's order")
            last = at

    def test_the_three_results_are_named(self):
        for result in ('"no-landing"', '"last-resort"', '"moved"'):
            self.assertIn(result, self.step_log)

    def test_one_line_per_mine_per_two_seconds(self):
        self.assertIn("hazardMine == mineStepLogMine", self.step_log)
        self.assertIn("WorldTimer::getMSTimeDiff(mineStepLogMs, nowMs) < 2000", self.step_log)
        self.assertIn("mineStepLogMine = hazardMine;", self.step_log)

    def test_the_mine_the_step_leaves_is_kept_for_the_line(self):
        for field in ("hazardMine = guid;", "hazardMineArmed = armed;", "hazardMineLeftMs = armingLeftMs;",
                      "hazardMineLeadMs = leadMs;", "hazardMineDist = bot->GetExactDist(unit);",
                      "hazardMineRingYd = circle.radius;"):
            self.assertIn(field, self.trigger)

    def test_the_line_is_written_only_for_a_mine(self):
        self.assertIn("if (hazardIsMine)\n        LogMineStep(outcome, moved);", self.execute)
        self.assertIn("AoeStepOutcome outcome = AoeStepOutcome::None;", self.execute)

    def test_the_last_resort_exit_is_the_one_result_marked(self):
        strafe = body(MOVEMENT, "bool AvoidAoeAction::StrafeToSafety(", "\nbool FleeWithPetAction::Execute(")
        last_resort = body(strafe, "if (!bestMineRoute.empty() &&", "return false;")
        self.assertIn("*outcome = AoeStepOutcome::LastResort;", last_resort)
        self.assertEqual(strafe.count("*outcome = AoeStepOutcome::Moved;"), 3)


class MineHoldLogWiring(unittest.TestCase):
    def setUp(self):
        self.trigger = body(MOVEMENT, "bool AvoidAoeAction::AvoidTriggerNpc(", "\nbool AvoidAoeAction::StrafeToSafety(")
        self.hold_log = body(MOVEMENT, "void AvoidAoeAction::LogMineHold(", "\nbool AvoidAoeAction::AvoidAuraWithDynamicObj(")

    def test_the_hold_line_is_written_at_the_avoid_refusal(self):
        refusal = body(self.trigger, "if (!ProximityMineAvoidedBy(", "if (!inside)")
        self.assertIn("LogMineHold(guid, bot->GetExactDist(unit), circle.radius);", refusal)
        self.assertIn("continue;", refusal)

    def test_the_hold_line_is_a_tank_in_combat_inside_the_ring(self):
        refusal = body(self.trigger, "if (!ProximityMineAvoidedBy(", "if (!inside)")
        self.assertIn("if (inside && PlayerbotAI::IsTank(bot) && bot->IsInCombat())", refusal)

    def test_the_hold_line_carries_mine_distance_and_ring(self):
        self.assertIn('"' + MINE_HOLD_FORMAT + '"', self.hold_log)
        self.assertIn("mine.GetCounter()", self.hold_log)
        self.assertIn("bot->GetName().c_str()", self.hold_log)

    def test_a_hold_is_logged_once_per_mine(self):
        self.assertLess(self.hold_log.index("mineHoldLogged.insert(mine).second"), self.hold_log.index("sLog.outBasic"))
        self.assertIn("if (!mineHoldLogged.insert(mine).second)\n        return;", self.hold_log)

    def test_the_held_set_is_pruned_and_cleared_with_the_fight(self):
        flush = body(self.trigger, "if (!mineHoldLogged.empty())", "for (ObjectGuid const& guid : triggers)")
        self.assertIn("if (!bot->IsInCombat())\n            mineHoldLogged.clear();", flush)
        self.assertIn("it = mineHoldLogged.erase(it);", flush)


class LoggingOnlyWiring(unittest.TestCase):
    def test_the_mine_diagnostics_are_never_a_decision_input(self):
        # The mine block must decide on the policy and the ring only: the fields the line reads are written, never tested.
        trigger = body(MOVEMENT, "if (ProximityMine const* mine = unit->IsCreature()", "// Selectable spinning bosses")
        decision = body(trigger, "if (!ProximityMineAvoidedBy(", "hazardIsMine = true;")
        for field in ("hazardMineArmed", "hazardMineLeftMs", "hazardMineLeadMs", "hazardMineDist", "hazardMineRingYd"):
            self.assertNotIn(field, decision)

    def test_the_header_declares_both_log_helpers(self):
        self.assertIn("void LogMineStep(AoeStepOutcome outcome, bool moved);", HEADER)
        self.assertIn("void LogMineHold(ObjectGuid const& mine, float dist, float ringYd);", HEADER)


if __name__ == "__main__":
    unittest.main()
