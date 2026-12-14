"""Wiring pins for `.tb run replan`: stop the run, swap the plan rows (the same all-or-nothing reload as `.tb plan reload`), start again at step N.

The pure verdict (which states refuse) is proven by `forever/tools/test_run_replan_check.cpp`; this file pins the command's one path: the same
reload the plan verb runs (no second copy of it), the stop before the reload and the start AFTER it, the unit rows another live run reads kept as
they are, the reply's fields, the `replan` event on the new record, and that nothing on the path teleports the party.

Run: python3 -m unittest forever/tools/test_run_replan_wiring.py
"""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
CHECK_CPP = ROOT / "forever/tools/test_run_replan_check.cpp"


def text(rel):
    return (ROOT / rel).read_text()


def check_pure():
    gxx = shutil.which("g++") or shutil.which("c++")
    if not gxx:
        return "no C++ compiler"
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "test_run_replan_check"
        build = subprocess.run([gxx, "-std=c++17", "-O1", "-Wall", "-Wextra", "-I", str(ROOT), str(CHECK_CPP), "-o", str(exe)],
                               capture_output=True, text=True)
        if build.returncode != 0:
            raise AssertionError("test_run_replan_check.cpp does not compile:\n" + build.stderr[-3000:])
        run = subprocess.run([str(exe)], capture_output=True, text=True)
        if run.returncode != 0 or "checks, 0 failed" not in run.stdout:
            raise AssertionError("the replan check failed:\n" + run.stdout + run.stderr)
    return None


def replan_path():
    commands = text("forever/src/host/run/TbRunCommands.cpp")
    start = commands.index("// ---- replan: stop, swap the plan rows")
    return commands[start:commands.index('if (verb == "skip")', start)]


