#!/usr/bin/env python3
"""Wiring pins for S3 (throws, falls and forced speed).

The decision is pure (forever/src/host/TbThrownPure.h, tested by test_thrown.cpp); the host watcher watches every
bot's EFFECT_MOTION spline, the engine's NoteThrown keeps IsJumping up, and the landing goes through the core's
own fall code. Run:
  python3 -m unittest forever/tools/test_kb_wiring.py
  python3 forever/tools/test_kb_wiring.py --mutate   # must FAIL (exit non-zero)
"""
import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
PURE = (ROOT / "forever/src/host/TbThrownPure.h").read_text()
THROWN = (ROOT / "forever/src/host/TbThrown.cpp").read_text()
THROWN_H = (ROOT / "forever/src/host/TbThrown.h").read_text()
KB_COMPAT = (ROOT / "forever/src/host/TbThrown.cpp").read_text()
UNPORTED_COMPAT = (ROOT / "forever/src/host/TbUnported.h").read_text()
BRAIN = (ROOT / "forever/src/host/TbEngineBrain.cpp").read_text()
BRAIN_H = (ROOT / "forever/src/host/TbEngineBrain.h").read_text()
RUN_TASKS = (ROOT / "forever/src/host/run/TbRunTasks.cpp").read_text()
MGR = (ROOT / "forever/src/TbBotMgr.cpp").read_text()
SCRIPTS = (ROOT / "forever/src/TbScripts.cpp").read_text()
PARTY_STATE = (ROOT / "forever/src/host/TbPartyState.cpp").read_text()
AI_H = (ROOT / "ai/playerbot/PlayerbotAI.h").read_text()
FEATURES = (ROOT / "ai/playerbot/UnportedFeatures.h").read_text()
UNPORTED = (ROOT / "forever/docs/UNPORTED.md").read_text()
COMMANDS = (ROOT / "forever/docs/TB-COMMANDS.md").read_text()
LIST = (ROOT / "forever/SLICE-KB.txt").read_text()
PURE_TEST = (ROOT / "forever/tools/test_thrown.cpp").read_text()
WORLD_POS = (ROOT / "ai/playerbot/WorldPosition.cpp").read_text()

WATCHER_CALL = "kb::Update(me, bot.brain.get());"
MASTER_AWAY_GATE = "if (!UpdateMasterAway(bot, diff))"   # the gate became a block so it can publish its work
ENGINE_DEADLINE = "if (kb::RaisesDeadline(pai->GetJumpTime(), jumpUntilMs))"


def check_pure(pure):
    for needle in ("enum class Kind", "Start", "Flying", "Land", "struct State", "jumpUntilMs",
                   "Step Observe(State& state, Sample const& s, InWater&& inWater)",
                   "struct Sample", "bool chargesFall", "constexpr float kLandingToleranceYd = 5.0f;"):
        if needle not in pure:
            raise AssertionError("TbThrownPure.h misses " + needle)
    if "return currentMs == 0 || int32_t(wantedMs - currentMs) > 0;" not in pure:
        raise AssertionError("the jump deadline ignores the unset (0) case or the uint32 wrap")
    if "if (RaisesDeadline(state.jumpUntilMs, until))" not in pure:
        raise AssertionError("a refresh can lower the jump deadline")
    if "state.jumpUntilMs = until;" not in pure:
        raise AssertionError("a start does not set the jump deadline")
    if "bool const flyingNow = s.effectMotion && !s.splineDone;" not in pure:
        raise AssertionError("the flight test is not generator and spline")
    if "state.mapId = s.mapId;" not in pure:
        raise AssertionError("the flight's map is not remembered for the landing check")
    if "bool const whereTheFlightWas = s.mapId == state.mapId && s.instanceId == state.instanceId &&" not in pure:
        raise AssertionError("a landing on another map/instance is charged")
    if "dx * dx + dy * dy <= kLandingToleranceYd * kLandingToleranceYd" not in pure:
        raise AssertionError("a landing far from the flight's spot is charged")
    if "step.chargesFall = whereTheFlightWas && !inWater();" not in pure:
        raise AssertionError("a landing in water is charged")
    if "if (state.flying && !state.landed)" not in pure:
        raise AssertionError("a landing needs a start and is reported once")


def check_watcher(thrown, compat):
    if "GetCurrentMovementGeneratorType() == EFFECT_MOTION_TYPE" not in thrown:
        raise AssertionError("TbThrown.cpp does not watch EFFECT_MOTION")
    if "bot->movespline->Finalized()" not in thrown or "bot->movespline->timeRemaining()" not in thrown:
        raise AssertionError("TbThrown.cpp does not read the spline")
    if "Observe(record.flight, sample," not in thrown:
        raise AssertionError("TbThrown.cpp does not use the pure decision")
    if "[bot] { return InWaterAt(bot); }" not in thrown:
        raise AssertionError("the landing does not ask the core's liquid read")
    if "GetLiquidStatus" not in thrown or "LIQUID_MAP_IN_WATER | LIQUID_MAP_UNDER_WATER" not in thrown:
        raise AssertionError("InWaterAt is not the core's liquid read")
    if "engine::NoteThrown(brain, step.jumpUntilMs, true)" not in thrown:
        raise AssertionError("a start is not handed to the engine")
    if "record.falldmg = step.chargesFall && !noCharge ? ChargeFall(bot, step.apexZ) : 0;" not in thrown:
        raise AssertionError("a landing is charged without the flight's own-start rule")
    if "record.falldmg" not in thrown or "++record.thrown" not in thrown:
        raise AssertionError("the state counters are not kept")
    # The core reads its own position and last-fall z; both must be put where its handler leaves them, in this order.
    for needle in ("bot->m_movementInfo.pos.Relocate(", "bot->SetFallInformation(0, apexZ);", "bot->HandleFall();",
                   "bot->SetFallInformation(0, bot->GetPositionZ());"):
        if needle not in compat:
            raise AssertionError("TbThrown.cpp misses " + needle)
    if compat.index("Relocate(") > compat.index("HandleFall()"):
        raise AssertionError("m_movementInfo.pos is relocated after the fall is calculated")
    if compat.index("SetFallInformation(0, apexZ)") > compat.index("HandleFall()"):
        raise AssertionError("the apex is set after the fall is calculated")


