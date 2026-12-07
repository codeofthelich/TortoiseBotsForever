"""The navmesh-island unstick teleport can land (issue #982).

The teleport used to ask SummonAction::FindSpotBeside for its landing spot. ForeverCore's slice build links a stand-in for that function
that always answers "no spot" (forever/src/slice/SliceLinkStubs.cpp), so with AiPlayerbot.DungeonRunPlaceUnstick on the bot was never
moved. The spot is now MovementAction::PlaceUnstickLandingSpot: the core's own near point beside the master, checked for floor, sight
and level (OwnerBesideSpotSane), out of liquid and near the master (PlaceUnstickLandingOk, tested in tools/test_place_unstick_policy.cpp).

Run: python3 -m unittest tools/test_place_unstick_landing_wiring.py
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text()


def func(text, signature):
    i = text.index(signature)
    j = text.index("{", i)
    depth = 0
    for k in range(j, len(text)):
        if text[k] == "{":
            depth += 1
        elif text[k] == "}":
            depth -= 1
            if depth == 0:
                return text[i:k + 1]
    raise AssertionError(signature)


MOVEMENT = read("ai/playerbot/strategy/actions/MovementActions.cpp")
MOVEMENT_H = read("ai/playerbot/strategy/actions/MovementActions.h")
STUBS = read("forever/src/slice/SliceLinkStubs.cpp")
POLICY = read("ai/playerbot/PlaceUnstickPolicy.h")


class PlaceUnstickLandingWiringTest(unittest.TestCase):
    def test_the_teleport_never_asks_a_slice_stand_in_for_its_spot(self):
        unstick = func(MOVEMENT, "bool MovementAction::TryPlaceUnstick(")
        self.assertNotIn("FindSpotBeside", unstick)
        self.assertIn("PlaceUnstickLandingSpot(master, x, y, z)", unstick)
        # a refused spot still stamps the attempt: the 30 s cooldown rate-limits the whole rescue
        refused = unstick[unstick.index("PlaceUnstickLandingSpot(master, x, y, z)"):]
        self.assertIn("ai::PlaceUnstickStamp(state, nowMs);", refused[:200])
        # the stand-in is still a stand-in; if it ever becomes real this pin may go, the landing helper stays correct
        self.assertRegex(STUBS, r"bool SummonAction::FindSpotBeside\([^)]*\)\s*\{[^}]*return false;")
        self.assertIn("bool PlaceUnstickLandingSpot(Player* master, float& x, float& y, float& z);", MOVEMENT_H)

    def test_the_landing_spot_is_the_cores_near_point_behind_the_sanity_rules(self):
        land = func(MOVEMENT, "bool MovementAction::PlaceUnstickLandingSpot(")
        self.assertIn("GetNearPointCompat(master, bot, nx, ny, nz,", land)
        self.assertIn("OwnerBesideSpotSane(mz, pz, floorZ > INVALID_HEIGHT, floorZ, inSight)", land)
        self.assertIn("map->GetHeight(PhasingHandler::GetEmptyPhaseShift(), px, py, pz + 2.0f)", land)
        self.assertIn("master->IsWithinLOS(px, py, pz, LINEOFSIGHT_ALL_CHECKS)", land)
        # never into liquid
        self.assertIn("TerrainLiquidStatus(terrain, px, py, pz)", land)
        for status in ("LIQUID_MAP_IN_WATER", "LIQUID_MAP_UNDER_WATER", "LIQUID_MAP_WATER_WALK"):
            self.assertIn(status, land)
        # never far from the master (flat distance: near-point distance plus both combat reaches, as the core's GetNearPoint2D adds them),
        # and the near point or the master's own spot only through the pure rule
        self.assertIn("PlaceUnstickLandMaxFlatYd(nearPointYd, master->GetCombatReach(), bot->GetCombatReach())", land)
        self.assertIn("PlaceUnstickLandingOk(sane, inLiquid, PlaceUnstickFlatDist(mx, my, px, py), maxFlatYd)", land)
        self.assertIn("GetNearPointCompat(master, bot, nx, ny, nz, 0.0f, nearPointYd,", land)
        self.assertIn("PlaceUnstickChooseLanding(besideOk, !besideOk && landingOk(mx, my, mz))", land)
        self.assertEqual(land.count("x = nx, y = ny, z = nz;"), 1)
        # no call to a function the slice build answers with a stand-in
        stubbed = set(re.findall(r"^[\w:<>\*&, ]+?\s((?:\w+::)+\w+)\(", STUBS, re.M))
        self.assertTrue(stubbed)
        for name in sorted(stubbed):
            self.assertNotRegex(land, r"(?<![\w])" + re.escape(name) + r"\(", name + " is a slice stand-in")

    def test_the_teleport_needs_a_dungeon_run_and_a_master_out_of_combat(self):
        unstick = func(MOVEMENT, "bool MovementAction::TryPlaceUnstick(")
        self.assertIn("in.inDungeonRun = !runLead.IsEmpty() || TortoiseBots::BotCommands::IsInRunningDungeonRun(bot);", unstick)
        self.assertIn("in.masterInCombat = hasMaster && master->IsInCombat();", unstick)
        decide = func(POLICY, "inline PlaceUnstickVerdict PlaceUnstickDecide(")
        self.assertIn("PlaceUnstickVerdict::NoRun", decide)
        self.assertIn("PlaceUnstickVerdict::MasterFighting", decide)
        # off by default: a blank input is no run
        self.assertIn("bool inDungeonRun = false;", POLICY)

    def test_the_policy_carries_the_bounds(self):
        self.assertNotIn("kPlaceUnstickLandMaxYd", POLICY)
        self.assertIn("inline float PlaceUnstickLandMaxFlatYd(", POLICY)
        self.assertIn("inline bool PlaceUnstickLandingOk(", POLICY)
        self.assertIn("inline PlaceUnstickLanding PlaceUnstickChooseLanding(", POLICY)


if __name__ == "__main__":
    unittest.main()
