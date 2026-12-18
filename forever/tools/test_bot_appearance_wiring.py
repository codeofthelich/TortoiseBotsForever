#!/usr/bin/env python3
"""Wiring pins for the new bot's appearance (TBF #594).

No build, no network, no core. The decision is the pure picker
(`forever/src/host/TbBotAppearancePure.h`) and its test
(`tools/test_bot_appearance_policy.cpp`, compiled and run by
`tools/verify_all.sh`). This file pins the call chain so every new bot of a
race and gender can no longer be created with the same default look:

  1 the shared creation path (pool, hire and auction-house seller) rolls the
     appearance and puts it in the create info before `Player::Create`
  2 the roll reads ForeverCore's own customisation tables, checks the set with
     the core's appearance check and drops it on refusal (the default look)
  3 nothing else writes customizations, so a relog or reseed keeps the look
  4 the picker test exists and builds the header the module uses

Run:
  python3 -m unittest forever/tools/test_bot_appearance_wiring.py
  python3 forever/tools/run_tools_tests.py test_bot_appearance
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
MGR = ROOT / "forever/src/TbBotMgr.cpp"
PURE = ROOT / "forever/src/host/TbBotAppearancePure.h"
PURE_TEST = ROOT / "tools/test_bot_appearance_policy.cpp"
POOL = ROOT / "forever/src/host/pool/TbPoolCreate.cpp"
HIRE = ROOT / "forever/src/host/hire/TbHireProvision.cpp"
SELLER = ROOT / "forever/src/host/TbHostAhBotSeller.cpp"


def read(path):
    return path.read_text(encoding="utf-8")


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class CreationPath(unittest.TestCase):
    def test_creation_rolls_the_appearance_before_the_core_makes_the_character(self):
        create = body(read(MGR), "std::string BotMgr::CreateCharacter(", "bool BotMgr::CreationInFlight(")
        roll = create.index("RollAppearance(*pending->session, race, playerClass, gender, info);")
        self.assertLess(roll, create.index("player->Create("))
        self.assertLess(create.index("info.UseNPE = false;"), roll)

    def test_one_creation_path_for_pool_hire_and_seller(self):
        self.assertIn("BotMgr::Instance().CreateCharacter(", read(POOL))
        self.assertIn("BotMgr::Instance().CreateCharacter(", read(HIRE))
        self.assertIn("BotMgr::Instance().CreateCharacter(", read(SELLER))


class Roll(unittest.TestCase):
    def test_roll_reads_the_cores_customisation_data(self):
        roll = body(read(MGR), "void RollAppearance(", "} // namespace")
        self.assertIn("sDB2Manager.GetCustomiztionOptions(race, gender)", roll)
        self.assertIn("sDB2Manager.GetCustomiztionChoices(option->ID)", roll)
        self.assertIn("appearance::PickOnePerGroup(", roll)

    def test_roll_checks_the_set_with_the_core_and_falls_back_to_the_default(self):
        roll = body(read(MGR), "void RollAppearance(", "} // namespace")
        self.assertLess(roll.index("info.Customizations.emplace_back()"),
                        roll.index("session.NormalizeDependentChoices("))
        self.assertLess(roll.index("session.NormalizeDependentChoices("),
                        roll.index("session.ValidateAppearance("))
        self.assertLess(roll.index("session.ValidateAppearance("),
                        roll.index("info.Customizations.clear();"))


class StableLook(unittest.TestCase):
    def test_the_look_is_written_only_at_creation(self):
        # The dashboard's 3D view (#1193) reads a character's Customizations to
        # draw its model; reading is fine. Only a write or a new roll outside the
        # bot manager would change the look after creation.
        readers = {ROOT / "forever/src/TbDashboard.cpp"}
        hits = []
        for path in (ROOT / "forever/src").rglob("*.cpp"):
            text = read(path)
            if path in readers:
                self.assertNotIn("PickOnePerGroup", text, path)
                self.assertNotIn("SetCustomizations", text, path)
                self.assertNotIn("Customizations =", text, path)
                continue
            if "Customizations" in text or "PickOnePerGroup" in text:
                hits.append(path)
        self.assertEqual(hits, [MGR])

    def test_relog_and_reseed_do_not_reroll(self):
        mgr = read(MGR)
        self.assertEqual(mgr.count("appearance::PickOnePerGroup("), 1)
        self.assertEqual(mgr.count("RollAppearance("), 2)  # the definition and its one call


class PickerTest(unittest.TestCase):
    def test_picker_test_builds_the_header_the_module_uses(self):
        self.assertIn("TbBotAppearancePure.h", read(PURE_TEST))
        self.assertIn("#include \"host/TbBotAppearancePure.h\"", read(MGR))
        self.assertIn("PickOnePerGroup", read(PURE))
        self.assertIn("IsCompleteChoiceSet", read(PURE))


if __name__ == "__main__":
    unittest.main()