def check_ground(pure, thrown, brain, brain_h):
    """#1027: a knockback landing in the air over a drop is grounded by a real fall, never chained, bots only."""
    if "if (landZ - floorZ <= kGroundAboveYd) { out.why = Ground::OnFloor; return out; }" not in pure:
        raise AssertionError("the drop test is not 'more than kGroundAboveYd above the floor'")
    if "constexpr float kGroundAboveYd = 3.0f;" not in pure:
        raise AssertionError("the grounding threshold is not ~3 yd")
    if "ai::TeleportLandingPolicy::TeleportLandingZ(landZ, f.probeFound, f.probeZ, mapForPolicy, jumpHeightLimit)" not in pure:
        raise AssertionError("the floor is not the teleport landing's rule (probe, map floor, jump limit)")
    for guard in ("if (l.fromGroundFall)", "if (!l.ownLanding)", "if (l.inWater)", "if (l.onTransport)", "if (l.onTaxi)",
                  "if (!l.alive)", "if (!l.instanceMap)", "hazardAt(out.groundZ)"):
        if guard not in pure:
            raise AssertionError("DecideGround misses the guard " + guard)
    for needle in ("inline bool OnTheFallsPath(", "inline bool FallRanUnseen(", "OpenWorld,", "constexpr float kSupportRangeYd = 0.5f;", "constexpr float kSupportDepthYd = 1.5f;",
                   "bool const polyUnder = polyFound && polyDxyYd <= kSupportRangeYd", "bool const collisionUnder = collisionFound &&",
                   "return (d < 0.0f ? -d : d) <= kFallArrivedYd;", "(f.probeFound ? f.probeZ : landZ)", "bool const mapUsable = f.mapFloorFound && f.mapFloorNav;", "if (f.supportNearFeet) {",
                   "out.intoWater = true;", "if (f.liquidDamaging) { out.why = Ground::Hazard; return out; }"):
        if needle not in pure:
            raise AssertionError("FloorFor misses " + needle)
    if pure.index("if (!l.alive)") > pure.index("Floors const f = readFloors();"):
        raise AssertionError("a terrain read is taken before the cheap guards")
    land = thrown[thrown.index("case Kind::Land:"):thrown.index("case Kind::None:")]
    if "DecideNow(bot, step.chargesFall, interrupted ? false : record.groundFall)" not in land:
        raise AssertionError("the land path does not ask DecideGround")
    if land.index("DecideNow(bot,") > land.index("record.falldmg = step.chargesFall && !noCharge ? ChargeFall("):
        raise AssertionError("the landing is charged before the grounding decision")
    now_fn = thrown[thrown.index("kb::GroundStep DecideNow("):thrown.index("// Queue the fall from where")]
    for needle in ("landing.instanceMap = bot->GetMap() && bot->GetMap()->IsDungeon();", "landing.ownLanding = ownLanding;", "landing.fromGroundFall = fromGroundFall;",
                   "landing.onTransport = bot->GetTransport() != nullptr;", "landing.onTaxi = bot->IsInFlight();",
                   "kb::DecideGround(landing,"):
        if needle not in now_fn:
            raise AssertionError("DecideNow misses " + needle)
    for needle in ("bool const interrupted = record.groundFall && step.chargesFall && !kb::FallArrived(step.landZ, record.groundFloorZ);",
                   "bool const retry = interrupted && record.groundRetries < 1;", "bool const snap = interrupted && !retry;",
                   "DecideNow(bot, step.chargesFall, interrupted ? false : record.groundFall)",
                   "if (ground.why == kb::Ground::Drop && snap)", "record.groundRetries = retry ? record.groundRetries + 1 : 0;",
                   "QueueFall(bot, ground.groundZ);", "record.groundIntoWater = ground.intoWater;", "record.groundPending = true;", "thrown: grounded {} from z {:.1f} to z {:.1f}",
                   "record.groundFall = true;", "record.groundFall = false;"):
        if needle not in land:
            raise AssertionError("the land path misses " + needle)
    floors_fn = thrown[thrown.index("bool SupportedUnder(Player* bot, float z)"):thrown.index("kb::GroundStep DecideNow(")]
    if "engine::NavFloorUnder(bot, floors.probeZ)" not in floors_fn:
        raise AssertionError("the floors are not the map height and the navmesh probe")
    for needle in ("floors.mapFloorNav = engine::NavPolyAround(bot, mapZ, kb::kFloorNavRangeYd,",
                   "floors.supportNearFeet = SupportedUnder(bot, z);",
                   "return kb::IsSupported(polyNear, polyDxy, polyZ, underZ > INVALID_HEIGHT, underZ, z);",
                   "bot->GetMapHeight(x, y, z, true, kb::kSupportDepthYd)", "kb::kSupportRangeYd,", "floors.liquidLevel = data.level;", "floors.liquidDamaging ="):
        if needle not in floors_fn:
            raise AssertionError("ReadFloors misses " + needle)
    if "MAX_FALL_DISTANCE" not in thrown:
        raise AssertionError("the map floor search is not unbounded below the feet")
    if "MAP_LIQUID" in thrown or "map_liquidHeaderTypeFlags::Magma" not in thrown or "map_liquidHeaderTypeFlags::Slime" not in thrown:
        raise AssertionError("the hazard check does not read magma and slime")
    queue = thrown[thrown.index("void QueueFall("):thrown.index("void SnapToFloor(")]
    for needle in ("LaunchMoveSpline(", "init.SetFall();", "MOTION_PRIORITY_HIGHEST"):
        if needle not in queue:
            raise AssertionError("QueueFall misses " + needle)
    # LaunchMoveSpline only queues the generator (it initializes at the next motion update): the snap is a timed fallback, never an
    # immediate check of the old spline.
    if "Finalized()" in queue or "UpdatePosition" in queue:
        raise AssertionError("QueueFall judges the queued fall at once")
    snap = thrown[thrown.index("void SnapToFloor("):thrown.index("void CompleteSnap(")]
    if "bot->GetMotionMaster()->Clear();" not in snap or "bot->TeleportTo(" not in snap or "UpdatePosition" in snap:
        raise AssertionError("the snap is not the core's near teleport (clients see it) with the queued fall dropped")
    done = thrown[thrown.index("void CompleteSnap("):thrown.index("Player* BotByName(")]
    if "ChargeFall(bot, record.snapApexZ)" not in done or "record.snapNoCharge" not in done:
        raise AssertionError("the snap is not charged once, at its landing, and never into water")
    if "record.groundPending && step.kind != Kind::Start && int32(sample.nowMs - record.groundLaunchMs) > kGroundStartWaitMs" not in thrown:
        raise AssertionError("a fall that never starts is not replaced by a snap after a wait")
    late = thrown[thrown.index("record.groundPending && step.kind"):]
    if ("sample.mapId == record.groundMapId" not in late or "bot->IsAlive()" not in late or
            "std::abs(sample.z - record.groundFromZ) <= kSnapZToleranceYd" not in late or "DecideNow(bot, true, false)" not in late):
        raise AssertionError("the snap moves a bot that was teleported, summoned or killed meanwhile, or uses the old floor")
    start = thrown[thrown.index("case Kind::Start:"):thrown.index("case Kind::Flying:")]
    if "if (record.groundFall && fallSpline)" not in start or "std::max(record.flight.apexZ, record.groundApexZ)" not in start:
        raise AssertionError("the grounding fall does not count from the knockback's apex, or a replacing knockback is taken for it")
    if "bool const fallSpline = !sample.splineDone && bot->movespline->isFalling();" not in thrown:
        raise AssertionError("the grounding fall is not told from a knockback by its falling spline")
    update = thrown[thrown.index("void Update(Player* bot"):]
    if ("!kb::OnTheFallsPath(sample.x, sample.y, sample.z, record.groundX, record.groundY, record.groundFromZ, record.groundFloorZ," not in update or
            "record.flight = State();" not in update):
        raise AssertionError("a move during the fall (a vertical teleport) is taken for the fall's own landing")
    if update.index("kb::OnTheFallsPath(") > update.index("Observe(record.flight, sample,"):
        raise AssertionError("the teleport check runs after the watcher has seen the move")
    if "kb::FallRanUnseen(sample.z, record.groundFloorZ, record.groundFromZ)" not in update or "ChargeFall(bot, record.groundApexZ)" not in update:
        raise AssertionError("a fall that ran between two turns loses its damage")
    flying = thrown[thrown.index("case Kind::Flying:"):thrown.index("case Kind::Land:")]
    if "RestartFlightKeepingApex(record.flight, sample);" not in flying:
        raise AssertionError("a replacing knockback in the air resets the interrupted apex")
    if "record.groundFall && !record.groundPending && !fallSpline" not in flying:
        raise AssertionError("a knockback during the fall is still taken for the grounding fall")
    # #1062: a teleport is never taken for the grounding fall, and a re-throw carries the interrupted height.
    drop = thrown[thrown.index("if (record.groundFall || record.groundPending)"):]
    drop = drop[:drop.index("Step const step = Observe(")]
    for needle in ("if (bot->IsBeingTeleported())", "record.groundTeleportSeen = true;",
                   "bool const fellTooFast = kb::FasterThanAFall(record.groundFromZ, sample.z, sample.nowMs - record.groundLaunchMs);",
                   "bool const teleported = record.groundTeleportSeen || bot->IsBeingTeleported();",
                   "if (moved || teleported || fellTooFast)", "kb::RethrowCarriesApex(sameInstance, teleported, flyingNow, fallSpline)",
                   "record.carryApexZ = std::max(record.groundApexZ, record.flight.apexZ);",
                   "was teleported during its grounding fall"):
        if needle not in drop:
            raise AssertionError("the grounding drop misses " + needle)
    if ("float const interruptedApex = record.carryApex ? record.carryApexZ : record.groundApexZ;" not in start or
            "record.flight.apexZ = std::max(record.flight.apexZ, interruptedApex);" not in start):
        raise AssertionError("a re-throw start does not take the interrupted apex")
    if "record.carryApexZ > 0.0f" in start or "carryApexZ = 0.0f" in start:
        raise AssertionError("the carried apex uses a zero sentinel: an apex at or below 0 is real")
    if "record.carryApex = true;" not in drop:
        raise AssertionError("the grounding drop does not set the carried apex")
    if "if (landZ - f.liquidLevel > jumpHeightLimit)" not in pure:
        raise AssertionError("deep water over an unmeshed bed is not bounded by the jump limit")
    if "inline void RestartFlightKeepingApex(State& state, Sample const& s)" not in pure:
        raise AssertionError("the in-air replacement restart does not keep the apex")
    note = thrown[thrown.index("void NoteTeleport(ObjectGuid guid)"):]
    note = note[:note.index("\n}\n")]
    if "if (record.groundFall || record.groundPending)" not in note or "record.groundTeleportSeen = true;" not in note:
        raise AssertionError("NoteTeleport flags a bot that is not in a grounding fall")
    if "out.groundZ = f.liquidLevel - kWaterStopDepthYd > f.mapFloorZ ? f.liquidLevel - kWaterStopDepthYd : f.mapFloorZ;" not in pure:
        raise AssertionError("water over an unmeshed bed is not the surface minus the swim depth")
    if ("bool NavFloorUnder(Player* bot, float& z);" not in brain_h or "float JumpHeightLimit();" not in brain_h or
            "bool NavPolyAround(Player* bot, float z, float rangeYd, float heightYd, float& polyZ, float& polyDxyYd);" not in brain_h):
        raise AssertionError("TbEngineBrain.h does not declare the floor probe")
    if "bool NavFloorUnder(Player*, float&) { return false; }" not in brain or "bool NavPolyAround(Player*, float, float, float, float&, float&) { return false; }" not in brain:
        raise AssertionError("the OFF build has no NavFloorUnder stub")
    probe = brain[brain.index("bool NavFloorUnder(Player* bot, float& z)\n{"):]
    probe = probe[:probe.index("\n}\n")]
    if "kNavFloorXyToleranceYd = 0.25f" not in brain or "kNavFloorXyToleranceYd" not in probe or "feet.getX() - bot->GetPositionX()" not in probe:
        raise AssertionError("NavFloorUnder takes a polygon beside the bot's own x/y")
    if "kFeetProbeDepth" not in probe or "ClosestCorrectPoint(" not in probe or "std::min(feet.getZ(), bot->GetPositionZ())" not in probe:
        raise AssertionError("NavFloorUnder is not the jump landing's feet probe")


