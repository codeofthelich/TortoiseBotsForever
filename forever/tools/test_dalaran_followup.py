"""Pin core-only boundaries paired with the standalone policy and task tests."""
from pathlib import Path
import unittest

SRC = Path(__file__).resolve().parents[1] / "src"


def read(path):
    return (SRC / path).read_text()


class Dalaran(unittest.TestCase):
    def test_grate_resurrection_uses_inside_location(self):
        mgr = read("TbBotMgr.cpp").split("void BotMgr::EnsureEntrance(", 1)[1].split("uint32 BotMgr::InstanceEntrance", 1)[0]
        self.assertIn("mapId == 2959", mgr)
        self.assertLess(mgr.index("safeLocId = 1104130"), mgr.index("GetWorldSafeLoc(safeLocId)"))
        self.assertLess(mgr.index("loc->Loc.GetMapId() != mapId"), mgr.index("SetEntranceLocation(safeLocId)"))

    def test_lyn_done_without_live_sighting(self):
        facts = read("host/run/TbRunFacts.cpp")
        point = facts.split("ItemPointProof ReadItemPointProof(", 1)[1].split("bool UnitIsFleeing", 1)[0]
        self.assertIn("GetBossState(1) == DONE", point)
        self.assertIn("return { true, true };", point.split("GetBossState(1) == DONE", 1)[1].split("NOT_STARTED")[0])
        self.assertIn("f.bossOwnDead = true", facts)

    def test_three_square_encounters(self):
        facts = read("host/run/TbRunFacts.cpp")
        for encounter in (2, 3, 4):
            self.assertIn(f"GetBossState({encounter}) == DONE", facts)
        self.assertIn("step->entry == 555247", facts)

    def test_point_walk_reaches_inside_stay_deadband(self):
        task = read("host/run/TbRunTasks.cpp").split("bool OrderWalk(", 1)[1].split("h3::QueueOrder", 1)[0]
        self.assertIn("spec.precisePoint = true", task.split("if (task.useAtPoint)", 1)[1].split("else")[0])
        orders = read("host/TbOrders.cpp")
        self.assertIn("order.precisePoint = spec.precisePoint", orders)
        self.assertRegex(orders, r"if \(staying && o.fromRun && o.precisePoint[^\n]*\)\s+MovePointCompat\([^;]*MOVE_PATHFINDING\)")

    def test_grate_uses_the_script_key_even_when_omitted(self):
        h4 = read("host/TbH4.cpp")
        self.assertIn("OrderObjectEntry(order, leaderBot, keyId,", h4)
        self.assertIn("HasItemCount(enterpure::kSewerKey)", h4)
        mgr = read("TbBotMgr.cpp")
        self.assertIn("entry.keyHolder = members.back()->GetGUID()", mgr)
        click = mgr.split("ObjectAccessor::FindPlayer(e.keyHolder)", 1)[1].split("tbhost::UseGameObject", 1)[0]
        self.assertIn("holder->HasItemCount(enterpure::kSewerKey)", click)
        self.assertIn("me->GetExactDist(holder) > 40.0f", click)

    def test_portal_departure_and_click_guards(self):
        start = read("host/run/TbRun.cpp").split("StartOutcome StartRun(", 1)[1].split("startcheck::PointObs", 1)[0]
        self.assertIn("DungeonRun::StartDistanceStep(*plan, fromStep", start)
        facts = read("host/run/TbRunFacts.cpp")
        self.assertIn("bot->GetGameObjectIfCanInteractWith(portal->GetGUID()) == portal", facts)
        use = read("host/run/TbRunTasks.cpp").split("OrderAnswer UsePortal(", 1)[1].split("OrderAnswer Begin(", 1)[0]
        self.assertIn("players != rec.run.portalPlayers", use)
        self.assertIn("bots.size() + rec.run.portalPlayers.size()", use)
        self.assertLess(use.index("players != rec.run.portalPlayers"), use.index("OrderWalk("))
        self.assertLess(use.index("if (gather)"), use.index("SendGameObjectUse("))
        self.assertEqual(use.count("SendGameObjectUse("), 1)
        self.assertIn("SendGameObjectUse(bot, object)", use)

    def test_partial_dispatch_still_awaits_landing(self):
        use = read("host/run/TbRunTasks.cpp").split("OrderAnswer UsePortal(", 1)[1].split("OrderAnswer Begin(", 1)[0]
        self.assertIn("ClickPortalParty(rec.run.portalMembers", use)
        self.assertIn("if (!sent)", use)
        self.assertIn('Accepted("party", sent)', use)


if __name__ == "__main__":
    unittest.main()
