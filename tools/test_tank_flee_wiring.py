"""The run's critical-health hold is the run's own tank, inside the run's instance.

A bot with a stored tank role on a class the slice cannot tank (a hired shaman) used to pass the hold: the triggers read
PlayerbotAI::IsTank, whose stored role bit says tank, while the run's IsTankMember (SliceHybridPolicy's CountsAsTank)
says no. The triggers now ask one host query, BotCommands::IsRunTankInInstance, which answers from the run's
IsTankMember and only on the plan's map in the copy of it the run started in (ai::InRunInstance).

Run: python3 -m unittest tools/test_tank_flee_wiring.py
"""
import pathlib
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


TRIGGERS = read("ai/playerbot/strategy/triggers/GenericTriggers.cpp")
QUERY_H = read("runtime/CommandedGroupQuery.h")
SHIM = read("forever/src/host/TbHostOwnership.cpp")
RUN = read("forever/src/host/run/TbRun.cpp")
HOOKS_H = read("forever/src/host/run/TbRunHooks.h")
FACTS = read("forever/src/host/run/TbRunFacts.cpp")

HOLD = "TortoiseBots::BotCommands::IsRunTankInInstance(bot)"


class TankFleeWiringTest(unittest.TestCase):
    def test_both_critical_health_triggers_ask_the_run_s_own_tank(self):
        for signature in ("bool PanicTrigger::IsActive()", "bool CriticalHealthNoMasterTrigger::IsActive()"):
            body = func(TRIGGERS, signature)
            self.assertIn(HOLD, body)
            # the engine's stored role bit is no tank to the run, so the trigger never reads it for the hold
            self.assertNotIn("ai->IsTank(bot)", body)

    def test_the_host_query_and_its_run_hook_exist(self):
        self.assertIn("bool IsRunTankInInstance(Player* bot);", QUERY_H)
        self.assertIn("bool BotRunTankInInstance(Player* bot);", HOOKS_H)
        shim = func(SHIM, "bool IsRunTankInInstance(")
        self.assertIn("return run::BotRunTankInInstance(bot);", shim)

    def test_the_run_answer_is_its_own_tank_on_the_plan_s_map_in_its_instance(self):
        body = func(RUN, "bool BotRunTankInInstance(")
        self.assertIn("RunOfBot(bot)", body)
        self.assertIn("rec->run.state != State::Running", body)
        # the run's own tank read, never the stored role bit
        self.assertIn("IsTankMember(bot)", body)
        self.assertNotIn("PlayerbotAI::IsTank", body)
        # and only inside the run's own instance
        self.assertIn("ai::InRunInstance(bot->GetMapId(), bot->GetInstanceId(), rec->run.plan->map, rec->instanceId)", body)

    def test_the_run_s_tank_read_is_the_class_eligible_one(self):
        body = func(FACTS, "bool IsTankMember(")
        self.assertIn("CountsAsTank(unsigned(bot->GetClass()), PlayerbotAI::IsTank(bot))", body)


if __name__ == "__main__":
    unittest.main()
