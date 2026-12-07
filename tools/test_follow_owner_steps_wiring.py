"""The player's jumps and the catch-up are wired into the follow (issue #956).

A follower of a real player repeats his jumps where the navmesh has no route to him (the chains up to Upper Blackrock Spire, a ledge) and is
set down beside him after 15 s if it still cannot follow, in free follow and in a player-led run; a bot-led run keeps its own summons.
The rules are Karrz's (ai/playerbot/policy/move/OwnerTrailPolicy.h, OwnerCatchUpPolicy.h, tested with the gates in tools/test_follow_owner_steps.cpp);
this test pins the call sites, the two config keys and the credit.
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text()


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


FOLLOW = read("ai/playerbot/strategy/actions/FollowActions.cpp")
FOLLOW_H = read("ai/playerbot/strategy/actions/FollowActions.h")
PLAYERBOT_AI = read("ai/playerbot/PlayerbotAI.cpp")
PLAYERBOT_AI_H = read("ai/playerbot/PlayerbotAI.h")
TRAIL = read("ai/playerbot/FollowTrailPolicy.h")
CONFIG_CPP = read("ai/playerbot/PlayerbotAIConfig.cpp")
CONFIG_H = read("ai/playerbot/PlayerbotAIConfig.h")
RUN_PLAN_H = read("forever/src/host/run/TbRunPlan.h")
RUN_CPP = read("forever/src/host/run/TbRun.cpp")


class FollowOwnerStepsWiringTest(unittest.TestCase):
    def test_ported_files_carry_the_donor_notice(self):
        for name, donor in (("OwnerTrailPolicy.h", "Fleet/OwnerTrail.h"), ("OwnerCatchUpPolicy.h", "Fleet/OwnerCatchUp.h")):
            text = read("ai/playerbot/policy/move/" + name)
            head = text[:900]
            with self.subTest(file=name):
                self.assertTrue(text.startswith("// SPDX-License-Identifier: GPL-2.0-or-later\n"))
                self.assertIn("Copyright (C) Karrz (Karrz1)", head)
                self.assertIn("Karrz1/Karrz-playerbots-wow-forever", head)
                self.assertIn(donor, head)
                self.assertIn("AGPL-3.0", head)
                self.assertIn("NOTICE.md", head)

    def test_the_trail_policy_includes_both_ports(self):
        self.assertIn('#include "policy/move/OwnerTrailPolicy.h"', TRAIL)
        self.assertIn('#include "policy/move/OwnerCatchUpPolicy.h"', TRAIL)

    def test_every_ai_tick_copies_his_way_and_runs_the_catch_up(self):
        update = body(PLAYERBOT_AI, "void PlayerbotAI::UpdateAI(uint32 elapsed, bool minimal)")
        self.assertIn("UpdateOwnerSteps();", update)
        step = body(PLAYERBOT_AI, "void PlayerbotAI::UpdateOwnerSteps()")
        # a real player only, in the bot's group, with the follow strategy on, and a bot-led run keeps its own summons
        self.assertIn("IsRealPlayer(followTarget)", step)
        self.assertIn("HasStrategy(\"follow\", BotState::BOT_STATE_NON_COMBAT)", step)
        self.assertIn("OwnerFollowRoleAllowed(runRole = TortoiseBots::run::RunRoleOf(bot))", step)
        # his jumps are recorded with the falling flag, off his feet forgets the way
        self.assertIn("TrailRecord(ownerSteps.trail,", step)
        self.assertIn("owner->IsFalling()", step)
        # the route probe, the join and the catch-up
        self.assertIn("OwnerStepsProbeWorth(", step)
        self.assertIn("OwnerRouteMissing(", step)
        self.assertIn("OwnerStepsRouteLook(", step)
        self.assertIn("TrailJoin(", step)
        self.assertIn("TrailBegin(", step)
        self.assertIn("CatchUpUpdate(ownerSteps.catchUp,", step)
        # the spot beside him is the core's own near-point search, never a slice stand-in
        self.assertIn("GetNearPointCompat(owner, bot, nx, ny, nz,", step)
        self.assertIn("OwnerBesideSpotSane(owner->GetPositionZ(), nz, floorZ > INVALID_HEIGHT, floorZ, inSight)", step)
        self.assertIn("map->GetHeight(PhasingHandler::GetEmptyPhaseShift(), nx, ny, nz + 2.0f)", step)
        self.assertIn("owner->IsWithinLOS(nx, ny, nz, LINEOFSIGHT_ALL_CHECKS)", step)
        # only an order (the manual follow target) keeps the bot off the master; a formation's target (another bot) does not
        self.assertIn('GetValue<GuidPosition>("manual follow target")->Get().GetUnit(bot->GetInstanceId()) != nullptr', step)
        self.assertIn("Player* const master = ordered ? nullptr : GetMaster();", step)
        self.assertNotIn("FindSpotBeside", step)
        # the movement modes: the catch-up does not need the follow mode, only that the player has not parked the bot
        self.assertIn("OwnerCatchUpModeOk(HasStrategy(\"stay\", BotState::BOT_STATE_NON_COMBAT)", step)
        self.assertNotIn("HasStrategy(\"follow\", BotState::BOT_STATE_NON_COMBAT) ||", step)
        self.assertIn("OwnerStepsModeOk(HasStrategy(\"follow\", BotState::BOT_STATE_NON_COMBAT))", step)
        self.assertIn('HasStrategy("guard", BotState::BOT_STATE_NON_COMBAT), HasStrategy("free", BotState::BOT_STATE_NON_COMBAT),\n        HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT));', step)
        # the core's near-point result is only ever used inside the sanity check
        self.assertEqual(step.count("x = nx, y = ny, z = nz;"), 1)
        self.assertRegex(step, r"if \(OwnerBesideSpotSane\([^\n]*\)\)\s*x = nx, y = ny, z = nz;")
        # a call the slice build answers with a stand-in that always says "nothing" (SliceLinkStubs.cpp) can never decide a teleport
        stubs = read("forever/src/slice/SliceLinkStubs.cpp")
        stubbed = set(re.findall(r"^[\w:<>\*&, ]+?\s((?:\w+::)+\w+)\(", stubs, re.M))
        # free functions too: a definition at the start of a line, "type name(" (no class), is a stand-in the same way
        free = set(re.findall(r"^(?:[\w<>\*&,]+\s+){1,3}\**&?(\w+)\(", stubs, re.M)) - {"if", "for", "while", "switch", "return", "inline", "static", "NoteMisc", "NotePool"}
        self.assertTrue(stubbed)
        self.assertTrue(free)
        for name in sorted(stubbed | free):
            self.assertNotRegex(step, r"(?<![\w])" + re.escape(name) + r"\(", name + " is a slice stand-in")
        self.assertIn("TELE_TO_NOT_LEAVE_COMBAT | TELE_TO_NOT_UNSUMMON_PET", step)
        # the catch-up waits for the movement permission (a run's revive hold, a root, a stun) and the walk for the pack hold
        self.assertIn("CanMove();", step)
        # the catch-up keeps to the hold-before-packs follow like the walk, and the probe has a reason
        self.assertIn("OwnerCatchUpWanted(sPlayerbotAIConfig.catchUpToOwner, sPlayerbotAIConfig.dungeonFollowHoldBeforePacks, inDungeon)", step)
        self.assertIn("OwnerProbeWanted(gap,", step)
        # the far rule's limits: closing in, and a player-led follower in a dungeon
        # the direction matters: the far gate takes the look away (eligible = false) when the rule says no, and only over the far distance
        self.assertRegex(step, r"if \(gap > kCatchUpFarYards && !OwnerCatchUpFarAllowed\(inDungeon, runRole, ownerSteps\.closingIn\)\)\s*"
                               r"eligible = false;")
        self.assertIn("if (gap > kCatchUpFarYards)\n            ownerSteps.closingIn = OwnerFarClosingIn(ownerSteps.farTrack, gap, nowMs);", step)
        # no catch-up while he swims or flies: the carried test has both, and both his usable and his settled test refuse a carried owner
        self.assertIn("p->IsInFlight() || p->GetTransport() || p->GetVehicle() || p->IsBeingTeleported() || p->IsInWater() || p->IsFlying();", step)
        self.assertIn("bool const ownerUsable = !ownerGone && !carried(owner);", step)
        self.assertIn("bool const ownerSettled = !ownerGone && !carried(owner) &&", step)
        self.assertIn("OwnerStepsWanted(sPlayerbotAIConfig.followOwnerSteps, sPlayerbotAIConfig.dungeonFollowHoldBeforePacks,", step)
        # the join step is the end of the navmesh route the probe checked
        self.assertIn("ownerSteps.joinStepMs = ownerSteps.nextStepMs;", step)
        # a bot of another map is the run's and the dungeon's own summon, never this one
        self.assertIn("CatchUpUpdate(ownerSteps.catchUp, eligible, false,", step)
        self.assertIn("OwnerStepsState& GetOwnerSteps()", PLAYERBOT_AI_H)
        self.assertIn("bool OwnerStepsWalking() const", PLAYERBOT_AI_H)
        self.assertIn("void UpdateOwnerSteps();", PLAYERBOT_AI_H)

    def test_the_follow_action_walks_the_steps_and_jumps(self):
        self.assertIn("bool FollowOwnerSteps(Unit* followTarget, bool& moved);", FOLLOW_H)
        execute = body(FOLLOW, "bool FollowAction::Execute(Event& event)")
        self.assertIn("FollowOwnerSteps(followTarget, moved)", execute)
        # before the hold and the stall rescues, so the normal follow cannot pull the bot off the way
        self.assertLess(execute.index("FollowOwnerSteps("), execute.index("FollowHoldingBeforePacks("))
        walk = body(FOLLOW, "bool FollowAction::FollowOwnerSteps(")
        for needle in ("ai::TrailReindex(", "ai::TrailStepFor(", "action == ai::TrailAction::Jump", "MoveJump(EVENT_JUMP,",
                       "ai::TrailAction::Done", "MovePoint(0, target.x, target.y, target.z, target.ms == st.joinStepMs)", "kOwnerStepsLostPauseMs",
                       "ai::OwnerStepsWanted(sPlayerbotAIConfig.followOwnerSteps, sPlayerbotAIConfig.dungeonFollowHoldBeforePacks,"):
            with self.subTest(needle=needle):
                self.assertIn(needle, walk)
        useful = body(FOLLOW, "bool FollowAction::isUseful()")
        self.assertIn("ai->OwnerStepsWalking()", useful)
        # the walk holds the bot before the "trusted core follow" return
        self.assertLess(useful.index("ai->OwnerStepsWalking()"), useful.index("FOLLOW_MOTION_TYPE"))

    def test_run_role_answers_from_the_run_table(self):
        self.assertIn("ai::OwnerRunRole RunRoleOf(Player* member);", RUN_PLAN_H)
        role = body(RUN_CPP, "ai::OwnerRunRole RunRoleOf(Player* member)")
        self.assertIn("Ended(*rec)", role)
        self.assertIn("!IsPlayerLed(*rec)", role)
        self.assertIn("ai::OwnerRunRole::BotLed", role)
        self.assertIn("ai::OwnerRunRole::PlayerLedLead", role)
        self.assertIn("ai::OwnerRunRole::PlayerLedMember", role)

    def test_config_keys(self):
        # off until a live check (lead decision, round 2)
        self.assertIn('config.GetBoolDefault("AiPlayerbot.FollowOwnerSteps", false)', CONFIG_CPP)
        self.assertIn('config.GetBoolDefault("AiPlayerbot.CatchUpToOwner", false)', CONFIG_CPP)
        self.assertIn("bool followOwnerSteps;", CONFIG_H)
        self.assertIn("bool catchUpToOwner;", CONFIG_H)
        template = read("forever/conf/aiplayerbot.conf.dist")
        self.assertIn("AiPlayerbot.FollowOwnerSteps = 0", template)
        self.assertIn("AiPlayerbot.CatchUpToOwner = 0", template)
        settings = read("docs/server/settings/party.md")
        self.assertIn("AiPlayerbot.FollowOwnerSteps", settings)
        self.assertIn("AiPlayerbot.CatchUpToOwner", settings)

    def test_credit_and_changelog(self):
        self.assertIn("Fleet/OwnerTrail.h", read("docs/developers/licensing-audit.md"))
        self.assertIn("OwnerCatchUp.h", read("docs/developers/licensing-audit.md"))
        self.assertIn("OwnerTrail.h", read("NOTICE.md"))
        changelog = read("CHANGELOG.md")
        # Both strings must sit on the #956 entry, not anywhere in the file.
        entry = [line for line in changelog.splitlines() if "/issues/956)" in line]
        self.assertEqual(len(entry), 1, "the #956 changelog entry")
        self.assertIn("FollowOwnerSteps", entry[0])
        self.assertIn("Karrz", entry[0])


if __name__ == "__main__":
    unittest.main()
