"""Wiring pins for the pack-safe kill pick (#954): a melee DPS bot of a dungeon group leaves a mob alone when the
walk to it goes deeper into an unpulled pack's aggro reach.

tools/test_pack_safe_kill_policy.cpp proves the rule (KillWalkWakesPack). The pins here prove the glue no standalone
test can run:

  * every DPS tournament pick and the tank-assist pick go through the one helper (KillWakesPack);
  * the helper only bounds a melee DPS bot of a group in a non-raid dungeon, reads the run's own pack read without
    requiring a running run, and calls the shared rule once;
  * the pack read leaves the run's own pulled pack out only when there is a run.

Run: python3 -m unittest forever/tools/test_954_pack_safe_kill_wiring.py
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


class PackSafeKillGlue(unittest.TestCase):
    def test_every_dps_pick_goes_through_the_one_helper(self):
        dps = repo("ai/playerbot/strategy/values/DpsTargetValue.cpp")
        self.assertIn('#include "playerbot/policy/combat/PackSafeKillPolicy.h"', dps)
        # the caster, general and combo tournaments, and the tank-assist pick
        self.assertEqual(dps.count("KillWakesPack(ai, ai->GetBot(), attacker)"), 3)
        self.assertEqual(dps.count("!KillWakesPack(ai, bot, tankTarget)"), 1)
        # the last-CC fallback is guarded too
        fallback = block(dps, "target = FindLastCcTarget();", "// Nobody attacks a held entry")
        self.assertIn("KillWakesPack(ai, bot, target)", fallback)
        self.assertIn("target = nullptr", fallback)

    def test_the_helper_bounds_only_a_melee_dps_bot_of_a_dungeon_group(self):
        dps = repo("ai/playerbot/strategy/values/DpsTargetValue.cpp")
        helper = block(dps, "bool KillWakesPack(", "// Whether an explicit attack order on")
        for gate in ("bot->GetGroup()", "PlayerbotAI::IsTank(bot)", "PlayerbotAI::IsHeal(bot)", "ai->IsRanged(bot)",
                     "map->IsDungeon()", "map->IsRaid()"):
            self.assertIn(gate, helper)
        self.assertIn("RunnerPacksOfMember(bot, target, packs, false)", helper)
        self.assertEqual(helper.count("ai::KillWalkWakesPack("), 1)
        # no read for a mob within a few yards, and a pack behind a wall (no sight of the walk) does not count
        self.assertLess(helper.index("ai::KillWalkNeedsPackRead("), helper.index("RunnerPacksOfMember("))
        self.assertIn("map->isInLineOfSight(PhasingHandler::GetEmptyPhaseShift(), pack.x", helper)
        # a near mob skips the read only while it is in sight (across a wall the bot has to walk round)
        self.assertIn("bot->IsWithinLOSInMap(target))", helper)

    def test_the_guard_stands_down_caps_its_refusals_and_its_cost(self):
        dps = repo("ai/playerbot/strategy/values/DpsTargetValue.cpp")
        helper = block(dps, "bool KillWakesPack(", "// Whether an explicit attack order on")
        # r2: raid marks are exempt, a hurt party (no tank alive, a member below half) is never made to wait
        self.assertIn("group->GetTargetIcon(icon) == target->GetGUID()", helper)
        self.assertIn("ai::PackSafeMayRefuse(true, tankLive, anyLow)", helper)
        # the 2 s verdict and the 8 s refusal clock, and the pass budget (reset where the pick starts)
        self.assertIn("ai::PackSafeVerdictFresh(entry, now)", helper)
        self.assertIn("ai::PackSafeRefuse(entry, now, wakes)", helper)
        # low: the book of bots is pruned by age, never wiped, and a hit pet counts as its owner being hit
        self.assertIn("ai::PackSafePruneBooks(g_packSafeBooks, now)", helper)
        self.assertNotIn("g_packSafeBooks.clear()", helper)
        self.assertIn("victim->GetCharmerOrOwnerPlayerOrPlayerItself()", helper)
        self.assertIn("sees, g_packSafeBudget)", helper)
        self.assertIn("if (g_packSafeBudget >= 0)", helper)
        calc = block(dps, "Unit* DpsTargetValue::Calculate()", "Unit* explicitTarget")
        self.assertIn("g_packSafeBudget = ai::kPackSafeSightBudget;", calc)

    def test_the_pack_read_leaves_out_units_that_are_no_idle_pack(self):
        facts = repo("forever/src/host/run/TbRunFacts.cpp")
        read = block(facts, "bool ReadRunnerPacksImpl(", "void ReadFleeFacts(")
        for flag in ("creature->IsInCombat()", "creature->GetVictim()", "REACT_PASSIVE", "UNIT_FLAG_IMMUNE_TO_PC",
                     "UNIT_FLAG_NOT_ATTACKABLE_1"):
            self.assertIn(flag, read)
        run = repo("forever/src/host/run/TbRun.cpp")
        cache = block(run, "bool RunnerPacksOfMember(Player* member", "void NoteInterrupt(")
        self.assertIn("p.reachYd, p.inert}", cache)

    def test_the_grid_scan_runs_outside_the_cache_lock(self):
        run = repo("forever/src/host/run/TbRun.cpp")
        cache = block(run, "bool RunnerPacksOfMember(Player* member", "void NoteInterrupt(")
        scan = cache.index("ReadRunnerPacks(member")
        # two lock scopes (lookup, store), the scan between them
        self.assertEqual(cache.count("std::lock_guard<std::mutex> lock(RunnerPackCacheMutex());"), 2)
        first = cache.index("std::lock_guard<std::mutex> lock(RunnerPackCacheMutex());")
        second = cache.index("std::lock_guard<std::mutex> lock(RunnerPackCacheMutex());", first + 1)
        self.assertLess(first, scan)
        self.assertLess(scan, second)
        self.assertEqual(cache[first:scan].count("}\n    }"), 1)

    def test_the_pack_read_needs_a_run_only_when_asked(self):
        plan = repo("forever/src/host/run/TbRunPlan.h")
        self.assertIn("std::vector<ai::RunnerPackReach>& out, bool runOnly = true);", plan)
        run = repo("forever/src/host/run/TbRun.cpp")
        cache = block(run, "bool RunnerPacksOfMember(Player* member", "void NoteInterrupt(")
        self.assertIn("if (!runRec && runOnly)", cache)
        self.assertIn("if (!runRec || !runRec->run.joinerPack.count(p.guid))", cache)
        # two copies of a dungeon share guids: the cache is keyed by the instance too; a failed read is held as well
        self.assertIn("static_cast<std::uint32_t>(runner->GetInstanceId())", cache)
        self.assertIn("return entry.read;", cache)
        # the read is the asking member's: its level (aggro reach) and whether a run's own pack is left out
        self.assertIn("member->GetLevel()) | (runRec ? 0x100u : 0u)", cache)


if __name__ == "__main__":
    unittest.main()
