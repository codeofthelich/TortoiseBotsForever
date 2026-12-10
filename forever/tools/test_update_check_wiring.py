#!/usr/bin/env python3
"""Wiring pins for the startup update check behind TBM:LATEST (`AiPlayerbot.UpdateCheck`).

The rules themselves are forever/src/host/TbUpdateCheckPure.h, exercised by
forever/tools/test_update_check_pure.cpp, which this file builds and runs. These pins prove the host half:

  * one lookup at server start, off the world thread, gated by the engine config's `updateCheck` member (the key's
    shipped default is on): off means no thread and no curl;
  * curl asks the module's and the addon's GitHub "releases/latest" with a short timeout and an empty answer on
    failure, and the two tags are cached for the handshake;
  * the roster trailer sends them through `LatestLine(module, addon)`, and an empty answer still reads `-|-`;
  * the key is shipped in the generated template and the generated key census says the build reads it;
  * the four scoped chat commands offer `raid`, and the docs name it and the update notice.

Run: python3 -m unittest forever/tools/test_update_check_wiring.py
"""
import os
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
HOST = ROOT / "forever/src/host"
PURE = HOST / "TbUpdateCheckPure.h"
IMPL = HOST / "TbUpdateCheck.cpp"
HEADER = HOST / "TbUpdateCheck.h"
ROSTER = HOST / "TbAddonRoster.cpp"
ROSTER_PURE = HOST / "TbAddonRosterPure.h"
SCRIPTS = ROOT / "forever/src/TbScripts.cpp"
CHOICE = ROOT / "forever/src/host/player/TbChoiceCmd.cpp"
CONFIG_CPP = ROOT / "ai/playerbot/PlayerbotAIConfig.cpp"
TEMPLATE = ROOT / "forever/conf/aiplayerbot.conf.dist"
KEYS = ROOT / "docs/server/config-keys.md"
README = ROOT / "docs/play/commands/README.md"
PANEL = ROOT / "docs/play/commands/bot-panel.md"
PARTY = ROOT / "docs/play/commands/party-actions.md"
ADDON = ROOT / "docs/play/commands/addon.md"
TEST = ROOT / "forever/tools/test_update_check_pure.cpp"


def read(path):
    return path.read_text()


def body(text, signature):
    i = text.index(signature)
    depth = 0
    for k in range(text.index("{", i), len(text)):
        if text[k] == "{":
            depth += 1
        elif text[k] == "}":
            depth -= 1
            if depth == 0:
                return text[i:k + 1]
    raise AssertionError(signature)


_pure_run = {}


def setUpModule():
    if shutil.which("g++") is None:
        raise unittest.SkipTest("no g++: the behavioural half is skipped")
    with tempfile.TemporaryDirectory() as tmp:
        binary = os.path.join(tmp, "test_update_check_pure")
        built = subprocess.run(["g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-I", str(ROOT / "forever/src"),
                                "-o", binary, str(TEST)],
                               capture_output=True, text=True)
        if built.returncode != 0:
            raise AssertionError("compile failed:\n" + built.stdout + built.stderr)
        ran = subprocess.run([binary], capture_output=True, text=True)
    _pure_run["code"] = ran.returncode
    _pure_run["out"] = ran.stdout + ran.stderr


