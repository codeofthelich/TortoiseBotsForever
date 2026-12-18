"""#1265: a living lead bot mid-teleport or not yet in the world on its way to the plan's map is waited out, not paused.

The pure rule (LeadCountsOffMap + LeadUnreadableTick) is in tools/test_dungeon_run_policy.cpp: TestLeadCountsOffMapStates and
TestAliveLeadMidTeleportOnPlanMap. These checks pin the host fact and the glue: the lead is read even out of the world, its
teleport destination is the map that counts while a teleport is in flight, and the unreadable wait uses the dead lead's bound.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
RUN = (ROOT / "forever/src/host/run/TbRun.cpp").read_text()
POLICY = (ROOT / "runtime/DungeonRunPolicy.h").read_text()


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class OffMapTeleportWiringTest(unittest.TestCase):
    def test_policy_waits_a_living_lead_on_the_plan_map_while_travelling(self):
        counts = body(POLICY, "TB_RUN_FN bool LeadCountsOffMap(", "\n}\n")
        self.assertIn("if (!alive)", counts)
        self.assertIn("return !inWorld || leadMap != planMap;", counts)
        self.assertIn("if (!inWorld || teleporting)", counts)
        self.assertIn("return teleportMap != planMap;", counts)
        self.assertIn("return leadMap != planMap;", counts)

    def test_host_fact_reads_the_connected_lead_and_its_teleport_destination(self):
        helper = body(RUN, "uint32 LeadTravelMap(Player* lead)", "\n}\n")
        self.assertIn("uint32 const last = lead->GetMapId();", helper)
        self.assertIn("if (lead->IsAlive() && lead->IsBeingTeleported())", helper)
        self.assertIn("uint32 const dest = lead->GetTeleportDest().Location.GetMapId();", helper)
        self.assertIn("if (dest != MAPID_INVALID)", helper)
        self.assertIn("return dest;", helper)
        self.assertIn("return last;", helper)
        # A dead lead keeps the old map (the #313 path is unchanged); a living lead's teleport destination is used.
        self.assertLess(helper.index("if (lead->IsAlive() && lead->IsBeingTeleported())"), helper.index("return dest;"))

    def test_running_and_paused_ticks_use_the_connected_lead(self):
        self.assertIn("Player* const leadConnected = ObjectAccessor::FindConnectedPlayer(rec.leader);", RUN)
        running = body(RUN, "    // ---- running ----", "std::string who, verb;")
        self.assertIn("DungeonRun::LeadCountsOffMap(leadConnected != nullptr, leadConnected && leadConnected->IsInWorld(), leadConnected && leadConnected->IsAlive(),", running)
        self.assertIn("leadConnected && leadConnected->IsBeingTeleported(), leadConnected ? leadConnected->GetMapId() : 0u,", running)
        self.assertIn("LeadTravelMap(leadConnected), plan->map))", running)
        self.assertIn("bool const leadUnreadableOnPlan = leadConnected && (!leadConnected->IsInWorld() || leadConnected->IsBeingTeleported()) &&", running)
        self.assertIn("LeadTravelMap(leadConnected) == plan->map;", running)
        paused = body(RUN, "        if (run.leadOffMapPaused)", "        else if (run.ceilingPaused")
        self.assertIn("LeadCountsOffMap(true, leadConnected->IsInWorld(), leadConnected->IsAlive(),", paused)
        self.assertIn("leadConnected->IsBeingTeleported(), leadConnected->GetMapId(), LeadTravelMap(leadConnected), plan->map);", paused)

    def test_wait_uses_the_dead_lead_bound_and_the_player_led_pick_handles_a_lead_out_of_world(self):
        facts = body(RUN, "    if (!ReadFacts(rec, nowMs, facts))", "DungeonRun::ApplyPlayerFacts(facts);")
        self.assertIn("if (leadUnreadableOnPlan)", facts)
        self.assertIn("stoppolicy::LeadUnreadableTick(rec.leadWatch, dt)", facts)
        self.assertIn("stoppolicy::UnreadableLeadNote(rec.leaderName, rec.leadWatch.unreadableMs)", facts)
        self.assertIn('PauseWith(rec, "lead-unreadable");', facts)
        self.assertLess(facts.index("if (leadUnreadableOnPlan)"), facts.index("PauseLeadOffMap(run, plan->map);"))
        self.assertIn("if (playerLed && lead)\n        anchor = PlayerLedPick(rec, lead);", RUN)


if __name__ == "__main__":
    unittest.main()
