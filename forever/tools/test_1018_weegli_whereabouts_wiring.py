#!/usr/bin/env python3
"""Wiring pins for #1018: a gossip refusal "no-npc" names what the map's instance script holds for the entry.

Weegli Blastfuse never came within the 40 yd search after Zul'Farrak's pyramid event in two live runs, and the refusal could not say whether he
lay dead far away or stood alive beyond the search. The words are pure (forever/src/host/run/TbRunTasksPure.h GossipNpcWhereText, tested in
forever/tools/test_run_tasks.cpp; the policy half in tools/test_dungeon_run_policy.cpp); these checks pin the glue: the refusal appends the
answer, the lookup guards a script that does not key creatures by entry, and it reads the respawn timer of a body.

Run: python3 -m unittest forever/tools/test_1018_weegli_whereabouts_wiring.py
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
TASKS = (ROOT / "forever" / "src" / "host" / "run" / "TbRunTasks.cpp").read_text()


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


class WeegliWhereaboutsWiring(unittest.TestCase):
    def test_refusal_appends_the_whereabouts(self):
        body = function_body(TASKS, r"OrderAnswer BeginTask\(")
        # A gossip's refusal appends the instance-script whereabouts; a quest step's buy/quest order (the same by-entry
        # refusal) does not, so the call is guarded by isGossip.
        m = re.search(r"Refuse\(GossipOrder::kCodeNoNpc, \"No living NPC of entry \"[^;]*GossipNpcWhereabouts\(bot, order\.spec\.entry\)", body, re.S)
        self.assertIsNotNone(m, "the by-entry no-npc refusal does not append GossipNpcWhereabouts")
        self.assertIn("isGossip ? GossipNpcWhereabouts(bot, order.spec.entry)", body)

    def test_lookup_is_guarded_for_scripts_not_keyed_by_entry(self):
        body = function_body(TASKS, r"std::string GossipNpcWhereabouts\(Player\* bot, uint32 entry\)")
        self.assertIn("GetInstanceScript()", body)
        self.assertIn("GetGuidData(entry)", body)
        self.assertIn("guid.IsEmpty()", body)
        self.assertIn("IsCreature()", body)
        self.assertIn("npc->IsInWorld()", body)
        self.assertIn("npc->GetEntry() != entry", body)  # a script keyed by data index may hand back another creature

    def test_body_carries_distance_and_respawn_timer(self):
        body = function_body(TASKS, r"std::string GossipNpcWhereabouts\(Player\* bot, uint32 entry\)")
        self.assertIn("GetRespawnTime()", body)
        self.assertIn("bot->GetDistance(npc)", body)
        self.assertIn("GossipNpcWhereText(", body)


if __name__ == "__main__":
    unittest.main()
