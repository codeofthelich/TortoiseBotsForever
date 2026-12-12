"""A teleport is never followed by walking the route planned before it.

The arena places a bot on GM Island (map 1, ~16200 16200) with a near teleport and
the bot then walked back toward its old travel destination (`.tb arena Erethil 7446 2
level=60`: `route replay kept the stored leg (39 points) to 15886.7 16005.8`, result
`outcome=gone secs=0.0`). The reuse check in ResolveMovePath only compares the stored
leg's END with the destination, so the leg still matched after the hop. The near
teleport reaches PlayerbotAI::HandleTeleportAck through the session's ack hook (a
bot's Player::TeleportTo leaves the teleport WaitingForTeleportAck: the login path
made the bot its own mover), so the clear has to sit there, before the reset/fight
decision, on every acknowledged teleport.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
AI = (ROOT / "ai/playerbot/PlayerbotAI.cpp").read_text()
AI_H = (ROOT / "ai/playerbot/PlayerbotAI.h").read_text()
LAST_MOVEMENT = (ROOT / "ai/playerbot/strategy/values/LastMovementValue.h").read_text()
MOVEMENT = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
ENGINE = (ROOT / "forever/src/host/TbEngineBrain.cpp").read_text()


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class TeleportRouteInvalidationWiringTest(unittest.TestCase):
    def test_the_stored_leg_is_reused_by_its_end_alone(self):
        # Why clearing is the fix: the replay's reuse check never looks at the leg's start, so a leg planned from the
        # pre-teleport position is still "the route" after the hop.
        fn = body(MOVEMENT, "TravelPath MovementAction::ResolveMovePath(",
                  "bool MovementAction::HandleSpecialMovement(")
        self.assertIn("lastMove.lastPath.GetBack().distance(endPosition) < maxDistChange", fn)
        self.assertNotIn("GetFront()", fn)

    def test_clearing_the_route_drops_the_leg_and_its_cache(self):
        fn = body(LAST_MOVEMENT, "void ClearRoute()", "}")
        self.assertIn("lastPath.clear();", fn)
        self.assertIn("routeCache = TravelRouteCacheEntry();", fn)

    def test_every_acknowledged_teleport_forgets_the_route(self):
        fn = body(AI, "void PlayerbotAI::HandleTeleportAck()", "\nvoid PlayerbotAI::Reset(")
        # Unconditional: after the movement stop, before the fight keep/reset decision, so a Blink keeps its fight.
        self.assertLess(fn.index("StopMoving();"), fn.index("ForgetStoredRoute();"))
        self.assertLess(fn.index("ForgetStoredRoute();"), fn.index("bool const keepFight"))
        self.assertEqual(fn.count("ForgetStoredRoute();"), 1)

    def test_forgetting_the_route_is_not_a_reset(self):
        fn = body(AI, "void PlayerbotAI::ForgetStoredRoute()", "\nvoid PlayerbotAI::Reset(")
        self.assertIn('->Get().ClearRoute();', fn)
        self.assertNotIn("Reset(", fn)
        self.assertIn("void ForgetStoredRoute();", AI_H)

    def test_the_ack_hook_is_the_near_teleport_path(self):
        # The near branch in HandleTeleportAck is only reached for a teleport the session acknowledges (a bot's
        # Player::TeleportTo sets WaitingForTeleportAck: the login path made the bot its own mover), so the clear
        # above covers every GM/command near teleport and the arena's placement without a packet hook of its own.
        session = (ROOT / "forever/src/TbBotSession.cpp").read_text()
        ack = body(session, "void BotSession::AcknowledgeTeleports()", "bool BotSession::Tick(")
        self.assertIn("case TeleportState::WaitingForTeleportAck:", ack)
        self.assertIn("_teleportAckHook();", ack)
        hook = (ROOT / "forever/src/TbBotMgr.cpp").read_text()
        self.assertIn("engine::HandleTeleportAck(", hook)
        engine = body(ENGINE, "void HandleTeleportAck(Brain* brain)", "void Destroy(Brain* brain)")
        self.assertIn("brain->ai->HandleTeleportAck();", engine)


if __name__ == "__main__":
    unittest.main()
