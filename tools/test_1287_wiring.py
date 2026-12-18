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


class AssistSiblingWiring(unittest.TestCase):
    def test_auto_cc_does_not_share_the_assist_sibling_group(self):
        full = read("ai/playerbot/strategy/StrategyContext.h")
        assist = full[full.index("class AssistStrategyContext"):full.index("class QuestStrategyContext")]
        self.assertNotIn('creators["auto cc"]', assist)
        self.assertNotIn('creators["auto cc off"]', assist)
        self.assertIn('creators["dps assist"]', assist)
        self.assertIn('creators["tank assist"]', assist)
        self.assertGreaterEqual(full.count('creators["auto cc"]'), 1)
        self.assertGreaterEqual(full.count('creators["auto cc off"]'), 1)
        slice_src = read("forever/src/slice/SliceAiObjectContext.cpp")
        slice_assist = slice_src[slice_src.index("class SliceAssistStrategyContext"):
                                 slice_src.index("class SliceQuestStrategyContext")]
        self.assertNotIn('creators["auto cc"]', slice_assist)
        self.assertNotIn('creators["auto cc off"]', slice_assist)
        self.assertIn('creators["dps assist"]', slice_assist)
        self.assertIn('creators["tank assist"]', slice_assist)
        self.assertGreaterEqual(slice_src.count('creators["auto cc"]'), 1)
        self.assertGreaterEqual(slice_src.count('creators["auto cc off"]'), 1)


class InCombatApproachWiring(unittest.TestCase):
    def test_reach_leader_action_and_trigger_are_wired(self):
        follow = read("ai/playerbot/strategy/actions/FollowActions.cpp")
        header = read("ai/playerbot/strategy/actions/FollowActions.h")
        self.assertIn("ReachLeaderFightAction", header)
        self.assertIn("ai::LeaderFightAnchorEligible(", follow)
        self.assertIn("ai::LeaderFightApproachWanted(", follow)
        self.assertIn("ai::LeaderFightJoinAllowed(", follow)
        self.assertIn('MoveTo2(WorldPosition(bot->GetMapId(), x, y, z)', follow)
        self.assertIn('"reach leader"', follow)
        action_ctx = read("ai/playerbot/strategy/actions/ActionContext.h")
        self.assertIn('creators["reach leader"] = [](PlayerbotAI* ai) { return new ReachLeaderFightAction(ai); };', action_ctx)
        slice_ctx = read("forever/src/slice/SliceAiObjectContext.cpp")
        self.assertIn('creators["reach leader"] = [](PlayerbotAI* ai) { return new ReachLeaderFightAction(ai); };', slice_ctx)
        class_strategy = read("ai/playerbot/strategy/generic/ClassStrategy.cpp")
        self.assertIn('new NextAction("select new target", ACTION_EMERGENCY)', class_strategy)
        self.assertIn('new NextAction("reach leader", ACTION_EMERGENCY - 1.0f)', class_strategy)
        combat_strategy = read("ai/playerbot/strategy/generic/CombatStrategy.cpp")
        self.assertIn('new NextAction("select new target", 89.0f)', combat_strategy)
        self.assertIn('new NextAction("reach leader", 88.0f)', combat_strategy)


class StayOrderWiring(unittest.TestCase):
    def test_reach_still_blocks_stay(self):
        reach = read("ai/playerbot/strategy/actions/ReachTargetActions.h")
        self.assertIn('if (!ai->HasStrategy("stay", ai->GetState()))', reach)


if __name__ == "__main__":
    unittest.main()
