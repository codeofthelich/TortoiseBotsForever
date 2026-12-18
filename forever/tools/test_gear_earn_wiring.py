#!/usr/bin/env python3
"""Wiring and pure-policy pins for issue #1284 (bots earn and equip their gear).

Pure policy sources (compiled and run here with the standalone g++):
  * tools/test_vendor_gear_upgrade_policy.cpp
      ai/playerbot/policy/gear/VendorGearUpgradePolicy.h: weak-slot rule, level
      cap and "free money for gear" affordability for vendor purchases.
  * tools/test_loot_roll_need_fit_policy.cpp
      ai/playerbot/policy/loot/LootRollNeedFitPolicy.h: a healer never NEEDs a
      strength two-hander made for warriors (Rhahk'Zor's Hammer case).
  * tools/test_gear_rating_pure.cpp
      forever/src/host/gear/TbGearRatingPure.h: per-slot rating, PvP slot counts
      as the level norm; level 24 with a WSG trinket and 15 weak slots is still
      under-geared.

Run: python3 -m unittest forever/tools/test_gear_earn_wiring.py
"""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]

PURE_TESTS = (
    (ROOT / "tools/test_vendor_gear_upgrade_policy.cpp", "vendor gear upgrade policy:"),
    (ROOT / "tools/test_loot_roll_need_fit_policy.cpp", "loot roll need fit policy:"),
    (ROOT / "tools/test_gear_rating_pure.cpp", "gear rating pure:"),
)


def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")


class GearEarnPure(unittest.TestCase):
    def test_pure_policy_tests_build_and_pass(self):
        if shutil.which("g++") is None:
            self.skipTest("g++ is not installed")
        with tempfile.TemporaryDirectory() as tmp:
            for source, marker in PURE_TESTS:
                with self.subTest(source=source.name):
                    exe = pathlib.Path(tmp) / source.stem
                    built = subprocess.run(
                        ["g++", "-std=c++17", "-O1", "-Wall", "-Wextra",
                         f"-I{ROOT}", f"-I{ROOT / 'forever/src'}", str(source), "-o", str(exe)],
                        cwd=ROOT, capture_output=True, text=True)
                    self.assertEqual(built.returncode, 0, f"{source.name} does not compile:\n{built.stderr}")
                    ran = subprocess.run([str(exe)], cwd=ROOT, capture_output=True, text=True)
                    self.assertEqual(ran.returncode, 0, f"{source.name} failed:\n{ran.stdout}{ran.stderr}")
                    self.assertIn(marker, ran.stdout)


class GearEarnWiring(unittest.TestCase):
    def test_vendor_gear_buy_path(self):
        buy = read("ai/playerbot/strategy/actions/BuyAction.cpp")
        vendor = read("ai/playerbot/strategy/values/VendorValues.cpp")
        for needle in (
            'VendorGearUpgradePolicy.h',
            'IsVendorGearUpgradeCandidate',
            'VendorGearSlotWantsUpgrade',
            'VendorGearItemLevelAllowed',
            'VendorGearUpgradeAffordable',
            'ahMarketBuyMaxItemLevelAboveLevel',
            'NeedMoneyFor::gear',
            'DoSpecificAction("equip upgrades"',
        ):
            self.assertIn(needle, buy)
        self.assertIn('ShouldEquipArmorForSpec', buy)
        self.assertIn('VendorGearUpgradePolicy.h', vendor)
        self.assertIn('VendorGearSlotWantsUpgrade', vendor)
        self.assertIn('VendorGearUpgradeAffordable', vendor)

    def test_loot_roll_role_fit_gate(self):
        roll = read("ai/playerbot/strategy/actions/LootRollAction.cpp")
        for needle in (
            'LootRollNeedFitPolicy.h',
            'LootRollNeedFitsRole(itemFamily, botFamily, bot->GetClass())',
            'DeriveItemStatFamily',
            'GetSpecStatFamily(specId)',
            'needVote = ROLL_GREED;',
        ):
            self.assertIn(needle, roll)

    def test_pvp_classification_shared_by_rating_and_audit(self):
        source = read("forever/src/host/gear/TbGearSourceTier.cpp")
        for needle in (
            'pvpItems',
            'vendorItem->ExtendedCost != 0',
            'IsBattlegroundFaction',
            'state.pvpItems.contains(itemId)',
            'Index().pvpItems.contains(itemId)',
        ):
            self.assertIn(needle, source)
        maintenance = read("ai/playerbot/strategy/values/MaintenanceValues.cpp")
        for needle in (
            'TbGearRatingPure.h',
            'TbGearSourceTier.h',
            'RateGearSlots(',
            'GearItemIsPvp(',
            'GearRatingUnderGeared(RateBotGear(bot))',
            'facts.underGeared',
        ):
            self.assertIn(needle, maintenance)
        buyer = read("runtime/policy/ah/AhBuyerPolicy.h")
        self.assertIn('bool underGeared = false;', buyer)
        self.assertIn('|| in.underGeared', buyer)

    def test_online_pool_gear_audit(self):
        party = read("forever/src/host/TbPartyState.cpp")
        for needle in (
            'TbGearRatingPure.h',
            'TbGearSourceTier.h',
            'Lower(args.w[1]) == "online"',
            'GearItemIsPvp(item->GetEntry())',
            'avg_ilvl_nopvp',
            'empty_slots',
            'GearLevelBandLabel(i)',
            'IsFreePoolBot(guid)',
        ):
            self.assertIn(needle, party)
        self.assertIn('.tb gear audit online', read("forever/docs/TB-COMMANDS.md"))
        self.assertIn('.tb gear audit online', read("docs/play/commands/roster-and-hiring.md"))


if __name__ == "__main__":
    unittest.main()
