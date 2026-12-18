#!/usr/bin/env python3
"""Wiring test for the automatic AH market buyer (TbHostAhMarketBuy.{h,cpp}, QueryMarketByName offset).

Run:
  python3 -m unittest forever/tools/test_ah_market_buy_wiring.py
  python3 forever/tools/test_ah_market_buy_wiring.py --mutate   # must FAIL (exit non-zero)
"""
import os
import sys
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
MUTATE = False


def read(rel):
    with open(os.path.join(ROOT, rel), "r", encoding="utf-8") as f:
        return f.read()


def check_buy_wiring(pure, source, seller, host_h, host_cpp, action):
    # Own and same-account listings are skipped before the action is even asked.
    grouper = source[source.index("std::vector<PageItem> GroupPage("):]
    grouper = grouper[:grouper.index("} // namespace") if "} // namespace" in grouper else len(grouper)]
    if MUTATE:
        grouper = grouper.replace("if (listing.isOwn)", "if (false)")
    if "listing.isOwn" not in grouper:
        raise AssertionError("GroupPage must skip own/same-account listings")
    if "IsBuyCandidate(in)" not in source:
        raise AssertionError("the scan must use IsBuyCandidate")
    if "BuyChancePasses(" not in source:
        raise AssertionError("the scan must gate on the chance roll")
    if "class HousePageCursors" not in pure or "NextPageOffset(offset, pageEmpty, totalBuckets)" not in pure:
        raise AssertionError("TbHostAhMarketBuyPure.h must keep house page cursors over NextPageOffset")
    if "pageOffset" in source:
        raise AssertionError("TbHostAhMarketBuy.cpp must not share one page cursor across houses")
    for required in ("ah::QueryMarketByName(buyer, auctioneer, \"\", offset, &totalBuckets)",
                     "ah::FactionHouseId(auctioneer)",
                     "Cycle().pages.Offset(houseId)",
                     "Cycle().pages.Advance(houseId, offset, page.empty(), totalBuckets)",
                     "RunAction(buyer, \"ah bid\"",
                     "sPlayerbotAIConfig.ahMarketBuyer", "sPlayerbotAIConfig.ahMarketChanceBuy",
                     "sPlayerbotAIConfig.ahMarketMaxOperations", "sPlayerbotAIConfig.ahMarketBudgetUs",
                     "sPlayerbotAIConfig.ahMarketMaxSpendPerBot",
                     "sPlayerbotAIConfig.ahMarketMaxSpendPercent",
                     "sPlayerbotAIConfig.ahMarketBuyMaxItemLevelAboveLevel",
                     "GearEffectiveRequiredLevel",
                     "GearItemIsPvp", "GearItemIsRaid",
                     "IsBuyOfferEligible(in)", "IsBuyCandidate(in)", "IsUpgradeFor(",
                     "ItemUsageValue::GetPreferredEquipSlot",
                     "ITEM_USAGE_EQUIP",
                     "\" slot=\"", "\" old_ilvl=\"", "->",
                     "FindNearestFactionAuctioneer"):
        if required not in source:
            raise AssertionError(f"TbHostAhMarketBuy.cpp missing {required}")
    # The buyer examines every item of the page cheaply before spending a probe, instead of stopping at 8 item ids.
    loop = source[source.index("std::vector<PageItem> const items = GroupPage(page);"):]
    loop = loop[:loop.index("LogInfo(std::string(\"[W8] ah-market-buy bot=\") + buyer->GetName() + \" chance=\"")]
    if "++scanned;" not in loop or "++probed;" not in loop:
        raise AssertionError("the page scan must count examined items separately from probed candidates")
    if "if (scanned >= kBuyCandidatesPerPage)" in loop:
        raise AssertionError("the cheap page scan must not stop after kBuyCandidatesPerPage item ids")
    for forbidden in ("AddAuction(", "RemoveAuction(", "Item::CreateItem", "->TeleportTo(", "WorldDatabase"):
        if forbidden in source:
            raise AssertionError(f"TbHostAhMarketBuy.cpp must not use {forbidden}")

    if "RunBuyStep();" not in seller:
        raise AssertionError("the seller sweep must call the buyer pass")
    if '#include "host/TbHostAhMarketBuy.h"' not in seller:
        raise AssertionError("TbHostAhMarket.cpp must include the buyer header")

    # The page offset is the one additive change to the host seam.
    decl = "QueryMarketByName(Player* bot, Creature const* auctioneer, std::string const& nameSubstr"
    if decl not in host_h or "uint32_t offset = 0" not in host_h or "uint32_t* outBucketTotal = nullptr" not in host_h:
        raise AssertionError("TbHostAuction.h must add the offset and bucket-total out parameters")
    if ("BuildListBuckets(bucketsResult, bot, wname, 0, MAX_LEVEL, everyQuality,\n        std::nullopt, {}, 0, 0, {})" not in host_cpp
            or "std::nullopt, {}, 0, offset, {})" not in host_cpp
            or "if (offset >= bucketTotal)" not in host_cpp):
        raise AssertionError("TbHostAuction.cpp must probe buckets at offset 0 and never pass an offset past the total")
    if "uint32_t FactionHouseId(Creature const* auctioneer);" not in host_h:
        raise AssertionError("TbHostAuction.h must declare FactionHouseId")
    if "uint32_t FactionHouseId(Creature const* auctioneer)" not in host_cpp:
        raise AssertionError("TbHostAuction.cpp must define FactionHouseId")
    if "in.isNeededMatOrExplicit = true;" not in action:
        raise AssertionError("AhBidAction must keep buying the scanned item within its ceiling")
    if "DoSpecificAction(\"equip upgrades\"" not in action:
        raise AssertionError("the AH buy action must equip a bought upgrade at once")
    if "AhMarketGearSellable(" not in action or "in.unusableGear" not in action:
        raise AssertionError("the AH seller action must list unusable greens/blues")


