"""Wiring pins: a commander binding never moves a live bot-led run's party, and the party follows the lead.

The decision is pure (forever/src/host/run/TbRunFollowPure.h) and
forever/tools/test_834_run_lead_follow.cpp exercises it standalone. These pins prove the decision is reached from the
live code: the engine's "master target" value, the bot manager's catch-up teleport and the navmesh rescue's move beside
the master all consult the run's lead, and a paused run names a lead that left the plan's map at once.

Run: python3 -m unittest forever/tools/test_834_run_lead_follow_wiring.py
"""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
PURE = (ROOT / "forever/src/host/run/TbRunFollowPure.h").read_text()
QUERY = (ROOT / "runtime/CommandedGroupQuery.h").read_text()
HOOKS = (ROOT / "forever/src/host/run/TbRunHooks.h").read_text()
RUN = (ROOT / "forever/src/host/run/TbRun.cpp").read_text()
OWNERSHIP = (ROOT / "forever/src/host/TbHostOwnership.cpp").read_text()
MASTER_TARGET = (ROOT / "ai/playerbot/strategy/values/MasterTargetValue.h").read_text()
MANAGER = (ROOT / "forever/src/TbBotMgr.cpp").read_text()
ENGINE = (ROOT / "ai/playerbot/PlayerbotAI.cpp").read_text()
MOVEMENT = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
TEST_CPP = ROOT / "forever/tools/test_834_run_lead_follow.cpp"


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


def compile_and_run(source, binary, includes):
    if shutil.which("g++") is None:
        raise unittest.SkipTest("no g++")
    args = ["g++", "-std=c++20", "-O1", "-Wall", "-Wextra"]
    for include in includes:
        args += ["-I", str(include)]
    args += [str(source), "-o", str(binary)]
    built = subprocess.run(args, capture_output=True, text=True, timeout=120)
    if built.returncode != 0:
        raise AssertionError("compile failed:\n" + built.stdout + built.stderr)
    return subprocess.run([str(binary)], capture_output=True, text=True, timeout=120)


