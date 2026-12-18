"""Wiring pins for the startup pool reset.

The behaviour is proved by forever/tools/pool_reset_check.cpp, the three real translation units against the fake core
in forever/tools/pool_registry_fakes: a pool-led guild with a real player refuses the reset before any deletion,
`once:t1` deletes every ready pool row once and a second plan deletes nothing. This file pins the wiring that the
behaviour cannot show from source text alone, plus the pure policy test.

Run: python3 -m unittest forever.tools.test_pool_reset_wiring
"""
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
TOOLS = ROOT / "forever" / "tools"
SCRIPTS = (ROOT / "forever/src/TbScripts.cpp").read_text()
RESET = (ROOT / "forever/src/host/pool/TbPoolReset.cpp").read_text()
RESET_H = (ROOT / "forever/src/host/pool/TbPoolReset.h").read_text()
SCHED = (ROOT / "forever/src/host/pool/TbPoolScheduler.cpp").read_text()
CREATE = (ROOT / "forever/src/host/pool/TbPoolCreate.cpp").read_text()
CREATE_H = (ROOT / "forever/src/host/pool/TbPoolCreate.h").read_text()
DOCS_POOL = (ROOT / "docs/server/bot-pool.md").read_text()
CONF = (ROOT / "forever/conf/tortoisebots.conf.dist").read_text()
SQL = (ROOT / "forever/sql/characters/2026_11_23_03_tb_pool_state.sql").read_text()
DOCS_CONF = (ROOT / "docs/server/configuration.md").read_text()
POLICY = (ROOT / "ai/playerbot/policy/world/PoolResetSafetyPolicy.h").read_text()
PURGE_POLICY = (ROOT / "ai/playerbot/policy/world/PoolPurgePolicy.h").read_text()
PURGE_TEST = (ROOT / "tools/test_pool_purge_policy.cpp").read_text()
SCHEDULE = (ROOT / "ai/playerbot/policy/world/PoolSchedulePolicy.h").read_text()
POLICY_TEST = (ROOT / "tools/test_pool_reset_safety_policy.cpp").read_text()
CHECK = (ROOT / "forever/tools/pool_reset_check.cpp").read_text()


def func(text, signature):
    """The text of the function whose definition line contains `signature` (up to its closing brace)."""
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


