"""Issue #1072: the attackers value asks TrainingDummyPolicy for dummies, and the Turtle id list is gone.

(a) IgnoreTarget passes over a dummy through the policy, and the bot's explicit attack target is what lets an order through.
(b) The old #define id list (cmangos 190013-190015 and Turtle 50514-50516) is not in the glue any more.
(c) The glue's immobile test feeds the policy (default movement, root), and the pure header lists Forever's entries.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
GLUE = (ROOT / "ai/playerbot/strategy/values/AttackersValue.cpp").read_text()
PAT = (ROOT / "ai/playerbot/strategy/values/PossibleAttackTargetsValue.cpp").read_text()
FACTS = (ROOT / "forever/src/host/run/TbRunFacts.cpp").read_text()
DPS = (ROOT / "ai/playerbot/strategy/values/DpsTargetValue.cpp").read_text()
TANK = (ROOT / "ai/playerbot/strategy/values/TankTargetValue.cpp").read_text()
POLICY = (ROOT / "ai/playerbot/policy/combat/TrainingDummyPolicy.h").read_text()
PULL = (ROOT / "ai/playerbot/strategy/actions/PullActions.cpp").read_text()


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class TrainingDummyWiringTest(unittest.TestCase):
    def test_ignore_target_uses_the_policy_with_the_explicit_order(self):
        ignore = body(GLUE, "bool AttackersValue::IgnoreTarget(", "std::string AttackersValue::Format()")
        self.assertIn("IgnoresTrainingDummy(target, playerToCheckAgainst)", ignore)
        self.assertNotIn("DUMMY_ATTACK_NUMBER", ignore)
        helper = body(GLUE, "bool AttackersValue::IgnoresTrainingDummy(", "bool AttackersValue::IgnoreTarget(")
        self.assertIn("IgnoreTrainingDummy(true, orderedTarget)", helper)
        self.assertIn('GetValue<ObjectGuid>("explicit attack target")->Get() == target->GetGUID()', helper)

    def test_possible_attack_targets_gate_skips_no_dummy_assist(self):
        gate = PAT.index("AttackersValue::IgnoresTrainingDummy(target, player)")
        self.assertLess(gate, PAT.index("if (checkAttackerValid)"))

    def test_hop_pull_scan_skips_dummies(self):
        scan = body(FACTS, "void HopCandidates(", "bool GroundUnder(")
        self.assertIn("ai::AttackersValue::IsTrainingDummyUnit(unit)", scan)
        self.assertLess(scan.index("IsTrainingDummyUnit"), scan.index("fx::HopObs h;"))

    def test_dps_raid_mark_pick_skips_unordered_dummy(self):
        self.assertEqual(DPS.count("RtiTargetValue::CalculateFocus();"), 2)
        self.assertIn("rti && AttackersValue::IgnoresTrainingDummy(rti, bot)", DPS)
        self.assertIn("rti && !AttackersValue::IgnoresTrainingDummy(rti, bot)", DPS)

    def test_tank_raid_mark_pick_skips_unordered_dummy(self):
        self.assertIn("AttackersValue::IgnoresTrainingDummy(rti, bot)", TANK)

    def test_focus_rti_list_falls_through_for_an_unordered_dummy_mark(self):
        calc = body(GLUE, "std::list<ObjectGuid> AttackersValue::Calculate()", "if (sPlayerbotAIConfig.shareTargets)")
        self.assertIn("!(rtiTarget && IgnoresTrainingDummy(rtiTarget, bot))", calc)
        self.assertLess(calc.index("IgnoresTrainingDummy"), calc.index("return { rtiTarget->GetGUID() };"))

    def test_old_id_list_is_gone(self):
        for token in ("HEROIC_TRAINING_DUMMY", "APPRENTICE_TRAINING_DUMMY", "EXPERT_TRAINING_DUMMY", "TRAINING_DUMMY_NPC_ENTRY",
                      "THERAMORE_COMBAT_DUMMY", "NAXXRAMAS_COMBAT_DUMMY", "50514", "190013"):
            self.assertNotIn(token, GLUE)

    def test_unit_helper_feeds_the_policy_immobile_facts(self):
        helper = body(GLUE, "bool AttackersValue::IsTrainingDummyUnit(", "bool AttackersValue::IgnoreTarget(")
        for token in ("IDLE_MOTION_TYPE", "UNIT_STATE_ROOT", "IsTrainingDummyCached(TrainingDummyNames()"):
            self.assertIn(token, helper)
        self.assertNotIn("GetScriptName", helper)   # no per-tick string copy

    def test_pull_order_marks_a_dummy_as_ordered(self):
        execute = body(PULL, "bool PullRequestAction::Execute(", "static int ParsePullbackJoinDelay(")
        self.assertIn("IsTrainingDummyUnit(target)", execute)
        self.assertIn('"explicit attack target"', execute)
        valid = execute.index("AttackersValue::IsValid(target, bot, nullptr, false)")
        self.assertLess(execute.index("IsTrainingDummyUnit(target)"), valid)
        self.assertLess(execute.index('"explicit attack target"'), valid)

    def test_pull_order_restores_on_refusal(self):
        execute = body(PULL, "bool PullRequestAction::Execute(", "static int ParsePullbackJoinDelay(")
        refusals = execute[execute.index("AttackersValue::IsValid(target, bot, nullptr, false)"):
                           execute.index("strategy->RequestPull(target)")]
        self.assertGreaterEqual(refusals.count('GetValue<ObjectGuid>("explicit attack target")->Set('), 2)

    def test_pull_end_failure_drops_the_ordered_dummy(self):
        execute = body(PULL, "bool PullEndAction::Execute(", "PositionMap& posMap")
        handover = execute[execute.index("if (landed)"):execute.index("ReleaseHeldPartyNow")]
        failed = handover[handover.index("else"):]
        self.assertIn('"explicit attack target"', failed)
        self.assertIn("pullTarget->GetGUID()", failed)
        self.assertLess(failed.index('"explicit attack target"'), failed.index("const bool fighting"))

    def test_policy_lists_forever_entries(self):
        listed = body(POLICY, "kTrainingDummyEntries[] = {", "};")
        for entry in ("176443", "177469", "5652"):
            self.assertIn(entry, listed)
        for entry in ("50514", "50515", "50516", "190013"):
            self.assertNotIn(entry, listed)


if __name__ == "__main__":
    unittest.main()