class RunLeadFollow(unittest.TestCase):
    def test_the_pure_rule_is_the_acceptance(self):
        self.assertIn("return MasterTarget::Nobody;\n    return leadReadable ? MasterTarget::RunLead : MasterTarget::LeadUnreadable;", PURE)
        self.assertIn("return groupMasterReadable && !groupMasterIsCommander ? LeadFallbackChoice::GroupMaster : LeadFallbackChoice::StandStill;", PURE)
        self.assertIn("return !botLedRun;", PURE)
        build = pathlib.Path(tempfile.mkdtemp(prefix="tbf834-follow-"))
        try:
            ran = compile_and_run(TEST_CPP, build / "pure", [ROOT / "forever/src"])
            self.assertEqual(0, ran.returncode, ran.stdout + ran.stderr)
            self.assertIn("RESULT: PASS", ran.stdout)
        finally:
            shutil.rmtree(build, ignore_errors=True)

    def test_the_engine_asks_the_run_before_the_binding(self):
        # CommandedGroupQuery -> TbRunHooks -> TbRun.cpp: one lookup, player-led and ended runs answer empty.
        self.assertIn("ObjectGuid BotLedRunLead(Player* bot);", QUERY)
        self.assertIn("ObjectGuid BotLedRunLead(Player* bot);", HOOKS)
        impl = func(RUN, "ObjectGuid BotLedRunLead(Player* bot)")
        self.assertIn("Find(group->GetLeaderGUID())", impl)
        self.assertIn("!IsPlayerLed(*rec)", impl)
        self.assertIn("return run::BotLedRunLead(bot);", OWNERSHIP)

        # The follow target reads the run first; only the ordinary branch can name the commander, and the lead's own
        # answer is the bot itself (it follows nobody).
        calculate = func(MASTER_TARGET, "Unit* Calculate() override")
        switch = calculate.index("ChooseMasterTarget(")
        nobody = calculate.index("MasterTarget::Nobody")
        commander = calculate.index("IsInCommandedGroup(bot)")
        self.assertLess(switch, nobody)
        self.assertLess(nobody, commander)
        self.assertIn("BotLedRunLead(bot)", calculate)
        self.assertIn("return bot;", calculate[nobody:commander])

        # A member whose lead cannot be read takes the fallback before the commanded branch: the group master when that
        # is not the commander, else the bot itself. The commander is never the answer to an unreadable lead.
        unreadable = calculate.index("MasterTarget::LeadUnreadable")
        self.assertLess(switch, unreadable)
        self.assertLess(unreadable, commander)
        fallback = calculate[unreadable:commander]
        self.assertIn("ChooseLeadFallback(", fallback)
        self.assertIn("GetGroupMaster()", fallback)
        self.assertIn("GetMaster()", fallback)
        self.assertIn("return bot;", fallback)

    def test_the_engine_summons_and_portal_helpers_skip_the_lead(self):
        # A GM commander inside the party is a real-player master: the dungeon summon, the mage-portal walk and the party
        # flight are the master-moving helpers that must not take the run's lead.
        update = func(ENGINE, "void PlayerbotAI::DoNextAction(")
        self.assertIn("BotLedRunLead(bot)", update)
        gate = update.index("runLeadHeld")
        summon = update.index("RequestSummon(master, bot)")
        portal = update.index("UpdatePortalFollow(master, group)")
        flight = update.index("UpdatePartyFlight(master, group)")
        self.assertLess(gate, summon)
        self.assertLess(gate, portal)
        self.assertLess(gate, flight)
        self.assertIn("if (!runLeadHeld)", update)
        self.assertIn("if (!runLeadHeld && group", update)

    def test_no_master_move_for_the_run_party(self):
        # The catch-up teleport: the run's gate sits before every reason and before TeleportTo(master...), and it
        # covers every member, not only the lead (a commander outside the instance pulls nobody out).
        think = func(MANAGER, "void BotMgr::Think(")
        gate = think.index("MasterMoveAllowed(")
        teleport = think.index("TeleportTo(master->GetWorldLocation())")
        self.assertIn("BotLedRunLead(me)", think[gate - 200:gate + 200])
        self.assertIn("MasterMoveAllowed(!runLead.IsEmpty())", think)
        self.assertLess(gate, teleport)

        # The navmesh rescue beside the master: a run's crew uses the lead, and the lead itself no master at all.
        unstick = func(MOVEMENT, "bool MovementAction::TryPlaceUnstick(")
        self.assertIn("BotLedRunLead(bot)", unstick)
        lead = unstick.index("BotLedRunLead(bot)")
        has_master = unstick.index("bool const hasMaster")
        self.assertLess(lead, has_master)
        self.assertIn("master = nullptr;", unstick[lead:has_master])

    def test_a_paused_run_names_a_lead_off_the_plan_map(self):
        # The paused tick watches the lead like the running one, but only a pause that goes on by itself may be renamed:
        # the name brings LeadBackWhilePaused with it, which must never resume a wipe loop, a back-off or a player's stop.
        paused = RUN.index("// ---- paused: only the pauses that end by themselves are watched ----")
        running = RUN.index("// ---- running ----")
        block = RUN[paused:running]
        self.assertIn("RenamePauseToLeadOffMap(", block)
        self.assertNotIn("PauseLeadOffMap(run, plan->map)", block)
        self.assertIn("PauseWith(rec, \"lead-off-map\")", block)
        policy = (ROOT / "runtime/DungeonRunPolicy.h").read_text()
        self.assertIn("inline bool PauseGoesOnByItself(", policy)
        self.assertIn("TB_RUN_FN bool RenamePauseToLeadOffMap(", policy)
        rename = func(policy, "TB_RUN_FN bool RenamePauseToLeadOffMap(")
        self.assertIn("PauseGoesOnByItself(r)", rename)
        self.assertIn("LeadStandsOffPlanMap(", rename)
        self.assertIn("PauseLeadOffMap(r, planMap)", rename)
        self.assertIn("lead off the plan map: the lead bot is not on the plan's map (", policy)
        # The pauses that need a human never take the name: their note and their stop stay.
        self.assertIn("leadOffMapPaused = false; // PauseLeadOffMap sets it after", policy)
        # A door hold renamed to the off-map name keeps its own resume condition, so the lead's return does not resume
        # a run still at a closed door.
        lead_pause = func(policy, "TB_RUN_FN void PauseLeadOffMap(")
        self.assertIn("r.doorPaused = true;", lead_pause)
        lead_back = func(policy, "TB_RUN_FN bool LeadBackWhilePaused(")
        self.assertIn("if (r.doorPaused)", lead_back)


if __name__ == "__main__":
    unittest.main()
