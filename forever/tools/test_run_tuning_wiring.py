#!/usr/bin/env python3
"""Wiring pins for the run's live tuning (`.tb run` reloadable `TortoiseBots.Run.*` keys).

The run reads its numbers at the point of use (runtime/DungeonRunTuning.h), the host re-reads the keys on every config
load (forever/src/host/run/TbRunTuning.cpp), and `.tb run status all` says `tuning=default|custom`. These checks pin the
shipped defaults in the template, the loader reads, both config-load call sites and the absence of a cached `Tuning()`.

Run: python3 -m unittest forever/tools/test_run_tuning_wiring.py
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
CONF = ROOT / "forever" / "conf" / "tortoisebots.conf.dist"
LOADER = ROOT / "forever" / "src" / "host" / "run" / "TbRunTuning.cpp"
SCRIPTS = ROOT / "forever" / "src" / "TbScripts.cpp"
POLICY = ROOT / "runtime" / "DungeonRunPolicy.h"
COMMANDS = ROOT / "forever" / "src" / "host" / "run" / "TbRunCommands.cpp"

# Every key of the tuning table and the default the template ships (the run's own constants).
DEFAULTS = {
    "RestLines": "80 50 35 90 80 60",
    "LightRestLines": "60 35 25 75 60 45",
    "WalkFloorHealthPct": "50",
    "RestCapSec": "60",
    "PatrolWaitSec": "60",
    "PatrolLapSec": "90",
    "PatrolWaitCapSec": "1800",
    "PullStallSec": "180",
    "IdleStallSec": "90",
    "WalkMovingCapSec": "120",
    "DeepUnitYd": "5.0",
    "WadeDepthYd": "2.03128",
    "StandHoldRecallSec": "0",
    "StealthPassedDeadClear": "0",
}


def function_body(source, signature_regex):
    m = re.search(signature_regex, source)
    assert m, f"function not found: {signature_regex}"
    start = source.index("{", m.end())
    depth = 0
    for i in range(start, len(source)):
        if source[i] == "{":
            depth += 1
        elif source[i] == "}":
            depth -= 1
            if depth == 0:
                return source[start:i + 1]
    raise AssertionError("unbalanced braces")


class RunTuningWiring(unittest.TestCase):
    def setUp(self):
        self.conf = CONF.read_text()
        self.loader = LOADER.read_text()

    def test_template_ships_every_key_with_its_default(self):
        for key, default in DEFAULTS.items():
            m = re.search(rf"^TortoiseBots\.Run\.{key}\s*=\s*(.+?)\s*$", self.conf, re.M)
            self.assertIsNotNone(m, f"TortoiseBots.Run.{key} is not set in tortoisebots.conf.dist")
            value = m.group(1).strip('"')
            self.assertEqual(value, default, f"TortoiseBots.Run.{key} ships {value}, not {default}")

    def test_template_documents_the_reload(self):
        # One commented block per key, each saying a running run uses the new value on its next tick.
        for key in DEFAULTS:
            block = re.search(rf"(?:^#.*\n|\n)+^TortoiseBots\.Run\.{key}\s*=", self.conf, re.M)
            self.assertIsNotNone(block, f"TortoiseBots.Run.{key} has no commented block above its line")
            self.assertIn(".reload config", block.group(0), f"TortoiseBots.Run.{key} does not say it is re-read on .reload config")
            self.assertIn("next tick", block.group(0), f"TortoiseBots.Run.{key} does not say a running run uses it on its next tick")

    def test_loader_reads_every_key(self):
        for key in DEFAULTS:
            m = re.search(rf'(?:Get\w+Default|SecondsOf|ReadRestLines|Bounded(?:<[^>]*>)?)\(\s*"TortoiseBots\.Run\.{key}"', self.loader)
            self.assertIsNotNone(m, f"TbRunTuning.cpp does not read TortoiseBots.Run.{key}")

    def test_loader_clamps_and_logs_once(self):
        body = function_body(self.loader, r"void LoadConfig\(\)")
        self.assertIn("TC_LOG_WARN", body)
        self.assertEqual(body.count("TC_LOG_WARN"), 1, "the clamped keys must be named in one log line")
        self.assertIn("SetTuning(tuning)", body)

    def test_both_config_load_sites_call_the_loader(self):
        scripts = SCRIPTS.read_text()
        for signature in (r"void OnConfigLoad\(bool reload\)", r"void OnWorldInitialized\(\)"):
            body = function_body(scripts, signature)
            self.assertIn("TortoiseBots::run::tuning::LoadConfig()", body, f"{signature} does not load the run tuning")
            self.assertIn("#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1", body)

    def test_policy_does_not_cache_the_tuning(self):
        policy = POLICY.read_text()
        self.assertIsNone(re.search(r"\bstatic\b[^\n;]*\bTuning\(\)", policy),
                          "DungeonRunPolicy.h caches Tuning() instead of reading it at the point of use")
        self.assertIn("Tuning().restCapMs", policy)

    def test_status_all_reports_default_or_custom(self):
        body = function_body(COMMANDS.read_text(), r"if \(verb == \"status\" && Lower\(leaderName\) == \"all\"\)")
        self.assertIn('S("tuning"', body)
        self.assertIn("IsDefault(DungeonRun::Tuning())", body)


if __name__ == "__main__":
    unittest.main()
