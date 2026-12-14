#!/usr/bin/env python3
"""Wiring pins for #18 dummy parity bench (`.tb arena <bot> dummy [seconds=60] [level=63]`).

Verifies:
1. `TbScripts.cpp` forwards `OnDamageSpell` and `OnDamage` to `TortoiseBots::arena::*`, alongside `OnSpellCast`.
2. `TbArena.cpp` reuses the arena slot/teleport/return machinery for `dummy`, sets boss armour, keeps the dummy
   unkillable via `ResolveUnkillableHit`, keeps it passive by default, orders the bot explicitly onto it, and logs
   `[BENCH] result` and `[BENCH] spell` lines plus a GM chat summary.
3. Give-up / stuck policies (`CombatStuckTrigger`, `GiveUpCombatStuckTarget`, `ReachTargetAction`) exempt an
   explicitly ordered training dummy via `ExemptOrderedTrainingDummyFromGiveUp`.
4. Pure unit tests (`forever/tools/test_arena_pure.cpp`, `forever/tools/test_bench_pure.cpp`) compile and pass when g++ is available.
"""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent


def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")


class BenchWiringTest(unittest.TestCase):
    def test_scripts_forward_damage_hooks_to_arena(self):
        scripts = read("forever/src/TbScripts.cpp")
        on_spell = scripts[scripts.index("void OnDamageSpell("):scripts.index("void OnHealOutcome(")]
        self.assertIn("TortoiseBots::arena::OnDamageSpell(attacker, victim, damage, spellInfo);", on_spell)
        on_dmg = scripts[scripts.index("void OnDamage("):scripts.index("void OnUnitDeath(")]
        self.assertIn("TortoiseBots::arena::OnDamage(attacker, victim, damage);", on_dmg)
        on_cast = scripts[scripts.index("void OnSpellCast("):scripts.index("void OnTextEmote(")]
        self.assertIn("TortoiseBots::arena::OnSpellCast(", on_cast)

    def test_arena_handles_dummy_bench(self):
        arena_cpp = read("forever/src/host/cmd/TbArena.cpp")
        for token in (
            "BossArmorForLevel(",
            "SetStatFlatModifier(UNIT_MOD_ARMOR, BASE_VALUE",
            "REACT_PASSIVE",
            "OrderAttackDummy(",
            "ResolveUnkillableHit(",
            "g_activeBenches",
            "FormatResultLine(",
            "FormatSpellLine(",
            "FormatChatSummary(",
            "ClearDummyOrder(",
            '"attack my target"',
            '"explicit attack target"',
        ):
            self.assertIn(token, arena_cpp)
        # Normal level cap check must not block dummy level=63.
        self.assertIn("(!parsed.dummy && parsed.level > MAX_LEVEL)", arena_cpp)
        # Lock-free early return when no dummy bench is running.
        dmg_spell_body = arena_cpp[arena_cpp.index("void OnDamageSpell("):arena_cpp.index("void OnDamage(")]
        self.assertLess(dmg_spell_body.index("g_activeBenches.load("), dmg_spell_body.index("FightsMutex()"))
        dmg_body = arena_cpp[arena_cpp.index("void OnDamage("):arena_cpp.index("} // namespace arena")]
        self.assertLess(dmg_body.index("g_activeBenches.load("), dmg_body.index("FightsMutex()"))

    def test_give_up_paths_exempt_ordered_training_dummy(self):
        for rel in (
            "ai/playerbot/strategy/triggers/StuckTriggers.h",
            "ai/playerbot/strategy/actions/UnstuckAction.cpp",
            "ai/playerbot/strategy/actions/ReachTargetActions.h",
        ):
            src = read(rel)
            self.assertIn("ExemptOrderedTrainingDummyFromGiveUp(", src, rel)
            self.assertIn("IsTrainingDummyUnit(", src, rel)
            self.assertIn('"explicit attack target"', src, rel)

    def test_docs_mention_dummy_bench(self):
        self.assertIn(".tb arena <bot> dummy", read("docs/server/admin-commands.md"))
        self.assertIn(".tb arena <bot> dummy", read("forever/docs/TB-COMMANDS.md"))

    @unittest.skipUnless(shutil.which("g++"), "g++ unavailable")
    def test_pure_checks_build_and_pass(self):
        for rel in ("forever/tools/test_arena_pure.cpp", "forever/tools/test_bench_pure.cpp"):
            with tempfile.TemporaryDirectory() as tmp:
                binary = Path(tmp) / Path(rel).stem
                build = subprocess.run(
                    ["g++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-I", str(ROOT), str(ROOT / rel), "-o", str(binary)],
                    capture_output=True, text=True,
                )
                self.assertEqual(build.returncode, 0, build.stderr)
                run = subprocess.run([str(binary)], capture_output=True, text=True)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertIn("PASS:", run.stdout)


if __name__ == "__main__":
    unittest.main()
