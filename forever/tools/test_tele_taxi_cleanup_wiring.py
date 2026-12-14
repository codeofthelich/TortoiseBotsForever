"""`.tb tele` coordinate form must end any taxi flight and active movement cleanly before TeleportTo."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
H4 = ROOT / "forever" / "src" / "host" / "TbH4.cpp"
POLICY = ROOT / "ai" / "playerbot" / "policy" / "move" / "TeleportTaxiCleanupPolicy.h"
CPP_TEST = ROOT / "tools" / "test_teleport_taxi_cleanup_policy.cpp"


def function_body(text: str, signature_re: str) -> str:
    match = re.search(signature_re, text)
    assert match is not None, f"signature not found: {signature_re}"
    start = match.end()
    depth = 1
    i = start
    while i < len(text) and depth > 0:
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
        i += 1
    assert depth == 0, f"unclosed braces for {signature_re}"
    return text[start : i - 1]


class TeleTaxiCleanupWiringTest(unittest.TestCase):
    def test_handle_tele_cleans_taxi_and_motion_before_teleport(self):
        h4 = H4.read_text(encoding="utf-8")
        self.assertIn('#include "MoveSpline.h"', h4)
        self.assertIn('#include "ai/playerbot/policy/move/TeleportTaxiCleanupPolicy.h"', h4)

        prep = function_body(h4, r"void PrepareBotForSetupTeleport\(Player\* bot\)\s*\{")
        for needle in (
            "bot->IsInFlight()",
            "!bot->m_taxi.empty()",
            "bot->HasUnitFlag(UNIT_FLAG_ON_TAXI)",
            "FLIGHT_MOTION_TYPE",
            "IDLE_MOTION_TYPE",
            "bot->movespline->Finalized()",
            "ai::PlanTeleportPreClean(facts)",
            "plan.suppressFlightFinalizeTeleport",
            "SuppressedFlightReplacement",
            "plan.clearMotionMaster",
            "motion->Clear();",
            "motion->MoveIdle();",
            "plan.cleanupTaxiFlight",
            "bot->CleanupAfterTaxiFlight();",
            "PLAYER_FLAGS_TAXI_BENCHMARK",
            "UNIT_STATE_IN_FLIGHT",
            "plan.stopMoving",
            "bot->StopMoving();",
        ):
            self.assertIn(needle, prep)

        # SuppressedFlightReplacement must be pushed before Clear() so FlightPathMovementGenerator finalizes inactive.
        self.assertLess(prep.index("SuppressedFlightReplacement"), prep.index("motion->Clear()"))

        # Replacement priority must exceed MOTION_PRIORITY_HIGHEST so DirectAdd leaves FLIGHT_MOTION_TYPE below top.
        self.assertIn("Priority = MOTION_PRIORITY_HIGHEST + 1;", h4)

        tele = function_body(h4, r"bool HandleTele\(ChatHandler\* handler, Trinity::ChatCommands::Tail tail\)\s*\{")
        self.assertIn("PrepareBotForSetupTeleport(bot);", tele)
        self.assertLess(tele.index("PrepareBotForSetupTeleport(bot);"), tele.index("bot->TeleportTo("))

    def test_shared_teleport_still_refuses_in_flight(self):
        h4 = H4.read_text(encoding="utf-8")
        shared = function_body(
            h4,
            r"TeleportResult TeleportBotNextTo\(Player\* source, Player\* dest, bool revive, Rec& rec,\s*"
            r"WorldLocation const\* landing, bool allowCombat, bool allowDeadDestination, bool movePet,\s*"
            r"bool joinDestParty, bool markPractice\)\s*\{",
        )
        self.assertIn("source->IsInFlight() || dest->IsInFlight()", shared)
        self.assertIn('"in-flight"', shared)

    def test_policy_header_is_core_free_and_standalone_test_passes(self):
        policy = POLICY.read_text(encoding="utf-8")
        self.assertNotIn("Player.h", policy)
        self.assertNotIn("MotionMaster.h", policy)

        if shutil.which("g++") is None:
            self.skipTest("no g++")
        with tempfile.TemporaryDirectory(prefix="tele-taxi-policy-") as tmp:
            binary = Path(tmp) / "test_teleport_taxi_cleanup_policy"
            built = subprocess.run(
                ["g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-I", str(ROOT), str(CPP_TEST), "-o", str(binary)],
                capture_output=True,
                text=True,
                timeout=120,
            )
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn("all checks passed", ran.stdout)


if __name__ == "__main__":
    unittest.main()