class Wiring(unittest.TestCase):
    def test_the_key_is_host_scoped_and_off_by_default(self):
        self.assertIn('TortoiseBots.Pool.Reset = "off"', CONF)
        self.assertIn('GetStringDefault("TortoiseBots.Pool.Reset", "off")', SCRIPTS)
        self.assertIn("| `TortoiseBots.Pool.Reset` | `off` |", DOCS_CONF)

    def test_the_reset_is_planned_only_at_world_startup(self):
        start = func(SCRIPTS, "void OnWorldInitialized(")
        self.assertIn("pool::Reset::PlanAtStartup(", start)
        config = func(SCRIPTS, "void OnConfigLoad(")
        self.assertNotIn("PlanAtStartup", config)
        tick = func(SCRIPTS, "void OnBeforeMapsUpdate(")
        self.assertLess(tick.index("pool::Reset::Update(diff)"), tick.index("PoolScheduler::Update(diff)"))
        shutdown = func(SCRIPTS, "void OnShutdown(")
        self.assertIn("pool::Reset::Shutdown()", shutdown)

    def test_no_live_reset_verb_exists(self):
        # The pool command table has create, prune, start, stop, status and population only.
        self.assertNotIn('"reset"', SCRIPTS)
        status = func(SCRIPTS, "bool HandlePoolStatus(")
        self.assertIn("pool::Reset::StatusLine()", status)

    def test_the_deletion_is_the_core_call_once_per_tick(self):
        self.assertEqual(RESET.count("Player::DeleteFromDB("), 1)
        self.assertIn("Player::DeleteFromDB(guid, target.accountId, true, true)", RESET)
        # One target per call: its index advances in the same branch and the phase does not loop.
        self.assertIn("++s.next;", RESET)
        deleting = func(RESET, "case Phase::Deleting:\n        {")
        self.assertNotIn("for (", deleting)
        self.assertIn("DeleteOne(s, ScopeOfPool(), why)", deleting)

    def test_the_row_is_rechecked_before_each_delete(self):
        body = func(RESET, "Step DeleteOne(")
        # Row still ready, account still the pool's, character still on that account, no human, no auction, guild clear.
        self.assertIn("FindCharacterRow(target.name, rowNow)", body)
        self.assertIn("rowNow.state == world::PoolRowState::Ready", body)
        self.assertIn("VerifyAccount(target.accountId, target.username, accountWhy)", body)
        self.assertIn("CharacterOwner(target.name, found, nowGuid, nowAccount)", body)
        self.assertIn("!session->IsBot()", body)
        self.assertIn("OwnsAuctions(target.guid, owned, auctionsAnswered)", body)
        self.assertIn("RecheckGuildsOfLeader(target.guid, scope, why, guildBlocked)", body)
        self.assertLess(body.index("RecheckGuildsOfLeader("), body.index("Player::DeleteFromDB("))

    def test_the_guild_predicate_holds_only_ready_pool_characters(self):
        self.assertIn("LEFT JOIN `tb_pool_character` p ON p.`guid` = gm.`guid` AND p.`state` = 'ready'", RESET)
        self.assertIn("c.`account` IS NULL OR p.`guid` IS NULL", RESET)
        self.assertIn("c.`account` NOT IN (", RESET)
        # The guild re-check right before a deletion is one query: the COUNT of the same statement.
        recheck = func(RESET, "bool RecheckGuildsOfLeader(")
        self.assertEqual(recheck.count("CharacterQueryGuardedCompat"), 0)  # it goes through the two helpers
        self.assertIn("CountGuildOutsiders(filter, scope, count)", recheck)
        self.assertIn("g.`leaderguid` = {}", recheck)

    def test_the_state_table_and_the_generation_are_recorded_last(self):
        self.assertIn("CREATE TABLE IF NOT EXISTS `tb_pool_state`", SQL)
        self.assertIn("`applied_generation` varchar(128) NOT NULL DEFAULT ''", SQL)
        self.assertIn('kStateTable = "tb_pool_state"', RESET)
        self.assertIn("ON DUPLICATE KEY UPDATE `applied_generation` = VALUES(`applied_generation`)", RESET)
        # The generation is written in Rebuilding, after Verifying cleared.
        update = func(RESET, "void Update(")
        self.assertLess(update.index("case Phase::Verifying:"), update.index("case Phase::Rebuilding:"))
        rebuilding = update[update.index("case Phase::Rebuilding:"):]
        self.assertIn("ApplyGeneration(s.setting)", rebuilding)
        self.assertIn("s.phase = Phase::Complete;", rebuilding)
        self.assertIn("s.maintenance = false;", rebuilding)
        self.assertLess(rebuilding.index("ApplyGeneration("), rebuilding.index("StartCreate("))

    def test_the_preflight_refuses_before_maintenance_and_deletes_nothing(self):
        start = func(RESET, "void PlanAtStartup(")
        # Human session, auction and guild checks all precede the maintenance switch.
        self.assertLess(start.index("FindSession("), start.index("`auctionhouse`"))
        self.assertLess(start.index("`auctionhouse`"), start.index("CheckGuilds("))
        self.assertLess(start.index("CheckGuilds("), start.index("s.maintenance = true"))
        self.assertLess(start.index("DecidePoolResetPlan("), start.index("s.maintenance = true"))
        # The generation is read through a COUNT probe, never a null result read as "not applied".
        self.assertIn("SELECT COUNT(*) FROM `{}` WHERE `pool_name` = {}", RESET)

    def test_the_exact_log_lines_are_pinned(self):
        for line in (
            "TortoiseBots: random pool reset aborted before any deletion: {}",
            "TortoiseBots: random pool generation {}; reset scheduled for {} characters on {} managed accounts",
            "TortoiseBots: random pool reset: {} character(s) to delete, one per world tick",
            "TortoiseBots: random pool reset progress: {}/{} characters deleted",
            "TortoiseBots: random pool reset verified: {} of {} pool characters remain; {} character(s) on pool accounts kept (not pool rows)",
            "TortoiseBots: random pool generation '{}' applied; pool rebuild starts now",
            "TortoiseBots: random pool generation '{}' already applied; reset skipped",
            "TortoiseBots: random pool reset failed: {}",
        ):
            self.assertIn(line, RESET)
        self.assertIn("is led by pool character", RESET)
        self.assertIn("but holds a member outside the managed pool (character", RESET)
        self.assertIn("); reset aborted", RESET)

    def test_the_scheduler_and_creation_pause_during_a_reset(self):
        start = func(SCHED, "SwitchResult Start(")
        self.assertIn("Reset::PoolAvailable()", start)
        update = func(SCHED, "bool Update(")
        self.assertIn("Reset::PoolAvailable()", update)
        self.assertIn("s.stopping = Draining(s) != 0;", update)
        create = func(CREATE, "CreateStart StartJob(")
        self.assertIn("Reset::PoolAvailable()", create)
        self.assertIn("CreateStart StartCreate(", CREATE)
        self.assertIn("CreateStart StartLineage(", CREATE)
        create_tick = func(CREATE, "void CreateUpdate(")
        self.assertIn("Reset::PoolAvailable()", create_tick)

    def test_a_short_pool_resumes_its_refill_at_startup(self):
        # After the reset has planned (so a running one has taken the pool) and before the scheduler starts.
        start = func(SCRIPTS, "void OnWorldInitialized(")
        self.assertLess(start.index("pool::Reset::PlanAtStartup("), start.index("pool::RefillAtStartup("))
        self.assertLess(start.index("pool::RefillAtStartup("), start.index("PoolScheduler::StartAtStartup()"))
        self.assertIn("PoolScheduler::StartupTargetOnline()", start)
        config = func(SCRIPTS, "void OnConfigLoad(")
        self.assertNotIn("RefillAtStartup", config)
        self.assertIn("CreateStart RefillAtStartup(std::uint32_t targetOnline);", CREATE_H)
        refill = func(CREATE, "CreateStart RefillAtStartup(")
        self.assertIn("Reset::Active()", refill)
        self.assertIn("Reset::PoolAvailable()", refill)
        self.assertIn("CreatePerMinute()", refill)
        self.assertIn("MaxCharacters()", refill)
        self.assertIn("PoolCharacters()", refill)
        # The trigger is the online target; the job is the reset rebuild's cap-filling one.
        self.assertIn("std::min(targetOnline, cap)", refill)
        self.assertIn("StartCreate(cap)", refill)
        # The harness proves the behaviour; this pins the proof exists.
        for case in ("TestStartupRefillResumesAShortPool", "TestStartupRefillLeavesAnEnoughPoolAlone",
                     "TestStartupRefillRespectsTheCap", "TestStartupRefillWaitsForTheReset",
                     "TestStartupRefillWaitsForAFailedReset", "TestStartupRefillIsOffWhenCreationIsOff"):
            self.assertIn(case + "();", CHECK)
        self.assertIn("A restart in the middle of the refill does not lose it", DOCS_POOL)

    def test_the_status_line_is_the_documented_shape(self):
        status = func(RESET, "std::string StatusLine(")
        self.assertIn('"reset={} phase={} targets={} applied={}"', status)
        self.assertIn("reset=", RESET_H)
        self.assertIn("phase=", RESET_H)

    def test_the_policy_states_the_safety_rules(self):
        self.assertIn("enum class PoolResetTargetAction", POLICY)
        self.assertIn("PoolResetMemberOutsidePool", POLICY)
        self.assertIn("FirstPoolResetOutsider", POLICY)
        self.assertIn("CountPoolResetKeptCharacters", POLICY)
        self.assertIn("DecidePoolResetTarget", POLICY)
        self.assertIn("DecidePoolResetPlan", POLICY)
        # The test's two headline cases.
        self.assertIn("A human session is final", POLICY_TEST)
        self.assertIn("A real player's character on a normal account blocks it", POLICY_TEST)


