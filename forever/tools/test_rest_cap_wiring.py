#!/usr/bin/env python3
"""Wiring pins for the rest cap extension (TortoiseBots.Run.RestCapExtend): the host reads the key with the same
default the shipped template sets, and the policy's hard cap stays 3 x the rest cap (TortoiseBots.Run.RestCapSec,
60 s by default).

Run: python3 -m unittest forever/tools/test_rest_cap_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent


def text(rel):
    return (ROOT / rel).read_text()


class RestCapWiring(unittest.TestCase):
    def test_option_on_by_default(self):
        facts = text("forever/src/host/run/TbRunFacts.cpp")
        self.assertIn('sConfigMgr->GetBoolDefault("TortoiseBots.Run.RestCapExtend", true)', facts)
        conf = text("forever/conf/tortoisebots.conf.dist")
        self.assertIn("TortoiseBots.Run.RestCapExtend = 1", conf)

    def test_hard_cap_is_three_times_the_rest_cap(self):
        policy = text("runtime/DungeonRunPolicy.h")
        self.assertIn("constexpr std::uint32_t kRestCapMs = 60000;", policy)
        self.assertIn("r.restRowMs < 3u * Tuning().restCapMs", policy)
        self.assertIn("r.restRowMs >= 3u * Tuning().restCapMs", policy)

    def test_extension_needs_a_clear_party_read(self):
        policy = text("runtime/DungeonRunPolicy.h")
        self.assertIn("!f.anyInCombat && f.restHostileRead && !f.restHostileNear && r.restRising", policy)

    def test_hostile_scan_covers_every_member(self):
        facts = text("forever/src/host/run/TbRunFacts.cpp")
        self.assertIn("Cell::VisitAllObjects(centre, searcher, restScanYd);", facts)
        self.assertIn("if (bot != c.lead && bot->GetDistance(c.lead) > restCoveredYd)", facts)
        self.assertIn("if (bot != c.lead && holds(bot))", facts)

    def test_pause_names_why_the_extension_did_not_wait_on(self):
        policy = text("runtime/DungeonRunPolicy.h")
        self.assertIn("RestCapWhyNote(r)", policy)
        self.assertIn("the extension is off, TortoiseBots.Run.RestCapExtend = 0", policy)
        self.assertIn('"no reading the party was short of rose over a 10 s window"', policy)


if __name__ == "__main__":
    unittest.main()
