"""Wiring pins for issue #17: real players first in battlegrounds (MakeRoomForPlayers).

The pure decision is `ai/playerbot/policy/bg/BgMakeRoomPolicy.h` (`forever/tools/test_bg_make_room_policy.cpp`). These pins hold the
host half in `forever/src/host/bg/TbBgQueue.cpp`, the config template and the docs.
"""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
HOST = ROOT / "forever/src/host/bg/TbBgQueue.cpp"
POLICY = ROOT / "ai/playerbot/policy/bg/BgMakeRoomPolicy.h"
CONF = ROOT / "forever/conf/tortoisebots.conf.dist"
DOCS_SETTINGS = ROOT / "docs/server/settings/queues.md"
DOCS_WORLD = ROOT / "docs/world/queues.md"


class BgMakeRoomWiring(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.host = HOST.read_text()
        cls.policy = POLICY.read_text()
        cls.conf = CONF.read_text()
        cls.settings = DOCS_SETTINGS.read_text()
        cls.world = DOCS_WORLD.read_text()

    def make_room(self):
        text = self.host[self.host.index("void MakeRoomForPlayers("):]
        return text[:text.index("\nvoid FillHumanQueues(")]

    def test_config_and_status(self):
        self.assertIn('GetIntDefault("TortoiseBots.Bg.MakeRoomForPlayers", 1)', self.host)
        self.assertIn("TortoiseBots.Bg.MakeRoomForPlayers = 1", self.conf)
        self.assertIn("`TortoiseBots.Bg.MakeRoomForPlayers`", self.settings)
        self.assertIn("TortoiseBots.Bg.MakeRoomForPlayers", self.world)
        status = self.host[self.host.index("std::vector<std::string> Status()"):]
        self.assertIn("make_room={}", status)

    def test_runs_before_fill_and_skips_accommodated_buckets(self):
        update = self.host[self.host.index("bool Update(std::uint32_t diff)"):]
        update = update[:update.index("\n}")]
        self.assertIn("MakeRoomForPlayers(now);", update)
        self.assertLess(update.index("MakeRoomForPlayers(now);"), update.index("FillHumanQueues(now);"))
        self.assertIn("else if (s.makeRoomRetry)", update)

        fill = self.host[self.host.index("void FillHumanQueues("):]
        fill = fill[:fill.index("\nvoid SeedAutonomousQueues(")]
        self.assertIn("if (s.madeRoom.count({ demand.listId, demand.bracket }) != 0)", fill)
        self.assertIn("s.madeRoom.clear();", fill)

    def test_uninvited_groups_and_both_inside_and_invited_bots(self):
        fn = self.make_room()
        self.assertIn("if (info.IsInvitedToBGInstanceGUID)", fn, "already-invited humans must not evict another bot")
        self.assertIn("info.Players.size()", fn, "group queues must ask for all their seats")
        self.assertIn("STATUS_WAIT_JOIN", fn)
        self.assertIn("STATUS_IN_PROGRESS", fn)
        self.assertIn("!track.invited || track.inside", fn, "pending invites holding seats must be evictable too")
        self.assertIn("BgPickInstanceForTeam(options, entry.need)", fn)
        self.assertIn("BgPickVictims(candidatesByInstance[pick.instanceId], pick.seatsToFree)", fn)
        self.assertIn("reservedSeats[pick.instanceId][side] += entry.need;", fn)

    def test_victim_exclusions_and_score(self):
        fn = self.make_room()
        self.assertIn("BotMgr::Instance().IsFreeBot(guid)", fn)
        self.assertIn("BotGroupedWithHuman(", fn)
        self.assertIn("BotCarriesWsgFlag(", fn)
        self.assertIn("bot->IsInCombat()", fn)
        self.assertIn("bot->IsBeingTeleported()", fn)
        self.assertIn("FillCandidateScore(bg, bot, candidate)", fn)

        grouped = self.host[self.host.index("bool BotGroupedWithHuman("):self.host.index("bool BotCarriesWsgFlag(")]
        self.assertIn("GetOriginalGroup()", grouped)
        self.assertIn("GetBgRaid(", grouped, "the BG raid group contains humans on the team and is not a pre-match party")

        carrier = self.host[self.host.index("bool BotCarriesWsgFlag("):self.host.index("void FillCandidateScore(")]
        self.assertIn("kWsgCarrierAuraWarsong", carrier)
        self.assertIn("kWsgCarrierAuraSilverwing", carrier)

        score = self.host[self.host.index("void FillCandidateScore("):self.host.index("// When a real player")]
        self.assertIn("GetBattlegroundScore(bot)", score)
        self.assertIn("GetHonorableKills()", score)
        self.assertIn("GetAttr(", score)

    def test_eviction_paths_logging_and_schedule(self):
        fn = self.make_room()
        self.assertIn("SendPort(bot, entry.listId, false)", fn)
        self.assertIn("bot->LeaveBattleground(true, /*withoutDeserterDebuff*/ true);", fn)
        self.assertIn('LogEvent("leave", logTrack, "make-room"', fn)
        self.assertIn('TC_LOG_INFO("tortoisebots"', fn)
        self.assertIn("sBattlegroundMgr->ScheduleQueueUpdate(", fn)

    def test_pure_policy_cpp(self):
        if shutil.which("g++") is None:
            self.skipTest("no g++")
        source = ROOT / "forever/tools/test_bg_make_room_policy.cpp"
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp) / "test_bg_make_room_policy"
            build = subprocess.run(
                ["g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-I", str(ROOT), str(source), "-o", str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("0 failed", run.stdout)


if __name__ == "__main__":
    unittest.main()