class UpdateCheckWiring(unittest.TestCase):
    def test_the_pure_rules_run(self):
        self.assertEqual(_pure_run["code"], 0, _pure_run["out"])
        self.assertIn("RESULT: PASS (test_update_check_pure)", _pure_run["out"])
        for name in ("the release tag is read and its v prefix dropped",
                     "a missing or malformed tag reads as no release",
                     "semver needs three dot-separated numbers"):
            self.assertIn("[PASS] " + name, _pure_run["out"])

    def test_start_reads_the_key_and_runs_once_off_thread(self):
        cpp = read(IMPL)
        start = body(cpp, "void Start()")
        self.assertIn("!engine::ConfigReady()", start, "the key is unread until the engine's config has loaded")
        self.assertIn("sPlayerbotAIConfig.updateCheck", start)
        self.assertIn("cache.started", start)
        self.assertIn("std::thread(LookUp).detach()", start)
        self.assertLess(start.index("sPlayerbotAIConfig.updateCheck"), start.index("std::thread"))

    def test_lookup_shells_out_with_a_timeout(self):
        cpp = read(IMPL)
        fetch = body(cpp, "std::string FetchLatestTag(char const* repo)")
        self.assertIn("curl -s -m 5", fetch)
        self.assertIn("gitlab.com/api/v4/projects/", fetch)
        self.assertIn("releases/permalink/latest", fetch)
        self.assertIn("ParseReleaseTag(reply)", fetch)
        self.assertIn("return std::string();", fetch)
        lookup = body(cpp, "void LookUp()")
        self.assertIn("FetchLatestTag(kModuleRepo)", lookup)
        self.assertIn("FetchLatestTag(kManagerRepo)", lookup)
        self.assertIn("cache.module = module", lookup)
        self.assertIn("cache.addon = addon", lookup)

    def test_the_parser_is_the_pure_header(self):
        cpp = read(IMPL)
        pure = read(PURE)
        self.assertIn("host/TbUpdateCheckPure.h", cpp)
        self.assertIn("inline std::string ParseReleaseTag(std::string_view json)", pure)
        for line in pure.splitlines():
            if line.strip().startswith("#include"):
                self.assertTrue(line.strip().startswith("#include <"), f"the pure parser includes a core header: {line.strip()}")

    def test_started_at_server_startup(self):
        scripts = read(SCRIPTS)
        startup = body(scripts, "void OnStartup() override")
        self.assertIn("TortoiseBots::updatecheck::Start();", startup)
        self.assertIn('#include "host/TbUpdateCheck.h"', scripts)
        world = body(scripts, "void OnWorldInitialized() override")
        self.assertNotIn("updatecheck::Start()", world, "the lookup starts after the world is up and config loaded")

    def test_the_handshake_carries_both_tags(self):
        roster = read(ROSTER)
        pure = read(ROSTER_PURE)
        trailer = body(roster, "void SendTrailer(Player* requester)")
        self.assertIn("LatestLine(updatecheck::LatestModule(), updatecheck::LatestAddon())", trailer)
        self.assertIn("inline std::string LatestLine(std::string_view moduleVersion, std::string_view addonVersion)", pure)
        self.assertIn('return "TBM:LATEST|" + addon::pure::Safe(moduleVersion) + "|" + addon::pure::Safe(addonVersion);', pure)

    def test_the_key_is_shipped_and_read(self):
        config = read(CONFIG_CPP)
        self.assertIn('updateCheck = config.GetBoolDefault("AiPlayerbot.UpdateCheck", true);', config)
        template = read(TEMPLATE)
        self.assertIn("\nAiPlayerbot.UpdateCheck = 1\n", template)
        keys = read(KEYS)
        row = next((line for line in keys.splitlines() if line.startswith("| `AiPlayerbot.UpdateCheck`")), "")
        self.assertIn("| yes |", row, "the key census must say the Forever build reads UpdateCheck")
        self.assertIn("TbUpdateCheck.cpp", row)

    def test_the_docs_name_raid_and_the_update_notice(self):
        readme = read(README)
        for verb in ("behavior", "totem", "blessing", "choice"):
            self.assertRegex(readme, r"\.bot " + verb + r" <bot\\\|party\\\|raid>")
        panel = read(PANEL)
        for verb in ("behavior", "totem", "blessing", "choice"):
            self.assertIn(".bot " + verb + " <bot|party|raid>", panel)
        self.assertIn("Raids and raid subgroups", panel)
        self.assertIn(".bot behavior <bot|party|raid>", read(PARTY))
        addon = read(ADDON)
        self.assertIn("AiPlayerbot.UpdateCheck", addon)
        self.assertIn("TBM:LATEST", addon)
        self.assertIn("raid", addon)

    def test_the_choice_usage_offers_raid(self):
        cpp = read(CHOICE)
        self.assertEqual(cpp.count("<bot|party|raid>"), 6)
        self.assertNotIn(".bot choice <bot|party>", cpp)
        self.assertNotIn(".bot behavior <bot|party>", cpp)
        self.assertNotIn(".bot blessing <bot|party>", cpp)
        self.assertNotIn(".bot totem <bot|party>", cpp)


if __name__ == "__main__":
    unittest.main()
