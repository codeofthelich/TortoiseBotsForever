"""Wiring pins for #874: an ordered chest the bot's loot code refuses is reported as a refusal, with its condition.

Live (Uldaman, Baelog's Chest): the run's loot task said act-started=yes, yet no cast ran and no window opened.
OpenLootAction::DoLoot answered true when LootObject::IsLootPossible refused ("clear the target"), and BeginLootAct
reads a true answer as an open under way. Pinned here:
(1) every refusal in IsLootPossible names its condition through the optional `why` out-parameter;
(2) DoLoot never answers true after an IsLootPossible refusal (corpse and game-object paths), and Execute still drops
    the target but returns the real result;
(3) BeginLootAct asks the action for the refusal and answers with the condition, before any retry text, and its
    pre-check names the condition too.

Run: python3 -m unittest forever/tools/test_loot_refusal_truthful_wiring.py
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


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


LOOT_STACK = strip_comments(read("ai/playerbot/LootObjectStack.cpp"))
LOOT_ACTION = strip_comments(read("ai/playerbot/strategy/actions/LootAction.cpp"))
LOOT_ACTION_H = read("ai/playerbot/strategy/actions/LootAction.h")
RUN_TASKS = strip_comments(read("forever/src/host/run/TbRunTasks.cpp"))


class LootRefusalTruthful(unittest.TestCase):
    def test_every_refusal_names_its_condition(self):
        possible = body(LOOT_STACK, "bool LootObject::IsLootPossible(")
        self.assertIn("char const** why", possible.split("\n", 1)[0])
        self.assertNotIn("return false;", possible.replace("[bot](uint32 item) { return bot->HasItemCount(item, 1); }", ""))
        for reason in ("bags-full", "not-for-quest", "in-use", "key-missing", "no-object"):
            self.assertIn('"%s"' % reason, possible)

    def test_do_loot_never_answers_true_after_a_refusal(self):
        do_loot = body(LOOT_ACTION, "bool OpenLootAction::DoLoot(")
        guards = [m.start() for m in re.finditer(r"if \(!lootObject\.IsLootPossible\(", do_loot)]
        self.assertEqual(len(guards), 2, "the corpse and the game-object guard")
        for at in guards:
            block = body(do_loot[at:], "if (!lootObject.IsLootPossible(")
            self.assertIn("&refusal", block)
            self.assertIn("return false;", block)
            self.assertNotIn("return true;", block)

    def test_execute_drops_a_refused_target_but_returns_the_result(self):
        execute = body(LOOT_ACTION, "bool OpenLootAction::Execute(")
        # Cleared first, before any early return, so LastRefusal() never names an earlier call's refusal.
        first = execute[execute.index("{") + 1:].strip()
        self.assertTrue(first.startswith("refusal = nullptr;"), first[:80])
        self.assertEqual(execute.count("refusal = nullptr;"), 1)
        # The outcome is the executable rule (tools/test_loot_window_policy.cpp, DecideOpenLootEnd).
        self.assertIn("ai::DecideOpenLootEnd(result, refusal != nullptr)", execute)
        drop = body(execute, "if (end.dropTarget)")
        self.assertIn("lootStack->Remove(lootGuid)", drop)
        self.assertIn("return end.answer;", drop)
        self.assertIn("LastRefusal()", LOOT_ACTION_H)

    def test_begin_loot_act_reports_the_condition(self):
        begin = body(RUN_TASKS, "ActResult BeginLootAct(")
        self.assertIn("IsLootPossible(bot, &why)", begin)
        refused = begin.index("LastRefusal()")
        self.assertLess(begin.index("openLoot->Execute(openEvent)"), refused)
        self.assertLess(refused, begin.index("ActStart::Retry", refused))
        self.assertIn("LootRefusalText(why)", begin[refused:])
        self.assertIn("task.rec.openSpell", begin)

    def test_failed_loot_task_releases_the_open_window(self):
        # uld-full-1200 step 21: under group loot a window that opened and took nothing kept the corpse's round-robin
        # claim until a resume. Finish releases it on a failed loot-like task, so the policy can ask the next bot.
        finish = body(RUN_TASKS, "void Finish(")
        # The same Finish also ends a task whose bot left the commander's party; that window is the new commander's,
        # so the release skips the unavailable code.
        self.assertIn("!ok && task.rec.lootLike && code != RC::kCodeUnavailable", finish)
        self.assertIn("GetLootByWorldObjectGUID(task.target)", finish)
        self.assertIn("LootReleaseCompat(bot, task.target)", finish)


if __name__ == "__main__":
    unittest.main()
