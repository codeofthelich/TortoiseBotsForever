#!/usr/bin/env python3
"""Wiring pins for #18 per-role GCD reaction metrics (AiPlayerbot.ReactionMetrics).

Verifies:
1. `AiPlayerbot.ReactionMetrics` defaults to false/0 in code and shipped config.
2. Accepted-cast hooks run right after `prepare()` succeeds at all 3 `CastSpell` overloads behind `reactionMetrics`.
3. AI turn-end check runs in `PlayerbotAI::UpdateAIInternal` after `DoNextAction`, and interrupts/resets/pushbacks
   update `m_reactionGcd`.
4. `BotMgr::Update` emits `TakeReactionMetricLines()` once per minute via `TC_LOG_INFO("tortoisebots", ...)`.
5. Pure policy test (`tools/test_reaction_metrics_policy.cpp`) compiles and passes when g++ is available.
"""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent


def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")


class ReactionMetricsWiringTest(unittest.TestCase):
    def test_config_default_and_shipped_template(self):
        cfg_h = read("ai/playerbot/PlayerbotAIConfig.h")
        cfg_cpp = read("ai/playerbot/PlayerbotAIConfig.cpp")
        dist = read("forever/conf/aiplayerbot.conf.dist")
        self.assertIn("bool reactionMetrics = false;", cfg_h)
        self.assertIn('GetBoolDefault("AiPlayerbot.ReactionMetrics", false)', cfg_cpp)
        self.assertRegex(dist, r"(?m)^AiPlayerbot\.ReactionMetrics = 0$")

    def test_cast_spell_overloads_record_accepted_casts(self):
        spells = read("ai/playerbot/PlayerbotAISpells.cpp")
        self.assertEqual(spells.count("NoteReactionMetricCast(pSpellInfo,"), 3)
        for anchor, check in (
            ("SpellCastResult spellSuccess = spell->prepare(targets);", "if (spellSuccess != SPELL_CAST_OK)"),
            ("SpellCastResult spellSuccess = spell->prepare(targets);", "if (spellSuccess != SPELL_CAST_OK)"),
            ("SpellCastResult coordPrep = spell->prepare(targets);", "if (coordPrep != SPELL_CAST_OK)"),
        ):
            idx = spells.index(anchor)
            if anchor == "SpellCastResult spellSuccess = spell->prepare(targets);":
                # Check both the unit and GO overloads.
                first_refused = spells.index("if (spellSuccess != SPELL_CAST_OK && !wandShootQueued)", idx)
                first_note = spells.index("NoteReactionMetricCast(pSpellInfo,", idx)
                self.assertGreater(first_note, first_refused)
                second_idx = spells.index(anchor, idx + 1)
                second_refused = spells.index(check, second_idx)
                second_note = spells.index("NoteReactionMetricCast(pSpellInfo,", second_idx)
                self.assertGreater(second_note, second_refused)
            else:
                refused = spells.index(check, idx)
                note = spells.index("NoteReactionMetricCast(pSpellInfo,", idx)
                self.assertGreater(note, refused)

    def test_ai_lifecycle_hooks(self):
        ai_cpp = read("ai/playerbot/PlayerbotAI.cpp")
        update_body = ai_cpp[ai_cpp.index("void PlayerbotAI::UpdateAIInternal("):ai_cpp.index("void PlayerbotAI::HandleTeleportAck(")]
        self.assertIn("DoNextAction(minimal);", update_body)
        self.assertIn("TickReactionMetrics();", update_body)
        self.assertGreater(update_body.index("TickReactionMetrics();"), update_body.index("DoNextAction(minimal);"))
        self.assertIn("m_reactionGcd.OnCastDelayed(delayMs);", ai_cpp)
        self.assertIn("m_reactionGcd.Reset();", ai_cpp)

    def test_botmgr_dumps_every_minute(self):
        mgr_h = read("forever/src/TbBotMgr.h")
        mgr_cpp = read("forever/src/TbBotMgr.cpp")
        brain_h = read("forever/src/host/TbEngineBrain.h")
        brain_cpp = read("forever/src/host/TbEngineBrain.cpp")
        self.assertIn("_reactionMetricsElapsedMs", mgr_h)
        self.assertIn("_reactionMetricsElapsedMs >= 60u * 1000u", mgr_cpp)
        self.assertIn("engine::TakeReactionMetricLines()", mgr_cpp)
        self.assertIn('TC_LOG_INFO("tortoisebots", "{}", line);', mgr_cpp)
        self.assertIn("TakeReactionMetricLines();", brain_h)
        self.assertEqual(brain_cpp.count("TakeReactionMetricLines()"), 2)  # ON + OFF stub

    def test_docs_mention_reaction_metrics(self):
        self.assertIn("AiPlayerbot.ReactionMetrics", read("docs/server/settings/logging.md"))
        self.assertIn("[REACTION] gcd", read("forever/docs/TB-COMMANDS.md"))

    @unittest.skipUnless(shutil.which("g++"), "g++ unavailable")
    def test_policy_checks_build_and_pass(self):
        policy_test = ROOT / "tools" / "test_reaction_metrics_policy.cpp"
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "test_reaction_metrics_policy"
            build = subprocess.run(
                ["g++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-I", str(ROOT), str(policy_test), "-o", str(binary)],
                capture_output=True, text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("PASS:", run.stdout)


if __name__ == "__main__":
    unittest.main()