class RunReplanWiring(unittest.TestCase):
    def test_the_run_verb_knows_replan(self):
        commands = text("forever/src/host/run/TbRunCommands.cpp")
        self.assertIn('verb != "replan"', commands)
        self.assertIn(".tb run start <leader> <plan>", commands)
        self.assertIn("| replan <leader> [from step <N> | from leg <leg>]", commands)

    def test_the_reload_is_one_shared_function(self):
        plan_commands = text("forever/src/host/run/TbPlanCommands.cpp")
        header = text("forever/src/host/run/TbPlanCommands.h")
        self.assertIn("PlanSwap ReloadPlansNow(std::string const& keepUnitsFor = std::string());", header)
        self.assertIn("PlanSwap ReloadPlansNow(std::string const& keepUnitsFor)", plan_commands)
        reload_body = plan_commands[plan_commands.index("PlanSwap ReloadPlansNow("):]
        self.assertIn("FillUnitReloadHost(host, veto, EntriesOfRunsInProgress());", reload_body)
        self.assertIn("ai::ReloadDungeonPlans(PlansInUse(), &host)", reload_body)
        # The plan verb calls the shared function instead of reading the tables itself, and without a keeper: it swaps for the whole server.
        verb_body = plan_commands[plan_commands.index("if (verb == Verb::Reload)"):plan_commands.index("ai::DungeonPlan const* plan = FindPlan(")]
        self.assertIn("ReloadPlansNow()", verb_body)
        self.assertNotIn("ai::ReloadDungeonPlans(", verb_body)

    def test_the_replan_stops_before_the_reload_and_starts_after_it(self):
        body = replan_path()
        self.assertIn("StopRun(*rec, nowMs, \"replan\")", body)
        self.assertIn("ReloadPlansNow(may.unitKeeper)", body)
        self.assertIn("PreflightStart(handler, leader, rec->leaderName, rec->planName, from, fromValue, untilArgs)", body)
        self.assertIn("StartRun(leader, check.plan, nowMs, check.fromStep, check.untilStep, check.untilText)", body)
        self.assertLess(body.index("StopRun("), body.index("ReloadPlansNow("))
        self.assertLess(body.index("ReloadPlansNow("), body.index("PreflightStart("))
        self.assertLess(body.index("PreflightStart("), body.index("StartRun("))

    def test_the_stop_is_skipped_for_an_ended_run(self):
        body = replan_path()
        self.assertIn("if (!Ended(*rec))", body)
        stopped = body.index("if (!Ended(*rec))")
        self.assertLess(stopped, body.index("StopRun("))
        self.assertLess(body.index("StopRun("), body.index("ReloadPlansNow("))

    def test_the_refusals_come_before_the_stop(self):
        body = replan_path()
        preflight = body.index("PreflightReplan(rec)")
        self.assertLess(preflight, body.index("StopRun("))
        self.assertIn("ReplanPreflight const may = PreflightReplan(rec);", body)
        self.assertIn('if (!may.code.empty())', body)

    def test_the_swap_cannot_change_another_runs_unit_rows(self):
        # One unit table serves every run (its packs and its wait_clear guard spawns): with another live run only the rows already in place may go in.
        plan_commands = text("forever/src/host/run/TbPlanCommands.cpp")
        self.assertIn("UnitsUnchangedFor(staged, keepUnitsFor)", plan_commands)
        self.assertIn("SameUnitRows(UnitsOfPlan(plan->name)", plan_commands)
        # Every plan of the table now in use is compared, so a plan the edit drops rows from counts as a changed one.
        self.assertIn("for (ai::DungeonPlan const* plan : ai::GetDungeonPlans().All())", plan_commands)
        unit_header = text("forever/src/host/run/TbPlanUnits.h")
        self.assertIn("using UnitVeto = std::function<std::string(std::unordered_map<std::string, std::vector<StepUnit>> const& staged)>;", unit_header)
        self.assertIn("void FillUnitReloadHost(ai::PlanReloadHost& host, UnitVeto const& veto = UnitVeto(), std::vector<uint32> const& keepEntries = {});", unit_header)
        units = text("forever/src/host/run/TbPlanUnits.cpp")
        self.assertIn("return veto(staged->units.store);", units)
        # After every row checked, before the install.
        self.assertLess(units.index("if (veto)"), units.index("host.install = [staged]"))

    def test_a_reload_keeps_the_spawns_a_run_in_progress_still_needs(self):
        # A run keeps the plan table it started on, and its boss and pull steps find their spawns in the index the reload builds: an entry the
        # incoming table drops must stay indexed, or that run's boss search reads the boss as absent.
        plan_commands = text("forever/src/host/run/TbPlanCommands.cpp")
        self.assertIn("FillUnitReloadHost(host, veto, EntriesOfRunsInProgress());", plan_commands)
        helper = plan_commands[plan_commands.index("std::vector<uint32> EntriesOfRunsInProgress()"):plan_commands.index("PlanSwap ReloadPlansNow(")]
        self.assertIn("for (ai::DungeonPlan const* plan : PlansInUse())", helper)
        self.assertIn("if (step.entry && std::find(out.begin(), out.end(), step.entry) == out.end())", helper)
        units = text("forever/src/host/run/TbPlanUnits.cpp")
        self.assertIn("staged->index = BuildSpawnIndex(staged->units.store, next, keepEntries);", units)
        self.assertIn("for (uint32 entry : keepEntries)", units)
        # The boot load has no run in progress to keep anything for.
        self.assertIn("staged.index = BuildSpawnIndex(staged.units.store, plans, {});", units)
        # The kept entries enter the wanted set the one pass indexes, next to the incoming table's own steps.
        build = units[units.index("SpawnIndex BuildSpawnIndex("):units.index(">> Plan unit spawn index")]
        self.assertLess(build.index("for (ai::DungeonPlan const* plan : plans.All())"), build.index("for (uint32 entry : keepEntries)"))

    def test_the_keeper_is_another_live_run_of_another_plan(self):
        run_cpp = text("forever/src/host/run/TbRun.cpp")
        body = run_cpp[run_cpp.index("ReplanPreflight PreflightReplan("):run_cpp.index("StartOutcome StartRun(")]
        self.assertIn("if (other->planName != rec->planName && out.unitKeeper.empty())", body)
        self.assertIn("out.unitKeeper = other->leaderName;", body)

    def test_a_fight_of_the_group_as_it_stands_refuses_it(self):
        # A stopped run has no bindings left, so a retry must read the group as it stands: a follower that picked its own fight is in it.
        run_cpp = text("forever/src/host/run/TbRun.cpp")
        self.assertIn("PartyGroupInCombat(InWorld(rec->leader))", run_cpp)
        helper = run_cpp[run_cpp.index("bool PartyGroupInCombat(Player* leader)"):run_cpp.index("bool PartyFighting(RunRec const& rec)")]
        self.assertIn("group->GetMemberSlots()", helper)
        self.assertIn("combat::InFight(FightReadOf(", helper)

    def test_the_replies_name_what_happened(self):
        body = replan_path()
        # swapped=no: nothing restarted
        self.assertIn('end.S("verb", "replan").B("swapped", false).B("restarted", false).T("why", swap.why)', body)
        # swapped=yes restarted=no: the start's own code
        self.assertIn('B("swapped", true).N("changes", int64(swap.changes)).B("restarted", false).S("code", startCode).T("why", why)', body)
        # swapped=yes restarted=yes
        self.assertIn('end.S("verb", "replan").B("swapped", true).N("changes", int64(swap.changes)).B("restarted", true)', body)
        # A refused start may remove the old record before it replies (Create refuses after the removal), so the reply reads a
        # copy taken before StartRun, never `rec` after it.
        self.assertLess(body.index("RunRec const replyRec = *rec;"), body.index("StartRun("))
        self.assertIn("notRestarted(started.code.c_str(), started.detail, replyRec)", body)
        self.assertNotIn("ReplyRun(handler, args, *rec, nowMs, end);", body[body.index("auto const notRestarted"):body.index("ai::DungeonPlan const* plan = FindPlan")])

    def test_the_new_record_gets_the_replan_event(self):
        body = replan_path()
        self.assertIn('NoteReplan(*started.rec, nowMs, int32(check.fromStep), "plan rows reloaded: " + std::to_string(swap.changes) +', body)
        self.assertLess(body.index("StartRun("), body.index("NoteReplan(*started.rec"))
        run_cpp = text("forever/src/host/run/TbRun.cpp")
        self.assertIn('NoteWithUnit(rec, nowMs, "replan", step, -1, why);', run_cpp)
        header = text("forever/src/host/run/TbRun.h")
        self.assertIn("void NoteReplan(RunRec& rec, uint32 nowMs, int32 step, std::string const& why);", header)
        self.assertIn("bag-clear | replan | event-hp", header)

    def test_the_default_restart_follows_the_row_and_an_explicit_from_wins(self):
        # The standalone check proves the row match: an inserted row refuses the default; the same list restarts where it stood.
        if not (shutil.which("g++") or shutil.which("c++")):
            self.skipTest("no C++ compiler")
        self.assertIsNone(check_pure())
        body = replan_path()
        # The old list's size and the row the run stood on are read before the stop replaces the record's plan and index.
        self.assertIn("size_t const requested = rec->run.step;", body)
        self.assertIn("std::size_t const oldSize = rec->run.plan ? rec->run.plan->steps.size() : 0;", body)
        self.assertIn("rec->run.plan->steps[requested].leg", body)
        self.assertIn("rec->run.plan->steps[requested].seq", body)
        self.assertLess(body.index("oldSize"), body.index("StopRun("))
        # Only the default consults the new list; an explicit `from step`/`from leg` skips that decision and starts where the words say.
        guard = body[body.index("if (!placed)"):body.index("DungeonRun::StartFrom const from")]
        self.assertIn("DefaultRestartStep(steps, oldSize", guard)
        self.assertIn("notRestarted(settled.code", guard)
        self.assertIn('"the reload changed the step list: pass from step "', guard)
        self.assertIn("std::to_string(requested)", guard)
        self.assertIn("std::to_string(int(oldLeg))", guard)
        self.assertNotIn("DefaultRestartStep(", body[:body.index("if (!placed)")])
        self.assertIn("DungeonRun::StartFrom const from = placed ? parsed.from : DungeonRun::StartFrom::Step;", body)
        self.assertIn("std::string const fromValue = placed ? parsed.value : std::to_string(current);", body)

    def test_the_words_are_the_starts_own_helpers(self):
        commands = text("forever/src/host/run/TbRunCommands.cpp")
        self.assertIn('untilArgs = DungeonRun::TakeUntil(joined);', commands)
        self.assertIn("DungeonRun::ParseStartArgs(Lower(rec->planName) + (replanRest.empty() ? \"\" : \" \" + replanRest))", commands)

    def test_the_path_neither_teleports_nor_moves_the_party(self):
        body = replan_path()
        for forbidden in ("Teleport", "TeleportBot", "Summon", "h4::"):
            self.assertNotIn(forbidden, body)

    def test_the_until_of_the_old_run_is_not_carried_over(self):
        # `untilArgs` is filled only from the words typed on the replan line, and the start's preflight resolves it against the new plan.
        body = replan_path()
        self.assertIn("untilArgs)", body)
        self.assertNotIn("rec->run.until", body)

    def test_the_command_is_documented(self):
        self.assertIn(".tb run replan <leader>", text("forever/docs/TB-COMMANDS.md"))
        self.assertIn(".tb run replan", text("docs/play/dungeon-run-leader.md"))
        self.assertIn(".tb run replan", text("docs/play/commands/commander.md"))


if __name__ == "__main__":
    unittest.main()
