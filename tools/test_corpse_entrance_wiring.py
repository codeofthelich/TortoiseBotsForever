"""The corpse run's door (Scarlet Monastery r20-19z39 slot 7, CorpseEntrancePolicy.h).

The ghosts of a Library wipe walked to the door nearest the GHOST (the
Graveyard wing's) and were raised in a wing with no way back. The rule (the
destination nearest the corpse wins) is tested in tools/test_corpse_entrance_policy.cpp;
the stall rule in tools/test_ghost_stall_policy.cpp. This file pins the wiring
that uses them: the door scan, the cross-map walk, the five-minute entrance
revive, the release door of the core's repop, and the stall hop, which replaces
the old hand-off to the spirit healer after 60 s.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ACTION = (ROOT / "ai/playerbot/strategy/actions/ReviveFromCorpseAction.cpp").read_text()
RELEASE = (ROOT / "ai/playerbot/strategy/actions/ReleaseSpiritAction.h").read_text()
DEAD = (ROOT / "ai/playerbot/strategy/values/DeadValues.cpp").read_text()
MGR = (ROOT / "forever/src/TbBotMgr.cpp").read_text()


def body(text, start, end):
    i = text.index(start)
    j = text.index(end, i + len(start))
    return text[i:j]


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


class CorpseEntranceWiringTest(unittest.TestCase):
    def test_the_policy_header_is_included(self):
        self.assertIn('#include "playerbot/CorpseEntrancePolicy.h"', ACTION)

    def test_the_scan_reads_every_external_door_and_lets_the_policy_pick(self):
        find = body(ACTION, "static bool FindEntranceTriggerByRules(", "// The corpse run:")
        self.assertIn("sAreaTriggerStore.GetNumRows()", find)
        self.assertIn("sObjectMgr->GetAreaTrigger(i)", find)
        self.assertIn("at->Loc.GetMapId() != corpseMapId", find)
        self.assertIn("atEntry->ContinentID", find)
        self.assertIn("MapEntry const* sourceMap = sMapStore.LookupEntry(atMap);", find)
        self.assertIn("c.sourceInstanceable = !sourceMap || sourceMap->Instanceable();", find)
        self.assertIn("c.ghostSqYd = onGhostMap ? botPos.sqDistance2d(", find)
        self.assertIn("PickCorpseEntrance(candidates, corpsePos.getX(), corpsePos.getY(), corpsePos.getZ(), rules)", find)
        # No nearest-to-the-ghost pick of its own.
        self.assertNotIn("bestDist", find)

    def test_the_repop_pick_answers_the_world_safe_locs_id_on_validated_maps(self):
        repop = func(ACTION, "uint32 ai::PickRepopEntrance(")
        self.assertIn("RepopDoorMapValidated(dungeonMapId)", repop)
        self.assertIn("dungeonMap->CorpseMapID", repop)
        self.assertIn("RepopEntranceRules(dungeonMapId, dungeonMap->CorpseMapID)", repop)
        self.assertIn("return at->ID;", repop)
        # The id is the one the core's RepopAtGraveyard hands to GetWorldSafeLoc, not the trigger's.

    def test_the_cross_map_leg_walks_to_the_door_on_the_ghost_map(self):
        find = func(ACTION, "bool FindCorpseAction::Execute(")
        self.assertIn(
            "FindInstanceEntranceTrigger(corpsePos.GetMapId(), botPos.GetMapId(), botPos, corpsePos, false, "
            "entranceTrigger, entranceTeleport)", find)
        self.assertIn("float const triggerRadius = std::max(5.0f, entranceTrigger->Radius);", find)
        self.assertIn("moveToPos = portalPos;", find)
        self.assertIn("reached instance entrance portal", find)

    def test_the_five_minute_timeout_revives_before_the_teleport(self):
        find = func(ACTION, "bool FindCorpseAction::Execute(")
        self.assertIn("if (corpseInDungeon && deadTime >= 5 * MINUTE)", find)
        timeout = body(find, "if (corpseInDungeon && deadTime >= 5 * MINUTE)", "if (botPos.GetMapId() != corpsePos.GetMapId())")
        pick = timeout.index("FindInstanceEntranceTrigger(dungeonMapId, botPos.GetMapId(), botPos, corpsePos, true,")
        fallback = timeout.index("entranceTeleport = sObjectMgr->GetMapEntranceTrigger(dungeonMapId);")
        self.assertLess(pick, fallback)
        self.assertRegex(timeout, r"if \(!FindInstanceEntranceTrigger\([^;]*\)\)\s*entranceTeleport = sObjectMgr->GetMapEntranceTrigger")
        # Resurrect before the teleport: a mapless player asserts in ResurrectPlayer.
        self.assertIn("if (!bot->FindMap())", timeout)
        self.assertLess(timeout.index("bot->ResurrectPlayer(0.5f, false);"), timeout.index("bot->TeleportTo("))
        self.assertIn("bot->SpawnCorpseBones();", timeout)
        self.assertEqual(find.count("sObjectMgr->GetMapEntranceTrigger("), 1)  # once in this path; MapEntranceFallbackDoor (a6bcdb7f2) has its own call

    def test_the_release_answers_the_door_nearest_the_body(self):
        # The pick runs before the corpse is woken, because waking drops the corpse and its position.
        wake = func(RELEASE, "void WakeStaleCorpseBones()")
        self.assertIn("repopDoor_ = PickRepopEntrance(bot,", wake)
        self.assertLess(wake.index("repopDoor_ = PickRepopEntrance("), wake.index("bot->SpawnCorpseBones();"))
        release = func(RELEASE, "bool RepopRequest()")
        self.assertIn("script->SetTemporaryEntranceLocation(door);", release)
        self.assertIn("PickRepopEntrance(bot, bot->GetMapId(),", release)
        self.assertIn("script->SetTemporaryEntranceLocation(0);", release)
        self.assertLess(release.index("SetTemporaryEntranceLocation(door)"), release.index("HandleRepopRequest(packet)"))
        self.assertLess(release.index("HandleRepopRequest(packet)"), release.index("SetTemporaryEntranceLocation(0)"))
        # The host's bounded release (DeadBackstop) uses the same pick.
        self.assertIn("ai::PickRepopEntrance(me, map->GetId(),", MGR)
        self.assertIn("script->SetTemporaryEntranceLocation(door);", MGR)

    def test_a_stalled_ghost_is_hopped_toward_the_body(self):
        find = func(ACTION, "bool FindCorpseAction::Execute(")
        self.assertIn("ShouldGhostStallTeleport(", find)
        self.assertIn('"ghost stall anchor"', find)
        self.assertIn('"ghost stall best"', find)
        self.assertIn("hopping toward the corpse", find)
        # The healer is only for a long dead time and the explicit nothing-to-lose cases.
        self.assertNotIn("ghost walk anchor", DEAD)
        self.assertNotIn("ghost walk best", DEAD)
        self.assertNotIn("reviving at the spirit healer", DEAD)
        self.assertIn("deadTime > 10 * MINUTE", DEAD)
        self.assertIn("deadTime > 20 * MINUTE", DEAD)


if __name__ == "__main__":
    unittest.main()
