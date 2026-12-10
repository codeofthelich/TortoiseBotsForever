"""#1130: run::RunOf picks a live run's record before an ended one the bot is still listed in (a former leader's finished run
sorts first by leader name and would settle a follower's move). The rule itself is small; this script pins its shape in the
glue so a later edit cannot drop the live-first pick or its fallback without a failing test."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ORDERS = (ROOT / "forever/src/host/TbOrders.cpp").read_text()


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class RunOfWiringTest(unittest.TestCase):
    def test_run_of_prefers_a_live_record(self):
        fn = body(ORDERS, "run::RunRec* RunOf(Player* bot)")
        self.assertIn("run::Ended(", fn)                              # a live record is told from an ended one
        loop = fn.index("for (run::RunRec* rec : run::All())")
        live = fn.index("run::Ended(*rec)")
        fallback = fn.index("return fallback;")
        self.assertLess(loop, live)                                   # the pick happens inside the walk over the table
        self.assertLess(live, fallback)                               # the ended record is only the fallback ...
        self.assertGreater(fallback, fn.rindex("}"))                  # ... returned once the loop is over
        self.assertIn("return rec;", fn[live:fallback])               # the first live record is the answer at once

    def test_run_of_still_matches_the_leader_and_the_bound_members(self):
        fn = body(ORDERS, "run::RunRec* RunOf(Player* bot)")
        self.assertIn("rec->leader", fn)
        self.assertIn("rec->bound.count(bot->GetGUID())", fn)


if __name__ == "__main__":
    unittest.main()
