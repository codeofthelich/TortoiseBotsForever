"""Wiring pins for TBF #826: a combat drop the run leader names reaches the host.

The run leader's policy already names the bots it drops from combat (`Run::combatDrops`, `CombatDropTick`), but no
host code acted on that list: the bots stayed in combat with a unit a script holds at low health. The pins here
prove the glue carries every name out: the tick applies the list after the policy tick, the list is re-checked with
the policy's pure lookup, and only a party bot's combat is stopped (never a real player).

`tools/test_dungeon_run_policy.cpp` proves the pure half: a held unit reaches `combatDrops`, the re-check keeps it
only while the member's read shows the shape, and the watch survives a plan step of the same leg.

Run: python3 -m unittest forever/tools/test_run_826_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SRC = ROOT / "forever" / "src"


def text(rel):
    return (SRC / rel).read_text()


def block(source, marker, end_marker):
    start = source.index(marker)
    end = source.index(end_marker, start)
    return source[start:end]


class CombatDropsReachTheHost(unittest.TestCase):
    def test_the_tick_applies_the_policy_combat_drops(self):
        run = text("host/run/TbRun.cpp")
        tick = block(run, "playerLed ? PlayerLed::Tick(run, rec.pl, facts, anchor, dt)", "G8 (item 5)")
        self.assertIn("DungeonRun::Tick(run, facts, dt)", tick)
        self.assertIn("ApplyCombatDrops(rec, facts, nowMs);", tick)
        self.assertLess(tick.index("DungeonRun::Tick(run, facts, dt)"), tick.index("ApplyCombatDrops(rec, facts, nowMs);"))
        # Both drivers: a player-led run's bots drop too (only the real player is never touched).
        self.assertGreater(tick.index("ApplyCombatDrops(rec, facts, nowMs);"), tick.index("DecisionCaptureService::Instance().AfterTick"))
        # The outputs are this tick's: a driver that returns before the policy does not replay an older drop.
        self.assertIn("run.combatDrops.clear();", run)
        self.assertIn("run.heldCombatDue = false;", run)
        self.assertLess(run.index("run.heldCombatDue = false;"), run.index("playerLed ? PlayerLed::Tick(run, rec.pl, facts, anchor, dt)"))

    def test_the_drop_rechecks_the_read_and_stops_a_bot_only(self):
        run = text("host/run/TbRun.cpp")
        drop = block(run, "void ApplyCombatDrops(", "// ---- one second of one run ----")
        self.assertIn("for (std::string const& name : DungeonRun::DropCombatNames(run, facts))", drop)
        self.assertIn("BotMgr::Instance().IsBot(bot->GetGUID())", drop)
        self.assertIn("bot->CombatStopWithPets(true);", drop)
        self.assertLess(drop.index("BotMgr::Instance().IsBot"), drop.index("CombatStopWithPets"))
        # The 30 s bound stops only the bots in the fight (a flag only held on a threat list has no name), never one
        # out of it, and never one the per-bot pass already stopped this tick.
        self.assertIn("DungeonRun::HeldCombatSweepNames(run, facts)", drop)
        self.assertIn("stopped.push_back(name);", drop)
        self.assertIn("std::find(stopped.begin(), stopped.end(), name)", drop)
        self.assertNotIn("PartyGuids(rec)", drop)
        # The drop is a run event naming the held unit, not a debug-only trace; a unit merely at low hp is not held
        # (the no-kill watch proves it), and a flag nothing fights writes no event.
        self.assertIn('Note(rec, nowMs, "combat-drop"', drop)
        self.assertIn("DungeonRun::CannotDieNow(run, u.guid)", drop)
        self.assertNotIn("a combat flag nothing fights", drop)
        self.assertNotIn("sLog.outDebug", drop)

    def test_the_held_fight_bound_reaches_the_rest_gate(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        tick = block(policy, "TB_RUN_FN std::string Tick(Run& r, const Facts& raw", "inline std::string TickBody(")
        self.assertIn("HeldCombatDropTick(r, in, dt);", tick)
        self.assertIn("constexpr std::uint32_t kHeldCombatDropMs = 30000;", policy)
        self.assertIn("constexpr std::uint32_t kHpHeldMs = 30000;", policy)
        self.assertIn("CombatLetGo(r) && !r.heldCombatDue;", policy)

    def test_the_policy_lookup_carries_the_recheck(self):
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        lookup = block(policy, "TB_RUN_FN std::vector<std::string> DropCombatNames(", "// A creature guid as the traces print it")
        self.assertIn("HeldByUnattackable(*member, &f, &r)", lookup)
        self.assertIn("HeldByFarUnitsOnly(*member)", lookup)
        self.assertIn("WedgedDropRecheck(", lookup)


class PetCombatReferencesAreRead(unittest.TestCase):
    def test_the_engaged_scan_reads_the_pets_pve_references(self):
        # #1248: a released swimmer must never clear the combat of a pet that fights something else, so the party read lists
        # the pet's own PvE references the way it lists the bot's.
        source = text("host/run/TbRunFacts.cpp")
        scan = block(source, "auto visitPartner = [&](Unit* unit, bool petSide)", "fx::CombatPartners read;")
        self.assertEqual(scan.count("GetCombatManager().GetPvECombatRefs()"), 2)
        self.assertIn("pet->GetCombatManager().GetPvECombatRefs()", scan)
        self.assertIn("note(other, true)", scan)


if __name__ == "__main__":
    unittest.main()
