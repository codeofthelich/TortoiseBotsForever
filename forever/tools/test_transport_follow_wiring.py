#!/usr/bin/env python3
"""Wiring of the follow step onto transports (#577; runtime/policy/movement/TransportFollowPolicy.h).

The pure decision has its own standalone test (tools/test_transport_follow_policy.cpp). These checks pin the core-side
choices that test cannot see: both ForeverCore platform implementations count and a vehicle seat does not; the board and
the leave are relocations onto the master's own spot at the transport boundary, never a walk, a navmesh query or a
static-height probe; and catch-up/summon/hire never land on a moving platform.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
GLUE = (ROOT / "forever/src/host/TbEngineGlue.h").read_text()
MOVE = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
FOLLOW = (ROOT / "ai/playerbot/strategy/actions/FollowActions.cpp").read_text()
POLICY = (ROOT / "runtime/policy/movement/TransportFollowPolicy.h").read_text()
SEAM = (ROOT / "forever/src/host/TbHostTransport.cpp").read_text()
SEAM_HEADER = (ROOT / "forever/src/host/TbHostTransport.h").read_text()


def function(text, signature):
    start = text.index(signature)
    end = text.index("\n}\n", start)
    return text[start:end]


def follow_body():
    return function(MOVE, "bool MovementAction::FollowOnTransport(Unit* target)")


class TransportFollowWiring(unittest.TestCase):
    def test_platform_is_any_transport_base_but_a_vehicle(self):
        body = function(GLUE, "inline TransportBase* PlatformOfCompat(WorldObject const* object)")
        self.assertIn("object->GetTransport()", body)
        self.assertIn("!dynamic_cast<Vehicle*>(base)", body)
        self.assertNotIn("dynamic_cast<Transport*>", body)
        self.assertIn('#include "Vehicle.h"', GLUE)

    def test_follow_step_reads_platforms(self):
        body = follow_body()
        self.assertIn("TransportBase* const botPlatform = PlatformOfCompat(bot);", body)
        self.assertIn("TransportBase* const masterPlatform = PlatformOfCompat(target);", body)
        self.assertNotIn("TransportOfCompat(", body)
        self.assertIn("if (followTarget && PlatformOfCompat(followTarget) != PlatformOfCompat(bot))", FOLLOW)

    def test_board_relocates_onto_the_masters_deck(self):
        # The master's own transport offset is the one trusted deck spot: relocate the bot there and add the passenger.
        # No walk, no sampled deck point, no navmesh or static-height query.
        body = follow_body()
        board = body[body.index("TransportFollowStep::Board:"):body.index("TransportFollowStep::Leave:")]
        self.assertIn("masterPlatform->GetPositionOffsetTo(target->GetPosition())", board)
        self.assertIn("masterPlatform->GetPositionWithOffset(offset)", board)
        self.assertLess(board.index("GetPositionOffsetTo("), board.index("PlayerRelocation("))
        self.assertIn("map->PlayerRelocation(bot, deckSpot.GetPositionX(), deckSpot.GetPositionY(), "
                      "deckSpot.GetPositionZ(),", board)
        self.assertLess(board.index("PlayerRelocation("), board.index("masterPlatform->AddPassenger(bot, offset);"))
        self.assertIn("init.SetTransportEnter();", board)
        self.assertIn("init.DisableTransportPathTransformations();", board)
        for gone in ("MovePoint", "MovebyPath", "PathGenerator", "CalculatePath", "StandsOnDeck",
                     "FindDeckEdgePoint", "GetStaticHeight"):
            with self.subTest(gone=gone):
                self.assertNotIn(gone, board)
        self.assertNotIn("HoldTransportFollow();", board)

    def test_leave_relocates_to_the_master(self):
        # The platform stands at its stop and the master is off every platform and settled: drop the seat and put the
        # bot on his own position. No step, no edge search, no ground probe.
        body = follow_body()
        leave = body[body.index("TransportFollowStep::Leave:"):]
        self.assertLess(leave.index("botPlatform->RemovePassenger(bot);"), leave.index("bot->TeleportTo("))
        self.assertIn("bot->TeleportTo(bot->GetMapId(), target->GetPositionX(), target->GetPositionY(), "
                      "target->GetPositionZ(),", leave)
        for gone in ("MovebyPath", "SetTransportExit", "FindDeckEdgePoint", "GetStaticHeight", "PathGenerator",
                     "TakeTransportExit", "StandsOnStaticGround"):
            with self.subTest(gone=gone):
                self.assertNotIn(gone, leave)

    def test_no_ground_probes_for_the_follow(self):
        # Live rounds 4 and 5: the static height around a lift station answers the mesa or the pit, and the tram's
        # platform is not static terrain either. The follow consults neither static height nor a deck sample.
        body = follow_body()
        for gone in ("StaticGroundUnder", "StandsOnStaticGround", "StandsOnDeck", "FindDeckEdgePoint",
                     "GetStaticHeight", "LeaveHere", "ApproachStepFits", "BotStopOnGround", "masterGrounded"):
            with self.subTest(gone=gone):
                self.assertNotIn(gone, body)
        for gone in ("bool StaticGroundUnder(", "bool StandsOnStaticGround(", "bool StandsOnDeck(",
                     "bool BoardingWindow(", "float MaxBoardReachYd("):
            with self.subTest(gone=gone):
                self.assertNotIn(gone, SEAM)
        for gone in ("StaticGroundUnder", "StandsOnStaticGround", "StandsOnDeck", "BoardingWindow",
                     "MaxBoardReachYd"):
            with self.subTest(gone=gone):
                self.assertNotIn(gone, SEAM_HEADER)

    def test_the_stop_gates_board_and_leave(self):
        # A moving deck is never boarded or left; the ride's own stop state is the gate, read through the seam.
        stopped = function(SEAM, "bool PlatformStopped(WorldObject const* platform)")
        self.assertIn("FindByGuid(platform->GetMap(), platform->GetGUID())", stopped)
        self.assertIn("return found.base && found.stopped;", stopped)
        self.assertIn("bool PlatformStopped(WorldObject const* platform);", SEAM_HEADER)
        body = follow_body()
        self.assertIn("in.platformStopped = tbhost::ride::PlatformStopped(masterPlatformObject);", body)
        self.assertIn("in.botPlatformStopped = botPlatformObject && "
                      "tbhost::ride::PlatformStopped(botPlatformObject);", body)
        self.assertLess(body.index("PlatformStopped(masterPlatformObject)"), body.index("DecideTransportFollow(in)"))
        decide = function(POLICY, "inline TransportFollowStep DecideTransportFollow(TransportFollowInput const& in)")
        self.assertIn("if (!in.platformStopped)\n                return TransportFollowStep::Wait;", decide)
        self.assertIn("if (!in.botPlatformStopped)\n            return TransportFollowStep::Wait;", decide)
        self.assertIn("constexpr float kBoardReachYd = 20.0f;", POLICY)
        self.assertIn("constexpr float kBoardLevelYd = 12.0f;", POLICY)
        self.assertIn("constexpr float kLeaveReachYd = 30.0f;", POLICY)
        self.assertIn("constexpr float kLeaveLevelYd = 15.0f;", POLICY)

    def test_the_master_settle_watch_gates_the_leave(self):
        # The master's own position is the landing, so it must have stopped moving: not falling, not a teleport in
        # flight, and held for a second. The watch resets while he rides so his step-off starts the clock.
        settle = function(POLICY, "inline bool MasterSettled(MasterSettledWatch& watch, bool falling, bool teleporting, "
                                  "float x, float y, float z,")
        self.assertIn("if (falling || teleporting)", settle)
        self.assertIn("ResetMasterSettled(watch);\n            return false;", settle)
        self.assertIn("watch.sinceMs = nowMs;", settle)
        self.assertIn("return nowMs - watch.sinceMs >= kMasterSettleMs;", settle)
        self.assertIn("kMasterSettleMoveYd = 1.0f", POLICY)
        self.assertIn("kMasterSettleMs = 1000", POLICY)
        body = follow_body()
        self.assertIn("target->HasUnitMovementFlag(MOVEMENTFLAG_FALLING)", MOVE)
        self.assertIn("Player* const master = target->ToPlayer();", MOVE)
        self.assertIn("bool const teleporting = master && master->IsBeingTeleported();", MOVE)
        self.assertIn("in.masterSettled = MasterSettledFor(bot, target, in.masterAboard);", body)
        self.assertLess(body.index("MasterSettledFor("), body.index("DecideTransportFollow(in)"))
        self.assertIn("ai::TransportFollowPolicy::ResetMasterSettled(watch);", MOVE)
        decide = function(POLICY, "inline TransportFollowStep DecideTransportFollow(TransportFollowInput const& in)")
        self.assertLess(decide.index("if (!in.masterSettled)"), decide.index("TransportFollowStep::Leave"))

    def test_an_off_deck_passenger_is_reseated_before_the_decision(self):
        # #577: a passenger attached +4.4 / -3.39 yd off the deck (a catch-up teleport that landed
        # while the lift moved) can neither board nor leave. The seam puts it back on the deck, or detaches it when the
        # hull has no deck surface there, before the follow decision reads the platform.
        body = follow_body()
        self.assertIn("tbhost::ride::ResetPassengerOnDeck(bot, botPlatformObject);", body)
        self.assertLess(body.index("ResetPassengerOnDeck("), body.index("DecideTransportFollow(in)"))
        reset = function(SEAM, "bool ResetPassengerOnDeck(Player* bot, WorldObject const* platform)")
        self.assertIn("bot->GetTransGUID() != platform->GetGUID()", reset)
        self.assertIn("ai::TransportFollowPolicy::PassengerOffDeck(bot->GetTransOffsetZ(), deckLocalZ, "
                      "kMaxDeckZDiffYd)", reset)
        self.assertLess(reset.index("PassengerOffDeck("), reset.index("base->AddPassenger(bot, offset);"))
        self.assertIn("base->AddPassenger(bot, offset);", reset)
        self.assertIn("map->PlayerRelocation(bot, bot->GetPositionX(), bot->GetPositionY(), deckZ, "
                      "bot->GetOrientation());", reset)
        # No deck surface under it: detach (the follow/catch-up recovers), never keep the offset.
        self.assertIn("ride-reseat-detached", reset)
        # The sample searches from above the deck, so an attach yards below it still finds the surface it belongs on.
        self.assertIn("SampleDeckZUnderBot(bot, platform, 0.5f, deckZ)", reset)

    def test_the_hire_lands_on_an_aboard_masters_deck(self):
        # #577 item 3: a hirer on a deck gets the hire as a passenger where it stands, not a plain teleport onto a deck
        # the navmesh does not know; a vehicle seat waits instead (Vehicle::AddPassenger aborts).
        hire = (ROOT / "forever/src/host/hire/TbHireProvision.cpp").read_text()
        body = function(hire, "bool PlaceBesideHirer(Player* bot, Player* master, Pending const& pending)")
        self.assertIn("if (TransportBase* const deck = master->GetTransport())", body)
        self.assertIn("tbhost::ride::AttachPassengerOnDeck(bot, platform)", body)
        self.assertIn("bot->GetTransport() == deck", body)
        self.assertIn("(no deck)", body)
        attach = function(SEAM, "bool AttachPassengerOnDeck(Player* bot, WorldObject const* platform)")
        self.assertIn("found.base->AddPassenger(bot, found.base->GetPositionOffsetTo(onDeckPoint));", attach)
        self.assertIn("kMaxAttachReseatYd", attach)

    def test_beside_is_not_swallowed_by_a_z_gap(self):
        # #577 item 4: 30 yd on the same map is not "beside" when the bot stands yards below (a lift landing under the
        # deck); the placement happens again.
        hire = (ROOT / "forever/src/host/hire/TbHireProvision.cpp").read_text()
        body = function(hire, "bool PlaceBesideHirer(Player* bot, Player* master, Pending const& pending)")
        self.assertIn("ai::TransportFollowPolicy::BesideHirer(bot->GetMap() == master->GetMap(),", body)
        self.assertIn("bot->GetPositionZ() - master->GetPositionZ()", body)
        self.assertNotIn("bot->IsWithinDist(master, 30.0f)", body)

    def test_a_hire_landing_off_the_masters_level_is_not_used(self):
        # #577 item 3 (live: hires frozen at z 79.85/80.51 under a hirer at 85.4): a close point over a lift shaft resolves
        # to the floor below, so a landing more than the deck band off the hirer's level falls back to the hirer's own spot.
        hire = (ROOT / "forever/src/host/hire/TbHireProvision.cpp").read_text()
        body = function(hire, "bool PlaceBesideHirer(Player* bot, Player* master, Pending const& pending)")
        self.assertIn("kHireLandingLevelBandYd", body)
        self.assertIn("if (std::fabs(z - master->GetPositionZ()) > kHireLandingLevelBandYd)", body)
        self.assertLess(body.index("kHireLandingLevelBandYd"), body.index("WorldLocation const landing"))
        self.assertIn("x = master->GetPositionX();", body)
        self.assertIn("z = master->GetPositionZ();", body)

    def test_a_summon_does_not_land_on_a_moving_platform(self):
        # #577 item 3: `.bot summon` and the summon service plan a landing from the master's position; a master on a
        # moving deck has no walkable landing beside it, so the teleport is refused, not made onto the deck or the shaft.
        h4 = (ROOT / "forever/src/host/TbH4.cpp").read_text()
        tele = function(h4, "TeleportResult TeleportBotNextTo(Player* source, Player* dest, bool revive, Rec& rec,")
        self.assertIn("if (dest->GetTransport())", tele)
        self.assertIn('"dest-aboard"', tele)
        self.assertLess(tele.index('"dest-aboard"'), tele.index("source->TeleportTo("))
        summon = (ROOT / "forever/src/host/TbHostSummon.cpp").read_text()
        request = function(summon, "PlayerConvenience::SummonOutcome PlayerConvenience::Request(")
        self.assertIn("if (origin->GetTransport())", request)
        self.assertIn('"master-aboard"', request)
        self.assertLess(request.index('"master-aboard"'), request.index("TeleportBotNextTo("))

    def test_the_host_catch_up_stands_down_for_an_aboard_master(self):
        # #577 item 3: the engine catch-up already stands down while the owner rides (PlayerbotAI.cpp `carried`); the
        # host catch-up's teleport would land on the deck (or in the shaft), so it brakes too.
        mgr = (ROOT / "forever/src/TbBotMgr.cpp").read_text()
        self.assertIn('else if (master->GetTransport())\n            reason = "master aboard";', mgr)
        self.assertLess(mgr.index('reason = "master aboard";'), mgr.index("me->TeleportTo(landing)"))

    def test_no_post_exit_recovery_teleport(self):
        # The board and the leave are relocations themselves, so the round-4 stuck watch has no work left: a bot is
        # never teleported by the follow step, only by the two boundary relocations onto the master's own spot.
        self.assertNotIn("RecoverStuckAfterTransport", MOVE)
        self.assertNotIn("ExitRecovery", MOVE)
        self.assertNotIn("ExitRecovery", POLICY)
        body = follow_body()
        self.assertEqual(body.count("TeleportTo("), 1)
        follow = MOVE[MOVE.index("bool MovementAction::Follow(Unit* target, float distance, float angle)"):]
        self.assertNotIn("RecoverStuckAfterTransport", follow)
        self.assertLess(follow.index("if (FollowOnTransport(target))"), follow.index("WorldPosition botPos(bot);"))

    def test_the_follow_ride_decision_is_logged_on_change(self):
        # #577 item 4: one INFO line per bot and decision change, never per tick, so the next live run reads Board,
        # Leave and the holds without Detail logging.
        body = follow_body()
        self.assertIn('sLog.outString("[W5] follow-ride bot=%s master=%s decision=%s dist2d=%.1f dz=%.1f",',
                      MOVE)
        logger = function(MOVE, "void LogFollowRide(Player* bot, Unit* target, int state, float distance2d, "
                                "float levelGap)")
        self.assertIn("static thread_local std::unordered_map<std::uint64_t, int> lastState;", logger)
        self.assertIn("int& last = lastState[bot->GetGUID().GetCounter()];", logger)
        self.assertIn("if (last == state)\n            return;", logger)
        self.assertLess(logger.index("if (last == state)"), logger.index("sLog.outString("))
        self.assertIn("if (state == FollowRideNone)\n            return;", logger)
        for state in ("FollowRideBoard", "FollowRideLeave", "FollowRideHold", "FollowRideDetach"):
            with self.subTest(state=state):
                self.assertIn(state + ", in.distance2d, in.levelGap);", body)
        # Back to no decision: silent, and the next ride logs again.
        self.assertIn("LogFollowRide(bot, target, FollowRideNone, in.distance2d, in.levelGap);", body)

    def test_the_deck_sample_is_reused_while_nothing_moved(self):
        # Review of 87349867f (low): ~530 ray casts per sample, asked every follow tick while a bot waits.
        find = function(SEAM, "bool FindBoardingPoint(Player const* bot, WorldObject const* transportObj, "
                              "ai::DeckPoint& out)")
        self.assertIn("ai::TransportFollowPolicy::DeckSampleReusable(", find)
        self.assertIn("memo.stopped == stopped", find)
        self.assertLess(find.index("DeckSampleReusable("),
                        find.index("SampleBoardingPoint(bot, transportObj, memo.point)"))

    def test_waits_hold_and_consume_the_follow_step(self):
        # A wait (a moving platform, an unreadable deck, a master not settled) holds the follow generator so the core
        # follow cannot walk a bot toward a moving deck or carry a passenger on. Board and Leave move the bot
        # themselves and never hold.
        body = follow_body()
        wait = body[body.index("TransportFollowStep::Wait:"):body.index("TransportFollowStep::Board:")]
        self.assertIn("HoldTransportFollow();\n            return true;", wait)
        board = body[body.index("TransportFollowStep::Board:"):body.index("TransportFollowStep::Leave:")]
        leave = body[body.index("TransportFollowStep::Leave:"):]
        self.assertNotIn("HoldTransportFollow();", board)
        self.assertNotIn("HoldTransportFollow();", leave)
        hold = function(MOVE, "void MovementAction::HoldTransportFollow()")
        self.assertIn("FOLLOW_MOTION_TYPE", hold)
        self.assertIn("bot->StopMoving();", hold)
        follow = MOVE[MOVE.index("if (FollowOnTransport(target))"):][:60]
        self.assertIn("return true;", follow)



class CatchUpOtherFloor(unittest.TestCase):
    def test_a_floor_apart_counts_as_out_of_sight(self):
        # #577 live round 6: the open lift shaft gives line of sight, so a bot left at the bottom station was never
        # pulled to its master at the top; a vertical gap over 30 yd now counts as out of sight.
        mgr = (ROOT / "forever/src/TbBotMgr.cpp").read_text()
        self.assertIn("bool const otherFloor = std::fabs(me->GetPositionZ() - master->GetPositionZ()) > 30.0f;", mgr)
        self.assertIn("(me->IsWithinLOSInMap(master) && !otherFloor) ? 0 : bot.outOfSightMs + ThinkIntervalMs", mgr)

if __name__ == "__main__":
    unittest.main()
