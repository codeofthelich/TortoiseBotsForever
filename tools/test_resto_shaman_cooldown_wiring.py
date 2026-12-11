"""Resto shaman cooldown rows (combat-t5, spec section 5 T5).

Ancestral Swiftness has no row on ForeverCore (no shaman ability carries the
name), so the Restoration kit never offers it; Earth Shield never goes on
another party member and Water Shield stays on the resto bars.

Run: python3 -m unittest tools/test_resto_shaman_cooldown_wiring.py
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SHAMAN = ROOT / "ai/playerbot/strategy/shaman"


def rows(path):
    """(trigger, action, relevance expression) for every single-action row."""
    text = (SHAMAN / path).read_text()
    pat = re.compile(r'TriggerNode\(\s*"([^"]+)",\s*NextAction::array\(0, new NextAction\("([^"]+)", ([^)]+)\), NULL\)\)')
    return [(m.group(1), m.group(2), m.group(3).strip()) for m in pat.finditer(text)]


class RestoShamanCooldownWiringTest(unittest.TestCase):
    def test_ancestral_swiftness_has_no_forever_row(self):
        combat = rows("RestorationShamanStrategy.cpp")
        self.assertEqual(
            [r for r in combat if "ancestral swiftness" in r[0] or "ancestral swiftness" in r[1]], [])

    def test_no_earth_shield_on_others(self):
        combat = rows("RestorationShamanStrategy.cpp")
        self.assertEqual(
            [r for r in combat if "earth shield" in r[0] or "earth shield" in r[1]], [])
        context = (SHAMAN / "ShamanAiObjectContext.cpp").read_text()
        self.assertNotIn("earth shield on party tank", context)
        self.assertNotIn("earth shield on party", context)
        triggers = (SHAMAN / "ShamanTriggers.h").read_text()
        self.assertNotIn("PartyTankEarthShieldTrigger", triggers)

    def test_resto_keeps_water_shield(self):
        combat = rows("RestorationShamanStrategy.cpp")
        self.assertIn(
            ("water shield", "water shield", "ACTION_HIGH"),
            combat)
        self.assertIn(
            ("water shield", "water shield", "ACTION_NORMAL"),
            combat)


if __name__ == "__main__":
    unittest.main()