def check_spent_fall(pure, thrown):
    """A finished fall spline still reads Falling and blocks every move: the watcher retires it with the core's forced stop, but
    only on ground of the bot's own (a collision floor right under it) or in water — always checked after a relocation — and a
    stranded bot is probed once a second."""
    if "inline bool SpentFallBlocksMove(bool splineDone, bool splineFalling, bool groundPending, bool snapPending)" not in pure:
        raise AssertionError("TbThrownPure.h misses the spent-fall decision")
    if "return splineDone && splineFalling && !groundPending && !snapPending;" not in pure:
        raise AssertionError("a spent fall is retired while the grounding fall or the snap is still pending")
    if "constexpr float kReleaseGroundYd = 2.0f;" not in pure:
        raise AssertionError("the release ground is not 2 yd under the feet")
    if "constexpr float kGroundAboveFeetYd = 0.5f;" not in pure:
        raise AssertionError("the release ground has no above-the-feet bound")
    if "inline bool GroundUnderFeet(bool collisionFound, float collisionZ, float feetZ)" not in pure:
        raise AssertionError("TbThrownPure.h misses the ground-under-the-feet decision")
    if "return collisionFound && collisionZ <= feetZ + kGroundAboveFeetYd && collisionZ >= feetZ - kReleaseGroundYd;" not in pure:
        raise AssertionError("a ceiling above the feet, a deep floor, or no floor at the bot's x/y counts as ground under it")
    if "inline bool SpentFallReleased(int32_t remainingMs, bool groundUnder, bool inWater, bool relocated)" not in pure:
        raise AssertionError("TbThrownPure.h misses the spent-fall release decision")
    if "return groundUnder || inWater || (remainingMs <= 0 && !relocated);" not in pure:
        raise AssertionError("an expired spline after a relocation is released without the ground check")
    if "constexpr float kRelocationYd = 30.0f;" not in pure:
        raise AssertionError("the relocation distance is not 30 yd")
    if ("inline bool Relocated(bool seen, uint32_t fromMapId, float fromX, float fromY, float fromZ, uint32_t mapId, float x, "
            "float y, float z)" not in pure):
        raise AssertionError("TbThrownPure.h misses the relocation decision")
    if "if (!seen || mapId != fromMapId)" not in pure or "return dx * dx + dy * dy + dz * dz > kRelocationYd * kRelocationYd;" not in pure:
        raise AssertionError("a relocation is not another map, a 3D move over 30 yd, or a spline never seen running")
    if ("inline bool ReleaseProbeDue(uint32_t nowMs, uint32_t lastMs)" not in pure or
            "int32_t(nowMs - lastMs) >= int32_t(kReleaseProbeMs)" not in pure):
        raise AssertionError("a stranded bot is probed without the wrap-safe once-a-second throttle")
    helper = thrown[thrown.index("bool GroundBelowFeet(Player* bot)"):]
    helper = helper[:helper.index("\n}\n")]
    if "bot->GetMapHeight(bot->GetPositionX(), bot->GetPositionY(), z - Z_OFFSET_FIND_HEIGHT, true, kb::kReleaseGroundYd)" not in helper:
        raise AssertionError("the release ground is not the map height from the feet at the bot's own x/y (a deck above it would hit)")
    if "kb::GroundUnderFeet(underZ > INVALID_HEIGHT, underZ, z)" not in helper:
        raise AssertionError("the release ground is not the collision floor under the feet")
    update = thrown[thrown.index("void Update(Player* bot"):]
    call = ("kb::SpentFallBlocksMove(bot->movespline->Finalized(), bot->movespline->isFalling(), record.groundPending, "
            "record.snapPending)")
    if call not in update:
        raise AssertionError("the watcher does not retire a finished fall spline")
    if "if (bot->movespline && bot->IsAlive() && !bot->IsBeingTeleported() &&" not in update:
        raise AssertionError("the spent fall is retired on a dead or teleporting bot, or with no spline")
    retired = update[update.index(call):]
    if "bot->StopMoving(true);" in retired:
        raise AssertionError("the spent fall stop replays an interrupted spline's position (UpdateSplinePosition)")
    tracked_at = "    if (!sample.splineDone)\n    {"
    if tracked_at not in update:
        raise AssertionError("the spot the spline was last seen running is not recorded")
    taken = update[update.index(tracked_at):]
    taken = taken[:taken.index("\n    }\n")]
    for needle in ("record.splineSeen = true;", "record.splineMapId = sample.mapId;", "record.splineX = sample.x;",
                   "record.splineY = sample.y;", "record.splineZ = sample.z;"):
        if needle not in taken:
            raise AssertionError("the spot the spline was last seen running is not recorded: " + needle)
    block = update[update.index("if (bot->movespline && bot->IsAlive() && !bot->IsBeingTeleported() &&"):]
    block = re.sub(r"/\*.*?\*/", "", block, flags=re.S)
    block = re.sub(r"//[^\n]*", "", block)
    open_at = block.index("{")
    depth = 0
    close_at = -1
    for index in range(open_at, len(block)):
        if block[index] == "{":
            depth += 1
        elif block[index] == "}":
            depth -= 1
            if depth == 0:
                close_at = index
                break
    if close_at < 0:
        raise AssertionError("the spent-fall block is not closed")
    code = block[:close_at + 1]
    if "SupportedUnder(bot" in code:
        raise AssertionError("a navmesh polygon beside the bot releases the spent fall (a ledge's lip)")
    if "int32 const remaining = bot->movespline->timeRemaining();" not in code:
        raise AssertionError("the spent fall is retired without its spline's remaining time")
    if "ground = GroundBelowFeet(bot);" not in code or "water = !ground && InWaterAt(bot);" not in code:
        raise AssertionError("the spent fall is released without the ground right under the bot or the liquid at its feet")
    if "if (kb::ReleaseProbeDue(sample.nowMs, record.releaseProbeMs))" not in code:
        raise AssertionError("a stranded bot is probed on every visit (no once-a-second check)")
    if "remaining > 0 &&" in code:
        raise AssertionError("the ground check is skipped on an expired spline (a teleport leaves its elapsed time untouched)")
    if "record.releaseProbeMs = sample.nowMs;" not in code:
        raise AssertionError("the release probe is not timestamped")
    relocation = ("kb::Relocated(record.splineSeen, record.splineMapId, record.splineX, record.splineY, record.splineZ,\n"
                  "            sample.mapId, sample.x, sample.y, sample.z)")
    if "bool const relocated = " + relocation + ";" not in code:
        raise AssertionError("the spent-fall release does not ask whether the bot was relocated")
    released = "if (kb::SpentFallReleased(remaining, ground, water, relocated))"
    if released not in code:
        raise AssertionError("the release ignores the remaining time, the ground, the water or the relocation")
    stop = "Movement::MoveSplineInit init(bot);\n            init.Stop(true);"
    if stop not in code:
        raise AssertionError("the spent fall spline is not retired with the core's forced stop (executable lines)")
    guard_at = code.index(released)
    open_at = code.index("{", guard_at)
    depth = 0
    close_at = -1
    for index in range(open_at, len(code)):
        if code[index] == "{":
            depth += 1
        elif code[index] == "}":
            depth -= 1
            if depth == 0:
                close_at = index
                break
    if close_at < 0 or not open_at < code.index(stop) < close_at:
        raise AssertionError("the forced stop is not inside the positive release branch")
    if "record.snapPending))\n" not in code:
        raise AssertionError("the retirement condition is not exactly the spent-fall predicate")
    if any(line.strip().startswith("return") for line in code.splitlines()):
        raise AssertionError("the forced stop is unreachable behind an early return")
    for line in code.splitlines():
        if line.strip().startswith("#") or line.strip().startswith("if (false"):
            raise AssertionError("the spent fall stop is behind a preprocessor or a false guard")
    snap_at = update.index("record.groundPending && step.kind != Kind::Start && int32(sample.nowMs - record.groundLaunchMs) > kGroundStartWaitMs")
    if update.index(call) < snap_at:
        raise AssertionError("the spent fall is retired before the grounding fall and the snap are given their chance")


