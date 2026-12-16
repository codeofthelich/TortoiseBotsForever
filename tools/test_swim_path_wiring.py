"""The core's straight swim answer reaches the bot's own move (SwimPathPolicy.h).

Blackfathom Deeps 2026-10-22/23: a lead bot standing in a deep pool got the
core's straight swim path (NORMAL|UNDERWATER 0x81, NORMAL|NOT_USING_PATH 0x11)
from the PathFinder. WorldPosition::getPathStepFrom kept only type ==
PATHFIND_NORMAL (or INCOMPLETE), threw that answer away, and the move failed
(dispatch-short) every 2 s, while `cmd move` had acked it. The pure rule and
the water test are tested in tools/test_swim_path_policy.cpp; this pins the
glue:
- getPathStepFrom decides by ClassifyPathStepType / KeepPathStep, never by an
  equality test on PATHFIND_NORMAL, and asks the water and sight test
  (SwimPathFits) only for a swim answer;
- SwimPathFits samples every leg in water or ocean only (no magma, no slime),
  asks the line of sight with dynamic objects, and refuses a bot on a
  transport or on another map;
- the policy's liquid states and the steep-slope NOPATH bit are static_asserted
  against the core's; the path-type bits are not (this core has no UNDERWATER,
  FLY or DEST_FORCED bit; the pin is kept, skipped, naming PR #364, commit
  14678ece5, where the assert went).
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
WORLDPOS = (ROOT / "ai/playerbot/WorldPosition.cpp").read_text()
# Slice 1 R4C/R4M: the liquid query and the other core calls of WorldPosition.cpp went to compat helpers.
MOVES = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class SwimPathWiringTest(unittest.TestCase):
    def setUp(self):
        self.step = body(WORLDPOS, "std::vector<WorldPosition> WorldPosition::getPathStepFrom(const WorldPosition& startPos, std::unique_ptr<PathGenerator>& pathfinder",
                         "\n}\n")
        self.fits = body(WORLDPOS, "bool SwimPathFits(", "\n    }\n}\n")

    def test_step_keeps_by_the_policy(self):
        self.assertIn("ClassifyPathStepType(static_cast<uint32>(type), forceNormalPath)", self.step)
        self.assertIn("verdict == PathStepVerdict::KeepIfSwimLine && SwimPathFits(retvec, bot)", self.step)
        self.assertIn("if (KeepPathStep(static_cast<uint32>(type), forceNormalPath, swimLine, swimLine))\n    {\n        LowerSwimRouteFor(bot, retvec);\n        return retvec;\n    }", self.step)
        # The old equality test is gone from the final decision.
        self.assertNotIn("|| type == PATHFIND_NORMAL)", self.step)

    def test_step_lowers_the_water_route(self):
        # A route over deep water is lowered to the swim z at both returns (issue #786): the navmesh holds a pool on its surface,
        # so the bot would otherwise walk on top of it.
        self.assertIn("LowerSwimRouteFor(bot, retvec);\n            return retvec;", self.step)
        self.assertIn("if (!bot || !ai::DungeonRunSwimOn(bot->GetMapId()) || dynamic_cast<Transport*>(bot->GetTransport()) || path.empty())", WORLDPOS)
        self.assertIn("ai::LowerSwimRoute(path, levelFloorAt, bot->GetCollisionHeight());", WORLDPOS)
        self.assertIn("floorZ = RouteFloorHeight(map, x, y, z);", WORLDPOS)
        # Only the points the lowering moved carry the mark.
        self.assertIn("path[i].swimLowered = path[i].z != before[i];", WORLDPOS)
        # DispatchMovement keeps a lowered swim z the core's clamp would raise -- only the marked point: a shallow waypoint
        # the clamp raised from under the floor takes the floor. Open-water routes are lowered by LowerSwimPathForBot
        # with no dungeon-swim knob.
        self.assertIn("bool const swimLowered = i < path.size() && path[i].swimLowered;", MOVES)
        self.assertIn("if (swimLowered && !bot->GetTransport() && clampedZ > navmeshZ)\n            p.z = navmeshZ;", MOVES)

    def test_step_keeps_the_underwater_incomplete_branch(self):
        # Codex review 2026-10-23: the partial path's swim-on step asks the full-line test.
        self.assertIn("if (type == PATHFIND_INCOMPLETE && !retvec.empty())", self.step)
        self.assertIn("if (dist < 50.0f && SwimPathFits({ lastPoint, end }, bot))", self.step)
        self.assertNotIn("isUnderWater()", self.step)
        self.assertNotIn("IsInLineOfSight(end)", self.step)

    def test_fits_samples_water_only_and_asks_sight(self):
        # Blackfathom Deeps r26-19z44e: the request goes to the core as the policy's
        # kSwimLiquidRequest (all liquids; a water | ocean request found no BFD water,
        # the vmap ANDs it with the WMO's raw liquid id 1), and the answer's type
        # flags (magma, slime) are handed back for the policy to refuse.
        # (R4M: the lambda calls LiquidStatusCompat.)
        self.assertIn("uint32 const status = static_cast<uint32>(ReadLiquid(terrain, x, y, z, request, &data));", self.fits)
        self.assertIn("typeFlags = status != LIQUID_MAP_NO_WATER ? data.typeFlags : 0;", self.fits)
        self.assertNotIn("MAP_LIQUID_TYPE_WATER | MAP_LIQUID_TYPE_OCEAN", self.fits)
        self.assertIn("ai::kSwimLiquidRequest == 0,", WORLDPOS)
        self.assertIn("ai::SwimLineInWater(a.getX(), a.getY(), a.getZ(), b.getX(), b.getY(), b.getZ(), liquidAt)", self.fits)
        self.assertIn("            if (!map->isInLineOfSight(PhasingHandler::GetEmptyPhaseShift(), a.getX(), a.getY(), a.getZ() + 0.5f,\n                    b.getX(), b.getY(), b.getZ() + 0.5f, LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing))\n                return false;", self.fits)
        self.assertIn("            if (!ai::SwimLineInWater(", self.fits)
        # Every leg, not just the first.
        self.assertIn("for (size_t i = 1; i < path.size(); ++i)", self.fits)

    def test_fits_refuses_transport_and_other_map(self):
        self.assertIn("if (!bot || dynamic_cast<Transport*>(bot->GetTransport()) || path.size() < 2)\n            return false;", self.fits)
        self.assertIn("a.GetMapId() != map->GetId() || b.GetMapId() != map->GetId()", self.fits)

    def test_liquid_bits_are_asserted_against_the_core(self):
        # The liquid numbering still mirrors the core's (the module's read re-encodes it); the steep
        # slope policy's NOPATH bit does too. A commented-out assert no longer counts.
        self.assertRegex(WORLDPOS, re.compile(
            r"^static_assert\(ai::kLiquidNoWater == LIQUID_MAP_NO_WATER && ai::kLiquidAboveWater == LIQUID_MAP_ABOVE_WATER &&\n"
            r"    ai::kLiquidWaterWalk == LIQUID_MAP_WATER_WALK && ai::kLiquidInWater == LIQUID_MAP_IN_WATER &&\n"
            r"    ai::kLiquidUnderWater == LIQUID_MAP_UNDER_WATER,",
            re.MULTILINE))
        self.assertRegex(WORLDPOS, re.compile(r"^static_assert\(ai::kSteepPathNoPath == PATHFIND_NOPATH,", re.MULTILINE))

    # BEHAVIOUR GONE, PR #364 (commit 14678ece5): the path-type bit pin went when the core's own names
    # replaced the compat helper; this core's PathGenerator.h has no UNDERWATER, FLY or DEST_FORCED bit.
    @unittest.skip("PR #364 (commit 14678ece5): this core's PathGenerator.h has no UNDERWATER, FLY or "
                   "DEST_FORCED path bit, so the policy's bit assert cannot be made")
    def test_path_type_bits_are_asserted_against_the_core(self):
        self.assertIn("static_assert(PathTypeBitsMatchCoreCompat(ai::kPathTypeNormal, ai::kPathTypeShortcut, "
                      "ai::kPathTypeIncomplete, ai::kPathTypeNoPath,\n"
                      "    ai::kPathTypeNotUsingPath, ai::kPathTypeDestForced, ai::kPathTypeFlyPath, ai::kPathTypeUnderwater),", WORLDPOS)

    def test_no_other_bot_move_path_tests_type_by_equality(self):
        # getPathStepFrom was the bot's route filter; the module's own move code
        # must not grow a second equality filter on the route.
        self.assertNotRegex(MOVES, r"getPathType\(\)\s*==\s*PATHFIND_NORMAL\s*\)\s*\n\s*return")


# The settle and the stay trigger (SwimSettleWiringTest): the deep-water gate, the combat breath gate and the retry budget.
POS = (ROOT / "ai/playerbot/strategy/actions/PositionAction.cpp").read_text()


class SwimSettleWiringTest(unittest.TestCase):
    def setUp(self):
        self.water = body(MOVES, "bool ai::DeepWaterUnder(Player* bot, float& level, float& groundZ)", "\n}\n")
        self.settle = body(MOVES, "bool ai::SettleSwimZ(PlayerbotAI* ai, Player* bot, Unit* anchor, float followRange)", "\n}\n")

    def test_the_knob_gates_the_settle(self):
        self.assertIn("if (!bot || !ai::DungeonRunSwimOn(bot->GetMapId()) || !bot->IsAlive() || bot->GetTransport())", self.water)
        self.assertIn("if (!DeepWaterUnder(bot, level, groundZ))", self.settle)
        # Lava and slime are no water to settle onto.
        self.assertIn("if (!BotLiquidRead(bot, level, groundZ, hazard) || hazard)", self.water)
        read = body(MOVES, "bool ai::BotLiquidRead(Player* bot, float& level, float& floorZ, bool& hazard)", "\n}\n")
        self.assertIn("map_liquidHeaderTypeFlags::Magma", read)
        self.assertIn("map_liquidHeaderTypeFlags::Slime", read)

    def test_the_water_read_needs_no_map_grid(self):
        # Live (BFD, a model-only dungeon): GetWaterOrGroundLevel answers only where the map GRID is loaded, so every bot read "not
        # deep" (38 BreathWatchSeen rows, all deep=0, breath down to 0 ms) and the settle and the watchdog never started. The read is
        # the core's own liquid query at the bot's point (vmap liquid first), which is what its IsUnderWater uses.
        read = body(MOVES, "bool ai::BotLiquidRead(Player* bot, float& level, float& floorZ, bool& hazard)", "\n}\n")
        self.assertNotIn("GetWaterOrGroundLevel", read)
        self.assertNotIn("GetWaterOrGroundLevel", self.water)
        self.assertIn("->GetLiquidStatus(bot->GetPhaseShift(), terrain->GetId(),", read)
        self.assertIn("bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()", read)
        self.assertIn("floorZ = liquid.depth_level;", read)

    def test_combat_surfaces_only_a_drowning_bot(self):
        self.assertIn("int32 const breathLeft = bot->GetMirrorTimerLeft(BREATH_TIMER);", self.settle)
        self.assertIn("BotSwimPolicy::CombatSettleAllowed(bot->IsInCombat(), bot->IsUnderWater(), breathLeft)", self.settle)
        self.assertNotIn("if (bot->IsInCombat())\n        return false;", self.settle)

    def test_the_settle_is_bounded(self):
        self.assertIn("lastMove.swimSettleTries >= BotSwimPolicy::kSettleTriesPerWindow", self.settle)
        self.assertIn("WorldTimer::getMSTimeDiff(lastMove.swimSettleWindowMs, nowMs) >= BotSwimPolicy::kSettleWindowMs", self.settle)

    def test_the_stay_asks_only_in_deep_water(self):
        useful = body(POS, "bool ReturnToStayPositionAction::isUseful()", "\n}\n")
        self.assertIn("if (DeepWaterUnder(bot, level, groundZ))", useful)
        self.assertNotIn("LIQUID_MAP_IN_WATER | LIQUID_MAP_UNDER_WATER | LIQUID_MAP_WATER_WALK", useful)


POLICY = (ROOT / "ai/playerbot/SwimPathPolicy.h").read_text()
LASTMOVE = (ROOT / "ai/playerbot/strategy/values/LastMovementValue.h").read_text()


class SwimHandoffWiringTest(unittest.TestCase):
    def setUp(self):
        self.move2 = body(MOVES, "bool MovementAction::MoveTo2(const WorldPosition& endPosRequested,", "\n}\n")
        self.hand = body(MOVES, "MovementAction::SwimHandoffResult MovementAction::SwimHandoff(", "\n}\n")

    def test_moveto2_asks_after_the_route_and_in_the_collapse(self):
        resolve = self.move2.index("movePath = ResolveMovePath(startPos, endPos, mover, lastMove);")
        first = self.move2.index("switch (SwimHandoff(startPos, endPos, movePath, lastMove, packHold, ignoreEnemyTargets, supportWalkRouteGuard))")
        empty = self.move2.index("lastMove.moveFailReason = MOVE_FAIL_EMPTY_ROUTE;")
        self.assertLess(resolve, first)
        self.assertLess(first, empty)
        # an exact route (the mine step-out's scored path) is never handed off: the hand-off replaces it
        self.assertIn("if (!exactPath)\n    {\n        switch (SwimHandoff(", self.move2)
        second = self.move2.index("switch (SwimHandoff(startPos, endPos, movePath, lastMove, packHold, ignoreEnemyTargets, supportWalkRouteGuard))", first + 1)
        self.assertLess(self.move2.index("movePath.makeShortCut(startPos, sPlayerbotAIConfig.reactDistance, bot);"), second)
        # Collapsed route with no swim counts as a failure (MoveFailReason
        # shortcut-empty), so the travel budget fills and the drop/rescue
        # machinery runs; a swim handoff still reports Moving.
        self.assertLess(second, self.move2.index("lastMove.moveFailReason = MOVE_FAIL_SHORTCUT_EMPTY;"))
        self.assertLess(second, self.move2.index("movePath.ClipPath(ai, mover, ignoreEnemyTargets, packHold);"))

    def test_handoff_guards_and_dispatch(self):
        h = self.hand
        self.assertIn("ai->IsRealPlayer() || bot->GetTransport() || bot->IsFlying() || bot->IsInFlight() ||\n        endPos.GetMapId() != bot->GetMapId()", h)
        self.assertIn("bot->IsInWater() || bot->IsUnderWater() || bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING)", h)
        # Round 1 (a): a follow that holds before packs never hands off.
        self.assertIn("if (packHold != nullptr)", h)
        self.assertLess(h.index("if (packHold != nullptr)"), h.index("PathGenerator path(bot);"))
        # Round 1: a 1-point route far away is progress, not a stall.
        self.assertIn("f.routeEndFromBot = route.empty() ? 0.0f : route.back().distance(startPos);", h)
        self.assertNotIn("route.size() < 2 ? 0.0f", h)
        self.assertLess(h.index("f.routeEndFromBot > ai::kSwimNoProgressYd"), h.index("PathGenerator path(bot);"))
        self.assertIn("MapLineOfSight(map, startPos.getX(), startPos.getY(), startPos.getZ(),", h)
        self.assertIn("TerrainSwimmable(terrain, startPos.getX(), startPos.getY(), startPos.getZ(), 1.5f, &here)", h)
        self.assertIn("LiquidData endData{};", h)
        self.assertIn("TerrainLiquidStatus(terrain, endPos.getX(), endPos.getY(), endPos.getZ() + 0.5f,\n            &endData);", h)
        self.assertIn("f.endInWater = ai::SwimSampleInWater(", h)
        self.assertIn("coreEnd.z + 0.5f", h)
        self.assertIn("bool const swimShortcut =", h)
        self.assertIn("if (kind == ai::SwimHandoff::SwimOut || swimShortcut)", h)
        self.assertIn("std::string const why = kind == ai::SwimHandoff::CoreLine && swimShortcut", h)

    def test_handoff_asks_the_policy_for_kind(self):
        # The glue feeds every filled fact through the policy: pin the call
        # statement feeding `kind` (a declaration grep would miss a deletion).
        h = self.hand
        self.assertIn("ai::SwimHandoff const kind = ai::ChooseSwimHandoff(f);", h)
        self.assertLess(h.index("f.surfaceLineClear ="), h.index("ai::SwimHandoff const kind = ai::ChooseSwimHandoff(f);"))
        self.assertLess(h.index("ai::SwimHandoff const kind = ai::ChooseSwimHandoff(f);"), h.index("if (kind == ai::SwimHandoff::None)"))

    def test_handoff_round1_clip_magma_slime_ground(self):
        h = self.hand
        # Round 1 (b)/(2): the 0x1 answer walks its own points (path.getPath()) through the same
        # ClipPath (hostile/hazard + packHold), and launches exactly that validated spline.
        self.assertIn("for (G3D::Vector3 const& p : path.GetPath())", h)
        self.assertIn("clipped.ClipPath(ai, bot, ignoreEnemyTargets, packHold);", h)
        self.assertIn("Movement::MoveSplineInit init(bot);", h)
        # The 0x1 branch launches the validated spline only (no MovePoint recompute beside the 0x81 line).
        core = h[h.index('if (kind == ai::SwimHandoff::CoreLine && f.coreType == ai::kPathTypeNormal)'):h.index('else if (kind == ai::SwimHandoff::CoreLine)')]
        self.assertIn("Movement::MoveSplineInit init(bot);", core)
        # Round 1 (c): the 0x81 line and the swim-out legs run the same ClipPath, segment by
        # segment; a cut refuses. packHold is threaded (a hold clips too).
        self.assertIn("static bool SwimHandoffLegClear(", MOVES)
        self.assertIn("clipped.addPath({ leg[i - 1], leg[i] });", MOVES)
        self.assertIn("clipped.ClipPath(ai, mover, ignoreEnemyTargets, packHold);", MOVES)
        self.assertIn("if (!SwimHandoffLegClear(ai, bot, ignoreEnemyTargets, packHold, linePoints))", h)
        # Round 1 (2): the walked path (not the chord) feeds the sampled guard.
        # Round 2: ONE sampled liquid-hazard guard for magma AND slime (the old
        # waypoint-only slime loop missed a leg crossing a pool between two safe
        # points); the hand-off passes slime on, ordinary moves pass it off.
        self.assertIn("RouteEntersLiquidHazard(bot, startPos, line, hazardAt, true, hazardIsSlime)", h)
        self.assertLess(h.index("for (G3D::Vector3 const& p : path.GetPath())"), h.index("RouteEntersLiquidHazard(bot, startPos, line, hazardAt, true,"))
        self.assertIn("hazardIsSlime", h)
        self.assertNotIn("slimeOnLine", h)
        self.assertIn("linePoints = coreRoute;", h)
        self.assertIn("coreRoute = kept;", h)
        self.assertIn('"slime"', h)
        self.assertIn('"magma"', h)
        # Round 1 (3): the swim-out end needs ground within 1 yd below it.
        self.assertIn("MapHeight(map, endPos.getX(), endPos.getY(), endPos.getZ() + 0.5f)", h)
        self.assertIn("INVALID_HEIGHT", h)
        self.assertIn("f.endHasGround", h)
        # Round 1: every refused stall logs its reason, rate-limited on the hand-off stamp.
        self.assertIn("swim hand-off refused (%s: %s)", MOVES)
        self.assertIn("static void LogSwimHandoffRefused(", MOVES)
        for reason in ('"core path", refusal', '"clipped (lead line blocked)"', '"clipped (lead line clipped)"',
            '? "core line" : "swim out", "clipped"',
            '? "core line" : "swim out", "slime"', '? "core line" : "swim out", "magma"',
            '? "core line" : "swim out", "route too long to check"', '"model on the line"', '"over 100 yd"'):
            self.assertIn(reason, h)
        refused = body(MOVES, "static void LogSwimHandoffRefused(", "\n}\n")
        self.assertIn("lastMove.swimHandoffLogAt = now;", refused)
        # The core's first point is the bot's own spot: kept once, never spliced into a zero leg.
        self.assertIn("coreRoute.insert(coreRoute.begin(), startPos);", h)

    def test_policy_takes_0x11_only_in_water(self):
        choose = body(POLICY, "inline SwimHandoff ChooseSwimHandoff(SwimHandoffFacts const& f)", "\n    }\n")
        self.assertIn("f.coreType == (kPathTypeNormal | kPathTypeUnderwater)", choose)
        self.assertIn("kPathTypeNotUsingPath", choose)
        self.assertIn("f.swimmableHere", choose)
        self.assertIn("f.endInWater", choose)
        inwater = body(POLICY, "inline bool SwimLineInWater(", "\n    }\n")
        self.assertIn("return SwimLineFirstFailing(", inwater)

    def test_log_stamp_survives_a_clear(self):
        self.assertIn("swimHandoffLogAt = other.swimHandoffLogAt;", LASTMOVE)
        clear = body(LASTMOVE, "void clear()", "\n        }\n")
        self.assertNotIn("swimHandoffLogAt", clear)

    def test_why_mirrors_the_fits_test(self):
        why = body(WORLDPOS, "std::string WorldPosition::SwimLineWhy(", "\n}\n")
        self.assertIn("ai::SwimLineFirstFailing(", why)
        self.assertIn("map->isInLineOfSight(PhasingHandler::GetEmptyPhaseShift(), a.getX(), a.getY(), a.getZ() + 0.5f,\n                b.getX(), b.getY(), b.getZ() + 0.5f, LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing)", why)


# The breath watchdog (BotSwimPolicy.h BreathWatchStep): the trigger is in both engines through the dungeon strategy, the action
# owns the movement while it surfaces, and the run's orders wait rather than sending the bot back down.
BOSS = (ROOT / "forever/src/slice/SliceBossTactics.cpp").read_text()
ORDERS = (ROOT / "forever/src/host/TbOrders.cpp").read_text()
RUNORDERS = (ROOT / "forever/src/host/run/TbRunOrders.cpp").read_text()
FACTORY = (ROOT / "forever/src/slice/SliceAiFactory.cpp").read_text()
ACTCTX = (ROOT / "ai/playerbot/strategy/actions/ActionContext.h").read_text()
TRIGCTX = (ROOT / "ai/playerbot/strategy/triggers/TriggerContext.h").read_text()
TRIGHDR = (ROOT / "ai/playerbot/strategy/triggers/DungeonTriggers.h").read_text()


class BreathWatchWiringTest(unittest.TestCase):
    def test_the_trigger_is_in_both_engines(self):
        combat = body(BOSS, "void DungeonStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)", "\n}\n")
        self.assertIn('new TriggerNode("breath low"', combat)
        self.assertIn('new NextAction("surface for breath", ACTION_EMERGENCY + 5)', combat)
        # The non-combat engine adds the same rows: an idle party is surfaced too.
        noncombat = body(BOSS, "void DungeonStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)", "\n}\n")
        self.assertIn("InitCombatTriggers(triggers);", noncombat)
        # The dungeon strategy is in both factory kits for every bot, so both engines carry the trigger.
        self.assertIn('nonCombatEngine->addStrategy("dungeon");', FACTORY)
        self.assertIn('combatEngine->addStrategy("dungeon");', FACTORY)

    def test_both_keys_are_registered(self):
        self.assertIn('creators["breath low"] = [](PlayerbotAI* ai) { return new BreathWatchTrigger(ai); };', TRIGCTX)
        self.assertIn('creators["surface for breath"] = [](PlayerbotAI* ai) { return new SurfaceForBreathAction(ai); };', ACTCTX)
        self.assertIn("class BreathWatchTrigger : public Trigger", TRIGHDR)
        # The slice build's generated context carries the same two creators.
        SLICE = (ROOT / "forever/src/slice/SliceAiObjectContext.cpp").read_text()
        self.assertIn('creators["breath low"] = [](PlayerbotAI* ai) { return new BreathWatchTrigger(ai); };', SLICE)
        self.assertIn('creators["surface for breath"] = [](PlayerbotAI* ai) { return new SurfaceForBreathAction(ai); };', SLICE)

    def test_the_action_is_the_watchdog(self):
        surface = body(MOVES, "bool ai::SurfaceForBreath(PlayerbotAI* ai, Player* bot)", "\n}\n")
        # The core's under-water state starts the rule, not the deep-water probe (which only gives the surface level to swim to).
        self.assertIn("bool const submerged = bot->IsUnderWater();", surface)
        self.assertIn("if (!deep && !submerged && !lastMove.breathSurfaceSinceMs)", surface)
        self.assertIn("BotSwimPolicy::BreathWatchStep(true, breathLeft, nowMs,", surface)
        self.assertIn("lastMove.breathUnderwaterSinceMs, lastMove.breathSurfaceSinceMs, lastMove.breathRetrySinceMs", surface)
        self.assertIn("getMSTime()", surface)
        self.assertIn("BotSwimPolicy::SurfaceTargetZ(haveLevel, level, bot->GetPositionZ())", surface)
        self.assertIn("BotLiquidRead(bot, lvl, floorZ, hazard)", surface)
        self.assertIn('"TortoiseBots: surface for breath: %s breath %d s"', surface)
        # The rule is gated on the swim knob like the settle (DeepWaterUnder checks it) and clears the state when it is off.
        self.assertIn("if (!bot || !ai::DungeonRunSwimOn(bot->GetMapId()) || !bot->IsAlive()", surface)
        self.assertIn("lastMove.breathSurfaceSinceMs = 0;", surface)
        # A water-breathing bot cannot drown: a disabled timer from the aura is not the unknown countdown.
        self.assertIn("breathLeft < 0 && bot->HasAuraType(SPELL_AURA_WATER_BREATHING)", surface)
        self.assertIn("breathLeft < 0 && bot->HasAuraType(SPELL_AURA_WATER_BREATHING)", BOSS)
        # The action row calls it, is useful in a stay, and the trigger/action share the clock in "last movement".
        header = (ROOT / "ai/playerbot/strategy/actions/MovementActions.h").read_text()
        self.assertIn("bool Execute(Event&) override { return SurfaceForBreath(ai, bot); }", header)
        self.assertIn("bool isUseful() override { return true; }", header)
        self.assertIn("bool ai::SurfacingForBreath(PlayerbotAI* ai)", MOVES)
        surfacing = body(MOVES, "bool ai::SurfacingForBreath(PlayerbotAI* ai)", "\n}\n")
        self.assertIn("if (!lastMove.breathSurfaceSinceMs)\n        return false;", surfacing)
        # The flag's readers drop a surfacing the action can no longer end: the dead engine has no dungeon strategy and a
        # stunned/rooted/feared bot does not run the action, so the queued orders would wait forever.
        self.assertIn("bool const alive = bot && bot->IsAlive();", surfacing)
        self.assertIn("bool const inWater = bot && bot->GetLiquidStatus() != LIQUID_MAP_NO_WATER;", surfacing)
        self.assertIn("BotSwimPolicy::BreathSurfaceStale(alive, inWater, WorldTimer::getMSTime(), lastMove.breathSurfaceSinceMs)", surfacing)
        self.assertIn("lastMove.breathSurfaceSinceMs = 0;", surfacing)
        self.assertIn("return true;", surfacing)
        # The trigger starts the same underwater clock the action reads, so the unknown-timer wait is not doubled.
        self.assertIn("lastMove.breathUnderwaterSinceMs = nowMs ? nowMs : 1;", BOSS)
        self.assertIn("lastMove.breathRetrySinceMs", BOSS)
        # The live run could not tell "never needed" from "needed but never run": a due count rides a bot event row (the action's
        # own line is detail-only), and the action marks each surfacing it starts.
        self.assertIn("++lastMove.breathDueCount;", BOSS)
        self.assertIn('sPlayerbotAIConfig.logEvent(ai, "BreathWatchDue", "breath=" + std::to_string(breathLeft) + "ms",', BOSS)
        self.assertIn('"due=" + std::to_string(lastMove.breathDueCount)', BOSS)
        self.assertIn('sPlayerbotAIConfig.logEvent(ai, "BreathWatchSurface", "surface",', surface)
        self.assertIn("uint32 breathDueCount = 0;", LASTMOVE)
        self.assertIn("breathDueCount = other.breathDueCount;", LASTMOVE)
        # Holds never keep it under: passive, freeze and seek multipliers let the watchdog's action through.
        self.assertIn('allowedActions.push_back("surface for breath");',
                      (ROOT / "ai/playerbot/strategy/PassiveMultiplier.cpp").read_text())
        hold = body(BOSS, "float BossTacticsFreezeMultiplier::GetValue(Action* action)", "\n}\n")
        self.assertIn('action->getName() == "surface for breath"', hold)
        seek = body(BOSS, "float BossTacticsSeekHoldMultiplier::GetValue(Action* action)", "\n}\n")
        self.assertIn('action->getName() == "surface for breath"', seek)

    def test_the_lead_move_loads_the_tiles_it_judges(self):
        # The run's first Blackfathom Deeps point (-323.85 193.84 -64.68) lies in a cave pool about 200 yd from the instance
        # entrance, in navmesh tiles nothing had loaded yet: the judge's raw PathGenerator found no end polygon and refused the
        # move as unreachable, while the mover's own path step (WorldPosition::getPathStepFrom) loads the tiles between its spot
        # and the goal before it queries. The judge loads the same tiles, before its query.
        check = body(RUNORDERS, "MoveCheck CheckLeadMove(Player* mover, MovePoint point, bool fromRun, bool gather, bool wade, bool swim,", "\n}\n")
        self.assertIn("WorldPosition const startPos(mover->GetMapId(), ox, oy, oz);", check)
        self.assertIn("WorldPosition const goalPos(mover->GetMapId(), point.x, point.y, point.z);", check)
        self.assertIn("startPos.loadMapAndVMaps(goalPos, mover->GetInstanceId());", check)
        self.assertLess(check.index("loadMapAndVMaps"), check.index("PathGenerator path(mover)"))
        self.assertIn('#include "playerbot/WorldPosition.h"', RUNORDERS)

    def test_the_run_waits_while_surfacing(self):
        # The queue is held, not popped-with-ok: the order stays pending and is executed after the surfacing ends.
        empty = ORDERS.index("if (rec->second.queue.empty())\n        return;")
        hold = ORDERS.index("if (ai::SurfacingForBreath(ai))")
        run = ORDERS.index("while (!rec->second.queue.empty())")
        self.assertLess(empty, hold)
        self.assertLess(hold, run)
        block = ORDERS[hold:run]
        self.assertIn("for (Order& pending : rec->second.queue)", block)
        self.assertIn("pending.queuedAt = now;", block)
        self.assertNotIn("MovementWaitsForBreath", ORDERS)
        # The run's own pending age is refreshed too: a held order is not called failed while a member surfaces.
        self.assertIn("ai::SurfacingForBreath(memberAi)", RUNORDERS)
        self.assertIn("if (surfacing(slot.bot))", RUNORDERS)
        self.assertIn("it->queuedMs = nowMs;", RUNORDERS)

    def test_the_state_survives_a_move_clear(self):
        self.assertIn("breathSurfaceSinceMs = other.breathSurfaceSinceMs;", LASTMOVE)
        self.assertIn("breathUnderwaterSinceMs = other.breathUnderwaterSinceMs;", LASTMOVE)
        clear = body(LASTMOVE, "void clear()", "\n        }\n")
        self.assertNotIn("breathSurfaceSinceMs", clear)
        self.assertNotIn("breathUnderwaterSinceMs", clear)


if __name__ == "__main__":
    unittest.main()
