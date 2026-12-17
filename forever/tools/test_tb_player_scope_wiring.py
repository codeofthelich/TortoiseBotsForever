#!/usr/bin/env python3
"""Wiring pins for the non-GM player-level `.tb` path (TBF #1292).

The pure decision runs through forever/tools/test_tb_scope.cpp; these pin where the hook stands, that the GM/console
command table and CheckBotAccess are untouched, that every player-level word goes through the shared player scope
rule and the existing handler, and that the addon handshake advertises the minimum addon version.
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
PLAYER = HOST / "player"
TOOLS = ROOT / "forever" / "tools"


def read(path):
    return Path(path).read_text()


def strip_comments(source):
    source = re.sub(r"/\*.*?\*/", "", source, flags=re.S)
    return re.sub(r"//[^\n]*", "", source)


def run_cpp_test(unit_path, expected_marker):
    if shutil.which("g++") is None:
        raise unittest.SkipTest("no g++")
    build = tempfile.mkdtemp(prefix="tbf1292-")
    try:
        binary = os.path.join(build, unit_path.stem)
        cmd = ["g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
               "-I", str(ROOT), "-I", str(SRC), str(unit_path), "-o", binary]
        subprocess.run(cmd, check=True, cwd=str(ROOT))
        ran = subprocess.run([binary], capture_output=True, text=True, timeout=60)
        assert ran.returncode == 0, ran.stdout + ran.stderr
        assert expected_marker in ran.stdout, ran.stdout + ran.stderr
    finally:
        shutil.rmtree(build, ignore_errors=True)


class TbPlayerScopeWiring(unittest.TestCase):
    def setUp(self):
        self.pure = read(PLAYER / "TbTbPlayerScopePure.h")
        self.cmd = read(PLAYER / "TbTbPlayerCmd.cpp")
        self.hdr = read(PLAYER / "TbTbPlayerCmd.h")
        self.scripts = read(SRC / "TbScripts.cpp")
        self.h3 = read(HOST / "TbH3.cpp")
        self.roster_pure = read(HOST / "TbAddonRosterPure.h")

    def test_pure_policy_compiles_and_passes(self):
        run_cpp_test(TOOLS / "test_tb_scope.cpp", "test_tb_scope:")
        for line in self.pure.splitlines():
            if line.strip().startswith("#include"):
                self.assertTrue(line.strip().startswith('#include "host/') or line.strip().startswith("#include <"),
                                f"TbTbPlayerScopePure.h includes a core header: {line.strip()}")

    def test_hook_is_registered_after_bot_and_los(self):
        self.assertIn("void AddScripts();", self.hdr)
        self.assertIn("TortoiseBots::tbplayer::AddScripts();", self.scripts)
        self.assertLess(self.scripts.index("TortoiseBots::player::AddScripts();"),
                        self.scripts.index("TortoiseBots::tbplayer::AddScripts();"))
        self.assertLess(self.scripts.index("TortoiseBots::losq::AddScripts();"),
                        self.scripts.index("TortoiseBots::tbplayer::AddScripts();"))

    def test_gm_and_console_keep_the_core_path(self):
        body = strip_comments(self.cmd)
        self.assertIn("if (session->HasPermission(rbac::RBAC_PERM_COMMAND_GM))\n            return false;", body)
        self.assertNotIn("GetSecurity() >= SEC_GAMEMASTER", body)
        self.assertIn("HasPermission(rbac::RBAC_PERM_COMMAND_GM)", body)
        self.assertIn("return false;", body)
        # The GM/console message path (`h3::CheckBotAccess` and the `.tb` rows) is not touched by the player hook.
        self.assertNotIn("CallerTbScope", self.h3)
        self.assertNotIn("TbTbPlayerScopePure", self.h3)
        table = self.scripts[self.scripts.index("static ChatCommandTable tbTable"):]
        table = table[:table.index("static ChatCommandTable commandTable")]
        rows = re.findall(r'\{\s*"([a-z]+)"\s*,\s*[^,]+,\s*rbac::(RBAC_PERM_[A-Z_]+)', table)
        self.assertTrue(rows)
        for verb, permission in rows:
            self.assertIn(permission, ("RBAC_PERM_COMMAND_GM", "RBAC_PERM_COMMAND_ACCOUNT_CREATE"),
                          f"`.tb {verb}` changed the GM table permission")

    def test_player_subset_uses_shared_scope_and_existing_handlers(self):
        body = strip_comments(self.cmd)
        self.assertIn("ClaimsTbCommand(", body)
        self.assertIn("ParseTbVerb(", body)
        self.assertIn("JudgeTbScope(", body)
        self.assertIn("TbGmOnlyReply(", body)
        self.assertIn("CallerVerdict(sender, bot, Tier::Tactical)", body)
        self.assertIn("IsPoolBot(guid)", body)
        self.assertIn("IsHired(guid)", body)
        self.assertIn("IsClaimed(", body)
        for call in ("TortoiseBots::h3::HandleOrder", "TortoiseBots::h3::HandleRole",
                     "TortoiseBots::lfg::HandleLfg", "TortoiseBots::h3::HandleParty",
                     "TortoiseBots::h3::HandleMaster", "TortoiseBots::p11::HandlePet"):
            self.assertIn(call, body, f"player `.tb` dispatch misses {call}")
        self.assertIn("TortoiseBots::losq::HandleLos", body)

    def test_scope_rules_for_player_words(self):
        body = strip_comments(self.cmd)
        # party: read-out only for non-GM; a foreign leader is refused; an addressed bot is checked.
        self.assertIn("forming a party with .tb party is GameMaster-only", body)
        self.assertIn("foreignLead = true", body)
        # pet: only the order verb for non-GM.
        self.assertIn('h3::Lower(args.w[1]) != "order"', body)
        # lfg: another player's status row is refused; the handler filters to the sender's row.
        self.assertIn("another player's entry is GameMaster-only", body)
        lfg = read(HOST / "TbHostLfgFill.cpp")
        self.assertIn("HasPermission(rbac::RBAC_PERM_COMMAND_GM)", strip_comments(lfg))
        self.assertIn("h3::Lower(row.player) != h3::Lower(sender->GetName())", lfg)

    def test_gm_only_reply_is_never_a_self_whisper(self):
        pure = strip_comments(self.pure)
        self.assertIn("GameMaster-only", pure)
        self.assertIn(".tb order", pure)
        self.assertIn("addon", pure)
        self.assertIn("return true;", strip_comments(self.cmd))

    def test_min_addon_handshake_cap(self):
        pure = strip_comments(self.roster_pure)
        self.assertIn('kMinAddonVersion = "1.1.0"', pure)
        self.assertIn('"min-addon="', pure)
        self.assertIn("MinAddonCap()", pure)
        proto = read(ROOT / "forever" / "data" / "waterys" / "TBM-PROTOCOL.md")
        self.assertIn("min-addon=1.1.0", proto)
        addon_doc = read(ROOT / "docs" / "play" / "commands" / "addon.md")
        self.assertIn("min-addon=1.1.0", addon_doc)


if __name__ == "__main__":
    unittest.main()
