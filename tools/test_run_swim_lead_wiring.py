"""The member's swim hand-off fallback (MovementActions.cpp SwimHandoff) and the wet target of a run move.

Blackfathom Deeps 2026-12-06: members of a bot-led run logged ``swim hand-off refused (core path: clipped)``
while the lead swam, because their own core route was clipped to nothing. The fallback swims the lead's
live line instead. This pins the glue the pure policy cannot:
- it runs only with ``AiPlayerbot.DungeonRunSwim`` on (off: the old clipped refusal, byte for byte);
- the line must be in sight (the core line's own check) and no hostile's combat reach or hazard's range may
  touch it, read by the same rules ClipPath applies (the clip itself cannot screen a two-point line: its
  window start skips the bot's own spot, so the line would reduce to its end);
- a blocked or touched line keeps the old refusal, named after the check;
- a run move's destination counts as wet only when its liquid status says the point is IN the liquid, so a
  point over a pool (a bridge) keeps the land rule and the 80-yd wet-stretch cap.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
MOVES = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
ORDERS = (ROOT / "forever/src/host/run/TbRunOrders.cpp").read_text()
LIQUID = (ROOT / "forever/src/host/run/TbRunLiquid.h").read_text()

LEAD_START = "// The clip cut the core's route to nothing"
LEAD_END = "return SwimHandoffResult::Refused;\n            }"


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class LeadRouteWiringTest(unittest.TestCase):
    def setUp(self):
        self.lead = body(MOVES, LEAD_START, LEAD_END)
        self.launch = self.lead.index("Movement::MoveSplineInit init(bot);")

    def test_the_swim_knob_gates_the_fallback(self):
        # The D2 fallback is behind AiPlayerbot.DungeonRunSwim: with the knob off a clipped core route keeps
        # the old refusal and the member never gets a new line.
        self.assertIn("if (ai::DungeonRunSwimOn(bot->GetMapId()) && lead && lead->IsAlive()", self.lead)
        self.assertLess(self.lead.index("ai::DungeonRunSwimOn(bot->GetMapId()) && lead"), self.launch)
        self.assertIn('char const* refusal = "clipped";', self.lead)
        self.assertIn('LogSwimHandoffRefused(bot, lastMove, "core path", refusal', self.lead)
        # The refusal is the one the old code logged, and it is logged once, after the branch.
        self.assertEqual(self.lead.count("LogSwimHandoffRefused(bot, lastMove, \"core path\""), 1)

    def test_the_line_must_be_in_sight(self):
        self.assertIn("if (!MapLineOfSight(map, startPos.getX(), startPos.getY(), startPos.getZ(), leadPos.getX(),",
                      self.lead)
        self.assertIn("leadPos.getY(), leadPos.getZ(), false))", self.lead)
        self.assertIn('refusal = "clipped (lead line blocked)";', self.lead)
        self.assertLess(self.lead.index("MapLineOfSight"), self.launch)

    def test_the_line_must_be_clear_of_enemies_and_hazards(self):
        self.assertIn('refusal = "clipped (lead line clipped)";', self.lead)
        self.assertIn("else if (RunLeadLineBlocked(ai, bot, ignoreEnemyTargets, startPos, leadPos))", self.lead)
        self.assertLess(self.lead.index("RunLeadLineBlocked(ai, bot"), self.launch)
        blocked = body(MOVES, "bool RunLeadLineBlocked(", "\n    }\n")
        # ClipPath's own rules, at every sample: the same target list (combat and a dead bot empty it), the
        # same level gate and combat reach, hostility and sight, the same hazard radius.
        self.assertIn('AI_VALUE_LAZY(std::list<ObjectGuid>, "possible attack targets")', blocked)
        self.assertIn('AI_VALUE(std::list<HazardPosition>, "hazards")', blocked)
        self.assertIn("!ai->IsStateActive(BotState::BOT_STATE_COMBAT)", blocked)
        self.assertIn("unit->GetLevel() > mover->GetLevel() + 5", blocked)
        self.assertIn("unit->GetCombatReach()", blocked)
        self.assertIn("unit->IsHostileTo(mover)", blocked)
        self.assertIn("unit->IsWithinLOSInMap(mover)", blocked)
        self.assertIn("hazard.second * hazard.second", blocked)
        self.assertIn("kStepYd = 1.5f", blocked)
        self.assertIn("i <= steps", blocked)
        # Not a ClipPath call: a two-point line has no point between its ends for it to read.
        self.assertNotIn(".ClipPath(", blocked)


class WetTargetWiringTest(unittest.TestCase):
    def test_the_wet_target_is_a_point_in_the_liquid(self):
        start = ORDERS.index("bool const wetTarget =")
        block = ORDERS[start:ORDERS.index("if (wetTarget)", start)]
        self.assertIn("liquid::WetTargetOf(check.pointProbe.status, check.pointProbe.typeFlags, "
                      "check.pointProbe.damageSpell)", block)
        # The old read took any liquid status, ABOVE_WATER included: a bridge across a pool dropped the cap.
        self.assertNotIn("status != 0", block)
        rule = body(LIQUID, "inline bool WetTargetOf(", "\n}\n")
        self.assertIn("(status & (kWaterWalkBit | kInWaterBit | kUnderWaterBit)) != 0", rule)
        self.assertIn("SwimWaterOf(typeFlags, damageSpell)", rule)
        self.assertNotIn("kAboveWaterBit", rule)
        self.assertNotIn("0x01", rule)


if __name__ == "__main__":
    unittest.main()