class PurgeWiring(unittest.TestCase):
    """`.tb pool purge`: a read-only preview, a confirm that reuses the reset's deletion path, and the stored pause."""

    def test_the_preview_and_the_confirm_are_separate_words(self):
        purge = func(SCRIPTS, "bool HandlePoolPurge(")
        self.assertIn('"purge",  HandlePoolPurge,  rbac::RBAC_PERM_COMMAND_GM', SCRIPTS)
        self.assertIn("ParsePoolPurgeCommand(words)", purge)
        self.assertIn("RBAC_PERM_COMMAND_ACCOUNT_DELETE", purge)   # the deleting form asks what `.account delete` asks
        self.assertIn("PreviewPurge()", purge)
        self.assertIn("StartPurge()", purge)
        self.assertIn("PoolPurgeCommand::Confirm", purge)

    def test_the_policy_holds_the_decisions(self):
        for name in ("ParsePoolPurgeCommand", "DecidePoolPurge", "PoolPurgeFacts", "PoolPurgeVerdict",
                     "PoolPauseLatchFromRead", "PoolPurgeBlocksStart", "CappedPoolPurgeLines"):
            self.assertIn(name, PURGE_POLICY)
        # Each blocking class is in the pure policy and has a standalone case.
        for fact in ("resetRunning", "createRunning",
                     "registryAnswered", "accountsAnswered", "charactersAnswered", "auctionsAnswered",
                     "debtsAnswered", "guildsAnswered", "pauseWritable", "unprovenOwnership", "humanSession",
                     "claimed", "auctions", "guildDebts", "guildOutsider"):
            self.assertIn(fact, PURGE_POLICY)
            self.assertIn(fact, PURGE_TEST)
        self.assertIn("PoolPauseLatch::Unreadable", PURGE_TEST)

    def test_a_running_creation_blocks_the_preview_and_the_confirm(self):
        # Both words run BuildPurgePlan: a `.tb pool create` job still filling the pool refuses them, like prune does.
        build = func(RESET, "bool BuildPurgePlan(")
        self.assertIn("if (Creating())", build)
        self.assertIn("facts.createRunning = true;", build)

    def test_the_pause_latch_is_the_policys(self):
        # The host maps the read through PoolPurgePolicy.h, so the tested latch rules are the running ones.
        read = func(RESET, "world::PoolPauseLatch ReadPauseLatch(")
        self.assertIn("PoolPauseLatchFromRead(", read)
        paused = func(RESET, "bool PurgePaused(")
        self.assertIn("PoolPurgeBlocksStart(", paused)
        self.assertNotIn("PauseLatchState", RESET)

    def test_the_chat_reply_is_capped(self):
        # A broken read on a big pool would otherwise send one chat line per target.
        purge = func(SCRIPTS, "bool HandlePoolPurge(")
        self.assertIn("CappedPoolPurgeLines(report.lines)", purge)
        self.assertNotIn("line : report.lines", purge)

    def test_the_purge_reuses_the_resets_facts_and_deletion(self):
        # The purge is the reset's phase machine in its own mode: the same target facts, the same DeleteOne, no rebuild.
        self.assertIn("State::Mode::Purge", RESET)
        self.assertIn("DeleteOne(s, ScopeOfPool(), why)", RESET)
        start = func(RESET, "PurgeReport StartPurge(")
        self.assertIn("BuildPurgePlan(", start)
        self.assertIn("WritePauseLatch(true, why)", start)
        self.assertIn("s.maintenance = true;", start)
        update = func(RESET, "void Update(")
        purge_branch = update[update.index("if (s.mode == State::Mode::Purge)"):update.index("if (!ApplyGeneration(s.setting))")]
        self.assertNotIn("StartCreate(", purge_branch)
        self.assertNotIn("ApplyGeneration(", purge_branch)
        self.assertIn("lineage::store::Reset();", purge_branch)

    def test_a_guild_claim_is_shown_and_refuses(self):
        build = func(RESET, "bool BuildPurgePlan(")
        self.assertIn("ClaimLifecycle::Instance().IsClaimed(", build)
        self.assertIn("guild-claimed", build)
        delete_one = func(RESET, "Step DeleteOne(")
        self.assertIn("State::Mode::Purge", delete_one)
        self.assertIn("was guild-claimed after the preview", delete_one)

    def test_nothing_starts_while_the_pause_is_stored(self):
        self.assertIn("Reset::PurgePaused()", func(SCHED, "SwitchResult Start("))
        self.assertIn("Reset::ClearPurgePause(pauseWhy)", func(SCHED, "SwitchResult Start("))
        self.assertIn("Reset::PurgePaused()", func(SCHED, "void StartAtStartup("))
        self.assertIn("Reset::PurgePaused()", func(SCHED, "bool Update("))
        self.assertIn("!in.purgePaused", SCHEDULE)
        self.assertIn("Reset::PurgePaused()", func(CREATE, "CreateStart StartJob("))
        self.assertIn("Reset::PurgePaused()", func(CREATE, "CreateStart RefillAtStartup("))
        self.assertIn("PurgePaused()", func(RESET, "void PlanAtStartup("))
        self.assertIn("if (PurgePaused())", func(RESET, "void PlanAtStartup("))

    def test_the_pause_column_has_an_idempotent_migration(self):
        sql = (ROOT / "forever/sql/characters/2026_12_10_00_tb_pool_pause.sql").read_text()
        self.assertIn("`pool_paused`", sql)
        self.assertIn("information_schema.COLUMNS", sql)
        self.assertNotIn("ADD COLUMN IF NOT EXISTS", sql)
        self.assertIn("`pool_paused` tinyint(1) NOT NULL DEFAULT 0", RESET)   # the module's own CREATE


