"""Wiring pins for #1248: after a wipe or a resume the party goes back to its last stand point before it rests and pulls.

tools/test_dungeon_run_policy.cpp proves the rules (TestLastReachedStandRowTable_1248, TestPullWipeOffStandTable_1248,
TestPullReturnToStandDueTable_1248, TestPlainPullWipeReturnsToTheStand_1248, TestResumeAtAPullReturnsToTheStand_1248,
TestStrandedTargetTable_1248, TestStrandedTakesTheLastStandRow_1248, TestOtherPartUsesTheLastStandRow_1248,
TestReturnTargetDecisionTable_1248, TestFullWipeKeepsTheSelectedStand_1248, the refused-stand rows). These pins
keep the wiring a standalone policy test does not reach: the wipe regroup decides the stand return, the regroup's end
arms the same return for a resume, a released party may leave the entrance fight, and the stranded/other-part rescues
target the stand row.

Run: python3 -m unittest forever/tools/test_1248_revive_return_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent


def text(rel):
    return (ROOT / rel).read_text()


class ReviveReturnWiring(unittest.TestCase):
    def test_the_wipe_regroup_decides_the_stand_return_for_a_pull_or_boss(self):
        policy = text("runtime/DungeonRunPolicy.h")
        self.assertIn("DecideReturnFor(r, f, fullWipeReturn, deathSpotKnown, false).to == ReturnTo::Stand", policy)
        self.assertNotIn("StandPullWipeOffStand(", policy)

    def test_the_regroups_end_arms_the_stand_return_for_a_resume(self):
        policy = text("runtime/DungeonRunPolicy.h")
        at = policy.index("        // A regroup that ends at a pull or boss row with the party off the stand before it")
        arm = policy[at:policy.index("bool const standRowReturn = wipeReturn && r.wipeReturnStandRow;", at)]
        self.assertIn("if (r.walkBackDue && !WipeReturnDecided(r) && PullReturnToStandDue(r, f))", arm)
        self.assertIn("r.wipeReturnDue = true;\n            r.wipeReturnOwed = true;\n            r.wipeReturnStandRow = true;", arm)
        # ... and the return is read after the arming, so the rescue below sees it.
        self.assertIn("bool const wipeReturn = WipeReturnDecided(r); // a wipe's or a resume's stand return",
                      policy)

    def test_a_released_near_wipe_return_leaves_the_entrance_fight(self):
        policy = text("runtime/DungeonRunPolicy.h")
        self.assertIn("bool const wipeReturnReleases = wipeReturnOwns && !WipeReturnKeepsBodies(r);", policy)
        start = policy.index("inline bool WipeReturnKeepsBodies(")
        body = policy[start:policy.index("inline bool PullReturnToStandDue(", start)]
        self.assertIn("return r.wipeReturnStandRow && StandPullPullRow(r);", body)
        graveyard = policy[policy.index("inline bool WipeGraveyardFight("):]
        graveyard = graveyard[:graveyard.index("for (const UnitFact& u : f.engagedUnits)")]
        self.assertIn("    if (WipeReturnKeepsBodies(r))\n        return false;", graveyard)

    def test_one_return_decision_serves_the_wipe_the_resume_and_the_fallback(self):
        policy = text("runtime/DungeonRunPolicy.h")
        # the pure function, and the three callers that go through its facts-reading wrapper
        self.assertIn("inline ReturnTargetDecision DecideReturnTarget(const ReturnTargetInput& in)", policy)
        wipe = policy[policy.index("inline std::size_t StandRowReturnPoint("):]
        wipe = wipe[:wipe.index("inline std::size_t ReturnStandWalkPoint(")]
        self.assertIn("DecideReturnTarget(in)", wipe)  # a full wipe keeps the selected stand (the return's destination)
        due = policy[policy.index("inline bool PullOffStandAtRow("):]
        due = due[:due.index("// A unit of the current step's own read")]
        self.assertIn("DecideReturnFor(r, f, false, false, r.standRefused).to == ReturnTo::Stand", due)
        walk = policy[policy.index("inline void StartWalkBack("):]
        walk = walk[:walk.index("// Issue #828 (live wipes of Shadowfang Keep")]
        self.assertIn("DecideReturnFor(r, f, false, false, refused)", walk)
        self.assertNotIn("StandPullRowStand(r) && last + 1 == r.step", walk)
        # a refused stand never ends on a proximity shortcut
        self.assertIn("bool const standRowWalkBack = standPending ||", walk)

    def test_a_blocked_stand_pauses_instead_of_a_plain_repull(self):
        policy = text("runtime/DungeonRunPolicy.h")
        at = policy.index("if (r.standWalkBlocked && r.state != State::Paused)")
        self.assertIn("Pause(r, \"wipe return refused: \"", policy[at:at + 400])

    def test_the_refusal_latches_use_the_selected_stand_not_only_a_stand_pull(self):
        policy = text("runtime/DungeonRunPolicy.h")
        self.assertIn("r.strandIdx == WipeReturnStandRowIdx(r) &&", policy)
        self.assertIn("(r.walkBackIdx == standWalkPoint ||", policy)
        self.assertIn("standWalkPoint == static_cast<std::size_t>(-1) && r.walkBackIdx >= r.step", policy)
        # the refusal is read at the selected stand's own point, never at the move waypoint the walk ends on
        self.assertIn("const PlanStep& stand = r.plan->steps[refusedStandIdx];", policy)

    def test_every_way_to_a_pull_goes_through_the_refused_stand_gate(self):
        import re
        policy = text("runtime/DungeonRunPolicy.h")
        # one refusal gate (callers: WalkBack's arrival and the pull guard), one arrival gate (caller: the pull guard), and
        # the pull guard itself, called only by TickBody's pull or boss row dispatch
        self.assertEqual(policy.count("inline bool StandRefusalGate("), 1)
        self.assertEqual(policy.count("inline bool StandArrivalGate("), 1)
        self.assertEqual(policy.count("inline bool StandPullGuard("), 1)
        refusal = [m.start() for m in re.finditer(r"StandRefusalGate\(r, f, dt\)", policy)]
        self.assertEqual(len(refusal), 2)
        arrival = [m.start() for m in re.finditer(r"StandArrivalGate\(r, f, dt, order\)", policy)]
        self.assertEqual(len(arrival), 1)
        calls = [m.start() for m in re.finditer(r"StandPullGuard\(r, f, dt, order\)", policy)]
        self.assertEqual(len(calls), 1)

        def enclosing(at):
            return re.findall(r"\ninline [^\n(]*?(\w+)\(", policy[:at])[-1]

        self.assertEqual(sorted(enclosing(c) for c in refusal), ["StandPullGuard", "WalkBack"])
        self.assertEqual([enclosing(c) for c in arrival], ["StandPullGuard"])
        self.assertEqual([enclosing(c) for c in calls], ["TickBody"])
        # the dispatch guard sits before the only calls of FightStep (a pull or boss row's only entry)
        dispatch = calls[0]
        fight = [m.start() for m in re.finditer(r"FightStep\(r, f, \*s,", policy)]
        self.assertEqual(len(fight), 2)
        self.assertTrue(all(dispatch < at and enclosing(at) == "TickBody" for at in fight))
        self.assertIn("r.phase != Phase::AwaitPull &&", policy[dispatch - 200:dispatch])
        # every function that starts a pull on a unit: none other than the known callers (a new one must be
        # reviewed against the gate before it is added here). TickBody's own call is a wait row's walker pull: a wait
        # row has no stand of its own, and a pull or boss row still passes the dispatch guard above before FightStep.
        pulls = {enclosing(m.start()) for m in re.finditer(r"PullUnit\(r, f,", policy)}
        self.assertEqual(pulls, {"WalkBack", "PackResidueTick", "StandPullAwayWait", "StepFightHoldTick", "FightStep",
                                 "MoveStep", "HoldStep", "TickBody"})

    def test_the_stand_arrival_is_owed_without_the_teleport_return(self):
        policy = text("runtime/DungeonRunPolicy.h")
        self.assertIn("if (standRowReturn && !r.wipeReturnDue)\n            r.standArrivalOwed = true;", policy)
        self.assertIn("!WipeReturnDecided(r) && !WipeReturnApplies(f) && PullOffStandAtRow(r, f)", policy)
        # no move order onto a stand nobody read (the resume gate's filtered read is no read: StandRefusedStandTick)
        gate = policy[policy.index("inline bool StandArrivalGate("):]
        gate = gate[:gate.index("inline bool StandPullGuard(")]
        self.assertLess(gate.index("RescueLiveReachFull(f, stand.x, stand.y, stand.z) == nullptr"),
                        gate.index("order = MoveOrder(stand.x, stand.y, stand.z, false);"))

    def test_the_recovery_rest_waits_for_the_stand_arrival(self):
        policy = text("runtime/DungeonRunPolicy.h")
        # the rest gates sit behind wipeReturnComing: a stand arrival still owed off the stand, and a return that
        # settled on an earlier safe point the party has not reached yet
        self.assertIn(
            "bool const wipeReturnComing = (r.strandDue && r.strandWipe) || StandArrivalPending(r, f) || wipeReturnSettling;",
            policy)
        self.assertEqual(policy.count("inline bool StandArrivalPending("), 1)
        self.assertEqual(policy.count("StandArrivalPending(r, f)"), 1)

    def test_combat_teleports_need_a_revival_and_the_stand_radius(self):
        policy = text("runtime/DungeonRunPolicy.h")
        gate = policy[policy.index("inline bool WipeGraveyardFight("):]
        gate = gate[:gate.index("\n}\n")]
        self.assertIn("!r.wipeDeadSeen", gate)
        self.assertIn("if (f.dead > 0)\n        r.wipeDeadSeen = true;", policy)
        self.assertIn("? kHoldReturnYd : kWipeReturnLandedYd;", policy)

    def test_r10_pins(self):
        policy = text("runtime/DungeonRunPolicy.h")
        # the large-pack rest waits for a return or stand arrival owed, like the other pre-pull rests
        at = policy.index("if (f.lightRest && bigHere && r.bigPackStep != r.step")
        self.assertIn("!combatLetGo && !wipeReturnComing)", policy[at:at + 300])
        # a stranded refusal that targets a later stand resets the replay cursor to that stand
        self.assertIn("if (byStand)\n                    r.walkBackIdx = r.walkBackStart = r.strandIdx;", policy)
        # the teleport's settlement judges a rest or hold stand inside the stand-arrival radius
        self.assertIn("(!settleOnStand || away <= kHoldReturnYd) &&", policy)

    def test_the_stranded_rescue_targets_the_stand_row(self):
        policy = text("runtime/DungeonRunPolicy.h")
        at = policy.index("if (IsPathRefusal(answer) && StrandedLead(r, answer))")
        body = policy[at:policy.index("RequestRescueScan(r, r.strandIdx);", at)]
        self.assertIn("r.strandIdx = StrandedTarget(r);", body)
        self.assertNotIn("r.strandIdx = r.walkBackIdx;", body)

    def test_the_other_part_rescue_starts_from_the_last_stand_row(self):
        policy = text("runtime/DungeonRunPolicy.h")
        at = policy.index("inline std::size_t OtherPartSafePoint(")
        body = policy[at:policy.index("inline OtherPartBlock OtherPartRescueWhyAs(", at)]
        self.assertIn("std::size_t last = LastReachedStandBefore(r, r.step);", body)
        self.assertIn("last = LastReachedOrStart(r);", body)

    def test_a_placed_runs_rescue_still_owes_the_stand(self):
        policy = text("runtime/DungeonRunPolicy.h")
        walk = policy[policy.index("inline void StartWalkBack("):]
        walk = walk[:walk.index("// Issue #828 (live wipes of Shadowfang Keep")]
        # the debt is latched before the rescue can return: the rescue lands short of a rest or hold stand
        debt = walk.index("if (standRow != static_cast<std::size_t>(-1))\n        r.standArrivalOwed = true;")
        self.assertLess(debt, walk.index("if (PlacedRunRescue(r, f))"))
        self.assertEqual(walk.count("PlacedRunRescue(r, f)"), 1)

    def test_a_walk_back_reads_the_stand_before_the_replay_enters_it(self):
        policy = text("runtime/DungeonRunPolicy.h")
        self.assertEqual(policy.count("inline bool StandReplayReadGate("), 1)
        gate = policy[policy.index("inline bool StandReplayReadGate("):]
        gate = gate[:gate.index("\n}\n")]
        self.assertIn("if (!r.standArrivalOwed || r.standRefused || !r.plan)", gate)
        self.assertIn("standIdx != r.walkBackIdx", gate)
        # the read comes first: no walk into a held stand, and a held read is the return's own refusal (the resume
        # gate's filtered read is no read of the stand: RescueLiveReachFull)
        self.assertLess(gate.index("RescueLiveReachFull(f, stand.x, stand.y, stand.z) == nullptr"),
                        gate.index("r.standRefused = true;"))
        self.assertIn("StandPointRefused(f, stand)", gate)
        # the walk to the point (the move that enters the stand) reads it first; the approach hops above do not
        walk = policy[policy.index("inline bool WalkBack("):]
        self.assertIn("if (StandReplayReadGate(r, f, dt))\n        return true;", walk)
        self.assertEqual(walk.count("StandReplayReadGate(r, f, dt)"), 1)
        gate_at = walk.index("StandReplayReadGate(r, f, dt)")
        self.assertLess(walk.index("if (!f.seen && !(r.phase == Phase::Walk"), gate_at)
        self.assertLess(gate_at, walk.index("if (WalkTo(r, f, p.x, p.y, p.z, direct, dt, order))"))


if __name__ == "__main__":
    unittest.main()
