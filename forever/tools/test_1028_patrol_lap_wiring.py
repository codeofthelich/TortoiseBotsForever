"""Wiring pins for the stand pull's patrol wait (#1028): the wait is a full lap read from the patrol's waypoint path.

tools/test_dungeon_run_policy.cpp proves the rule (PatrolCycleWaitMs: 1.2 laps + 10 s, capped by the row's own timeout_s
and 600 s; TestPatrolWaitIsTheLapReadFromThePath) and forever/tools/test_run_facts.cpp the fill (UnitFact::cycleMs through
FillStandPullUnits and FillStandPatrols). The pins here prove the ForeverCore glue no standalone test can run:

  * one helper reads a spawn's lap from sWaypointMgr (path length / speed, plus node and script delays), and the boss
    step's patrol read and the stand pull's read both go through it;
  * a listed patroller's lap is read from its own path, or its formation leader's when it only follows one;
  * both stand-pull reads (the row's units and the other patrols) hand the lap to the facts.

Run: python3 -m unittest forever/tools/test_1028_patrol_lap_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent


def repo(rel):
    return (ROOT / rel).read_text()


def block(source, marker, end_marker):
    start = source.index(marker)
    end = source.index(end_marker, start)
    return source[start:end]


class PatrolLapGlue(unittest.TestCase):
    def setUp(self):
        self.glue = repo("forever/src/host/run/TbRunFacts.cpp")

    def test_one_helper_reads_the_lap_from_the_waypoint_path(self):
        helper = block(self.glue, "bool PathCycleMs(", "// A listed patroller's lap")
        self.assertIn("sWaypointMgr->GetPath(pathId)", helper)
        # the path is the one the core walks: the living creature's loaded path id, else its addon as a whole (the spawn's
        # own, only without one the template's), never a mix of the two
        ids = block(self.glue, "std::uint32_t WalkedPathId(", "bool PathCycleMs(")
        self.assertIn("creature->GetWaypointPathId()", ids)
        self.assertIn("sObjectMgr->GetCreatureAddon(spawnId)", ids)
        self.assertIn("if (!addon)", ids)
        self.assertNotIn("!addon->PathId", ids)
        self.assertEqual(helper.count("DungeonRun::WaypointCycleMs("), 1)
        # the node delays and a script's pause at a node are part of a lap
        self.assertIn("node.Delay", helper)
        self.assertIn("WaypointScriptPauseMs(", helper)
        # the boss step's patrol read uses it, and keeps no copy of the path walk
        boss = block(self.glue, "bool BossPatrol(", "void HopCandidates(")
        self.assertIn("return PathCycleMs(spawnId, step.entry,", boss)
        self.assertNotIn("sWaypointMgr", boss)

    def test_a_follower_reads_its_leaders_lap(self):
        lap = block(self.glue, "std::uint32_t PatrolLapMs(", "class CoreStepWorld")
        self.assertIn("!WalksWaypointPath(creature)", lap)
        self.assertIn("!WalksWaypointPath(leader)", lap)
        self.assertIn("group->GetLeader()", lap)
        self.assertIn("leader->IsAlive()", lap)
        self.assertIn("PathCycleMs(walker->GetSpawnId(), walker->GetEntry(), walker, cycleMs)", lap)
        # read once per spawn per run, not every tick
        # keyed by spawn AND path id: a path change is a new read
        self.assertIn("state->patrolLaps.find(lapKey)", lap)
        self.assertIn("WalkedPathId(walker->GetSpawnId()", lap)

    def test_a_path_that_mixes_walk_and_run_is_sized_at_its_slowest_speed(self):
        helper = block(self.glue, "bool PathCycleMs(", "// A listed patroller's lap")
        self.assertIn("node.MoveType.value_or(path->MoveType)", helper)
        self.assertIn("usesWalk", helper)
        self.assertIn("usesRun", helper)

    def test_both_stand_pull_reads_carry_the_lap(self):
        # the row's own units, residue and patrollers (FillStandPullUnits' read) ...
        units = block(self.glue, "fx::FillStandPullUnits(f, [&c, sightStand]", "if (wantLos)")
        self.assertIn("o.cycleMs = PatrolLapMs(c.state, creature)", units)
        self.assertIn("o.ownWaypoint || o.followsWaypointLeader", units)
        # ... and the other patrols' scan (FillStandPatrols' read)
        scan = block(self.glue, "fx::StandPatrolObs o;", "seen.push_back(o);")
        self.assertNotIn("PatrolLapMs", scan)  # the lap is read for the kept patrols only, not for every creature scanned
        fill = block(self.glue, "auto const lapOf = [&c]", "fx::AnswerShotStandUnread")
        self.assertIn("PatrolLapMs(c.state, ObjectAccessor::GetCreature(*c.lead, guid))", fill)
        # the away formation's known unit (StandPullAwayWait's wait) carries the lap too
        self.assertIn("f.packNearestLeft.cycleMs = lapOf(f.packNearestLeft.guid);", fill)
        pure = repo("forever/src/host/run/TbRunFactsPure.h")
        self.assertIn("u.cycleMs = o.cycleMs;", block(pure, "inline std::size_t FillStandPullUnits(", "// ---- the stand pull's other patrols"))
        self.assertIn("u.cycleMs = lapOf ? lapOf(o->handle) : 0;", block(pure, "inline std::size_t FillStandPatrols(", "// ---- a stand-pull pull row's own formations"))


class PlainFallbackKey(unittest.TestCase):
    def test_the_key_reaches_the_policy_facts(self):
        # AiPlayerbot.DungeonRunStandPullPlainFallback: conf -> PlayerbotAIConfig -> fx::Config -> Facts::standPullPlainFallback
        cfg = repo("ai/playerbot/PlayerbotAIConfig.cpp")
        self.assertIn('dungeonRunStandPullPlainFallback = config.GetBoolDefault("AiPlayerbot.DungeonRunStandPullPlainFallback", false);', cfg)
        glue = repo("forever/src/host/run/TbRunFacts.cpp")
        self.assertIn("c.standPullPlainFallback = sPlayerbotAIConfig.dungeonRunStandPullPlainFallback;", glue)
        pure = repo("forever/src/host/run/TbRunFactsPure.h")
        self.assertIn("f.standPullPlainFallback = c.standPullPlainFallback;", pure)
        conf = repo("forever/conf/aiplayerbot.conf.dist")
        self.assertIn("AiPlayerbot.DungeonRunStandPullPlainFallback = 0", conf)

    def test_the_policy_pauses_unless_the_key_or_the_row_says_otherwise(self):
        policy = repo("runtime/DungeonRunPolicy.h")
        # The gate asks DecideStandPull with the key and the row's flag, and pauses only on its Pause verdict.
        facts = block(policy, "StandPullWaitFacts sf;\n    sf.sight = inShotOf(*pick)", "switch (decision.verdict)")
        self.assertIn("sf.plainFallback = f.standPullPlainFallback;", facts)
        self.assertIn("sf.noWalk = StandPullNoWalk(s);", facts)
        self.assertIn("sf.resumed = r.standPullNoWalkAsked;", facts)
        # The release's clear-path fact is handed in at this site too ...
        self.assertIn("sf.blockerNearPath = otherNearPath;", facts)
        # ... and at the static-unit hold (the units left to the plain pull).
        held = block(policy, "StandPullWaitFacts sf;\n        sf.sight = StandPullSight::InSight", "StandPullDecision const decision")
        self.assertIn("sf.blockerNearPath = otherNearPath;", held)
        # The blocker scan reports ANY patrol on the pull's way or by the step-off point, not only the one it returns,
        # and the one it returns is ranked: the pull's way first, then the step-off point, then the nearest (the wait and
        # the pause name the patrol on the way).
        scan = block(policy, "inline const UnitFact* StandPullOtherPatrol(", "// The gate's automatic plain release read the pull's way")
        self.assertIn("if (nearPath || nearStepOff)", scan)
        self.assertIn("anyNearPath = true;", scan)
        self.assertLess(scan.index("anyNearPath = true;"), scan.index("int const rank = nearPath ? 3"))
        # The gate's own plain release is read again at the dispatch, never a pull into another patrol.
        self.assertIn("if (StandPullPlainHoldTick(r, f, *pick))", policy)
        # A bounded blocker's hold is one obstacle, one clock (the row's other-patrol time), and the release waits for the
        # clear path: the decision reads both facts.
        decide = block(policy, "inline StandPullDecision DecideStandPull(", "// ... and where a wait of")
        self.assertIn("bool const blockerDone = f.otherMs >= f.blockerWaitMs;", decide)
        self.assertIn("if (!f.blockerNearPath || f.resumed)", decide)
        gate = block(policy, "case StandPullVerdict::Pause:", "case StandPullVerdict::Wait:")
        self.assertIn("StandPullNoWalk(s)", gate)
        self.assertIn("MarkStandPullSpent(r);", gate)
        self.assertIn("bool const pauses = f.noWalk || (!f.plainFallback && !f.walksNoPatrol);", decide)


if __name__ == "__main__":
    unittest.main()
