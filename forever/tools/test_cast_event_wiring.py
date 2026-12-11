#!/usr/bin/env python3
"""Wiring pins for the "Cast" bot_events row (AiPlayerbot.CastEvents).

The cast path cannot run here (no server), so these tests pin what the live proof depends on:
1. A cast the core accepted is counted in the unit overload and the ground overload of PlayerbotAI::CastSpell, after the
   prepare() result was checked and behind the config switch, never before it.
2. The tick closes a window for a bot that stopped casting.
3. The key is read with the code default the shipped config states, and the row carries the documented columns.
4. The pure counting checks (tools/test_cast_event_policy.cpp) build and pass.
"""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
AI = ROOT / "ai" / "playerbot"
POLICY_TEST = ROOT / "tools" / "test_cast_event_policy.cpp"


def text(path):
    return Path(path).read_text()


class CastEventWiringTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.spells = text(AI / "PlayerbotAISpells.cpp")

    def test_unit_overload_counts_after_prepare_accepts(self):
        i = self.spells.index("SpellCastResult spellSuccess = spell->prepare(targets);")
        refused = self.spells.index("if (spellSuccess != SPELL_CAST_OK)", i)
        note = self.spells.index("NoteCastEvent(pSpellInfo, target);", i)
        self.assertGreater(note, refused)
        self.assertLess(note, self.spells.index("PlayAttackEmote(6);", i))
        window = self.spells[self.spells.rindex("if (sPlayerbotAIConfig.castEvents)", 0, note):note]
        self.assertIn("castEvents", window)

    def test_ground_overload_counts_after_prepare_accepts(self):
        i = self.spells.index("SpellCastResult coordPrep = spell->prepare(targets);")
        refused = self.spells.index("if (coordPrep != SPELL_CAST_OK)", i)
        note = self.spells.index("NoteCastEvent(pSpellInfo, nullptr);", i)
        self.assertGreater(note, refused)
        self.assertIn("castEvents", self.spells[self.spells.rindex("if (", 0, note):note])

    def test_no_other_count_site_in_the_cast_overloads(self):
        self.assertEqual(self.spells.count("NoteCastEvent(pSpellInfo,"), 3)  # the unit, game object and x,y,z overloads

    def test_target_kind_is_decided_from_the_spell_and_interactions_are_skipped(self):
        body = self.spells[self.spells.index("void PlayerbotAI::NoteCastEvent"):self.spells.index("void PlayerbotAI::TickCastEvents")]
        self.assertIn("SPELL_EFFECT_OPEN_LOCK", body)
        self.assertIn("SPELL_EFFECT_SKINNING", body)
        self.assertIn("TARGET_FLAG_DEST_LOCATION", body)
        self.assertIn("who.forcedRole = GetForcedRole();", body)
        # The spec is the tree the active kit plays (AiFactory::GetKitSpecTab: forced tab, forced role, spent points), not the value cached at login.
        self.assertIn("AiFactory::GetKitSpecTab(bot, this)", body)
        self.assertNotIn("GetTalentSpec", body)

    def test_kit_rebuild_closes_the_window(self):
        ai = text(AI / "PlayerbotAI.cpp")
        body = ai[ai.index("void PlayerbotAI::ResetStrategies"):]
        body = body[:body.index("removeAllStrategies")]
        self.assertIn("CloseCastEvents();", body)

    def test_window_is_per_bot(self):
        self.assertEqual(self.spells.count("CastEventWindow()"), 3)  # two calls and the definition

    def test_tick_runs_each_bot_update(self):
        ai = text(AI / "PlayerbotAI.cpp")
        body = ai[ai.index("void PlayerbotAI::UpdateAIInternal"):]
        self.assertIn("TickCastEvents();", body[:body.index("\n}\n")])

    def test_row_columns(self):
        i = self.spells.index("void PlayerbotAI::WriteCastRows")
        body = self.spells[i:]
        # One log call for the whole window: one lock, one flush, whatever the number of rows.
        self.assertEqual(body.count('logEventRows(this, "Cast", lines)'), 1)
        self.assertNotIn("logEvent(", body)
        loop_end = body.index('logEventRows(this, "Cast", lines)')
        self.assertNotIn("logEventRows", body[:body.index("for (castevent::CastRow")])
        self.assertGreater(loop_end, body.index("for (castevent::CastRow"))
        for token in ('"rank="', '" target="', '" combat="', '"role="', '" spec="', '"count="'):
            self.assertIn(token, body)

    def test_batch_writer_is_one_log_call(self):
        cfg = text(AI / "PlayerbotAIConfig.cpp")
        body = cfg[cfg.index("void PlayerbotAIConfig::logEventRows"):]
        body = body[:body.index("\n}\n")]
        self.assertEqual(body.count('log("bot_events.csv"'), 1)
        self.assertLess(body.index("for ("), body.index('log("bot_events.csv"'))
        self.assertIn("logEventRows", text(AI / "PlayerbotAIConfig.h"))

    def test_key_default_matches_shipped_config(self):
        cfg = text(AI / "PlayerbotAIConfig.cpp")
        self.assertIn('GetBoolDefault("AiPlayerbot.CastEvents", false)', cfg)
        self.assertIn('GetIntDefault("AiPlayerbot.CastEventWindowSeconds", 60)', cfg)
        dist = text(ROOT / "forever" / "conf" / "aiplayerbot.conf.dist")
        self.assertRegex(dist, r"(?m)^AiPlayerbot\.CastEvents = 0$")
        self.assertRegex(dist, r"(?m)^AiPlayerbot\.CastEventWindowSeconds = 60$")

    @unittest.skipUnless(shutil.which("g++"), "g++ unavailable")
    def test_policy_checks_build_and_pass(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "test_cast_event_policy"
            build = subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-I", str(ROOT), str(POLICY_TEST), "-o", str(binary)],
                                   capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("test_cast_event_policy: all checks passed", run.stdout)


if __name__ == "__main__":
    unittest.main()
