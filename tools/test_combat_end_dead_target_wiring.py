"""A killed target ends the fight at once.

CombatEndTrigger lets a held order on a live unit wait out the idle window
(policy/combat/CombatIdlePolicy.h): it may still turn into a fight. A target
that died is a finished order. Counted as stale, it kept every fight shorter
than the window in the combat engine: the bot stood by the corpse with nothing
to do, no loot and no next pull, until the window ran out.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
TRIGGERS = (ROOT / "ai/playerbot/strategy/triggers/BotStateTriggers.cpp").read_text()


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class CombatEndDeadTargetWiringTest(unittest.TestCase):
    def setUp(self):
        self.fn = body(TRIGGERS, "bool CombatEndTrigger::IsActive()", "\n}\n")

    def test_only_live_orders_wait_for_the_idle_window(self):
        self.assertIn("bool const staleOrder = (currentTarget && sServerFacade.IsAlive(currentTarget)) ||", self.fn)
        self.assertIn("(attackTarget && sServerFacade.IsAlive(attackTarget)) ||", self.fn)
        self.assertIn("(explicitTarget && sServerFacade.IsAlive(explicitTarget));", self.fn)
        self.assertIn("CombatEndDue(hasForeignAttackers, orderHolds, staleOrder,", self.fn)

    def test_every_held_order_is_cleared_on_the_way_out(self):
        self.assertIn("bool const anyOrder = currentTarget || attackTarget || !attackGuid.IsEmpty() || !explicitGuid.IsEmpty();", self.fn)
        clear = self.fn[self.fn.index("if (anyOrder)"):]
        self.assertIn('GetValue<ObjectGuid>("attack target")->Set(ObjectGuid());', clear)
        self.assertIn('GetValue<ObjectGuid>("explicit attack target")->Set(ObjectGuid());', clear)
        self.assertIn('GetValue<Unit*>("current target")->Set(nullptr);', clear)


if __name__ == "__main__":
    unittest.main()
