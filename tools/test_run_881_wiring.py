"""PR #881 round 6 (the Gnomeregan wall live recheck): the host-side calls that carry the new behaviour are pinned here, the policy halves
are in tools/test_dungeon_run_policy.cpp and the glue's pure half in forever/tools/test_run_facts.cpp (a host file with a Creature or a Map
cannot be a standalone test).

(0) The run's `step` event carries why= (the note the previous step left, run.note), and a `hold` event is written when a step hold starts
    and ends (DungeonRun::StepHoldText: the rule and the unit or spawn ids), so a live run's events show why a row did or did not advance.
(e) A wait_clear row's guard is read by spawn id: the pure glue asks the world (StepWorld::WaitClearSpawns), the core world answers from the
    preceding pull row's exact matches and the spawn index's spawns inside the radius (SpawnsAroundOnMap), and drops a spawn on its own
    waypoint path (the spawn's own creature_addon PathId).
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
RUN = (ROOT / "forever/src/host/run/TbRun.cpp").read_text()
RUN_HEADER = (ROOT / "forever/src/host/run/TbRun.h").read_text()
FACTS = (ROOT / "forever/src/host/run/TbRunFacts.cpp").read_text()
FACTS_PURE = (ROOT / "forever/src/host/run/TbRunFactsPure.h").read_text()
UNITS = (ROOT / "forever/src/host/run/TbPlanUnits.cpp").read_text()
UNITS_HEADER = (ROOT / "forever/src/host/run/TbPlanUnits.h").read_text()
POLICY = (ROOT / "runtime/DungeonRunPolicy.h").read_text()
COMMANDS_DOC = (ROOT / "forever/docs/TB-COMMANDS.md").read_text()


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class RunEventsExplainTheStep(unittest.TestCase):
    def test_step_event_carries_the_note(self):
        observe = body(RUN, "void Observe(RunRec& rec", "\n}\n")
        self.assertIn('Note(rec, nowMs, "step", int32(run.step), ended);', observe)
        self.assertIn("rec.run.stepEndNote.empty() ? run.note : rec.run.stepEndNote", observe)
        self.assertNotIn('Note(rec, nowMs, "step", int32(run.step));', observe)
        # the note is the one NextStep ended the step with, kept apart from Run::note
        self.assertIn("r.stepEndNote = full;", body(POLICY, "TB_RUN_FN void NextStep(Run& r, const std::string& note)", "\n}\n"))

    def test_hold_event_starts_and_ends(self):
        observe = body(RUN, "void Observe(RunRec& rec", "\n}\n")
        self.assertIn('Note(rec, nowMs, "hold", held, "end: "', observe)
        self.assertIn('Note(rec, nowMs, "hold", int32(run.step), "start: " + holdNow);', observe)
        self.assertIn("run.holdStep == run.step ? run.holdText", observe)
        # the end of a hold is written before the step event it goes with
        self.assertLess(observe.index('"hold"'), observe.index('"step", int32(run.step), ended'))
        self.assertIn("std::string seenHold;", RUN_HEADER)
        self.assertIn("hold |", RUN_HEADER)
        self.assertIn("`hold` (", COMMANDS_DOC)

    def test_policy_sets_the_hold_text_for_the_step_it_ticked(self):
        tick = body(POLICY, "inline std::string TickBody(Run& r, const Facts& f, std::uint32_t dt, const RestLines& lines, bool combatForRounds)\n{",
                    "r.stepFoughtStep = r.step;")
        self.assertIn("r.stepFoughtStep != r.step", tick)
        after = POLICY[POLICY.index("r.holdText = StepHoldText(r, f);"):][:120]
        self.assertIn("r.holdStep = r.step;", after)


class WaitClearReadsItsSpawns(unittest.TestCase):
    def test_pure_glue_asks_the_world(self):
        self.assertIn("virtual bool WaitClearSpawns(ai::PlanStep const&", FACTS_PURE)
        clear = body(FACTS_PURE, "case ai::PlanStepKind::WaitClear:", "case ai::PlanStepKind::WaitObject:")
        self.assertIn("w.WaitClearSpawns(*step, guards)", clear)
        self.assertIn("f.waitClearSpawns = std::move(guards);", clear)

    def test_core_world_reads_by_spawn_id(self):
        self.assertIn("bool WaitClearSpawns(ai::PlanStep const& /*step*/, std::vector<DungeonRun::PackSpawnFact>& out) override", FACTS)
        read = body(FACTS, "bool WaitClearSpawns(ai::PlanStep const& /*step*/", "\n    }\n")
        self.assertIn("_waitRows", read)
        self.assertIn("addon->PathId", read)
        self.assertIn("ReadSpawnFact(row, fact)", read)
        # #946: a waypoint walker is still listed, marked, so the wait may finish it when it runs (GuardFleeFinishable).
        self.assertIn("fact.walksPath = addon && addon->PathId;", read)
        ctor = body(FACTS, "if (step->kind == ai::PlanStepKind::WaitClear)", "_waitRows.push_back")
        self.assertIn("MatchedSpawnsOfStep(*held, before.leg, before.seq)", ctor)
        self.assertIn("SpawnsAroundOnMap(c.map, step->x, step->y, step->z", ctor)
        self.assertIn("kWaitGuardZYd", ctor)

    def test_spawn_index_lookup_exists_and_is_cleared_with_the_index(self):
        self.assertIn("std::vector<SpawnAround> SpawnsAroundOnMap(Map const* map", UNITS_HEADER)
        clear = body(UNITS, "void ClearPlanChecks()", "\n}\n")
        self.assertIn("AroundCache().clear();", clear)


if __name__ == "__main__":
    unittest.main()
