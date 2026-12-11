// S3 (throws and falls): see TbThrown.h. Core only; no engine header and no legacy type.
#include "host/TbThrown.h"
#include "host/TbThrownPure.h"
#include "host/cmd/TbPlacePure.h"
#include "host/TbEngineBrain.h"
#include "host/TbH3.h"
#include "TbBotMgr.h"

#include "CharacterCache.h"
#include "GridDefines.h"
#include "Log.h"
#include "Chat.h"
#include "Map.h"
#include "MotionMaster.h"
#include "MovementGenerator.h"
#include "MoveSpline.h"
#include "MoveSplineInit.h"
#include "Player.h"
#include "SharedDefines.h"
#include "Timer.h"
#include "runtime/policy/movement/TeleportLandingPolicy.h"
#include "Unit.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace TortoiseBots
{
namespace kb
{
namespace
{
struct Record
{
    State flight;
    uint32 thrown = 0;
    uint32 falldmg = 0;
    // #1027: the bot is falling from a knockback's landing to the floor. The fall is a flight of its own: it is not counted as
    // a thrown, it charges the fall from the knockback's apex, and its landing is never grounded again (no chain).
    bool groundFall = false;
    float groundApexZ = 0.0f;
    // The queued fall starts at the next motion update, not inside LaunchMoveSpline: until the watcher sees it fly it is pending,
    // and a fall that never starts is replaced by a snap to the floor.
    bool groundPending = false;
    uint32 groundLaunchMs = 0;
    float groundFloorZ = 0.0f;
    float groundFromZ = 0.0f;
    bool groundIntoWater = false;   // the fall ends in water: no fall damage
    int groundRetries = 0;          // an interrupted fall is re-grounded once, then snapped
    // #1062: IsBeingTeleported() seen on a sample since the grounding started (a teleport may take several samples to land), and the
    // interrupted height a new knockback carries into the next flight (an apex at or below 0 is real, hence the flag).
    bool groundTeleportSeen = false;
    float carryApexZ = 0.0f;
    bool carryApex = false;
    // The snap is a near teleport (it reaches the clients and drops the queued fall); the damage is charged when it lands.
    bool snapPending = false;
    uint32 snapUntilMs = 0;
    float snapFloorZ = 0.0f;
    float snapApexZ = 0.0f;
    bool snapNoCharge = false;
    float groundX = 0.0f;
    float groundY = 0.0f;
    uint32 groundMapId = 0;
    int32 groundInstanceId = 0;
    // A spent fall that was not let go (a bot cut short above a ledge) is probed again at most once a second, never on every visit.
    uint32 releaseProbeMs = 0;
    // Where the bot's own spline was last seen running: a teleport finalises the spline with its elapsed time untouched, so a spline
    // that reads expired at another spot is no proof of ground there.
    bool splineSeen = false;
    uint32 splineMapId = 0;
    float splineX = 0.0f;
    float splineY = 0.0f;
    float splineZ = 0.0f;
};

// How long a queued fall may take to start flying before the bot is put on the floor instead (ms): a few world ticks.
constexpr int32 kGroundStartWaitMs = 1500;

// The snap is only for a bot still where it was grounded: this far (yd) horizontally, and vertically from the landing.
constexpr float kSnapMoveToleranceYd = 2.0f;
constexpr float kSnapZToleranceYd = 1.5f;
// How long the snap's teleport may take to land before it is given up (ms).
constexpr int32 kSnapWaitMs = 3000;

std::map<ObjectGuid, Record>& Records()
{
    static std::map<ObjectGuid, Record> records;
    return records;
}

// Fall damage the core applies for a thrown flight from apexZ to the bot's current position. A bot flies on a spline, so its
// movement info still holds the spot it was thrown from; Player::HandleFall reads exactly that position and the last fall z,
// which the core only fills from a client's CMSG_MOVE_FALL_LAND. Put both where the core's own handler would leave them, then
// let it calculate the damage: same thresholds, safe-fall and rate modifiers as a real player's fall.
uint32 ChargeFall(Player* bot, float apexZ)
{
    if (!bot)
        return 0;
    bot->m_movementInfo.pos.Relocate(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetOrientation());
    uint32 const before = bot->GetHealth();
    bot->SetFallInformation(0, apexZ);
    bot->HandleFall();
    // The next fall starts where this one ended (Player::UpdateFallInformationIfNeed's own reset).
    bot->SetFallInformation(0, bot->GetPositionZ());
    return before > bot->GetHealth() ? before - bot->GetHealth() : 0;
}

// The core's liquid read at the bot's feet. A landing in water is a swim start on a client, not CMSG_MOVE_FALL_LAND:
// nothing is charged. Asked only when a flight ends, never per tick.
bool InWaterAt(Player* bot)
{
    Map* map = bot->FindMap();
    if (!map)
        return false;
    ZLiquidStatus const status = map->GetLiquidStatus(bot->GetPhaseShift(), bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
    return (status & (LIQUID_MAP_IN_WATER | LIQUID_MAP_UNDER_WATER)) != 0;
}

// Magma or slime at the floor point: a bot is never dropped into damaging liquid. Asked only for a landing that would be grounded.
bool DamagingLiquidAt(Player* bot, float x, float y, float z)
{
    Map* map = bot->FindMap();
    if (!map)
        return false;
    LiquidData data;
    ZLiquidStatus const status = map->GetLiquidStatus(bot->GetPhaseShift(), x, y, z, {}, &data);
    if ((status & (LIQUID_MAP_IN_WATER | LIQUID_MAP_UNDER_WATER | LIQUID_MAP_WATER_WALK)) == 0)
        return false;
    return data.type_flags.HasFlag(map_liquidHeaderTypeFlags::Magma) || data.type_flags.HasFlag(map_liquidHeaderTypeFlags::Slime);
}

// Does the bot stand on a floor near its feet: a navmesh polygon under its own x/y, or a collision floor (a deck, the terrain) just
// under it. The mesh is eroded from walls and edges, where a knockback pins a bot: the collision floor is what tells a pinned bot from
// one just past a ledge.
bool SupportedUnder(Player* bot, float z)
{
    float const x = bot->GetPositionX();
    float const y = bot->GetPositionY();
    float polyZ = 0.0f;
    float polyDxy = 0.0f;
    float const nearZ = z - 0.5f * kb::kSupportDepthYd;
    float const underZ = bot->GetMapHeight(x, y, z, true, kb::kSupportDepthYd);
    bool const polyNear = engine::NavPolyAround(bot, nearZ, kb::kSupportRangeYd, 0.5f * kb::kSupportDepthYd + 0.5f, polyZ, polyDxy);
    return kb::IsSupported(polyNear, polyDxy, polyZ, underZ > INVALID_HEIGHT, underZ, z);
}

// The collision floor directly under the bot's own x/y within the release depth (the same map height read the grounding uses). A
// navmesh polygon that only lies beside the bot is a ledge's lip, never the ground it stands over. WorldObject::GetMapHeight starts its
// search Z_OFFSET_FIND_HEIGHT above the z it is given, so pass the feet less that offset: a deck over the bot's head is then not a hit.
bool GroundBelowFeet(Player* bot)
{
    float const z = bot->GetPositionZ();
    float const underZ = bot->GetMapHeight(bot->GetPositionX(), bot->GetPositionY(), z - Z_OFFSET_FIND_HEIGHT, true, kb::kReleaseGroundYd);
    return kb::GroundUnderFeet(underZ > INVALID_HEIGHT, underZ, z);
}

// The floors below the landing point: the map's height lookup (static terrain, WMO and objects, searching down from the feet) and
// the engine's navmesh probe (a walkable polygon at or under the feet; false without the engine).
kb::Floors ReadFloors(Player* bot)
{
    kb::Floors floors;
    float const x = bot->GetPositionX();
    float const y = bot->GetPositionY();
    float const z = bot->GetPositionZ();
    float const mapZ = bot->GetMapHeight(x, y, z, true, MAX_FALL_DISTANCE);
    float polyZ = 0.0f;
    float polyDxy = 0.0f;
    if (mapZ > INVALID_HEIGHT)
    {
        floors.mapFloorFound = true;
        floors.mapFloorZ = mapZ;
        // The height lookup misses WMO decks: a floor of its own needs a navmesh polygon near it.
        floors.mapFloorNav = engine::NavPolyAround(bot, mapZ, kb::kFloorNavRangeYd, 2.0f, polyZ, polyDxy);
    }
    floors.probeFound = engine::NavFloorUnder(bot, floors.probeZ);
    // Footing: a polygon under the bot's own x/y, or a collision floor (a deck, the terrain) just under its feet.
    floors.supportNearFeet = SupportedUnder(bot, z);
    if (Map* map = bot->FindMap())
    {
        // The liquid column at the bot's x/y (the surface is filled in even above it). Water between the feet and the floor is
        // fallen into, never through to the bed; magma and slime refuse.
        LiquidData data{};
        if (map->GetLiquidStatus(bot->GetPhaseShift(), x, y, z, {}, &data) != LIQUID_MAP_NO_WATER)
        {
            floors.liquidFound = true;
            floors.liquidLevel = data.level;
            floors.liquidDamaging = data.type_flags.HasFlag(map_liquidHeaderTypeFlags::Magma) || data.type_flags.HasFlag(map_liquidHeaderTypeFlags::Slime);
        }
    }
    return floors;
}

// The grounding decision for the bot where it is now (at the landing, and again at the snap fallback).
kb::GroundStep DecideNow(Player* bot, bool ownLanding, bool fromGroundFall)
{
    kb::Landing landing;
    landing.ownLanding = ownLanding;
    landing.inWater = InWaterAt(bot);
    landing.onTransport = bot->GetTransport() != nullptr;
    landing.onTaxi = bot->IsInFlight();
    landing.alive = bot->IsAlive();
    landing.instanceMap = bot->GetMap() && bot->GetMap()->IsDungeon();
    landing.fromGroundFall = fromGroundFall;
    landing.z = bot->GetPositionZ();
    landing.jumpHeightLimit = engine::JumpHeightLimit();
    float const x = bot->GetPositionX();
    float const y = bot->GetPositionY();
    return kb::DecideGround(landing, [bot] { return ReadFloors(bot); },
        [bot, x, y](float floorZ) { return DamagingLiquidAt(bot, x, y, floorZ); });
}

// After a moving jump the core resumes the bot's own move one motion update after the jump spline ends: the bot stood
// still on its landing for a tick, which a player never does. Pop the finished jump and restart that move now.
void ResumeMoveNow(Player* bot)
{
    MotionMaster* mm = bot->GetMotionMaster();
    for (int pass = 0; pass < 2; ++pass)
    {
        MovementGenerator const* top = mm->GetCurrentMovementGenerator();
        if (!top)
            return;
        bool const jumpDone = top->GetMovementGeneratorType() == EFFECT_MOTION_TYPE && bot->movespline->Finalized();
        if (!jumpDone && !top->HasFlag(MOVEMENTGENERATOR_FLAG_DEACTIVATED))
            return;
        mm->Update(0);
    }
}

// Queue the fall from where the knockback ended to `floorZ`: the core's falling spline (the one MoveFall launches for a creature), so a
// bystander sees the bot fall and the landing charges the fall damage from the apex. LaunchMoveSpline only queues the generator; it
// initializes at the next motion update, so the caller waits for the watcher to see it fly (SnapToFloor is the fallback).
void QueueFall(Player* bot, float floorZ)
{
    float const x = bot->GetPositionX();
    float const y = bot->GetPositionY();
    float const hover = bot->GetHoverOffset();
    bot->GetMotionMaster()->LaunchMoveSpline([x, y, floorZ, hover](Movement::MoveSplineInit& init)
    {
        init.MoveTo(x, y, floorZ + hover, false);
        init.SetFall();
    }, 0, MOTION_PRIORITY_HIGHEST, EFFECT_MOTION_TYPE);
}

// The fallback: the queued fall did not start (the spline had no length, or the generator was refused). Drop whatever is queued and
// put the bot on the floor with a near teleport, the core's own relocation that the clients see; the fall is charged once it landed
// (CompleteSnap).
void SnapToFloor(Player* bot, Record& record, float floorZ, bool intoWater, uint32 nowMs)
{
    bot->GetMotionMaster()->Clear();
    record.snapPending = bot->TeleportTo(bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(), floorZ + bot->GetHoverOffset(),
        bot->GetOrientation(), TELE_TO_NOT_LEAVE_COMBAT | TELE_TO_NOT_UNSUMMON_PET);
    record.snapUntilMs = nowMs + uint32(kSnapWaitMs);
    record.snapFloorZ = floorZ;
    record.snapApexZ = record.groundApexZ;
    record.snapNoCharge = intoWater;
}

// The snap's teleport has been processed (or timed out): charge the fall from the knockback's apex, once, at the spot it landed.
void CompleteSnap(Player* bot, Record& record, uint32 nowMs)
{
    if (bot->IsBeingTeleported())
    {
        if (int32(nowMs - record.snapUntilMs) > 0)
            record.snapPending = false;
        return;
    }
    record.snapPending = false;
    if (record.snapNoCharge || !bot->IsAlive() || std::abs(bot->GetPositionZ() - record.snapFloorZ) > kSnapZToleranceYd)
        return;
    record.falldmg = ChargeFall(bot, record.snapApexZ);
    TC_LOG_INFO("tortoisebots", "thrown: {} landed at z {:.1f} after the snap ({} fall damage)", bot->GetName(), bot->GetPositionZ(), record.falldmg);
}

Player* BotByName(ChatHandler* handler, std::string const& name)
{
    ObjectGuid const guid = sCharacterCache ? sCharacterCache->GetCharacterGuidByName(name) : ObjectGuid::Empty;
    if (guid.IsEmpty())
    {
        handler->PSendSysMessage("TortoiseBots: no character named %s.", name.c_str());
        handler->SetSentErrorMessage(true);
        return nullptr;
    }
    if (Player* bot = BotMgr::Instance().FindBot(guid))
        return bot;
    handler->PSendSysMessage("TortoiseBots: %s is not a logged-in bot.", name.c_str());
    handler->SetSentErrorMessage(true);
    return nullptr;
}
}

void Update(Player* bot, engine::Brain* brain)
{
    if (!bot || !bot->IsInWorld())
        return;

    Record& record = Records()[bot->GetGUID()];
    MotionMaster* motion = bot->GetMotionMaster();
    Sample sample;
    sample.effectMotion = motion && motion->GetCurrentMovementGeneratorType() == EFFECT_MOTION_TYPE;
    sample.splineDone = !bot->movespline || bot->movespline->Finalized();
    sample.remainingMs = sample.splineDone ? 0 : uint32(std::max(0, bot->movespline->timeRemaining()));
    sample.mapId = bot->GetMapId();
    sample.instanceId = bot->GetInstanceId();
    sample.x = bot->GetPositionX();
    sample.y = bot->GetPositionY();
    sample.z = bot->GetPositionZ();
    sample.nowMs = getMSTime();

    // The queued grounding fall is the only falling spline a bot flies here (a knockback is parabolic): it tells the fall from a
    // second knockback that replaced it.
    bool const fallSpline = !sample.splineDone && bot->movespline->isFalling();
    bool const flyingNow = sample.effectMotion && !sample.splineDone;

    // Where the bot's spline was last seen running. A teleport finalises it with its elapsed time untouched, so a spline that reads
    // expired at another spot says nothing about the ground there; the release below only trusts "it ran out" while the bot is still
    // where it was flying.
    if (!sample.splineDone)
    {
        record.splineSeen = true;
        record.splineMapId = sample.mapId;
        record.splineX = sample.x;
        record.splineY = sample.y;
        record.splineZ = sample.z;
    }

    // A grounding fall is vertical at the x/y it was grounded at. A bot anywhere else was moved by something else (a teleport above or
    // below it on the same instance, a summon, a new throw): the grounding is dropped, and the watcher starts clean from here, so the
    // move is neither taken for the fall's landing nor charged the old knockback's apex.
    bool const sameInstance = sample.mapId == record.groundMapId && sample.instanceId == record.groundInstanceId;
    if (record.groundFall || record.groundPending)
    {
        // A teleport may take several samples to land: one seen since the grounding started is remembered. The manager skips this
        // update while a bot is teleporting, so the flag is normally set by NoteTeleport from the session's ack hook; this covers an
        // ack that lands between two visits.
        if (bot->IsBeingTeleported())
            record.groundTeleportSeen = true;
        bool const moved = !sameInstance ||
            !kb::OnTheFallsPath(sample.x, sample.y, sample.z, record.groundX, record.groundY, record.groundFromZ, record.groundFloorZ,
                kSnapMoveToleranceYd, kb::kFallArrivedYd);
        // #1062: the flag alone can be missed, and a same-instance teleport that lands on the fall's own column passes OnTheFallsPath:
        // a drop no fall could have made since the launch is a teleport down too.
        bool const teleported = record.groundTeleportSeen || bot->IsBeingTeleported();
        bool const fellTooFast = kb::FasterThanAFall(record.groundFromZ, sample.z, sample.nowMs - record.groundLaunchMs);
        if (moved || teleported || fellTooFast)
        {
            // A new knockback that replaced the fall in the air carries the interrupted height into its own flight (a teleport never
            // does): its landing is charged from the higher apex.
            if (kb::RethrowCarriesApex(sameInstance, teleported, flyingNow, fallSpline))
            {
                record.carryApexZ = std::max(record.groundApexZ, record.flight.apexZ);
                record.carryApex = true;
            }
            if (teleported || fellTooFast)
                TC_LOG_INFO("tortoisebots", "thrown: {} was teleported during its grounding fall (z {:.1f}): grounding dropped",
                    bot->GetName(), sample.z);
            else
                TC_LOG_INFO("tortoisebots", "thrown: {} was moved during its grounding fall (z {:.1f}): grounding dropped", bot->GetName(), sample.z);
            record.groundFall = false;
            record.groundPending = false;
            record.groundIntoWater = false;
            record.groundRetries = 0;
            record.groundTeleportSeen = false;
            record.flight = State();
        }
    }

    Step const step = Observe(record.flight, sample, [bot] { return InWaterAt(bot); });
    switch (step.kind)
    {
        case Kind::Start:
            if (record.groundFall && fallSpline)
            {
                record.groundPending = false;
                record.flight.apexZ = std::max(record.flight.apexZ, record.groundApexZ);   // the fall counts from the knockback's apex
            }
            else
            {
                // A new knockback replaced the queued fall: it is a flight of its own, grounded again if it too ends in the air.
                // The interrupted height still counts: the carried apex when the drop block caught the replacement in the air, or the
                // original knockback's apex when the replacement's first sample is still inside the fall's column as this start.
                bool const interrupted = record.carryApex || record.groundFall || record.groundPending;
                float const interruptedApex = record.carryApex ? record.carryApexZ : record.groundApexZ;
                record.groundFall = false;
                record.groundPending = false;
                record.groundTeleportSeen = false;
                record.carryApex = false;
                if (interrupted)
                    record.flight.apexZ = std::max(record.flight.apexZ, interruptedApex);
                ++record.thrown;
            }
            if (brain)
                engine::NoteThrown(brain, step.jumpUntilMs, true);
            break;
        case Kind::Flying:
            // A second knockback during the fall replaced its spline: from here on it is that knockback's flight; the highest point the
            // interrupted fall reached still counts (the core keeps the highest z since the fall began), so the landing is never
            // under-charged.
            if (record.groundFall && !record.groundPending && !fallSpline)
            {
                record.groundFall = false;
                RestartFlightKeepingApex(record.flight, sample);
            }
            // A flight may grow (the spline is re-timed); the engine's wait follows it, never shrinks.
            if (brain)
                engine::NoteThrown(brain, step.jumpUntilMs, false);
            break;
        case Kind::Land:
        {
            // Not charged when the flight ended somewhere else (a teleport mid-flight) or in liquid: what the core would
            // charge there is a fall the bot did not take.
            // A grounding fall that ended short of its floor was interrupted (a stun, a stop, a new throw): no damage for a fall that did
            // not finish. One bounded recovery by the same spline from where it stopped, then the snap.
            bool const interrupted = record.groundFall && step.chargesFall && !kb::FallArrived(step.landZ, record.groundFloorZ);
            bool const retry = interrupted && record.groundRetries < 1;
            bool const snap = interrupted && !retry;
            kb::GroundStep const ground = DecideNow(bot, step.chargesFall, interrupted ? false : record.groundFall);
            if (ground.why == kb::Ground::Drop && snap)
            {
                record.groundApexZ = std::max(record.groundApexZ, step.apexZ);
                record.groundFall = false;
                record.groundPending = false;
                record.groundTeleportSeen = false;
                SnapToFloor(bot, record, ground.groundZ, ground.intoWater, sample.nowMs);
                TC_LOG_INFO("tortoisebots", "thrown: grounded {} from z {:.1f} to z {:.1f} (snapped, the fall was interrupted twice)",
                    bot->GetName(), step.landZ, ground.groundZ);
                break;
            }
            if (ground.why == kb::Ground::Drop)
            {
                // A knockback spline ends in the air over a drop and a bot has no client to fall: fall it to the floor.
                record.groundRetries = retry ? record.groundRetries + 1 : 0;
                record.groundFall = true;
                record.groundPending = true;
                record.groundTeleportSeen = false;
                record.groundApexZ = retry ? std::max(record.groundApexZ, step.apexZ) : step.apexZ;
                record.groundFloorZ = ground.groundZ;
                record.groundFromZ = step.landZ;
                record.groundIntoWater = ground.intoWater;
                record.groundLaunchMs = sample.nowMs;
                record.groundX = sample.x;
                record.groundY = sample.y;
                record.groundMapId = sample.mapId;
                record.groundInstanceId = sample.instanceId;
                QueueFall(bot, ground.groundZ);
                // The engine's jump wait covers the whole fall, so its own landing cannot cut the queued spline.
                if (brain)
                    engine::NoteThrown(brain, sample.nowMs + ai::TeleportLandingPolicy::SimulatedFallMs(step.landZ - ground.groundZ) +
                        uint32(kGroundStartWaitMs) + 1000, false);
                TC_LOG_INFO("tortoisebots", "thrown: grounded {} from z {:.1f} to z {:.1f}{}{}", bot->GetName(), step.landZ, ground.groundZ,
                    ground.intoWater ? " (into water)" : "", retry ? " (the fall was interrupted, once more)" : "");
                break;
            }
            if (ground.why == kb::Ground::Hazard || ground.why == kb::Ground::NoSupport)
                TC_LOG_INFO("tortoisebots", "thrown: not grounding {} at z {:.1f}: {}", bot->GetName(), step.landZ,
                    ground.why == kb::Ground::Hazard ? "magma or slime below" : "no navmesh at the floor");
            // The fall's own landing in water is not charged (the flight's liquid read may miss a landing at the surface).
            bool const noCharge = record.groundFall && record.groundIntoWater;
            record.groundFall = false;
            record.groundPending = false;
            record.groundIntoWater = false;
            record.groundRetries = 0;
            record.groundTeleportSeen = false;
            record.falldmg = step.chargesFall && !noCharge ? ChargeFall(bot, step.apexZ) : 0;
            TC_LOG_INFO("tortoisebots", "thrown: {} landed at z {:.1f} from apex {:.1f} ({} fall damage{})", bot->GetName(),
                step.landZ, step.apexZ, record.falldmg, step.chargesFall ? "" : ", not this flight's landing");
            if (bot->IsAlive())
            {
                ResumeMoveNow(bot);
                if (brain)
                    engine::RunOnAfterJump(brain, bot);
            }
            break;
        }
        case Kind::None:
            break;
    }

    if (record.snapPending)
        CompleteSnap(bot, record, sample.nowMs);

    if (record.groundPending && step.kind == Kind::None && sample.splineDone && kb::FallRanUnseen(sample.z, record.groundFloorZ, record.groundFromZ))
    {
        // The whole fall ran between two of this bot's turns, so it was never seen flying: it arrived. Charge it once, from the
        // knockback's apex (not into water).
        record.groundPending = false;
        record.groundFall = false;
        bool const intoWater = record.groundIntoWater;
        record.groundIntoWater = false;
        record.groundRetries = 0;
        record.groundTeleportSeen = false;
        record.falldmg = intoWater || !bot->IsAlive() ? 0 : ChargeFall(bot, record.groundApexZ);
        TC_LOG_INFO("tortoisebots", "thrown: {} landed at z {:.1f} after an unseen fall ({} fall damage)", bot->GetName(), sample.z, record.falldmg);
    }

    if (record.groundPending && step.kind != Kind::Start && int32(sample.nowMs - record.groundLaunchMs) > kGroundStartWaitMs)
    {
        // The queued fall never flew. Snap only a bot still where it was grounded (a teleport, a summon or a move in between
        // changed the floor under it), and read the floor again where it is now.
        float const dx = sample.x - record.groundX;
        float const dy = sample.y - record.groundY;
        bool const same = sample.mapId == record.groundMapId && sample.instanceId == record.groundInstanceId &&
            dx * dx + dy * dy <= kSnapMoveToleranceYd * kSnapMoveToleranceYd && std::abs(sample.z - record.groundFromZ) <= kSnapZToleranceYd;
        record.groundPending = false;
        record.groundFall = false;
        record.groundTeleportSeen = false;
        if (same && bot->IsAlive() && !bot->IsBeingTeleported())
        {
            kb::GroundStep const now = DecideNow(bot, true, false);
            if (now.why == kb::Ground::Drop)
            {
                SnapToFloor(bot, record, now.groundZ, now.intoWater, sample.nowMs);
                TC_LOG_INFO("tortoisebots", "thrown: grounded {} from z {:.1f} to z {:.1f} (snapped, the fall did not start)", bot->GetName(),
                    sample.z, now.groundZ);
            }
        }
    }

    // A spent fall spline (the grounding fall above, or any other) must not leave the bot "falling" for good: see kb::SpentFallBlocksMove.
    if (bot->movespline && bot->IsAlive() && !bot->IsBeingTeleported() &&
        kb::SpentFallBlocksMove(bot->movespline->Finalized(), bot->movespline->isFalling(), record.groundPending, record.snapPending))
    {
        // A spline that ran out at the spot it was flying took the bot where it was going. One cut short (a teleport's DisableSpline, a
        // stop, the snap) is only retired where the collision floor is right under the bot's own x/y or it is swimming; and after a
        // relocation (another map, or more than kRelocationYd away) the ground check is the only way out, because a teleport finalises
        // the spline with its elapsed time untouched. A stranded bot is probed once a second, never on every visit.
        int32 const remaining = bot->movespline->timeRemaining();
        bool ground = false;
        bool water = false;
        if (kb::ReleaseProbeDue(sample.nowMs, record.releaseProbeMs))
        {
            record.releaseProbeMs = sample.nowMs;
            ground = GroundBelowFeet(bot);
            water = !ground && InWaterAt(bot);
        }
        bool const relocated = kb::Relocated(record.splineSeen, record.splineMapId, record.splineX, record.splineY, record.splineZ,
            sample.mapId, sample.x, sample.y, sample.z);
        if (kb::SpentFallReleased(remaining, ground, water, relocated))
        {
            // Never Unit::StopMoving(true) here: its forced stop first re-reads a started spline's position (UpdateSplinePosition), and a
            // spline interrupted by a teleport or the snap (Done, not run out) would put the bot back where it was. MoveSplineInit::Stop
            // re-initialises a finalized spline at the bot's current position with flags = Done only, and sends the same stop packet.
            bot->ClearUnitState(UNIT_STATE_MOVING);
            Movement::MoveSplineInit init(bot);
            init.Stop(true);
            TC_LOG_INFO("tortoisebots", "thrown: {}'s finished fall no longer holds it (falling cleared)", bot->GetName());
        }
    }
}

void Forget(ObjectGuid guid)
{
    Records().erase(guid);
}

void NoteTeleport(ObjectGuid guid)
{
    auto const it = Records().find(guid);
    if (it == Records().end())
        return;
    Record& record = it->second;
    if (record.groundFall || record.groundPending)
        record.groundTeleportSeen = true;
}

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
void AppendThrownState(h3::Rec& rec, Player* bot)
{
    Record const& record = Records()[bot->GetGUID()];
    rec.N("thrown", record.thrown).N("falldmg", record.falldmg).F("runrate", bot->GetSpeedRate(MOVE_RUN), 2);
}
#else   // TbH3.cpp (Rec's writers) is not built without the engine, and only the engine's `.tb state` calls this
void AppendThrownState(h3::Rec&, Player*) {}
#endif

bool HandleKnock(ChatHandler* handler, std::string name, float speedXY, float speedZ)
{
    Player* bot = BotByName(handler, name);
    if (!bot)
        return false;
    if (!bot->IsAlive())
    {
        handler->PSendSysMessage("TortoiseBots: %s is dead.", name.c_str());
        handler->SetSentErrorMessage(true);
        return false;
    }
    if (std::abs(speedXY) < 0.01f && std::abs(speedZ) < 0.01f)
    {
        handler->PSendSysMessage("TortoiseBots: both speeds are zero: nothing would move.");
        handler->SetSentErrorMessage(true);
        return false;
    }

    place::Vec2 const front = place::FrontFromOrientation(bot->GetOrientation());
    bot->KnockbackFrom(Position(bot->GetPositionX() + front.x, bot->GetPositionY() + front.y, bot->GetPositionZ(), bot->GetOrientation()),
        speedXY, speedZ);
    handler->PSendSysMessage("TortoiseBots: %s knocked back (speedXY %.1f, speedZ %.1f); the host watches the flight and lands it with the core's fall damage.",
        name.c_str(), speedXY, speedZ);
    return true;
}

bool HandleSpeed(ChatHandler* handler, std::string name, std::string kind, float rate)
{
    Player* bot = BotByName(handler, name);
    if (!bot)
        return false;
    UnitMoveType type;
    if (kind == "run")
        type = MOVE_RUN;
    else if (kind == "walk")
        type = MOVE_WALK;
    else if (kind == "swim")
        type = MOVE_SWIM;
    else
    {
        handler->PSendSysMessage("TortoiseBots: the speed is run, walk or swim.");
        handler->SetSentErrorMessage(true);
        return false;
    }
    if (!(rate > 0.0f) || rate > 10.0f)
    {
        handler->PSendSysMessage("TortoiseBots: the rate must be above 0 and at most 10.");
        handler->SetSentErrorMessage(true);
        return false;
    }
    bot->SetSpeedRate(type, rate);
    handler->PSendSysMessage("TortoiseBots: %s %s rate is %.2f (runrate=%.2f).", name.c_str(), kind.c_str(), rate, bot->GetSpeedRate(MOVE_RUN));
    return true;
}
}
}
