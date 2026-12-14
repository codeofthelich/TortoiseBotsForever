"""Wiring pins for `.tb travel` (pinned travel target, lifecycle, and overrides)."""

from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[2]


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


class TbTravelWiringTests(unittest.TestCase):
    def test_command_registered_and_both_build_modes_covered(self) -> None:
        scripts = read("forever/src/TbScripts.cpp")
        h4_h = read("forever/src/host/TbH4.h")
        h4_cpp = read("forever/src/host/TbH4.cpp")
        self.assertIn('{ "travel", TortoiseBots::h4::HandleTravel', scripts)
        self.assertIn("bool HandleTravel(ChatHandler* handler, Trinity::ChatCommands::Tail args);", h4_h)
        self.assertIn("bool HandleTravel(ChatHandler* handler, Trinity::ChatCommands::Tail tail)", h4_cpp)
        self.assertIn('NotBuilt(handler, args, "travel")', h4_cpp)
        self.assertIn('Rec("travel")', h4_cpp[:h4_cpp.index("void SelfTestRecords") + 3500])

    def test_engine_brain_declares_and_stubs_travel_api(self) -> None:
        brain_h = read("forever/src/host/TbEngineBrain.h")
        brain_cpp = read("forever/src/host/TbEngineBrain.cpp")
        for sym in ("HasPinnedTravelTarget", "StartPinnedTravel", "StopPinnedTravel"):
            self.assertIn(sym, brain_h)
            self.assertGreaterEqual(brain_cpp.count(sym), 2)
        self.assertIn('FinishTbTravel("given-up", "logout")', brain_cpp)
        self.assertIn('FinishTbTravel("given-up", "dead")', brain_cpp)
        self.assertIn('FinishTbTravel("arrived", "")', brain_cpp)
        self.assertIn("if (!travelTarget || travelTarget->IsTbPinned())", brain_cpp)

    def test_pinned_target_guards_all_override_paths(self) -> None:
        tm_h = read("ai/playerbot/TravelMgr.h")
        tm_cpp = read("ai/playerbot/TravelMgr.cpp")
        mtt = read("ai/playerbot/strategy/actions/MoveToTravelTargetAction.cpp")
        mov = read("ai/playerbot/strategy/actions/MovementActions.cpp")
        cho = read("ai/playerbot/strategy/actions/ChooseTravelTargetAction.cpp")
        tst = read("ai/playerbot/strategy/generic/TravelStrategy.cpp")
        rpg = read("ai/playerbot/strategy/actions/ChooseRpgTargetAction.cpp")
        atk = read("ai/playerbot/strategy/actions/ChooseTargetActions.cpp")
        tgt = read("ai/playerbot/strategy/values/TargetValue.cpp")
        fol = read("ai/playerbot/strategy/actions/FollowActions.cpp")
        pos = read("ai/playerbot/strategy/actions/PositionAction.cpp")
        sty = read("ai/playerbot/strategy/actions/StayActions.cpp")
        uns = read("ai/playerbot/strategy/actions/UnstuckAction.cpp")
        pai = read("ai/playerbot/PlayerbotAI.cpp")
        mgr = read("forever/src/TbBotMgr.cpp")
        farm = read("forever/src/host/TbHostGuildOrderFarm.cpp")
        dlv = read("forever/src/host/TbHostGuildOrderDeliver.cpp")

        self.assertIn("class TbTravelDestination", tm_h)
        self.assertIn("FinishTbTravel(", tm_h)
        self.assertIn("kTbTravelEventName", tm_cpp)
        self.assertIn("TbTravelAllowsLift", mtt)
        self.assertIn("TbTravelSuppressesRescueTeleport", mtt)
        self.assertIn("!target->IsTbPinned()", mtt)
        self.assertIn("TbTravelSuppressesShortcutTeleport", mov)
        self.assertIn("TbTravelBlocksOtherTravel", cho)
        self.assertIn("TbTravelBlocksOtherTravel", tst)
        self.assertIn("TbTravelBlocksRpg", rpg)
        self.assertIn("TbTravelBlocksOtherTravel", atk)
        self.assertIn("TbTravelSuppressesGroupMovement", tgt)
        self.assertIn("TbTravelSuppressesGroupMovement", fol)
        self.assertIn("TbTravelSuppressesGroupMovement", pos)
        self.assertIn("TbTravelSuppressesGroupMovement", sty)
        self.assertIn('FinishTbTravel("given-up", "unstuck")', uns)
        self.assertIn('FinishTbTravel("given-up", "reset")', pai)
        self.assertIn("HasPinnedTravelTarget(me)", mgr)
        self.assertIn("target->IsTbPinned()", farm)
        self.assertIn("target->IsTbPinned()", dlv)

    def test_docs_cover_tb_travel(self) -> None:
        tb_docs = read("forever/docs/TB-COMMANDS.md")
        adm_docs = read("docs/server/admin-commands.md")
        self.assertIn(".tb travel", tb_docs)
        self.assertIn(".tb travel", adm_docs)


if __name__ == "__main__":
    unittest.main()