class Behaviour(unittest.TestCase):
    """The reset's own translation units against the fake core: g++ and a run, no build tree."""

    def test_the_pure_policy_test_passes(self):
        gxx = shutil.which("g++")
        if not gxx:
            self.skipTest("no g++")
        with tempfile.TemporaryDirectory(prefix="pool-reset-policy-") as tmp:
            exe = pathlib.Path(tmp) / "policy"
            subprocess.run([gxx, "-std=c++17", "-O1", "-Wall", "-Wextra", "-I", str(ROOT),
                            str(ROOT / "tools/test_pool_reset_safety_policy.cpp"), "-o", str(exe)],
                           check=True, capture_output=True, text=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True)
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
        self.assertIn("OK:", out.stdout)

    def test_the_purge_policy_test_passes(self):
        gxx = shutil.which("g++")
        if not gxx:
            self.skipTest("no g++")
        with tempfile.TemporaryDirectory(prefix="pool-purge-policy-") as tmp:
            exe = pathlib.Path(tmp) / "policy"
            subprocess.run([gxx, "-std=c++17", "-O1", "-Wall", "-Wextra", "-I", str(ROOT),
                            str(ROOT / "tools/test_pool_purge_policy.cpp"), "-o", str(exe)],
                           check=True, capture_output=True, text=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True)
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
        self.assertIn("OK:", out.stdout)

    def test_the_reset_check_passes(self):
        gxx = shutil.which("g++")
        if not gxx:
            self.skipTest("no g++")
        with tempfile.TemporaryDirectory(prefix="pool-reset-") as tmp:
            tmp_path = pathlib.Path(tmp)
            for rel in ("forever/tools/pool_reset_check.cpp",
                        "forever/src/host/pool/TbPoolReset.h", "forever/src/host/pool/TbPoolReset.cpp",
                        "forever/src/host/pool/TbPoolRegistry.h", "forever/src/host/pool/TbPoolRegistry.cpp",
                        "forever/src/host/pool/TbPoolCreate.h", "forever/src/host/pool/TbPoolCreate.cpp",
                        "forever/src/host/pool/TbPoolDb.h", "forever/src/host/TbPoolAuth.h", "forever/src/host/TbCharStore.h",
                        "forever/src/host/TbSqlNames.h", "forever/src/host/TbSqlNamesPure.h",
                        "forever/src/host/pool/TbPoolLineageStore.h", "forever/src/host/pool/TbPoolLineageStore.cpp",
                        "forever/src/host/gear/TbGearMode.h", "forever/src/host/gear/TbGearMode.cpp",
                        "runtime/policy/gear/GearRefitPolicy.h",
                        "ai/playerbot/policy/world/PoolRegistryPolicy.h",
                        "ai/playerbot/policy/world/ForeverRacePairs.h",
                        "ai/playerbot/policy/world/PoolCompositionPolicy.h",
                        "ai/playerbot/policy/world/PoolClientPairsPolicy.h",
                        "ai/playerbot/policy/world/PoolPurgePolicy.h",
                        "ai/playerbot/policy/world/PoolResetSafetyPolicy.h",
                        "runtime/policy/infra/PoolResetPolicy.h"):
                (tmp_path / rel).parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(ROOT / rel, tmp_path / rel)
            shutil.copytree(TOOLS / "pool_registry_fakes", tmp_path / "forever/tools/pool_registry_fakes")
            exe = tmp_path / "pool_reset_check"
            subprocess.run([gxx, "-std=c++17", "-O0", "-DTORTOISEBOTS_SLICE1",
                            "-I", str(tmp_path / "forever/tools/pool_registry_fakes"),
                            "-I", str(tmp_path / "forever/src"), "-I", str(tmp_path),
                            str(tmp_path / "forever/tools/pool_reset_check.cpp"),
                            str(tmp_path / "forever/src/host/pool/TbPoolRegistry.cpp"),
                            str(tmp_path / "forever/src/host/pool/TbPoolCreate.cpp"),
                            str(tmp_path / "forever/src/host/pool/TbPoolLineageStore.cpp"),
                            str(tmp_path / "forever/src/host/gear/TbGearMode.cpp"),
                            str(tmp_path / "forever/src/host/pool/TbPoolReset.cpp"), "-o", str(exe)],
                           check=True, capture_output=True, text=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True)
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
        self.assertIn("RESULT: PASS", out.stdout)


if __name__ == "__main__":
    unittest.main()
