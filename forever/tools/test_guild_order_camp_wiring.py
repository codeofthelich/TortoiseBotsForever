#!/usr/bin/env python3
"""Wiring pins for leaving a farm camp the order keeps dying in (w15 Corin).

The death count resets on every zone or route move, and the spot picker only
refused the exact death points, so a mithril leg re-armed the same Azshara
satyr camp after each move and gave up with noprogress. The pins:
  - every death on the leg records its hunting ground for the order's lifetime
    (kOrderDeathPlaceYd, not the exact point), and the picker refuses it in
    all three of its passes;
  - a herb or ore spot counts its whole camp as dangerous (kFarmSpotCampDangerYd),
    a drop or skin spot keeps the pull ring;
  - the death move ranks the plan by the route the travel pick uses, so it
    never lands on ground the leg cannot enter (Stonetalon's guarded town), and
    with no reachable other zone it keeps the zone and changes the cluster.

Run:
  python3 -m unittest forever/tools/test_guild_order_camp_wiring.py
  python3 forever/tools/test_guild_order_camp_wiring.py --mutate   # must FAIL
"""
import os
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
MUTATE = False

FARM = (ROOT / "forever/src/host/TbHostGuildOrderFarm.cpp").read_text()
ORDERS = (ROOT / "forever/src/host/TbHostGuildOrders.cpp").read_text()
STORE = (ROOT / "runtime/GuildOrderStore.h").read_text()
GIVEUP = (ROOT / "runtime/GuildOrderGiveUpPolicy.h").read_text()
SOURCES = (ROOT / "runtime/GuildOrderSourcesPolicy.h").read_text()


def between(text, start, end):
    first = text.index(start)
    return text[first:text.index(end, first)]


