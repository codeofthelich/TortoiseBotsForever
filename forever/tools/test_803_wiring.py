"""Wiring pins for TBF #803: a fight the party cannot finish holds no run gate.

The run leader already lets a fight go when every unit engaged with the party is one the group cannot attack
(`DungeonRun::CombatLetGo`, the same set for 10 s). Three host gates still read the raw combat flag: `skip` refused
`in-fight`, a run gossip/open task refused `in-combat` and paused the run, and `.tb tele` refused `in-combat`.
The pins here prove each gate reads the policy's own answer. The skip's check calls
`DungeonRun::CombatLetGoAllowsSkip` beside its party-combat read, so a later merge that swaps that read
(#856, #813) keeps the let-go rule or fails this pin.

`tools/test_dungeon_run_policy.cpp` proves the pure half: the grace elapses only for that shape, and a rest does not
wait its cap while the party is held by such a unit.

Run: python3 -m unittest forever/tools/test_803_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SRC = ROOT / "forever" / "src"


def text(rel):
    return (SRC / rel).read_text()


def block(source, marker, end_marker):
    start = source.index(marker)
    end = source.index(end_marker, start)
    return source[start:end]


class TheFightIsLetGoForTheHostGates(unittest.TestCase):
    def test_the_party_combat_test_reads_the_policy(self):
        run = text("host/run/TbRun.cpp")
        party = block(run, "bool PartyInCombat(RunRec const& rec)", "// Issue #139")
        self.assertIn("DungeonRun::CombatLetGo(rec.run)", party)
        self.assertLess(party.index("DungeonRun::CombatLetGo"), party.index("InCombatWithPet(bot)"))

    def test_a_run_task_does_not_refuse_or_stop_on_it(self):
        tasks = text("host/run/TbRunTasks.cpp")
        order = block(tasks, "RunRec* const runRec = ownerKind == OwnerKind::Run ? Find(owner) : nullptr;",
                      "if (ownerKind == OwnerKind::Run && bot != lead")
        self.assertIn("DungeonRun::CombatLetGo(runRec->run)", order)
        self.assertIn("bot->IsInCombat() && !combatLetGo", order)
        look = block(tasks, "RunRec* const runRec = task.ownerKind == OwnerKind::Run ? Find(owner) : nullptr;",
                     "o.botAvailable =")
        self.assertIn("DungeonRun::CombatLetGo(runRec->run)", look)
        self.assertIn("o.inCombat = bot->IsInCombat() && !combatLetGo;", tasks)

    def test_the_setup_teleport_lets_a_held_member_out(self):
        h4 = text("host/TbH4.cpp")
        pair = block(h4, "bool const sourceQuiet = run::CombatLetGoFor", "if (!allowDeadDestination")
        self.assertIn("run::CombatLetGoFor(source->GetGUID())", pair)
        self.assertIn("run::CombatLetGoFor(dest->GetGUID())", pair)
        self.assertIn("bot->IsInCombat() && !run::CombatLetGoFor(bot->GetGUID())", h4)

    def test_the_skip_keeps_the_let_go_beside_its_combat_read(self):
        run = text("host/run/TbRun.cpp")
        skip = block(run, "SkipOutcome SkipRun(RunRec& rec", "if (IsPlayerLed(rec) && rec.pl.picked == PlayerLed::kNone)")
        self.assertIn("DungeonRun::CombatLetGoAllowsSkip(rec.run,", skip)
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        helper = block(policy, "TB_RUN_FN bool CombatLetGoAllowsSkip(const Run& r, bool fighting)",
                       "// One tick of that grace")
        self.assertIn("CombatLetGo(r)", helper)

    def test_the_policy_reads_its_own_tick_and_the_rest_stands_down(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        self.assertIn("TB_RUN_FN bool CombatLetGo(const Run& r)", policy)
        rest = block(policy, "bool const combatLetGo = CombatLetGo(r) && !r.heldCombatDue;", "// A pull that brings many joiners")
        self.assertIn("if (combatLetGo)", rest)
        self.assertIn("rest skipped: the party is in combat with units it cannot attack only", rest)
        # The wait is bounded: once the held fight's drop is due, the rest runs instead of waiting for the flags.
        self.assertIn("!r.heldCombatDue", rest)


if __name__ == "__main__":
    unittest.main()