def check_world_position(world):
    """#1062: ClosestCorrectPoint refuses before copying newPoint (findNearestPoly leaves it uninitialized on failure)."""
    body = world[world.index("bool WorldPosition::ClosestCorrectPoint("):]
    body = body[:body.index("\n}\n")]
    guard = "if (!dtStatusSucceed(dtResult) || polyRef == INVALID_POLYREF)"
    if guard not in body:
        raise AssertionError("ClosestCorrectPoint has no early refusal")
    if body.index(guard) > body.index("y = newPoint[0];"):
        raise AssertionError("ClosestCorrectPoint copies an uninitialized point before it refuses")
    if "return true;" not in body:
        raise AssertionError("ClosestCorrectPoint no longer reports success")


def check_engine(brain, ai_h, brain_h):
    stub = brain[brain.index("#else   // not built with the slice"):]
    if "void NoteThrown(Brain*, uint32, bool) {}" not in stub:
        raise AssertionError("the OFF build has no NoteThrown stub")
    if "bool InFlight(Brain*) { return false; }" not in stub:
        raise AssertionError("the OFF build has no InFlight stub")
    if "bool InFlight(Brain* brain);" not in brain_h:
        raise AssertionError("TbEngineBrain.h does not declare InFlight")
    body = brain[brain.index("void NoteThrown(Brain* brain"):]
    body = body[:body.index("\n}\n")]
    if "pai->InterruptSpell(false, \"knockback\")" not in body or "pai->ResetJumpDestination()" not in body:
        raise AssertionError("a start does not stop the cast and the old jump target")
    if ENGINE_DEADLINE not in body:
        raise AssertionError("the jump deadline ignores the unset (0) case or the uint32 wrap")
    if "int32(jumpUntilMs - pai->GetJumpTime())" in body:
        raise AssertionError("the jump deadline is compared the wrap-unsafe way")
    if "pai->SetJumpTime(jumpUntilMs);" not in body:
        raise AssertionError("the jump deadline is not set")
    if "bool InFlight(Brain* brain)\n{\n    return Usable(brain) && brain->ai->IsJumping();\n}" not in brain:
        raise AssertionError("InFlight is not the engine's jump time")
    if "uint32 GetJumpTime() const { return jumpTime; }" not in ai_h:
        raise AssertionError("PlayerbotAI.h has no jump-time getter")
    if "void NoteThrown(Brain* brain, uint32 jumpUntilMs, bool start);" not in brain_h:
        raise AssertionError("TbEngineBrain.h does not declare NoteThrown")
    # A rebind must not cut a flight.
    bind = brain[brain.index("void BindMaster(Brain* brain"):]
    bind = bind[:bind.index("\n}\n")]
    if "if (!brain->ai->IsJumping())" not in bind or "brain->ai->StopMoving();" not in bind:
        raise AssertionError("BindMaster stops a bot in flight")


