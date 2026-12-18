"""A dead run bot waits at its body: the playerbot gate (SM-REVIVE-PATH-2026-10-23 fix 3).

The pure verdict (RunReleaseHold::Decide, HeldByRun with and without a query)
is tested in tools/test_run_release_hold_policy.cpp; this pins where the
auto release (ai/playerbot/strategy/actions/ReleaseSpiritAction.h) obeys it,
since that file only builds against the core:
- AutoReleaseSpiritAction::isUseful asks Decide with the bot's lease, the
  registered run query and the crew's rezzer and combat reads, after the
  ghost check and before every stock rule (group, master, distance);
- Wait returns false, Release returns true, Stock falls through to the stock
  rules, so a bot whose run is over releases as before;
- the seam is header-only and does nothing until a run leader registers its
  query, so the module without the run leader keeps the old gate.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ACTION = (ROOT / "ai/playerbot/strategy/actions/ReleaseSpiritAction.h").read_text()
SEAM = (ROOT / "runtime/RunReleaseHold.h").read_text()
REVIVE = (ROOT / "ai/playerbot/strategy/actions/ReviveFromCorpseAction.cpp").read_text()
BOTMGR = (ROOT / "forever/src/TbBotMgr.cpp").read_text()


def body(text, start, end):
    i = text.index(start)
    j = text.index(end, i + len(start))
    return text[i:j]


class RunReleaseHoldWiringTest(unittest.TestCase):
    def setUp(self):
        auto = body(ACTION, "class AutoReleaseSpiritAction", "class CorpseRunAction")
        self.useful = body(auto, "virtual bool isUseful() override", "\n        }\n")

    def test_the_gate_asks_the_verdict_before_the_stock_rules(self):
        u = self.useful
        self.assertIn('#include "runtime/RunReleaseHold.h"', ACTION)
        gate = u.index("TortoiseBots::RunReleaseHold::Decide(")
        # slice 4 (P4): the ghost-flag read goes through the both-core helper (Turtle: the same HasFlag call); the gate still comes after it
        self.assertLess(u.index("if (bot->HasPlayerFlag(PLAYER_FLAGS_GHOST))"), gate)
        for stock in ("if (!bot->GetGroup())", "if (!ai->GetGroupMaster())", "if (!ai->HasActivePlayerMaster())",
                      'AI_VALUE2(float, "distance", "master target")'):
            self.assertLess(gate, u.index(stock), stock)
        call = body(u, "TortoiseBots::RunReleaseHold::Decide(", ";")
        self.assertIn("BotActivityLeaseManager::Instance().GetActivity(bot->GetGUID().GetCounter())", call)
        self.assertIn("TortoiseBots::RunReleaseHold::HeldByRun(bot)", call)
        self.assertIn("DungeonCrewHasLivingResurrecter()", call)
        self.assertIn("DungeonCrewInCombat()", call)

    def test_the_verdicts_map_to_wait_release_and_fall_through(self):
        u = self.useful
        self.assertIn("if (verdict == TortoiseBots::RunReleaseHold::AutoRelease::Wait)\n                return false;", u)
        self.assertIn("if (verdict == TortoiseBots::RunReleaseHold::AutoRelease::Release)\n                return true;", u)
        # The old Dungeon-lease line is gone (Decide holds it now), so there is one gate only.
        self.assertNotIn("== TortoiseBots::BotActivity::Dungeon)\n                return !DungeonCrewHasLivingResurrecter()", u)

    def test_the_seam_does_nothing_until_registered(self):
        self.assertIn("static Query query = nullptr;", SEAM)
        self.assertIn("return bot && query && query(bot);", body(SEAM, "inline bool HeldByRun(", "}"))
        decide = body(SEAM, "inline AutoRelease Decide(", "\n}\n")
        self.assertIn("lease == BotActivity::PlayerMaster && heldByRun", decide)

    def test_player_master_on_the_instance_map_asks_for_a_rezzer(self):
        # #1272: no longer a blind "return false"; the bot waits only while someone alive on the map can resurrect.
        u = self.useful
        self.assertIn("return TortoiseBots::RunReleaseHold::PlayerMasterInstanceRelease(DungeonCrewHasLivingResurrecter(), DungeonCrewInCombat()) ==", u)
        self.assertNotIn("(bot->GetMap()->IsRaid() || bot->GetMap()->IsDungeon()))\n                return false;", u)
        pm = body(SEAM, "inline AutoRelease PlayerMasterInstanceRelease(", "\n}\n")
        self.assertIn("return livingRezzerOnMap || crewInCombat ? AutoRelease::Wait : AutoRelease::Release;", pm)

    def test_fresh_instance_falls_back_to_the_map_entrance_trigger(self):
        # #1272: a fresh instance has no entrance (only a saved lock restores one) and the host sets one only for a commanded
        # crew; a player-led party releases at the map's own entrance trigger, for that release only.
        fb = body(ACTION, "uint32 FallbackEntrance() const", "\n        }\n")
        self.assertIn("return MapEntranceFallbackDoor(bot);", fb)
        door = body(REVIVE, "uint32 ai::MapEntranceFallbackDoor(Player* bot)", "\n}\n")
        self.assertIn("sObjectMgr->GetMapEntranceTrigger(map->GetId())", door)
        self.assertIn("sObjectMgr->GetWorldSafeLoc(first->ID)", door)
        known = body(ACTION, "bool InstanceEntranceKnown() const", "\n        }\n")
        self.assertIn("|| FallbackEntrance() != 0", known)
        repop = body(ACTION, "bool RepopRequest()", "\n        }\n")
        self.assertIn("if (!door)\n                door = FallbackEntrance();", repop)
        self.assertIn("script->SetTemporaryEntranceLocation(door);", repop)
        self.assertIn("script->SetTemporaryEntranceLocation(0);", repop)

    def test_host_release_gates_count_the_fallback_door(self):
        # #1272 live: the addon `release` order and the commanded bounded wait read the host's ReleaseHasEntrance; without the
        # fallback it refused `no-entrance` in a fresh instance the engine could already release in.
        has = body(BOTMGR, "bool BotMgr::ReleaseHasEntrance(Player* bot) const", "\n}\n")
        self.assertIn("return ai::MapEntranceFallbackDoor(bot) != 0;", has)
        backstop = body(BOTMGR, "void BotMgr::DeadBackstop(Bot& bot, Player* me)", "\n}\n")
        self.assertIn("door = ai::MapEntranceFallbackDoor(me);", backstop)


if __name__ == "__main__":
    unittest.main()
