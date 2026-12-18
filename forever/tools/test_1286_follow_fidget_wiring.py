"""Wiring checks for issue #1286: party bots stand idle while the leader stands still.

Pins the shared follow dead zone, the formation station orientation
hysteresis, the companion instance field-errand gate, and the opt-in
movement reason log.

Run: python3 -m unittest forever/tools/test_1286_follow_fidget_wiring.py
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
RANGE_TRIGGERS = (ROOT / "ai/playerbot/strategy/triggers/RangeTriggers.h").read_text()
STATION = (ROOT / "ai/playerbot/FormationStationPolicy.h").read_text()
STALL = (ROOT / "ai/playerbot/DungeonFollowStallPolicy.h").read_text()
HOLD = (ROOT / "ai/playerbot/DungeonFollowHoldPolicy.h").read_text()
MOVEMENT = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
FOLLOW_ACTIONS = (ROOT / "ai/playerbot/strategy/actions/FollowActions.cpp").read_text()
CHOOSE_RPG = (ROOT / "ai/playerbot/strategy/actions/ChooseRpgTargetAction.cpp").read_text()
MOVE_RPG = (ROOT / "ai/playerbot/strategy/actions/MoveToRpgTargetAction.cpp").read_text()
CONFIG = (ROOT / "ai/playerbot/PlayerbotAIConfig.cpp").read_text()
COLLISION_VALUE = (ROOT / "ai/playerbot/strategy/values/CollisionValue.cpp").read_text()


class FollowDeadZoneWiringTest(unittest.TestCase):
    def test_update_follow_uses_base_dead_zone_and_slot(self):
        at = RANGE_TRIGGERS.index("class UpdateFollowTrigger")
        end = RANGE_TRIGGERS.index("class FormationStationTrigger", at)
        body = RANGE_TRIGGERS[at:end]
        self.assertIn("if (!NotNearMasterTrigger::IsActive())", body)
        self.assertIn("FollowInPlace(masterDistance, slotDistance, hasSlot, ai->GetRange(\"follow\"))", body)
        self.assertIn("station.formation == formation->GetSerial()", body)

    def test_formation_station_rearms_on_orientation(self):
        self.assertIn("kFormationStationTurnRad", STATION)
        self.assertIn("FormationStationLeaderStill(memory, leaderX, leaderY, followTarget->GetOrientation())",
                      RANGE_TRIGGERS)
        self.assertIn("FormationStationTick(memory, formation->GetSerial(), botX, botY, leaderX, leaderY,",
                      RANGE_TRIGGERS)
        self.assertIn("followTarget->GetOrientation(), loc.x, loc.y", RANGE_TRIGGERS)
        self.assertIn("kFormationStationOwnYd = kFollowDeadZoneYd", STATION)

    def test_stall_and_hold_share_dead_zone(self):
        self.assertIn("FollowWithinDeadZone(leaderDistance, followRange + kDungeonFollowStallSlackYd)", STALL)
        self.assertIn("kDungeonFollowHoldReleaseDistanceYd > kFollowDeadZoneYd", HOLD)


class CompanionInstanceGateWiringTest(unittest.TestCase):
    def test_rpg_actions_stand_down_in_instances(self):
        self.assertIn("CompanionFieldErrandBlockedByInstance(ai->HasRealPlayerMaster(), bot->GetGroup() != nullptr,",
                      CHOOSE_RPG)
        self.assertIn("CompanionFieldErrandBlockedByInstance(ai->HasRealPlayerMaster(), bot->GetGroup() != nullptr,",
                      MOVE_RPG)

    def test_idle_and_random_wander_stand_down_in_instances(self):
        self.assertIn("CompanionFieldErrandBlockedByInstance(ai->HasRealPlayerMaster(), bot->GetGroup() != nullptr,",
                      MOVEMENT)
        self.assertGreaterEqual(MOVEMENT.count("CompanionFieldErrandBlockedByInstance"), 2)


class CollisionSlotWiringTest(unittest.TestCase):
    def test_collision_value_respects_a_held_formation_slot_for_party(self):
        self.assertIn("FormationStationHoldsSlot(station, formation->GetSerial(),", COLLISION_VALUE)
        self.assertIn("CollisionUnstackAllowed(stationHoldsSlot, partyOrLeader)", COLLISION_VALUE)
        self.assertIn("group->IsMember(other->GetGUID())", COLLISION_VALUE)
        self.assertIn("ownerGuid == bot->GetGUID() || (group && group->IsMember(ownerGuid))", COLLISION_VALUE)
        self.assertIn("followTarget->GetGUID() == other->GetGUID()", COLLISION_VALUE)
        self.assertIn('"collision", "self target"', MOVEMENT)


class MovementReasonLogWiringTest(unittest.TestCase):
    def test_config_key_is_read_and_off_by_default(self):
        self.assertIn('config.GetBoolDefault("AiPlayerbot.MovementReasonLog", false)', CONFIG)

    def test_point_moves_are_logged_with_action_name(self):
        self.assertIn("void ai::LogMovementReason(", MOVEMENT)
        self.assertIn("LogMovementReason(ai, bot, getName().c_str(), \"MoveTo\"", MOVEMENT)
        self.assertIn("LogMovementReason(ai, bot, getName().c_str(), \"MovePoint\"", FOLLOW_ACTIONS)
        self.assertIn("LogMovementReason(botAi, bot, actionName, \"MovePoint\"", MOVEMENT)


if __name__ == "__main__":
    unittest.main()
