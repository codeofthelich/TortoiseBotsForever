#!/usr/bin/env python3
"""Wiring pins for the run leader's rescue read (TBF #1013): the pure rules live in TbRunFactsPure.h and a pure check cannot tell
whether the glue still calls them, so this reads TbRunFacts.cpp.

  * ReadRescueFacts asks RescueScanIsRead (a scan over an unloaded grid is no read) after loading the grids round the point;
  * the creature filter, the read and the note's read all place a creature through CreatureHoldSpot, which goes through
    RescueHoldSpot (an evading creature is read at its home) and no longer drops evading creatures;
  * the scan visits kRescueEvadeVisitYd, wider than the filter, so an evader is found by its home;
  * the lone-trash drop (a lone unlisted non-elite unit) serves the resume gate's read only: ReadRescueFacts drops it behind
    loneTrashGate, which the glue fills from Run::rescueScanGate (only ResumeLiveGateTick's requests set it), and the
    wipe-return refusal note's own read passes the gate off, as a landing counts every aggressive unit.

Run: python3 -m unittest forever/tools/test_rescue_read_wiring.py
"""
import os
import re
import unittest

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
SRC = open(os.path.join(ROOT, "forever/src/host/run/TbRunFacts.cpp"), encoding="utf-8").read()


def body(name):
    m = re.search(r"^[\w:<>\*& ]+\b" + re.escape(name) + r"\(.*?\)\s*\n\{\n(.*?)\n\}\n", SRC, re.S | re.M)
    assert m, name
    return m.group(1)


class RescueReadWiring(unittest.TestCase):
    def test_unloaded_grid_is_no_read(self):
        b = body("ReadRescueFacts")
        self.assertIn("map->LoadGridsInRange(x, y, DungeonRun::kRescueEvadeVisitYd)", b)
        self.assertRegex(b, r"if \(!fx::RescueScanIsRead\(GridsLoadedAround\(map, x, y, DungeonRun::kRescueEvadeVisitYd\)\)\)\s*return;")
        self.assertLess(b.index("RescueScanIsRead"), b.index("rescueRead") if "rescueRead" in b else len(b))
        self.assertLess(b.index("RescueScanIsRead"), b.index("VisitAllObjects"))

    def test_the_note_read_loads_its_grids_too(self):
        b = body("NearestPointHostile")
        self.assertIn("map->LoadGridsInRange(x, y, DungeonRun::kRescueEvadeVisitYd)", b)
        self.assertLess(b.index("LoadGridsInRange"), b.index("GridsLoadedAround"))

    def test_evading_creatures_are_read_at_home(self):
        self.assertIn("fx::RescueHoldSpot(creature->IsInEvadeMode(), now, home)", body("CreatureHoldSpot"))
        self.assertNotIn("IsInEvadeMode", SRC[SRC.index("struct RescueHostileNear"):SRC.index("void ReadRescueFacts")])
        self.assertIn("CreatureHoldSpot(static_cast<Creature*>(unit))", SRC)
        read = body("ReadRescueFacts")
        self.assertIn("CreatureHoldSpot(creature)", read)
        self.assertIn("reach.x = at.x;", read)
        self.assertIn("CreatureHoldSpot(creature)", body("NearestPointHostile"))

    def test_units_that_cannot_threaten_are_left_out(self):
        flt = SRC[SRC.index("struct RescueHostileNear"):SRC.index("void ReadRescueFacts")]
        self.assertIn("RescueCreatureIgnored(static_cast<Creature*>(unit), partyLowest, plan)", flt)
        self.assertIn("fx::RescueUnitIgnored(o, partyLowest)", body("RescueCreatureIgnored"))
        self.assertIn("lowest, c.rec ? c.rec->run.plan : nullptr}", body("ReadRescueFacts"))
        self.assertIn("lowest, plan}", body("NearestPointHostile"))
        run = open(os.path.join(ROOT, "forever/src/host/run/TbRun.cpp"), encoding="utf-8").read()
        self.assertIn("NearestPointHostile(lead, p.x, p.y, p.z, unit, &read, run.plan, /*loneTrashGate=*/false)", run)

    def test_lone_trash_is_dropped_only_for_the_resume_gate(self):
        # #1021: the lone-trash drop is the resume gate's check only. ReadRescueFacts drops it behind loneTrashGate, and the glue passes
        # Run::rescueScanGate, which only ResumeLiveGateTick's requests set; a rescue or wipe-return landing counts every aggressive unit.
        self.assertIn("fx::DropLoneTrash(obs)", body("DropLoneTrash"))
        self.assertIn("fx::RescueUnitTrash(o, partyLowest)", body("DropLoneTrash"))
        read = body("ReadRescueFacts")
        self.assertRegex(read,
            r"if \(loneTrashGate\)\n\s+DropLoneTrash\(found, lowest, c\.rec \? c\.rec->run\.plan : nullptr\);")
        self.assertEqual(read.count("DropLoneTrash(found"), 1)
        self.assertIn("ReadRescueFacts(c, rec.run.rescueScanX, rec.run.rescueScanY, rec.run.rescueScanZ, f, "
            "rec.run.rescueScanGate)", SRC)
        # ... and the units that cannot threaten (a critter, a passive one) are left out on both paths.
        self.assertIn("RescueCreatureIgnored(static_cast<Creature*>(unit), partyLowest, plan)", SRC)
        # The note's own read (the wipe-return refusal note) is a landing too: it passes the gate off, so a lone unlisted
        # unit that holds the point is named instead of dropped.
        note = body("NearestPointHostile")
        self.assertRegex(note, r"if \(loneTrashGate\)\n\s+DropLoneTrash\(found, lowest, plan\);")
        self.assertEqual(note.count("DropLoneTrash(found"), 1)
        with open(os.path.join(ROOT, "forever/src/host/run/TbRunFacts.h"), encoding="utf-8") as f:
            header = f.read()
        self.assertIn("ai::DungeonPlan const* plan = nullptr, bool loneTrashGate = false);", header)

    def test_scan_is_wider_than_the_filter(self):
        self.assertEqual(SRC.count("Cell::VisitAllObjects(x, y, map, searcher, DungeonRun::kRescueEvadeVisitYd)"), 2)

    def test_loot_step_scan_uses_requested_corpse_coordinates(self):
        at = SRC.index("else if (rec.run.lootStepScanWanted")
        branch = SRC[at:SRC.index(";", at) + 1]
        self.assertIn("ReadRescueFacts(c, rec.run.rescueScanX, rec.run.rescueScanY, rec.run.rescueScanZ, f, false)", branch)
        self.assertNotIn("restStep->x", branch)


if __name__ == "__main__":
    unittest.main()
