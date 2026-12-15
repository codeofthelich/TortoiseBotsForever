"""Wiring pins for the run's revive held-body rule: a member is never revived (or given a resurrection) on a body a
live, unpulled pack still holds.

tools/test_dungeon_run_policy.cpp (TestReviveNeverOnABodyNextToALivePack) proves the rule and the decision table. The
pins here prove the host glue no standalone test can run: the policy asks for the bodies' read in the tick, the glue
answers it, the run publishes the names to the order and res paths, and both of those leave such a body down.

Run: python3 -m unittest forever/tools/test_rez_body_held_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent


def text(rel):
    return (ROOT / rel).read_text()


class RezBodyHeldWiring(unittest.TestCase):
    def test_the_policy_asks_for_the_read_before_any_revive(self):
        policy = text("runtime/DungeonRunPolicy.h")
        sync = policy.index("    SyncRezBodyHeld(r, f);")
        self.assertLess(sync, policy.index("if (MemberDeathLoopTick(r, f, combatForRounds))", sync))
        self.assertIn("    r.rezBodyScanWanted = RezBodyScanDue(r, f);", policy)
        # the regroup's revive sends nothing while every body it would raise is held
        self.assertIn("bool const heldAll = ReviveBodyHeldAll(r, f);", policy)
        self.assertIn("if (!heldAll && (!r.reviveSent || r.regroupMs % 60000 < dt))", policy)
        # the pause names the pack, never the generic "still dead after"
        self.assertIn(": no revive there while the pack is alive and not pulled", policy)
        # the rez hold stands down for a held target
        self.assertIn("bool const heldTarget = RezTargetBodyHeld(r, f);", policy)
        # a held body, however near, is the far-body rescue's (raised at the lead bot, the safe spot)
        self.assertIn("bool const held = listed(r.rezBodyHeld, name);", policy)

    def test_the_glue_answers_the_read(self):
        facts = text("forever/src/host/run/TbRunFacts.cpp")
        self.assertIn("    if (rec.run.rezBodyScanWanted)\n        ReadRezBodyFacts(c, f);", facts)
        body = facts[facts.index("void ReadRezBodyFacts("):facts.index("fx::Config ReadConfig()")]
        self.assertIn("DungeonRun::kRezBodyScanMax", body)
        self.assertIn("!m.dead || !m.placed || m.corpseYd >= DungeonRun::kFarGhostSentinelYd", body)
        self.assertIn("if (p.inert || p.evading)\n                continue;", body)
        self.assertIn("DungeonRun::kCorpseScanYd", body)
        self.assertIn("    f.rezBodiesRead = true;", body)

    def test_the_run_publishes_the_held_names(self):
        glue = text("forever/src/host/run/TbRun.cpp")
        self.assertIn("    rec.rezBodyHeld = run.rezBodyHeld;", glue)
        self.assertLess(glue.index("rec.rezBodyHeld ="), glue.index("ApplyGhostRescues(rec, nowMs);"))

    def test_a_held_body_is_left_down_and_its_resurrection_declined(self):
        orders = text("forever/src/host/run/TbRunOrders.cpp")
        held = orders[orders.index("bool RezBodyHeldByRun("):orders.index("// `revive party`: every dead bot releases")]
        self.assertIn("ctx.runRec->rezBodyHeld", held)
        self.assertNotIn("GetDistance", held)  # one rule: the policy's own read, no second geometry here
        hooks = text("forever/src/host/TbOrders.cpp")
        decline = hooks[hooks.index("run::RunRec* const heldRec = RunOf(bot);"):hooks.index('sLog.outString("TortoiseBots: %s declined the resurrection offered by %s: its body lies in a live pack')]
        self.assertIn("heldRec->rezBodyHeld.begin(), heldRec->rezBodyHeld.end(), bot->GetName()", decline)
        self.assertIn("decline.Response = 1;", decline)
        self.assertIn("bot->GetSession()->HandleResurrectResponse(decline);", decline)

    def test_a_held_body_takes_no_resurrection(self):
        # The core raises the member at the caster's own place as recorded when the spell landed (lifted onto the floor
        # there), never at the corpse, and the module cannot read that place: the caster's place a tick later is not it,
        # so a caster that walked out of the pack after the spell landed would still raise the member in it. Every offer
        # over a held body is declined, and no read of the caster's current place stands in for the landing.
        hooks = text("forever/src/host/TbOrders.cpp")
        landing = hooks[hooks.index("run::RunRec* const heldRec = RunOf(bot);"):hooks.index('sLog.outString("TortoiseBots: %s declined the resurrection offered by %s: its body lies in a live pack')]
        self.assertIn("if (held)\n", landing)
        self.assertNotIn("offerer->GetPosition", landing)
        for rel in ("forever/src/host/TbOrders.cpp", "forever/src/host/run/TbRunFacts.cpp",
                    "forever/src/host/run/TbRunFacts.h", "forever/src/host/run/TbRun.cpp",
                    "runtime/DungeonRunPolicy.h"):
            self.assertNotIn("RezLandingHeld", text(rel))

    def test_the_hold_is_the_active_runs_alone(self):
        # RunOf falls back to an ended record and a paused run stops refreshing its copy: the veto reads only a running one.
        hooks = text("forever/src/host/TbOrders.cpp")
        veto = hooks[hooks.index("run::RunRec* const heldRec = RunOf(bot);"):hooks.index('sLog.outString("TortoiseBots: %s declined the resurrection offered by %s: its body lies in a live pack')]
        self.assertIn("heldRec->run.state == DungeonRun::State::Running &&", veto)
        policy = text("runtime/DungeonRunPolicy.h")
        pause = policy[policy.index("TB_RUN_FN void Pause(Run& r, const std::string& why)"):policy.index("r.note = why;", policy.index("TB_RUN_FN void Pause(Run& r, const std::string& why)"))]
        self.assertIn("r.rezBodyHeld.clear();", pause)
        step = policy[policy.index("TB_RUN_FN void ResetStep(Run& r)"):policy.index("    r.stepRested = false;", policy.index("TB_RUN_FN void ResetStep(Run& r)"))]
        self.assertIn("r.rezBodyHeld.clear();", step)

    def test_a_stand_row_near_wipe_keeps_the_guard(self):
        # Only the full wipe's return raises at the entrance. A near wipe on a stand-pull row keeps the party beside the
        # pack and its resurrection (#1104), so it neither drops the holds nor stops asking for the read.
        policy = text("runtime/DungeonRunPolicy.h")
        rule = policy[policy.index("inline bool WipeReturnRaisesAtEntrance(const Run& r)"):policy.index("inline bool OwnPullUnit(")]
        self.assertIn("return (r.wipeReturnOwed || r.wipeReturnDue) && !r.wipeReturnStandRow;", rule)
        cleared = policy.index("    if (WipeReturnRaisesAtEntrance(r))\n        r.rezBodyHeld.clear();")
        sync = policy[cleared:policy.index("r.rezBodyScanWanted = RezBodyScanDue(r, f);", cleared)]
        self.assertIn("SyncRezBodyHeld(r, f);", sync)
        due = policy[policy.index("inline bool RezBodyScanDue(const Run& r, const Facts& f)"):policy.index("inline bool OwnPullUnit(")]
        self.assertIn("!WipeReturnRaisesAtEntrance(r)", due)


if __name__ == "__main__":
    unittest.main()
