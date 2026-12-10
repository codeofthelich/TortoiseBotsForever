"""Issue #1119: the reflect guard decides "harmful" with TargetsEnemy, and a
reflected mage filler starts the wand (SpellReflectPolicy.h promises it).

(a) The reflect block in CheckCanCastSpell reads the same enemy test as the
    guard just above it (the spell override list included), not IsPositive().
(b) NukeUnaffordableTrigger::IsActive adds the immune/reflected probe to the
    mana-short rule through WandPolicy.h's WandForUnusableNuke.
(c) WandBlocksNukeTrigger::IsActive asks WandPolicy.h's ImmuneRowOwnsWand, so
    an immune filler owns the wand (no stop/restart loop) only once the
    rotation's Frostbolt fallback is refused the same way.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SPELLS = (ROOT / "ai/playerbot/PlayerbotAISpells.cpp").read_text()
TRIGGERS = (ROOT / "ai/playerbot/strategy/mage/MageTriggers.cpp").read_text()
WANDPOLICY = (ROOT / "ai/playerbot/WandPolicy.h").read_text()


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class SpellReflectWiringTest(unittest.TestCase):
    def test_reflect_guard_reads_targets_enemy(self):
        block = body(SPELLS,
                     "// Spell reflect (#1077): a harmful spell into a unit",
                     "ai::WouldBeReflected(")
        self.assertIn("TargetsEnemy(", block)
        self.assertNotIn("!spellInfo->IsPositive()", block)

    def test_mage_wand_row_asks_the_immune_probe(self):
        fn = body(TRIGGERS, "bool NukeUnaffordableTrigger::IsActive()", "\n}\n")
        self.assertIn("WandForUnusableNuke(", fn)
        self.assertIn('NukeImmuneOn(ai, nuke, target)', fn)

    def test_wand_stop_asks_the_immune_row(self):
        fn = body(TRIGGERS, "bool WandBlocksNukeTrigger::IsActive()", "\n}\n")
        self.assertIn("ImmuneRowOwnsWand(", fn)
        self.assertIn('NukeImmuneOn(ai, "frostbolt", target)', fn)

    def test_wand_rule_lives_in_the_pure_header(self):
        self.assertIn("bool WandForUnusableNuke(bool manaShort", WANDPOLICY)
        self.assertIn("bool ImmuneRowOwnsWand(bool fillerImmune", WANDPOLICY)


if __name__ == "__main__":
    unittest.main()
