#!/usr/bin/env python3
"""Wiring pin for a revived member's run-back through the flooded cave.

A revived member walks back after the lead, and its follow uses the same swim route lowering as the run's walks
(WorldPosition::getPathStepFrom). A follow that finds no route through the water never hands its move to the core's swim, so the member
stands in the pool while the party waits at the regroup's gather ceiling, and the run pauses. The rule and its 5 yd / 30 s clock are pure
(ReviveWaterPolicy.h, tools/test_revive_water_policy.cpp); these checks pin that the run fills every gate from live state and that the
teleport cannot fire in a fight, under a boss tactic or during a breath surfacing.
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SRC = ROOT / "forever" / "src" / "host"
AI = ROOT / "ai" / "playerbot"


def text(path):
    return path.read_text()


def function_body(source, signature_regex):
    m = re.search(signature_regex, source)
    assert m, f"function not found: {signature_regex}"
    start = source.index("{", m.end() - 1 if source[m.end() - 1] == "{" else m.end())
    depth = 0
    for i in range(start, len(source)):
        if source[i] == "{":
            depth += 1
        elif source[i] == "}":
            depth -= 1
            if depth == 0:
                return source[start:i + 1]
    raise AssertionError("unbalanced braces")


class ReviveTeleportWiring(unittest.TestCase):
    def setUp(self):
        self.run = text(SRC / "run" / "TbRun.cpp")
        self.body = function_body(
            self.run, r"void TeleportStuckRevived\(RunRec& rec, Player\* lead, Group\* group, uint32 nowMs\)")

    def test_the_run_teleports_only_an_eligible_revived_bot(self):
        self.assertIn("BotMgr::Instance().RunningBack(slot.guid)", self.body)
        self.assertIn("BotMgr::Instance().IsBot(slot.guid)", self.body)
        self.assertIn("ai::revwater::Tracked(gate)", self.body)
        self.assertIn("ai::revwater::Tick(watch, member->GetDistance(lead), nowMs)", self.body)
        self.assertIn("!ai::revwater::MayFire(gate)", self.body)

    def test_a_held_teleport_says_which_condition_holds_it(self):
        # Live: no teleport and no line. A due teleport that is held back writes a note naming the condition (throttled per member);
        # the refused-run-back path names its condition the same way instead of returning silently.
        self.assertIn("ai::revwater::BlockedNoteDue(watch, nowMs)", self.body)
        self.assertIn("ai::revwater::BlockerName(ai::revwater::BlockedBy(gate))", self.body)
        refused = function_body(
            self.run, r"void TeleportRevivedRefused\(RunRec& rec, Player\* lead, std::string const& order, std::string const& answer, uint32 nowMs\)")
        for why in ("the party is in combat", "it (or its pet) is in combat", "a boss tactic holds its movement",
                    "it is surfacing for breath", "its master is not the run's leader"):
            self.assertIn(why, refused)

    def test_the_refused_teleport_is_gated_like_the_water_rescue(self):
        # Swim off (the default) keeps the old behaviour, and a player-led run summons its own members: both must return before
        # the refusal is looked at.
        body = function_body(
            self.run, r"void TeleportRevivedRefused\(RunRec& rec, Player\* lead, std::string const& order, std::string const& answer, uint32 nowMs\)")
        self.assertIn("ai::revwater::MayReviveTeleport(ai::DungeonRunSwimOn(lead ? lead->GetMapId() : 0u), IsPlayerLed(rec))", body)
        # The held-back note shares the rescue's throttle; an inline comparison here is a second rule to drift.
        self.assertIn("ai::revwater::NoteDue(last, nowMs)", body)
        self.assertNotIn("kBlockedNoteMs", body)

    def test_a_refused_order_that_is_no_revive_says_nothing(self):
        # A member that is not bound to the run, or no longer on a run-back, is not a revive held back: return silently.
        body = function_body(
            self.run, r"void TeleportRevivedRefused\(RunRec& rec, Player\* lead, std::string const& order, std::string const& answer, uint32 nowMs\)")
        self.assertNotIn("held(\"it is not one of the run's bound members\")", body)
        self.assertNotIn("held(\"it is no longer on a run-back\")", body)

    def test_land_is_watched_too(self):
        # The water test is gone from the rule: a stranded member on land is teleported like one in the pool.
        policy = text(AI / "policy" / "dungeon" / "ReviveWaterPolicy.h")
        self.assertIn("return gate.swimOn && gate.runningBack && gate.sameMap;", policy)
        self.assertNotIn("gate.inWater &&", policy)

    def test_the_gate_reads_every_condition(self):
        # The swim mode the rescue exists for, switched off by default.
        self.assertIn("gate.swimOn = ai::DungeonRunSwimOn(member->GetMapId())", self.body)
        # (a) post-revive run-back, on the lead's map, still in the water.
        self.assertIn("gate.runningBack = BotMgr::Instance().RunningBack(slot.guid)", self.body)
        self.assertIn("gate.sameMap = member->GetMap() == lead->GetMap()", self.body)
        self.assertIn("gate.inWater = member->IsInWater() || member->IsUnderWater()", self.body)
        # (b) no fight, not its own (pet included) and not the run's.
        self.assertIn("gate.inCombat = InCombatWithPet(member) || PartyInCombat(rec)", self.body)
        # (c) no boss tactic owns its movement.
        self.assertIn("gate.bossMovementOwner = ai && ai::BossMovementOwnedByTactics(ai, member)", self.body)
        # (d) no breath surfacing under way.
        self.assertIn("gate.surfacingForBreath = ai && ai::SurfacingForBreath(ai)", self.body)

    def test_progress_is_distance_to_the_lead_not_movement(self):
        # The old rule restarted on any 1 yd of movement, which bobbed a surfacing bot's clock forever.
        self.assertNotIn("kReviveStuckMovedYd", self.run)
        self.assertNotIn("kReviveStuckMs", self.run)
        self.assertIn("member->GetDistance(lead)", self.body)

    def test_only_the_runs_own_members_are_moved(self):
        # A group joiner another commander or another live run holds is not the run's to teleport.
        self.assertIn("!rec.bound.count(slot.guid) || BotMgr::Instance().MasterOf(slot.guid) != rec.leader", self.body)

    def test_the_teleport_and_the_note(self):
        # allowCombat is false: the helper refuses a teleport if either end turns out to be fighting.
        self.assertIn("h4::TeleportBotNextTo(member, lead, false, answer, nullptr, false, true, true)", self.body)
        self.assertIn('Note(rec, nowMs, "revive-teleport"', self.body)
        # Fired or refused, the clock is dropped; a member out of the party stops being watched.
        self.assertIn("rec.reviveStuck.erase(", self.body)

    def test_the_tick_runs_it_before_the_facts_but_after_a_hand_order_check(self):
        call = self.run.index("TeleportStuckRevived(rec, lead, group, nowMs)")
        self.assertLess(call, self.run.index("if (!ReadFacts(rec, nowMs, facts))"))
        # A member the player just ordered must not be moved by the run's automation.
        self.assertLess(self.run.index("else if (OutsideOrder(rec, who, verb))"), call)

    def test_a_pause_drops_every_watch(self):
        # A pause freezes the run's ticks while the bots live on; a death and revival during it must not reuse an old clock. Every
        # pause cause (a policy pause included) lands in the paused branch of the tick.
        paused = self.run.index("---- paused: only the pauses that end by themselves are watched ----")
        clear = self.run.index("rec.reviveStuck.clear();")
        self.assertGreater(clear, paused)
        self.assertLess(clear, self.run.index("DungeonRun::CeilingFightOverWhilePaused"))

    def test_the_record_keeps_the_stall_window(self):
        hdr = text(SRC / "run" / "TbRun.h")
        self.assertIn("std::map<ObjectGuid, ai::revwater::Watch> reviveStuck;", hdr)
        self.assertIn('#include "ai/playerbot/policy/dungeon/ReviveWaterPolicy.h"', hdr)

    def test_a_refused_runback_is_teleported_at_once(self):
        # A revived member's walk back refused `unreachable` (no navmesh route) waits out the policy's stall budget and then
        # still pauses the gather; the run now puts it beside the lead on the same tick.
        body = function_body(
            self.run, r"void TeleportRevivedRefused\(RunRec& rec, Player\* lead, std::string const& order, std::string const& answer, uint32 nowMs\)")
        self.assertTrue(body)
        self.assertIn('answer.compare(0, 11, "unreachable") != 0', body)
        # The run-back orders that name the bot: its walk and the summon-turned-walk.
        self.assertIn('order.compare(0, 5, "walk ") == 0', body)
        self.assertIn('order.compare(0, 7, "summon ") == 0', body)
        # The #860 r4 terms, unchanged for a teleport of a run's own member.
        self.assertIn("BotMgr::Instance().RunningBack(member->GetGUID())", body)
        self.assertIn("!rec.bound.count(member->GetGUID())", body)
        self.assertIn("BotMgr::Instance().MasterOf(member->GetGUID()) != rec.leader", body)
        self.assertIn("member->GetMap() != lead->GetMap()", body)
        self.assertIn("if (InCombatWithPet(member))", body)
        self.assertIn("if (PartyInCombat(rec))", body)
        self.assertIn("ai::BossMovementOwnedByTactics(ai, member)", body)
        self.assertIn("ai::SurfacingForBreath(ai)", body)
        self.assertIn("h4::TeleportBotNextTo(member, lead, false, needed, nullptr, false, true, true)", body)
        self.assertIn('Note(rec, nowMs, "revive-teleport"', body)
        self.assertIn("rec.revivePending[member->GetGUID()] = nowMs", body)

    def test_both_refusal_paths_call_it(self):
        # An order refused as it goes out, and one whose executor failed it later: both reach OrderRefused, so both need the hook.
        self.assertEqual(self.run.count("TeleportRevivedRefused(rec, lead,"), 2)
        late = self.run.index("for (LateFailure const& failure : late)")
        self.assertGreater(self.run.index("TeleportRevivedRefused(rec, lead, failure.order"), late)
        self.assertLess(self.run.index("TeleportRevivedRefused(rec, lead, failure.order"),
                        self.run.index("DungeonRun::OrderRefused(run, failure.order"))
        # #951 wrapped this path in TakeTooFarLeg and appends its leg note to the refusal text.
        self.assertLess(self.run.index("TeleportRevivedRefused(rec, lead, order, answer.text"),
                        self.run.index("DungeonRun::OrderRefused(run, order, answer.text + legNote, &facts)"))

    def test_the_gather_holds_the_pending_teleport_without_a_resume(self):
        # A revived member a teleport is bringing in does not count against the gather's ceilings: the tick hands the policy
        # facts with the member at the lead bot's spot and a recomputed farthest member, so the ceiling never pauses for it.
        hold = function_body(
            self.run, r"void HoldGatherForReviveTeleport\(RunRec& rec, DungeonRun::Facts& facts, uint32 nowMs\)")
        self.assertIn("rec.revivePending", hold)
        self.assertIn("m.yd = 0.0f;", hold)
        self.assertIn("m.dz = 0.0f;", hold)
        self.assertIn("facts.maxMemberYd", hold)
        self.assertIn("facts.absentNames", hold)          # the out-of-the-world member keeps its 1000 yd
        # Never a resume from this path: a resume clears autoRegroups, stepDeaths, nearWipeMarks and the wipe flags, so a
        # death -> refused run-back -> teleport -> resume loop would dodge the death-loop and wipe stops.
        self.assertNotIn("Resume", hold)
        self.assertNotIn("IsGatherCeilingPause", self.run)
        # Applied to this tick's facts after the late refusals start a teleport and before the policy decides.
        call = self.run.index("HoldGatherForReviveTeleport(rec, facts, nowMs)")
        self.assertGreater(call, self.run.index("for (LateFailure const& failure : late)"))
        self.assertLess(call, self.run.index("DungeonRun::Tick(run, facts, dt)"))
        # The note is said once per window through the pure rule.
        self.assertIn("gather::HoldNoteDue(nowMs, rec.reviveHoldNoteMs)", hold)
        # Bounded: the window, and a landed/left/dead member drops the pending entry.
        prune = function_body(self.run, r"void PruneRevivePending\(RunRec& rec, uint32 nowMs\)")
        self.assertIn("kReviveTeleportPendingMs", prune)
        self.assertIn("!BotMgr::Instance().RunningBack(it->first)", prune)
        self.assertIn("constexpr uint32 kReviveTeleportPendingMs = 15000;", self.run)
        self.assertIn("PruneRevivePending(rec, nowMs)", self.run)
        # Both teleport paths (the water rescue and the refused run-back) are a pending window for the gather.
        self.assertEqual(self.run.count("rec.revivePending["), 2)
        self.assertIn("rec.revivePending[slot.guid] = nowMs ? nowMs : 1;", self.run)
        # A real pause starts every watch over, as the water rescue's clock does.
        paused = self.run.index("---- paused: only the pauses that end by themselves are watched ----")
        self.assertGreater(self.run.index("rec.revivePending.clear();"), paused)

    def test_the_record_keeps_the_pending_map(self):
        hdr = text(SRC / "run" / "TbRun.h")
        self.assertIn("std::map<ObjectGuid, uint32> revivePending;", hdr)
        self.assertIn("uint32 reviveHoldNoteMs = 0;", hdr)

    def test_the_owner_query_is_declared_and_defined(self):
        hdr = text(AI / "BossTacticsStand.h")
        self.assertIn("bool BossMovementOwnedByTactics(PlayerbotAI* ai, Player* bot);", hdr)
        slice = text(ROOT / "forever" / "src" / "slice" / "SliceBossTactics.cpp")
        body = function_body(slice, r"bool BossMovementOwnedByTactics\(PlayerbotAI\* ai,Player\* bot\)")
        self.assertIn("BossMovementOwnerOf(ai,bot)!=BossMover::None", body)


if __name__ == "__main__":
    unittest.main()