class TestAhMarketBuyWiring(unittest.TestCase):
    def test_files_exist(self):
        for rel in ("forever/src/host/TbHostAhMarketBuy.h", "forever/src/host/TbHostAhMarketBuy.cpp",
                    "forever/src/host/TbHostAhMarketBuyPure.h"):
            self.assertTrue(os.path.exists(os.path.join(ROOT, rel)), rel)

    def test_buy_wiring(self):
        check_buy_wiring(
            read("forever/src/host/TbHostAhMarketBuyPure.h"),
            read("forever/src/host/TbHostAhMarketBuy.cpp"),
            read("forever/src/host/TbHostAhMarket.cpp"),
            read("forever/src/host/TbHostAuction.h"),
            read("forever/src/host/TbHostAuction.cpp"),
            read("ai/playerbot/strategy/actions/AhAction.cpp"),
        )

    def test_auction_action_skips_own_listings(self):
        action = read("ai/playerbot/strategy/actions/AhAction.cpp")
        self.assertIn("if (l.isOwn || l.unitPrice == 0)", action)

    def test_market_trip_wiring(self):
        maintenance = read("ai/playerbot/strategy/values/MaintenanceValues.cpp")
        travel = read("forever/src/host/TbTravelHelpers.cpp")
        chooser = read("ai/playerbot/strategy/actions/ChooseTravelTargetAction.cpp")
        core = read("forever/src/host/travel/TbTravelCore.cpp")
        self.assertIn("AhMarketTripNeeded(facts)", maintenance)
        self.assertIn("CountWeakGearSlots(bot)", maintenance)
        self.assertIn("ScanMarketSellables(bot)", maintenance)
        self.assertIn("AhMarketTripCooldownActive(", chooser)
        self.assertIn("AhBuyerTripNeeded(ai)", travel)
        self.assertIn("house && houseId != 7", core)
        self.assertIn("in.unusableGear", read("ai/playerbot/policy/ah/AhSellPolicy.h"))

    def test_pure_policy_tests(self):
        import pathlib
        import shutil
        import subprocess
        import tempfile
        if shutil.which("g++") is None:
            self.skipTest("no g++")
        build = pathlib.Path(tempfile.mkdtemp(prefix="tbf1289-"))
        try:
            for rel in ("forever/tools/test_ah_market_buy_policy.cpp", "tools/test_ah_buyer_policy.cpp",
                        "tools/test_ah_sell_policy.cpp"):
                exe = build / os.path.basename(rel).replace(".cpp", "")
                built = subprocess.run(["g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-I.", rel, "-o", str(exe)],
                                       cwd=ROOT, capture_output=True, text=True, timeout=120)
                self.assertEqual(0, built.returncode, built.stdout + built.stderr)
                ran = subprocess.run([str(exe)], cwd=ROOT, capture_output=True, text=True, timeout=120)
                self.assertEqual(0, ran.returncode, ran.stdout + ran.stderr)
        finally:
            shutil.rmtree(build, ignore_errors=True)


if __name__ == "__main__":
    if "--mutate" in sys.argv:
        MUTATE = True
        sys.argv.remove("--mutate")
    unittest.main()
