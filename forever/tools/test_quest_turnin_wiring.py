"""Wiring pins for the run's quest hand-in: the NPC relation and the bag room the core's own turn-in path requires.

BeginQuestAct rewards a quest with the core's low-level RewardQuest, so it must make the checks the core's
CMSG_QUESTGIVER_CHOOSE_REWARD handler makes for a player:
(1) the NPC must be the quest's turn-in NPC (the creature quest-involved relation), checked before the accept and the
    reward, unless the quest auto-completes as the core's handler does;
(2) the reward items must fit in the bot's bags before the quest is completed: the fixed rewards always (RewardQuest
    skips a fixed item it cannot store) and the chosen one when the quest offers a choice.

The step's own behaviour (skipping a quest every party bot has rewarded, the door wait) is in the policy test
tools/test_dungeon_run_policy.cpp.

Run: python3 -m unittest forever/tools/test_quest_turnin_wiring.py
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
RUN_TASKS = re.sub(r"//[^\n]*", "", (ROOT / "forever/src/host/run/TbRunTasks.cpp").read_text(encoding="utf-8"))
HELPERS = (ROOT / "forever/src/host/TbQuestHelpers.h").read_text(encoding="utf-8")


def body(text, head):
    start = text.index(head)
    open_at = text.index("{", start)
    depth = 0
    for i in range(open_at, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
    raise AssertionError("unbalanced " + head)


class QuestTurnInWiring(unittest.TestCase):
    def test_hand_in_requires_the_quest_ender(self):
        act = body(RUN_TASKS, "ActResult BeginQuestAct(")
        self.assertIn("hasInvolvedQuest", act)
        self.assertIn("QUEST_FLAGS_AUTO_COMPLETE", act)
        self.assertIn('"not-ender"', act)
        # before the accept and the reward: the NPC must be able to end the quest at all
        self.assertLess(act.index("hasInvolvedQuest"), act.index("AcceptDirect"))
        self.assertLess(act.index("hasInvolvedQuest"), act.index("RewardDirect"))

    def test_reward_room_is_checked_before_completing(self):
        act = body(RUN_TASKS, "ActResult BeginQuestAct(")
        self.assertIn("CanStoreReward", act)
        self.assertIn('"bags-full"', act)
        self.assertLess(act.index("CanStoreReward"), act.index("RewardDirect"))
        # the fixed rewards of a quest with no choice are checked too, not only a choice item
        fixed = act[act.index("else if (!tbhost::quest::CanStoreReward"):]
        self.assertIn("CanStoreReward(bot, quest, 0, false)", fixed)
        # the no-choice path of CanRewardWithChoice is the status check, which has no inventory check in it
        self.assertNotIn("CanRewardWithChoice", act)

    def test_store_helper_runs_one_combined_inventory_check(self):
        helper = body(HELPERS, "inline bool CanStoreReward(")
        # ONE call over the chosen choice and every fixed reward: the core carries one destination set across both, so
        # two rewards cannot each pass against the same last free slot. The plain CanRewardQuest(quest, msg) is the
        # status check, with no inventory check in it, and a check per reward would let them compete for one slot.
        self.assertEqual(helper.count("CanRewardQuest("), 1)
        self.assertIn("CanRewardQuest(quest, LootItemType::Item, rewardItemId, msg)", helper)
        self.assertIn("RewardChoiceItemId[rewardIndex]", helper)
        self.assertNotIn("CanRewardQuest(quest, msg)", helper)

    def test_currency_choice_reward_is_skipped(self):
        store = body(HELPERS, "inline bool CanStoreReward(")
        reward = body(HELPERS, "inline bool RewardDirect(")
        for fn in (store, reward):
            self.assertIn("RewardChoiceItemType[rewardIndex] != LootItemType::Item", fn)
        act = body(RUN_TASKS, "ActResult BeginQuestAct(")
        self.assertIn("RewardChoiceItemType[i] != LootItemType::Item", act)
        self.assertIn('"currency-reward"', act)
        self.assertLess(act.index("RewardChoiceItemType[i] != LootItemType::Item"), act.index("RewardDirect"))

    def test_walking_npc_is_held_for_trade_and_turn_in(self):
        for head in ("ActResult BeginBuyAct(", "ActResult BeginQuestAct("):
            act = body(RUN_TASKS, head)
            self.assertIn("HoldNpcForInteraction(npc)", act)
            self.assertLess(act.index("IsWithinDistInMap"), act.index("HoldNpcForInteraction"))
            self.assertLess(act.index("NpcIfCanInteract"), act.index("HoldNpcForInteraction"))
        hold = body(RUN_TASKS, "void HoldNpcForInteraction(")
        self.assertIn("GetInteractionPauseTimer()", hold)
        self.assertIn("PauseMovement(pause)", hold)
        self.assertNotIn("SetHomePosition", hold)


if __name__ == "__main__":
    unittest.main()
