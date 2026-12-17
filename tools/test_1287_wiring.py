#!/usr/bin/env python3
"""Wiring pins for #1287: party bots join a fight their leader starts.

  * AttackersValue gates a group member's attackers with the pure
    GroupMemberAttackersInRange decision (master/leader/tank in combat out to
    ReactDistance, same map and instance) in both the fresh scan and the
    copied-list validation.
  * PartyMemberToHeal picks a tank/leader/master in combat out to
    ReactDistance so "reach party member to heal" can close the gap.
  * DungeonFollowHoldPolicy keeps the route walk to a fighting leader and
    hands off a tick that cannot walk; FollowActions passes the order gate
    and never follows a staying bot.
  * TravelNode's ClipBeforePack still stops for an unpulled pack a joining
    bot's follow route would pull.
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")


class AttackersWiring(unittest.TestCase):
    def test_group_range_uses_pure_policy(self):
        src = read("ai/playerbot/strategy/values/AttackersValue.cpp")
        self.assertIn("LeaderFightJoinPolicy.h", src)
        self.assertGreaterEqual(src.count("ai::GroupMemberAttackersInRange("), 2)
        self.assertGreaterEqual(src.count("ai::LeaderFightJoinAllowed("), 2)
        self.assertIn("sPlayerbotAIConfig.reactDistance", src)
        self.assertIn("GetLeaderGUID()", src)
        self.assertIn("PlayerbotAI::IsTank(member)", src)
        self.assertIn("member->GetInstanceId() == bot->GetInstanceId()", src)


class HealerWiring(unittest.TestCase):
    def test_heal_target_pick_extends_to_react_distance(self):
        src = read("ai/playerbot/strategy/values/PartyMemberToHeal.cpp")
        self.assertIn("LeaderFightJoinPolicy.h", src)
        self.assertIn("ai::HealTargetPickRange(", src)
        self.assertIn("sPlayerbotAIConfig.reactDistance", src)
        self.assertIn("ai->GetMaster()", src)
        self.assertIn("GetLeaderGUID()", src)
        self.assertIn("ai->IsTank(", src)
        reach = read("ai/playerbot/strategy/actions/ReachTargetActions.h")
        self.assertIn('ReachPartyMemberToHealAction(PlayerbotAI* ai) : ReachTargetAction(ai, "reach party member to heal", ai->GetRange("heal"))', reach)


class DungeonFollowHoldWiring(unittest.TestCase):
    def test_policy_keeps_route_walk_for_fighting_leader(self):
        policy = read("ai/playerbot/DungeonFollowHoldPolicy.h")
        self.assertIn("DungeonFollowHoldOwnsTick", policy)
        self.assertIn("playerOrderAllows", policy)
        follow = read("ai/playerbot/strategy/actions/FollowActions.cpp")
        self.assertIn("ai::LeaderFightJoinAllowed(", follow)
        self.assertIn("ai::DungeonFollowHoldOwnsTick(", follow)
        self.assertRegex(follow, r"UseDungeonFollowHold\([^;]*holdGateOpen, orderAllows\)")
        self.assertIn('if (ai->HasStrategy("stay", ai->GetState()))', follow)
        travel = read("ai/playerbot/TravelNode.cpp")
        self.assertIn("if (mover->IsInCombat())", travel)
        self.assertNotIn("ai->IsStateActive(BotState::BOT_STATE_COMBAT) || mover->IsInCombat()", travel)


class StayOrderWiring(unittest.TestCase):
    def test_reach_still_blocks_stay(self):
        reach = read("ai/playerbot/strategy/actions/ReachTargetActions.h")
        self.assertIn('if (!ai->HasStrategy("stay", ai->GetState()))', reach)


if __name__ == "__main__":
    unittest.main()
