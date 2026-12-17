#!/usr/bin/env python3
"""Wiring pins for addon server-side fixes (solo transport, held bots, capabilities, refusals).

Run:
  PATH=/root/tbf-run/shim:$PATH python3 -m unittest forever/tools/test_1273_addon_server_wiring.py
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "forever" / "src"
HOST = SRC / "host"


def read(path):
    return Path(path).read_text()


def strip_comments(source):
    source = re.sub(r"/\*.*?\*/", "", source, flags=re.S)
    return re.sub(r"//[^\n]*", "", source)


def function_body(source, signature_regex):
    m = re.search(signature_regex, source)
    assert m, f"function not found: {signature_regex}"
    start = source.index("{", m.end() - 1 if source[m.end() - 1] == "{" else m.end())
    depth = 0
    for i in range(start, len(source)):
        if source[i] == "{":
            depth += 1
        elif source[i] == "}":
            depth -= 1
            if depth == 0:
                return source[start:i + 1]
    raise AssertionError("unbalanced braces")


def run_cpp_test(unit_path, include_dirs, expected_marker):
    if shutil.which("g++") is None:
        raise unittest.SkipTest("no g++")
    build = tempfile.mkdtemp(prefix="tbf1273-")
    try:
        binary = os.path.join(build, unit_path.stem)
        cmd = ["g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror"]
        for inc in include_dirs:
            cmd.extend(["-I", str(inc)])
        cmd.extend([str(unit_path), "-o", binary])
        subprocess.run(cmd, check=True, cwd=str(ROOT))
        ran = subprocess.run([binary], capture_output=True, text=True, timeout=60)
        assert ran.returncode == 0, ran.stdout + ran.stderr
        assert expected_marker in ran.stdout, ran.stdout + ran.stderr
    finally:
        shutil.rmtree(build, ignore_errors=True)


class AddonServerSideWiring(unittest.TestCase):
    def setUp(self):
        self.roster_pure = read(HOST / "TbAddonRosterPure.h")
        self.roster_cpp = read(HOST / "TbAddonRoster.cpp")
        self.channel_cpp = read(HOST / "TbAddonChannel.cpp")
        self.orders_cpp = read(HOST / "TbOrders.cpp")
        self.verbs_pure = read(HOST / "TbAddonVerbsPure.h")
        self.verbs_h = read(HOST / "TbAddonVerbs.h")
        self.verbs_cpp = read(HOST / "TbAddonVerbs.cpp")
        self.autogear_h = read(HOST / "TbAutogear.h")
        self.autogear_cpp = read(HOST / "TbAutogear.cpp")
        self.actions_pure = read(HOST / "TbAddonActionsPure.h")
        self.actions_cpp = read(HOST / "TbAddonActions.cpp")
        self.addon_doc = read(ROOT / "docs" / "play" / "commands" / "addon.md")
        self.proto_doc = read(ROOT / "forever" / "data" / "waterys" / "TBM-PROTOCOL.md")

    def test_pure_policy_tests_compile_and_pass(self):
        run_cpp_test(ROOT / "tools" / "test_1273_addon_server_policy.cpp", [ROOT, SRC], "OK 1273 addon server policy:")
        run_cpp_test(ROOT / "forever" / "tools" / "test_addon_roster.cpp", [SRC], "OK addon roster pure:")
        run_cpp_test(ROOT / "forever" / "tools" / "test_addon_actions.cpp", [ROOT], "test_addon_actions:")
        run_cpp_test(ROOT / "forever" / "tools" / "test_addon_verbs.cpp", [SRC], "0 failed")

    def test_solo_transport_whisper(self):
        verdict = function_body(self.roster_pure, r"inline std::string TransportVerdict\([^\)]*\)\s*\{")
        self.assertIn('return "none";', verdict)
        self.assertIn('return "whisper";', verdict)
        self.assertIn('return "party";', verdict)
        self.assertIn("receiver == player", strip_comments(self.channel_cpp))
        self.assertIn("WhisperAddon(", strip_comments(self.channel_cpp))
        self.assertIn("TBM:TRANSPORT|<party|whisper|none>", self.addon_doc)
        self.assertIn("`TBM:TRANSPORT|whisper`", self.proto_doc)
        self.assertIn("backward compatible", self.addon_doc)
        self.assertIn("backward compatible", self.proto_doc)

    def test_held_bot_releases_on_any_accepted_player_order(self):
        queue_body = function_body(self.orders_cpp, r"bool QueueOrder\([^\)]*\)\s*\{")
        self.assertIn(
            "if (queued && !spec.fromRun && !spec.placeMaintenance && ai::OrderWakesBot(spec.verb))\n"
            "        tbhost::ritualfill::ReleaseForOrder(bot);",
            queue_body,
        )
        self.assertNotIn('spec.verb == "follow" || spec.verb == "stay" || spec.verb == "attack"', queue_body)
        handle_order = function_body(self.orders_cpp, r"bool HandleOrder\([^\)]*\)\s*\{")
        self.assertIn("if (ai::OrderWakesBot(verb))\n            tbhost::ritualfill::ReleaseForOrder(bot);", handle_order)
        run_body = function_body(self.orders_cpp, r"std::string Run\(Player\* bot, PlayerbotAI\* ai, Order const& o\)\s*\{")
        self.assertIn("ai::OrderWakesBot(o.verb)", run_body)
        self.assertIn("ai::OrderStandsBot(o.verb)", run_body)

    def test_capabilities_reflect_live_features(self):
        reg = function_body(self.verbs_cpp, r"void RegisterAddonVerbsPassthrough\(\)\s*\{")
        self.assertNotIn('AdvertiseCap("downtime")', strip_comments(reg))
        self.assertIn('addon::AdvertiseCap("focus-mark");', strip_comments(reg))
        self.assertIn("void AppendDynamicVerbCaps(std::vector<std::string>& caps);", self.verbs_h)
        dyn = function_body(self.verbs_cpp, r"void AppendDynamicVerbCaps\(std::vector<std::string>& caps\)\s*\{")
        self.assertIn("tbhost::downtime::Enabled()", dyn)
        self.assertIn("autogear::IsEnabled()", dyn)
        self.assertIn("upkeep::IsEnabled()", dyn)
        self.assertIn("AppendFeatureCaps(", dyn)
        self.assertIn("bool IsEnabled();", self.autogear_h)
        self.assertIn("ownedBotAutogearEnabled", self.autogear_cpp)
        trailer = function_body(self.roster_cpp, r"void SendTrailer\(Player\* requester\)\s*\{")
        self.assertIn("addonverbs::AppendDynamicVerbCaps(caps);", trailer)
        self.assertLess(trailer.index("addonverbs::AppendDynamicVerbCaps(caps);"), trailer.index("CapsLine(caps)"))
        # Documentation sync for capabilities.
        caps_section = self.addon_doc.split("### Capabilities")[1]
        self.assertIn("`focus-mark`", caps_section)
        self.assertNotIn("stays off until the direct focus order lands", caps_section)
        self.assertIn("`downtime` (`TortoiseBots.World.Downtime`)", caps_section)
        self.assertIn("`autogear` (`AiPlayerbot.OwnedBotAutogearEnabled`)", caps_section)
        self.assertIn("`upkeep` (`AiPlayerbot.OwnedBotMaintenanceEnabled`)", caps_section)

    def test_addon_action_refusals_and_silent_drops_fixed(self):
        facts = function_body(self.actions_cpp, r"player::BotFacts FactsFor\([^\)]*\)\s*\{")
        self.assertIn("facts.runOrders = sPlayerbotAIConfig.dungeonRunBotKeysForPlayers;", facts)

        cc_clear = function_body(self.actions_cpp, r"void HandleCcClear\([^\)]*\)\s*\{")
        self.assertIn("ResolveTacticalBot(", cc_clear)
        self.assertIn("NormalizeRefusalCode(code)", cc_clear)
        self.assertNotIn("No live owned party bots are controllable", cc_clear)

        cc_mark = function_body(self.actions_cpp, r"void HandleCcMark\([^\)]*\)\s*\{")
        self.assertIn("if (!unit->IsAlive())", cc_mark)
        self.assertIn('"dead-target"', cc_mark)
        self.assertIn("ResolveTacticalBot(", cc_mark)
        self.assertIn("NormalizeRefusalCode(code)", cc_mark)

        run = function_body(self.actions_cpp, r"void RunActionVerb\([^\)]*\)\s*\{")
        # Non-bots in group must not set hadCandidates; interrupt must check scope.empty() first.
        self.assertIn("!BotMgr::Instance().IsBot(candidate->GetGUID())", run)
        self.assertIn("Classify(intent) == ExecKind::ComeAt", run)
        self.assertIn('"other-map"', run)
        self.assertIn('"not-dead"', run)
        self.assertNotIn("mature action", run)
        self.assertLess(run.index('if (scope.empty())\n    {\n        ReplyEmptyScope('),
                        run.index('if (intent == "interrupt")'))
        self.assertIn("ReplyEmptyScope(", run)

    def test_no_issue_numbers_or_dates_in_edited_code_comments(self):
        # Verify our new/edited header and source sections do not add issue numbers or dates in comments.
        for path in (
            HOST / "TbAddonVerbs.h",
            HOST / "TbAddonVerbs.cpp",
            HOST / "TbAddonVerbsPure.h",
            HOST / "TbAddonActionsPure.h",
            HOST / "TbAutogear.h",
        ):
            text = read(path)
            comments = "\n".join(re.findall(r"//[^\n]*", text))
            self.assertNotRegex(comments, r"#1273|2026-\d{2}-\d{2}")


if __name__ == "__main__":
    unittest.main()
