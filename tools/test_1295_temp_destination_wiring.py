"""#1295: a temporary travel destination (a `.tb travel` point) is retired, never deleted.

Its pointer is shared between travel targets (ChooseTravelTargetAction's group copy through a local TravelTarget and
CopyTarget, UnstuckAction's keep path after a reset), and deleting it in TravelTarget::SetTarget or ~TravelTarget freed
memory that the bots' AI objects then reused: the worldserver crashed within minutes of a `.tb travel` flood.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


class TemporaryDestinationsAreRetired(unittest.TestCase):
    def test_no_target_deletes_its_destination(self):
        src = (ROOT / "ai" / "playerbot" / "TravelMgr.cpp").read_text()
        self.assertNotIn("delete tDestination", src)
        self.assertEqual(src.count("RetireTemporaryDestination(tDestination);"), 2)
        retire = src[src.index("static void RetireTemporaryDestination("):]
        retire = retire[:retire.index("\n}\n")]
        self.assertNotIn("delete", retire)
        self.assertIn("retired.push_back(destination);", retire)


if __name__ == "__main__":
    unittest.main()
