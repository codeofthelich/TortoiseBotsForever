"""Blackmaw Hold's resurrection entrance: a wipe revives inside the instance, not at the zone's graveyard."""
from pathlib import Path
import unittest

SRC = Path(__file__).resolve().parents[1] / "src"


class BlackmawEntrance(unittest.TestCase):
    def test_entrance_location_is_the_inside_landing(self):
        mgr = (SRC / "TbBotMgr.cpp").read_text().split("void BotMgr::EnsureEntrance(", 1)[1].split("uint32 BotMgr::InstanceEntrance", 1)[0]
        self.assertIn("mapId == 2974", mgr)
        self.assertIn("safeLocId = 1104126", mgr)
        # The fixed landing is used only when no trigger of this map is known, and it is checked against the map like the others.
        self.assertLess(mgr.index("safeLocId = 1104126"), mgr.index("GetWorldSafeLoc(safeLocId)"))
        self.assertLess(mgr.index("loc->Loc.GetMapId() != mapId"), mgr.index("SetEntranceLocation(safeLocId)"))
        self.assertLess(mgr.index("mapId == 2974"), mgr.index("GetMapEntranceTrigger(mapId)"))


if __name__ == "__main__":
    unittest.main()