def check_wiring(mgr, scripts, party_state, unported_compat, run_tasks):
    if WATCHER_CALL not in mgr:
        raise AssertionError("BotMgr::Update does not run the watcher for every bot")
    # #1062: the watcher is skipped while a bot is teleporting, so the session's ack hook is where a teleport is seen.
    hook = mgr[mgr.index("SetTeleportAckHook("):]
    hook = hook[:hook.index("});")]
    if "kb::NoteTeleport(characterGuid);" not in hook:
        raise AssertionError("the session teleport ack does not tell the grounding watcher")
    if "kb::NoteTeleport(characterGuid);" not in mgr:
        raise AssertionError("the teleport ack note is not wired")
    watcher_at = mgr.find(WATCHER_CALL)
    away_at = mgr.find(MASTER_AWAY_GATE)
    if watcher_at < 0 or away_at < 0 or watcher_at > away_at:
        raise AssertionError("the watcher runs only after the master-away gate")
    # Every host stop holds for a flight: Unit::StopMoving and MotionMaster::Clear cut the spline.
    lines = mgr.splitlines()
    for index, line in enumerate(lines):
        if "StopMoving();" not in line:
            continue
        window = "\n".join(lines[max(0, index - 8):index + 1])
        if "engine::InFlight(bot.brain.get())" not in window:
            raise AssertionError("BotMgr stops a bot in flight: " + line.strip())
    if "if (moving && !ai->IsJumping())" not in run_tasks:
        raise AssertionError("HoldForAct stops a bot in flight")
    if "kb::Forget(leaving);" not in mgr:
        raise AssertionError("BotMgr::OnPlayerLogout does not drop the state")
    if '{ "knock",  TortoiseBots::kb::HandleKnock' not in scripts:
        raise AssertionError(".tb knock is not registered")
    if '{ "speed",  TortoiseBots::kb::HandleSpeed' not in scripts:
        raise AssertionError(".tb speed is not registered")
    if "kb::AppendThrownState(rec, bot);" not in party_state:
        raise AssertionError(".tb state does not print the thrown keys")
    if "inline void SetFallInformationCompat(Player* player, float z) { player->SetFallInformation(0, z); }" not in unported_compat:
        raise AssertionError("SetFallInformationCompat is still a no-op on ForeverCore")


def check_rows(features, unported, commands, listing):
    # The legacy 1.12 speed and knock-back cases stay in PlayerbotAIPackets.cpp for the Turtle build, but ForeverCore
    # acks its own speed changes and flies a bot server-side, so neither is an unported feature any more.
    for gone in ("X(IncomingSpeedChange,", "X(IncomingKnockBack,"):
        if gone in features:
            raise AssertionError("the legacy packet row is back in UnportedFeatures.h: " + gone)
    for row in ("| incoming: forced speed change |", "| incoming: knock back |"):
        if row in unported:
            raise AssertionError("UNPORTED.md still has the row " + row)
    if ".tb knock <bot> <speedXY> <speedZ>" not in commands or ".tb speed <bot> run|walk|swim <rate>" not in commands:
        raise AssertionError("TB-COMMANDS does not document the two commands")
    for key in ("thrown=", "falldmg=", "runrate="):
        if key not in commands:
            raise AssertionError("TB-COMMANDS does not document " + key)
    w1 = (ROOT / "forever/SLICE-W1.txt").read_text()
    if not listing.startswith(w1.splitlines()[0] + "\n") and not listing.startswith("#"):
        raise AssertionError("SLICE-KB.txt is not built on SLICE-W1.txt")
    if "forever/src/host/TbThrownPure.h" not in listing:
        raise AssertionError("SLICE-KB.txt misses the round's files")


