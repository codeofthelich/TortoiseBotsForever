"""Shaman spells no Forever shaman can train (issue #210).

Bloodlust, Tranquil Air Totem and Spirit Link have no Forever spell for the
class, so no shaman spec may register an action or trigger for them, and the
air totem order must refuse Tranquil Air like any other unknown totem.

Run: python3 -m unittest tools/test_shaman_dead_spells_wiring.py
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SHAMAN = ROOT / "ai/playerbot/strategy/shaman"
SPECS = [
    "ElementalShamanStrategy.cpp",
    "EnhancementShamanStrategy.cpp",
    "RestorationShamanStrategy.cpp",
    "TankShamanStrategy.cpp",
]
DEAD = ("bloodlust", "tranquil air", "spirit link")


class ShamanDeadSpellsTest(unittest.TestCase):
    def test_spec_rows_select_no_dead_spell(self):
        pat = re.compile(r'TriggerNode\(\s*"([^"]+)"')
        for spec in SPECS:
            selected = [m.group(1).lower() for m in pat.finditer((SHAMAN / spec).read_text())]
            hits = [name for name in selected if any(dead in name for dead in DEAD)]
            self.assertEqual(hits, [], f"{spec} still selects {hits}")

    def test_no_shaman_source_names_a_dead_spell(self):
        for path in sorted(SHAMAN.glob("*")):
            text = path.read_text().lower()
            for dead in DEAD:
                self.assertNotIn(dead, text, f"{path.name} still mentions {dead}")

    def test_air_totem_order_has_no_tranquil(self):
        text = (SHAMAN / "ShamanTotemCommandPolicy.h").read_text()
        match = re.search(r'static char const\* const air\[\] = \{(.*?)\};', text, re.S)
        self.assertIsNotNone(match, "air slot table not found")
        choices = re.findall(r'"([^"]+)"', match.group(1))
        self.assertNotIn("tranquil air totem", choices)
        self.assertIn("windfury totem", choices)
        self.assertIn("grace of air totem", choices)


if __name__ == "__main__":
    unittest.main()
