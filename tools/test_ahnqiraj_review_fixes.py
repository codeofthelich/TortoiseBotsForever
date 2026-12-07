"""Regression guards for the Ahn'Qiraj review findings.

The Viscidus globs are passive and the boss can be invisible, so the shared
kill_first scan needs a passive-add path while combat lasts. The Viscidus
spread row must also be ranged-only and its seats must not fight it.

Run: python3 -m unittest tools.test_ahnqiraj_review_fixes
"""
import math
import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from forever.tools.test_boss_tactics_ahnqiraj import SQL, _commentless, insert_rows  # noqa: E402

POLICY = ROOT / "ai/playerbot/BossTacticsPolicy.h"
TACTICS = ROOT / "forever/src/slice/SliceBossTactics.cpp"


class AhnQirajReviewFixes(unittest.TestCase):
    def test_passive_glob_scan_keeps_encounter_context(self):
        policy = POLICY.read_text()
        tactics = TACTICS.read_text()
        self.assertIn("PassiveKillFirstCandidate(", policy)
        self.assertIn('"possible targets no los"', tactics)
        self.assertIn("PassiveKillFirstCandidate(bot->IsInCombat(),bot->IsValidAttackTarget(unit),unit->IsAlive()", tactics)
        self.assertIn("PassiveKillFirstTarget(ai,bot,pick)", tactics)
        self.assertIn("PassiveKillFirstAdd(row.map,row.bossEntry,row.targetEntry)", tactics)
        self.assertIn("ViscidusEncounterActive(bot)", tactics)
        self.assertIn('"attackers","possible targets no los"', tactics)
        self.assertIn("(!healersJoin && !BossSpreadJoins(ai->IsRanged(member),PlayerbotAI::IsHeal(member),false,PlayerbotAI::IsTank(member)))", tactics)

    def test_viscidus_spread_is_ranged_only_and_uses_one_distance(self):
        tactics = TACTICS.read_text()
        # The join set is per row (t3y, #537/#538): BossSpreadJoins with the live rows' with_healers word.
        self.assertGreaterEqual(tactics.count("BossSpreadSlotApplies(BossSpreadJoinsBot(ai,bot),BossSeeking(ai,bot),"), 2)
        self.assertIn("SpreadDestinationCentre(spread,bot->GetCombatReach(),member->GetCombatReach(),2.0f)", tactics)
        self.assertIn("!SpreadSlotClear(yd,BossSpreadYd(ai,bot,0.0f))", tactics)

    def test_spawn_post_passes_to_the_other_tank_after_a_swap(self):
        # Review b05a633 high 2, t3y's call: the tank that took Fankriss keeps him; the other tank takes the Spawn post.
        tactics = TACTICS.read_text()
        start = tactics.index("static BossTankPost FindBossTankPostRead(PlayerbotAI* ai,Player* bot,BossTacticsFight const& fight)\n{")
        read = tactics[start:start + 6000]
        self.assertIn("int const postTank=TankPostHolderIndex(slot,bossHolder);", read)
        self.assertIn("if (roles.tanks[i]==victim) { bossHolder=int(i);break; }", read)
        hand = read[read.index("if (roles.botIndex!=postTank)"):]
        # Codex final review of #538: any outgoing holder drops its record for this boss (tank 0 too), not only the
        # slot's own tank.
        self.assertNotIn("roles.botIndex==slot", read)
        self.assertLess(hand.index("TankPostHandoffDropsRecord(slot,roles.botIndex,postTank,it->second.bossEntry==row->bossEntry)"),
                        hand.index("continue;"))
        self.assertLess(hand.index("g_tankPosts.erase(it);"), hand.index("continue;"))
        self.assertLess(read.index("TankPostHolderIndex("), read.index("Trinity::AllCreaturesOfEntryInRange check("))

    def test_a_kill_first_glob_survives_the_current_target_check(self):
        # Codex final review of #538: GetViscidusCombatTarget is a slice stand-in (null), so InvalidTargetValue dropped
        # the passive glob kill_first picked before a ranged bot's first cast landed.
        invalid = (ROOT / "ai/playerbot/strategy/values/InvalidTargetValue.cpp").read_text()
        self.assertIn("if (target->GetEntry() == 15667 && PassiveKillFirstTarget(ai, bot, target)) return false;", invalid)
        self.assertLess(invalid.index("PassiveKillFirstTarget(ai, bot, target)"),
                        invalid.index("const bool validTarget = PossibleAttackTargetsValue::IsValid("))
        stubs = (ROOT / "forever/src/slice/SliceLinkStubs.cpp").read_text()
        self.assertNotIn("PassiveKillFirstTarget", stubs)
        self.assertIn("bool PassiveKillFirstTarget(PlayerbotAI* ai, Player* bot, Unit* unit);",
                      (ROOT / "ai/playerbot/BossTacticsStand.h").read_text())

    def test_viscidus_ranged_and_healer_seats_do_not_fight_the_spread(self):
        rows = insert_rows(_commentless(SQL.read_text()), "ai_boss_stand")
        seats = [(float(row["x"]), float(row["y"])) for row in rows
                 if int(row["boss_entry"]) == 15299 and row["role"] in ("ranged", "healer")]
        self.assertGreaterEqual(len(seats), 7)
        for i in range(len(seats)):
            for j in range(i + 1, len(seats)):
                # The trigger reads GetDistance2d, which subtracts 1.5 yd of reach from each player.
                self.assertGreaterEqual(math.hypot(seats[i][0] - seats[j][0], seats[i][1] - seats[j][1]), 13.0,
                                        "Viscidus spread seats %d and %d are closer than 10 yd measured" % (i, j))


if __name__ == "__main__":
    unittest.main()