def mutation_proofs():
    """Each (name, callable) must raise AssertionError on the mutated text: the pin is what keeps the fix in."""
    moved = MGR.replace("        " + WATCHER_CALL + "\n", "", 1)
    moved = moved.replace(
        "        if (!me || !me->IsInWorld() || me->IsBeingTeleported())\n            continue;\n",
        "        if (!me || !me->IsInWorld() || me->IsBeingTeleported())\n            continue;\n        " + WATCHER_CALL + "\n", 1)
    return [
        ("engine deadline compare", lambda: check_engine(
            BRAIN.replace(ENGINE_DEADLINE, "if (int32(jumpUntilMs - pai->GetJumpTime()) > 0)"), AI_H, BRAIN_H)),
        ("pure deadline zero clause", lambda: check_pure(PURE.replace("currentMs == 0 || ", ""))),
        ("pure water rule", lambda: check_pure(PURE.replace("whereTheFlightWas && !inWater()", "whereTheFlightWas && true"))),
        ("pure landing distance", lambda: check_pure(PURE.replace(
            "dx * dx + dy * dy <= kLandingToleranceYd * kLandingToleranceYd", "true"))),
        ("watcher charge rule", lambda: check_watcher(
            THROWN.replace("step.chargesFall && !noCharge ? ChargeFall(bot, step.apexZ) : 0",
                           "ChargeFall(bot, step.apexZ)"), KB_COMPAT)),
        ("ground: threshold", lambda: check_ground(
            PURE.replace("if (landZ - floorZ <= kGroundAboveYd)", "if (landZ - floorZ <= 0.0f)"), THROWN, BRAIN, BRAIN_H)),
        ("ground: not asked at the land", lambda: check_ground(
            PURE, THROWN.replace("DecideNow(bot, step.chargesFall, interrupted ? false : record.groundFall)", "DecideNow(bot, true, false)"), BRAIN, BRAIN_H)),
        ("ground: chain guard", lambda: check_ground(
            PURE, THROWN.replace("landing.fromGroundFall = fromGroundFall;", ""), BRAIN, BRAIN_H)),
        ("ground: hazard guard", lambda: check_ground(
            PURE.replace("hazardAt(out.groundZ)", "false"), THROWN, BRAIN, BRAIN_H)),
        ("ground: transport guard", lambda: check_ground(
            PURE.replace("if (l.onTransport)", "if (false)"), THROWN, BRAIN, BRAIN_H)),
        ("ground: no navmesh floor", lambda: check_ground(
            PURE, THROWN.replace("engine::NavFloorUnder(bot, floors.probeZ)", "false"), BRAIN, BRAIN_H)),
        ("ground: snap wait", lambda: check_ground(
            PURE, THROWN.replace("int32(sample.nowMs - record.groundLaunchMs) > kGroundStartWaitMs", "true"), BRAIN, BRAIN_H)),
        ("ground: probe beside the bot", lambda: check_ground(
            PURE, THROWN, BRAIN.replace("feet.getX() - bot->GetPositionX()", "0.0f"), BRAIN_H)),
        ("ground: replacing knockback", lambda: check_ground(
            PURE, THROWN.replace("record.groundFall && fallSpline", "record.groundFall"), BRAIN, BRAIN_H)),
        ("ground: knockback mid-fall", lambda: check_ground(
            PURE, THROWN.replace("record.groundFall && !record.groundPending && !fallSpline", "false"), BRAIN, BRAIN_H)),
        ("ground: wide probe", lambda: check_ground(
            PURE, THROWN, BRAIN.replace("kNavFloorXyToleranceYd = 0.25f", "kNavFloorXyToleranceYd = 2.0f"), BRAIN_H)),
        ("ground: probe-only floor", lambda: check_ground(
            PURE.replace("(f.probeFound ? f.probeZ : landZ)", "landZ"), THROWN, BRAIN, BRAIN_H)),
        ("ground: map floor needs a navmesh", lambda: check_ground(
            PURE.replace("bool const mapUsable = f.mapFloorFound && f.mapFloorNav;", "bool const mapUsable = f.mapFloorFound;"),
            THROWN, BRAIN, BRAIN_H)),
        ("ground: support near the feet", lambda: check_ground(
            PURE.replace("if (f.supportNearFeet) {", "if (false) {"), THROWN, BRAIN, BRAIN_H)),
        ("ground: water bed", lambda: check_ground(
            PURE.replace("out.intoWater = true;", ""), THROWN, BRAIN, BRAIN_H)),
        ("ground: ledge counts as footing", lambda: check_ground(
            PURE.replace("constexpr float kSupportRangeYd = 0.5f;", "constexpr float kSupportRangeYd = 1.5f;"), THROWN, BRAIN, BRAIN_H)),
        ("ground: interrupted fall is a landing", lambda: check_ground(
            PURE, THROWN.replace("bool const interrupted = record.groundFall && step.chargesFall && !kb::FallArrived(step.landZ, record.groundFloorZ);",
                                 "bool const interrupted = false;"), BRAIN, BRAIN_H)),
        ("ground: unbounded recovery", lambda: check_ground(
            PURE, THROWN.replace("record.groundRetries < 1", "true"), BRAIN, BRAIN_H)),
        ("ground: footing needs no collision floor", lambda: check_ground(
            PURE, THROWN.replace("underZ > INVALID_HEIGHT, underZ, z)", "false, 0.0f, z)"), BRAIN, BRAIN_H)),
        ("ground: open world is grounded", lambda: check_ground(
            PURE, THROWN.replace("landing.instanceMap = bot->GetMap() && bot->GetMap()->IsDungeon();", "landing.instanceMap = true;"), BRAIN, BRAIN_H)),
        ("ground: teleport taken for the fall", lambda: check_ground(
            PURE, THROWN.replace("record.flight = State();", ""), BRAIN, BRAIN_H)),
        ("ground: unseen fall uncharged", lambda: check_ground(
            PURE, THROWN.replace("kb::FallRanUnseen(sample.z, record.groundFloorZ, record.groundFromZ)", "false"), BRAIN, BRAIN_H)),
        ("ground: snap by teleport", lambda: check_ground(
            PURE, THROWN.replace("bot->TeleportTo(", "bot->UpdatePosition("), BRAIN, BRAIN_H)),
        ("ground: snap rereads the floor", lambda: check_ground(
            PURE, THROWN.replace("DecideNow(bot, true, false)", "DecideNow(bot, true, true)"), BRAIN, BRAIN_H)),
        ("ground: snap 3d move", lambda: check_ground(
            PURE, THROWN.replace("std::abs(sample.z - record.groundFromZ) <= kSnapZToleranceYd", "true"), BRAIN, BRAIN_H)),
        ("ground: apex of a replacing knockback", lambda: check_ground(
            PURE, THROWN.replace("RestartFlightKeepingApex(record.flight, sample);", "RestartFlight(record.flight, sample);"), BRAIN, BRAIN_H)),
        ("ground: teleport down taken for the fall", lambda: check_ground(
            PURE, THROWN.replace("bool const fellTooFast = kb::FasterThanAFall(record.groundFromZ, sample.z, sample.nowMs - record.groundLaunchMs);",
                                 "bool const fellTooFast = false;"), BRAIN, BRAIN_H)),
        ("ground: teleport flag", lambda: check_ground(
            PURE, THROWN.replace("record.groundTeleportSeen = true;", ""), BRAIN, BRAIN_H)),
        ("ground: teleport ack not noted", lambda: check_wiring(
            MGR.replace("kb::NoteTeleport(characterGuid);", ""), SCRIPTS, PARTY_STATE, UNPORTED_COMPAT, RUN_TASKS)),
        ("ground: teleport note outside a grounding fall", lambda: check_ground(
            PURE, THROWN.replace("if (record.groundFall || record.groundPending)\n        record.groundTeleportSeen = true;",
                                 "record.groundTeleportSeen = true;"), BRAIN, BRAIN_H)),
        ("ground: rethrow loses the apex", lambda: check_ground(
            PURE, THROWN.replace("record.carryApexZ = std::max(record.groundApexZ, record.flight.apexZ);", "record.carryApexZ = 0.0f;"),
            BRAIN, BRAIN_H)),
        ("ground: rethrow apex not taken", lambda: check_ground(
            PURE, THROWN.replace("record.flight.apexZ = std::max(record.flight.apexZ, interruptedApex);", ""), BRAIN, BRAIN_H)),
        ("ground: carry sentinel", lambda: check_ground(
            PURE, THROWN.replace("record.carryApex ? record.carryApexZ : record.groundApexZ",
                                 "record.carryApexZ > 0.0f ? record.carryApexZ : record.groundApexZ"), BRAIN, BRAIN_H)),
        ("ground: carry flag not set", lambda: check_ground(
            PURE, THROWN.replace("record.carryApex = true;", ""), BRAIN, BRAIN_H)),
        ("ground: deep water not bounded", lambda: check_ground(
            PURE.replace("if (landZ - f.liquidLevel > jumpHeightLimit)", "if (false)"), THROWN, BRAIN, BRAIN_H)),
        ("ground: water over an unmeshed bed", lambda: check_ground(
            PURE.replace("out.groundZ = f.liquidLevel - kWaterStopDepthYd > f.mapFloorZ ? f.liquidLevel - kWaterStopDepthYd : f.mapFloorZ;",
                         "out.groundZ = f.mapFloorZ;"), THROWN, BRAIN, BRAIN_H)),
        ("world position copy before refuse", lambda: check_world_position(
            WORLD_POS.replace("if (!dtStatusSucceed(dtResult) || polyRef == INVALID_POLYREF)", "if (false)"))),
        ("ground: not a fall", lambda: check_ground(
            PURE, THROWN.replace("init.SetFall();", ""), BRAIN, BRAIN_H)),
        ("spent fall not retired", lambda: check_spent_fall(
            PURE, THROWN.replace("            init.Stop(true);\n", ""))),
        ("spent fall commented out", lambda: check_spent_fall(
            PURE, THROWN.replace("            init.Stop(true);\n", "            // init.Stop(true);\n"))),
        ("spent fall block-commented", lambda: check_spent_fall(
            PURE, THROWN.replace("            Movement::MoveSplineInit init(bot);\n            init.Stop(true);",
                                 "            /*\n            Movement::MoveSplineInit init(bot);\n"
                                 "            init.Stop(true);\n            */"))),
        ("spent fall disabled", lambda: check_spent_fall(
            PURE, THROWN.replace("            Movement::MoveSplineInit init(bot);",
                                 "            #if 0\n            Movement::MoveSplineInit init(bot);"))),
        ("spent fall behind a false guard", lambda: check_spent_fall(
            PURE, THROWN.replace("            Movement::MoveSplineInit init(bot);",
                                 "            if (false)\n            Movement::MoveSplineInit init(bot);"))),
        ("spent fall guard inverted", lambda: check_spent_fall(
            PURE, THROWN.replace("if (kb::SpentFallReleased(remaining, ground, water, relocated))",
                                 "if (!kb::SpentFallReleased(remaining, ground, water, relocated))"))),
        ("spent fall guard disabled", lambda: check_spent_fall(
            PURE, THROWN.replace("if (kb::SpentFallReleased(remaining, ground, water, relocated))",
                                 "if (kb::SpentFallReleased(remaining, ground, water, relocated) && false)"))),
        ("spent fall stop outside the guard", lambda: check_spent_fall(
            PURE, THROWN.replace("        if (kb::SpentFallReleased(remaining, ground, water, relocated))\n        {\n",
                                 "        if (kb::SpentFallReleased(remaining, ground, water, relocated))\n        {\n        }\n        {\n"))),
        ("spent fall released regardless of the remaining time", lambda: check_spent_fall(
            PURE, THROWN.replace("int32 const remaining = bot->movespline->timeRemaining();", "int32 const remaining = 0;"))),
        ("spent fall released on a nearby polygon", lambda: check_spent_fall(
            PURE, THROWN.replace("ground = GroundBelowFeet(bot);", "ground = SupportedUnder(bot, bot->GetPositionZ());"))),
        ("spent fall probe on every visit", lambda: check_spent_fall(
            PURE, THROWN.replace("if (kb::ReleaseProbeDue(sample.nowMs, record.releaseProbeMs))", "if (true)"))),
        ("spent fall probe skipped when expired", lambda: check_spent_fall(
            PURE, THROWN.replace("if (kb::ReleaseProbeDue(sample.nowMs, record.releaseProbeMs))",
                                 "if (remaining > 0 && kb::ReleaseProbeDue(sample.nowMs, record.releaseProbeMs))"))),
        ("spent fall release ignores the relocation", lambda: check_spent_fall(
            PURE, THROWN.replace("if (kb::SpentFallReleased(remaining, ground, water, relocated))",
                                 "if (kb::SpentFallReleased(remaining, ground, water, false))"))),
        ("spent fall relocation not tracked", lambda: check_spent_fall(
            PURE, THROWN.replace("    if (!sample.splineDone)\n    {", "    if (false)\n    {"))),
        ("spent fall ground probed above the feet", lambda: check_spent_fall(
            PURE, THROWN.replace("z - Z_OFFSET_FIND_HEIGHT, true, kb::kReleaseGroundYd", "z, true, kb::kReleaseGroundYd"))),
        ("spent fall probe not timestamped", lambda: check_spent_fall(
            PURE, THROWN.replace("            record.releaseProbeMs = sample.nowMs;\n", ""))),
        ("spent fall release depth", lambda: check_spent_fall(
            PURE.replace("constexpr float kReleaseGroundYd = 2.0f;", "constexpr float kReleaseGroundYd = 50.0f;"), THROWN)),
        ("spent fall ceiling counts as ground", lambda: check_spent_fall(
            PURE.replace("collisionZ <= feetZ + kGroundAboveFeetYd", "collisionZ <= feetZ + 50.0f"), THROWN)),
        ("spent fall released without ground", lambda: check_spent_fall(
            PURE.replace("return collisionFound && collisionZ <= feetZ + kGroundAboveFeetYd && collisionZ >= feetZ - kReleaseGroundYd;",
                         "return true;"), THROWN)),
        ("spent fall relocation distance", lambda: check_spent_fall(
            PURE.replace("constexpr float kRelocationYd = 30.0f;", "constexpr float kRelocationYd = 300.0f;"), THROWN)),
        ("spent fall expired after a relocation released", lambda: check_spent_fall(
            PURE.replace("(remainingMs <= 0 && !relocated)", "(remainingMs <= 0)"), THROWN)),
        ("spent fall unknown landing trusted", lambda: check_spent_fall(
            PURE.replace("if (!seen || mapId != fromMapId)", "if (mapId != fromMapId)"), THROWN)),
        ("spent fall probe not wrap safe", lambda: check_spent_fall(
            PURE.replace("int32_t(nowMs - lastMs) >= int32_t(kReleaseProbeMs)", "nowMs >= lastMs + kReleaseProbeMs"), THROWN)),
        ("spent fall outer guard disabled", lambda: check_spent_fall(
            PURE, THROWN.replace("record.snapPending))", "record.snapPending) && false)"))),
        ("spent fall unreachable stop", lambda: check_spent_fall(
            PURE, THROWN.replace("            Movement::MoveSplineInit init(bot);",
                                 "            return;\n            Movement::MoveSplineInit init(bot);"))),
        ("spent fall replays the old position", lambda: check_spent_fall(
            PURE, THROWN.replace("Movement::MoveSplineInit init(bot);\n            init.Stop(true);", "bot->StopMoving(true);"))),
        ("spent fall retired while pending", lambda: check_spent_fall(
            PURE.replace("&& !groundPending && !snapPending", ""), THROWN)),
        ("spent fall retired before the snap", lambda: check_spent_fall(
            PURE, THROWN.replace(
                "Step const step = Observe(record.flight, sample,",
                "if (false && kb::SpentFallBlocksMove(bot->movespline->Finalized(), bot->movespline->isFalling(), "
                "record.groundPending, record.snapPending)) {}\n    Step const step = Observe(record.flight, sample,"))),
        ("watch before master-away", lambda: check_wiring(moved, SCRIPTS, PARTY_STATE, UNPORTED_COMPAT, RUN_TASKS)),
        ("host stop in flight", lambda: check_wiring(
            MGR.replace("engine::InFlight(bot.brain.get())", "true"), SCRIPTS, PARTY_STATE, UNPORTED_COMPAT, RUN_TASKS)),
        ("act hold in flight", lambda: check_wiring(
            MGR, SCRIPTS, PARTY_STATE, UNPORTED_COMPAT, RUN_TASKS.replace("if (moving && !ai->IsJumping())", "if (moving)"))),
    ]


