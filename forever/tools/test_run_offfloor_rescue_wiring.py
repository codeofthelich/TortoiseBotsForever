"""TBF #1248: the off-floor rescue's wiring (the policy's lifecycle, its landing value and its teleport guard are table-tested in
tools/test_dungeon_run_policy.cpp: TestRescueSpotIsOneValueForEveryCheck, TestRescueLifecycleEveryExitDisarms,
TestOffFloorTeleportAuthorizedTable, TestOffFloorRescueScansOnTheOneClock ...).

The executor must judge the SAME landing the policy chose, with the same pure functions, and must re-read the lead bot before an
off-floor teleport (the fall rescue's rules: not in water, not falling, not aboard a transport):
  * DoRescue and DoRescueMember call DungeonRun::RescueSpotJudge on the order's coordinates (no private band or liquid logic),
  * DoRescue refuses a strandOffFloor rescue unless DungeonRun::OffFloorTeleportAuthorized passes on its own read of the lead,
  * the facts' lead ground read and the executor's re-read both go through DungeonRun::LeadOffFloorRead,
  * the policy writes the order from the RescueSpot value (SendRescue: RescueOrderText) and the facts carry the lead's falling bit.
Run: python3 forever/tools/test_run_offfloor_rescue_wiring.py
"""
import os
import re
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def read(path):
    with open(os.path.join(ROOT, path), encoding="utf-8") as fh:
        return fh.read()


def body_of(text, signature):
    start = text.index(signature)
    brace = text.index("{", start)
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace:i + 1]
    raise AssertionError("unbalanced " + signature)


class OffFloorRescueWiring(unittest.TestCase):
    orders = read("forever/src/host/run/TbRunOrders.cpp")
    policy = read("runtime/DungeonRunPolicy.h")
    facts_pure = read("forever/src/host/run/TbRunFactsPure.h")
    facts = read("forever/src/host/run/TbRunFacts.cpp")
    facts_h = read("forever/src/host/run/TbRunFacts.h")
    run_cpp = read("forever/src/host/run/TbRun.cpp")

    def test_the_executor_judges_the_landing_with_the_policys_pure_function(self):
        for sig in ("OrderAnswer DoRescueMember(", "OrderAnswer DoRescue(Party const& ctx"):
            fn = body_of(self.orders, sig)
            self.assertIn("DungeonRun::RescueSpotJudge(", fn, sig)
            self.assertIn("DungeonRun::RescueSpotVerdict::Ok", fn, sig)
            # the private band and liquid logic is gone: one judgement
            self.assertNotIn("DungeonRun::TeleportLandingLiquidOk(", fn, sig)
            self.assertNotIn("onFloor", fn, sig)

    def test_the_executor_teleports_to_the_orders_coordinates_unchanged(self):
        fn = body_of(self.orders, "OrderAnswer DoRescue(Party const& ctx")
        self.assertIn("lead->NearTeleportTo(p.x, p.y, ground + 0.5f", fn)
        # the floor it lands on is the same 4-yd search the policy's floor reader makes
        self.assertIn("GetHeightCompat(map, p.x, p.y, p.z, true, 4.0f)", fn)
        self.assertIn("f.pointFloorZ = [mapId, instanceId](float x, float y, float z)", self.facts)
        self.assertIn("GetHeightCompat(m, x, y, z, true, 4.0f)", self.facts)

    def test_the_off_floor_rescue_is_guarded_by_the_executors_own_read(self):
        fn = body_of(self.orders, "OrderAnswer DoRescue(Party const& ctx")
        guard = fn.index("run.strandOffFloor")
        self.assertLess(guard, fn.index("NearTeleportTo"))
        self.assertLess(guard, fn.index("DungeonRun::RescueSpotJudge("))
        for needle in ("DungeonRun::OffFloorTeleportAuthorized(off)", "lead->IsFalling()", "lead->GetTransport() != nullptr",
                       "IsUnderwaterCompat(lead)", "DungeonRun::LeadOffFloorRead(", 'Refuse("not-off-floor"'):
            self.assertIn(needle, fn)

    def test_the_policy_and_the_executor_read_the_floor_one_way(self):
        self.assertIn("DungeonRun::LeadOffFloorRead(leadZ, g.mmapLoaded,", self.facts_pure)
        self.assertNotIn("DungeonRun::LeadOffFloor(", self.facts_pure)
        self.assertIn("f.leadOnTransport = g.onTransport;", self.facts_pure)
        self.assertIn("f.leadFalling = l.falling;", self.facts_pure)
        self.assertIn("lo.falling = lead->IsFalling();", self.facts)

    def test_the_policy_writes_the_order_from_the_spot_and_guards_the_send(self):
        send = body_of(self.policy, "inline void SendRescue(")
        self.assertIn("RescueSpotOf(&f, tx, ty, tz)", send)
        self.assertIn("RescueOrderText(now, spot, r.strandApproach)", send)
        self.assertNotIn("Num(tx)", send)
        tick = body_of(self.policy, "inline bool StrandedTeleportTick(")
        self.assertIn("OffFloorTeleportAuthorized(OffFloorFactsOf(r, f))", tick)
        # no check reads the row's own coordinates any more: every candidate is a RescueSpot
        self.assertNotIn("RescueLandingZ", self.policy)
        self.assertNotIn("RescueLandingOk", self.policy)

    def test_every_exit_disarms_through_one_function(self):
        for sig in ("TB_RUN_FN void Pause(Run& r", "TB_RUN_FN void ResetStep(Run& r)", "TB_RUN_FN void EndRunEarly("):
            self.assertIn("RescueLifeDisarm(r)", body_of(self.policy, sig), sig)
        self.assertIn("RescueLifeTick(r, f, dt);", self.policy)
        self.assertIn("OffFloorConfirmTick(r, f, dt);", self.policy)
        # the throttle gates both asks
        self.assertIn("RescueScanOpen(r, x, y, z)", body_of(self.policy, "inline bool RequestRescueScan(Run& r, std::size_t idx, bool forGate)"))
        self.assertIn("RescueScanOpen(r, x, y, z)", body_of(self.policy, "inline bool RequestRescueScanAt("))

    def test_the_paused_off_floor_pause_rereads_the_lead_floor(self):
        self.assertIn("LeadFloorNow const now = ReadLeadFloorNow(lead);", self.run_cpp)
        self.assertIn("DungeonRun::LeadOffFloorBackWhilePaused(run, now.inWorld, now.alive, now.offFloor, now.floorUnread,", self.run_cpp)
        self.assertIn("LeadFloorNow ReadLeadFloorNow(Player* lead);", self.facts_h)
        fn = body_of(self.facts, "LeadFloorNow ReadLeadFloorNow(Player* lead)")
        self.assertIn("out.z = lead->GetPositionZ();", fn)
        self.assertIn("fx::JudgeLeadGround(out.z, g)", fn)
        off_floor = body_of(self.policy, "TB_RUN_FN bool LeadOffFloorBackWhilePaused(")
        self.assertIn("Resume(r, ResumeKind::Automatic)", off_floor)
        self.assertIn("the off-floor pause cleared", off_floor)
        self.assertIn("if (!inWorld || !leadAlive || floorUnread || offFloor)", off_floor)
        self.assertIn("r.leadFloorBackMs += dt;", off_floor)
        self.assertIn("r.leadFloorBackMs < kLeadFloorBackSettleMs", off_floor)
        self.assertIn("r.leadFloorBackMs = 0;", off_floor)
        self.assertIn("now.z, now.floorZ, dt", self.run_cpp)


if __name__ == "__main__":
    unittest.main()