class GuildOrderCampWiring(unittest.TestCase):
    def test_death_ground_lives_for_the_order(self):
        # The ruling struct is pure (unit tested in test_guild_order_farm_zone):
        # a 300-yd ring per death place, four places, oldest dropped.
        self.assertIn("inline constexpr uint32_t kOrderLegDeathSpots = 4;", GIVEUP)
        self.assertIn("inline bool OrderLegDeathSpotNear(OrderLegDeathSpots const& leg, uint32_t itemId,", GIVEUP)
        self.assertIn("float radiusYd = kOrderDeathPlaceYd)", GIVEUP)
        self.assertIn("inline void AddOrderLegDeathSpot(OrderLegDeathSpots& leg,", GIVEUP)
        self.assertIn("std::unordered_map<uint32_t, OrderLegDeathSpots> farmLegDeathSpots;", ORDERS)
        # A death records the row's farmed item and the ground it fell on.
        note = between(ORDERS, "void FarmStoreNoteDeath(uint32_t botGuidLow)",
                       "bool FarmStoreNoteDeathZone(")
        self.assertIn("AddOrderLegDeathSpot(s.farmLegDeathSpots[botGuidLow],", note)
        self.assertIn("record.farmItemId ? record.farmItemId : record.itemId, mapId, x, y);", note)
        # The row's erase takes the memory with it: a new order starts clean.
        delete = between(ORDERS, "bool DeleteOrderRowLocked(StoreState& s, uint32_t botGuidLow)",
                         "bool DeleteOrderRow(uint32_t botGuidLow)")
        self.assertIn("ForgetOrderMemoryLocked(s, botGuidLow);", delete)
        forget = between(ORDERS, "void ForgetOrderMemoryLocked(StoreState& s, uint32_t botGuidLow)",
                         "std::string FinishedPruneSql(uint64_t nowSec)")
        self.assertIn("s.farmLegDeathSpots.erase(botGuidLow);", forget)
        # The query answers only for the Working farm row of the item.
        query = between(ORDERS, "bool FarmStoreLegDeathSpotNear(",
                        "bool FarmStoreLastDeathPlace(")
        self.assertIn("row->second.state != OrderState::Working", query)
        self.assertIn("row->second.type != OrderType::Farm", query)
        self.assertIn("farmedItemId != itemId", query)
        self.assertIn("bool FarmLegDeathSpotNear(uint32_t botGuidLow, uint32_t itemId, uint32_t mapId, float x, float y,",
                      STORE)
        self.assertIn("float radiusYd = kOrderDeathPlaceYd);", STORE)

    def test_the_spot_picker_refuses_the_whole_camp(self):
        farm = FARM
        if MUTATE:
            farm = farm.replace("FarmLegDeathSpotNear(botGuidLow, itemId,", "LegacyExactPointPick(")
        # Every pass (best score, nearest retry, farthest fallback) checks it,
        # not only the exact-point death memory of the AI.
        self.assertEqual(3, farm.count("TortoiseBots::GuildOrders::FarmLegDeathSpotNear(botGuidLow, itemId,"))
        self.assertIn("if (botAi && botAi->IsDeathSpotAvoided(point.mapId, point.x, point.y, deathNowMs))",
                      farm)
        picker = between(farm, "size_t best = size_t(-1);", "if (!trip.destination)")
        self.assertEqual(3, picker.count("FarmLegDeathSpotNear("))
        # With every point inside a death ground the search fails, so three
        # failed searches move the zone instead of walking back into the camp.
        self.assertIn("NoteSearchFailed(botGuidLow, zoneId);", picker)

    def test_a_node_counts_the_camp_a_hunt_counts_its_pulls(self):
        self.assertIn("inline constexpr float kFarmSpotCampDangerYd = 300.0f;", SOURCES)
        self.assertIn("inline constexpr float kFarmSpotPullDangerYd = 40.0f;", SOURCES)
        self.assertIn("inline float FarmSpotDangerRingYd(uint8_t sourceFlags)", SOURCES)
        self.assertIn("(sourceFlags & (SourceHerb | SourceOre)) ? kFarmSpotCampDangerYd : kFarmSpotPullDangerYd",
                      SOURCES)
        spots = between(FARM, "FarmSpotsPtr SpotsFor(uint32_t itemId)", "bool SpotDangerousFor(")
        self.assertIn("float const dangerYd = FarmSpotDangerRingYd(sourceFlags);", spots)
        self.assertIn("sourceFlags |= source.flag;", spots)
        self.assertIn("kFarmSpotCellYd - dangerYd;", spots)
        self.assertIn("kFarmSpotCellYd + 2.0f * dangerYd;", spots)
        # The last word stays the spot rule, so a camp read as dangerous is
        # still refused by the same level test as before.
        self.assertIn("SpotDangerousFor(spot, team, botLevel)", FARM)

    def test_the_death_move_only_moves_to_reachable_ground(self):
        move = between(FARM, "bool DeathMovesFarmZone(Player* bot, uint32_t botGuidLow, uint32_t itemId)",
                      "void RestoreLiftedFollow(Player* bot)")
        # Rank by the travel pick's route: the unranked plan sent the leg to
        # Stonetalon's guarded ground, and SetTarget refused every walk there.
        self.assertIn("PlanGuildOrderSources(bot, itemId, OrderType::Farm, true)", move)
        self.assertNotIn("PlanGuildOrderSources(bot, itemId, OrderType::Farm, false)", move)
        self.assertIn("if (!bot->IsAlive())", move)
        # A dead bot reads every zone unreachable; the verdict waits for the
        # revive instead of being spent on "no zone right now".
        self.assertLess(move.index("if (!bot->IsAlive())"), move.index("PlanGuildOrderSources("))
        # No reachable other zone: keep the zone and let the death ground move
        # the cluster, instead of giving up or re-arming the camp.
        self.assertIn("plan.zones.empty() ? plan.verdict == OrderReason::None : oneZone", move)
        self.assertIn("keepZone ? 0", move)
        self.assertIn("keepZone ? zoneId : plan.zones[pick].zoneId", move)
        self.assertIn("if (!keepZone && !NoteFarmDeathZone(botGuidLow, itemId, zoneId))", move)
        self.assertIn("if (!keepZone && pick >= plan.zones.size())", move)
        self.assertIn('giveUpForDeaths("all-left")', move)
        # A plan that carries a verdict (dangerous, sourceless) is no ground
        # to re-arm: only an empty plan without a verdict keeps the zone.
        self.assertIn("if (plan.zones.empty() && !keepZone)\n        return false;", move)


if __name__ == "__main__":
    if "--mutate" in os.sys.argv:
        MUTATE = True
        os.sys.argv.remove("--mutate")
    unittest.main()