class KbWiring(unittest.TestCase):
    def test_pure(self):
        check_pure(PURE)
        self.assertIn("knockback_off_ledge_lands_once_with_apex", PURE_TEST)
        self.assertIn("TestRefreshNeverLowers", PURE_TEST)
        self.assertIn("TestDeadlineAtZeroAndAcrossWrap", PURE_TEST)
        self.assertIn("TestTeleportMidFlightIsNotLanded", PURE_TEST)
        self.assertIn("TestWaterLandingIsNotCharged", PURE_TEST)

    def test_watcher(self):
        check_watcher(THROWN, KB_COMPAT)

    def test_ground(self):
        check_ground(PURE, THROWN, BRAIN, BRAIN_H)
        check_spent_fall(PURE, THROWN)
        for name in ("TestDireMaulHangIsGrounded", "TestGuardsRefuseBeforeAnyTerrainRead", "TestHazardAtTheFloorRefuses",
                     "TestKnockbackThenFallLandsOnce", "TestFasterThanAFall", "TestWaterOverAnUnmeshedBed",
                     "TestRethrowCarriesApex", "TestProbeOnlyFloorAtZero", "TestSpentFallBlocksMove",
                     "TestSpentFallRelease"):
            self.assertIn(name, PURE_TEST)

    def test_engine(self):
        check_engine(BRAIN, AI_H, BRAIN_H)

    def test_world_position(self):
        check_world_position(WORLD_POS)

    def test_wiring(self):
        check_wiring(MGR, SCRIPTS, PARTY_STATE, UNPORTED_COMPAT, RUN_TASKS)

    def test_rows(self):
        check_rows(FEATURES, UNPORTED, COMMANDS, LIST)

    def test_header_names(self):
        for decl in ("void Update(Player* bot, engine::Brain* brain);", "void Forget(ObjectGuid guid);",
                     "void NoteTeleport(ObjectGuid guid);", "void AppendThrownState(h3::Rec& rec, Player* bot);"):
            self.assertIn(decl, THROWN_H)

    def test_mutation_fails(self):
        for name, mutate in mutation_proofs():
            with self.assertRaises(AssertionError, msg=name):
                mutate()


if __name__ == "__main__":
    if "--mutate" in sys.argv:
        missed = []
        for name, mutate in mutation_proofs():
            try:
                mutate()
            except AssertionError:
                continue
            missed.append(name)
        if missed:
            print("missed mutations (a pin is gone): " + ", ".join(missed))
            sys.exit(0)
        print("all %d mutations caught" % len(mutation_proofs()))
        sys.exit(1)
    unittest.main()
