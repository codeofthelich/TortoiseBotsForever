// S3 (throws and falls): the decision half of the host's thrown-flight watcher. Core-free: it sees only the
// movement generator's type, the spline's state, where the bot is and the liquid at the landing point, so
// forever/tools/test_thrown.cpp compiles it with a bare g++.
//
// One State per bot. Observe() is called every world tick for every bot in the world: a flight starts when the
// bot's current movement generator is EFFECT_MOTION and its spline is not done, and ends on the first later tick
// where either is no longer true. The landing is reported exactly once; the apex is the highest z seen during the
// flight (the server's own rule, Player::UpdateFallInformationIfNeed).
//
// A flight that ends somewhere else is not a landing (a `.tb tele`, a summon, a host catch-up to another map moves
// the bot mid-flight): the core would charge the fall from the old apex at the new spot, possibly across maps.
// A landing in liquid is a swim start on a client, not CMSG_MOVE_FALL_LAND, so it is not charged either.
//
// #1027: a knockback spline ends where its horizontal run ends, at the height the bot was thrown from. A player's client
// then falls to the floor and reports it; a bot has no client, so it stayed in the air over a drop (Dire Maul West: z 5.0
// over a floor at -3.4). DecideGround answers, from the landing point and the floors read there, whether the bot is to be
// dropped to the floor and to which z.
#pragma once

#include "runtime/policy/movement/TeleportLandingPolicy.h"

#include <cstdint>

namespace TortoiseBots
{
namespace kb
{
enum class Kind : uint8_t
{
    None,     // not flying, nothing to do
    Start,    // the flight began this tick
    Flying,   // still in the air: keep the engine's wait out
    Land      // the flight ended this tick: fall damage from apexZ to landZ when chargesFall
};

// What one world tick shows of the bot. inWater is a callable, asked only when the flight ends (a plain tick costs
// no terrain read).
struct Sample
{
    bool effectMotion = false;   // the current movement generator is EFFECT_MOTION_TYPE (a knockback or another core flight)
    bool splineDone = true;      // the movespline is absent or Finalized()
    uint32_t mapId = 0;
    int32_t instanceId = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    uint32_t nowMs = 0;
    uint32_t remainingMs = 0;    // the spline's remaining duration, 0 when there is none
};

struct State
{
    bool flying = false;
    bool landed = true;          // a Land is reported once and then the state is quiet until the next Start
    float apexZ = 0.0f;          // highest z of the flight, start included
    uint32_t jumpUntilMs = 0;    // absolute ms the engine's IsJumping must hold; only raised, never lowered
    // The flight's map and the last place it was seen in the air: a landing away from them is a teleport's, not this flight's.
    uint32_t mapId = 0;
    int32_t instanceId = 0;
    float x = 0.0f;
    float y = 0.0f;
};

struct Step
{
    Kind kind = Kind::None;
    float apexZ = 0.0f;
    float landZ = 0.0f;
    uint32_t jumpUntilMs = 0;
    bool chargesFall = false;    // Land only: the core's fall damage applies (same map and instance, at the flight's own spot, dry)
};

// How far a landing may be from the last airborne sample and still be this flight's.
constexpr float kLandingToleranceYd = 5.0f;

// A deadline is raised, never lowered, and 0 means "none set". A plain timestamp compare is wrong across the uint32
// wrap (24.8 days of uptime) and misses the 0 case entirely, which leaves the bot's jump time unset on a server up
// that long.
inline bool RaisesDeadline(uint32_t currentMs, uint32_t wantedMs)
{
    return currentMs == 0 || int32_t(wantedMs - currentMs) > 0;
}

// The engine is held off for the flight plus one second (the legacy knockback wait); a refresh may extend that deadline
// but never shorten it.
template <class InWater>
inline Step Observe(State& state, Sample const& s, InWater&& inWater)
{
    Step step;
    bool const flyingNow = s.effectMotion && !s.splineDone;
    if (flyingNow)
    {
        bool const start = !state.flying;
        uint32_t const until = s.nowMs + s.remainingMs + 1000;
        if (start)
        {
            state.flying = true;
            state.landed = false;
            state.apexZ = s.z;
            state.mapId = s.mapId;          // the throw's map: a sample in another map is a teleport's, not a landing's
            state.instanceId = s.instanceId;
            state.jumpUntilMs = until;
        }
        else
        {
            if (s.z > state.apexZ)
                state.apexZ = s.z;
            if (RaisesDeadline(state.jumpUntilMs, until))
                state.jumpUntilMs = until;
        }
        state.x = s.x;
        state.y = s.y;
        step.kind = start ? Kind::Start : Kind::Flying;
        step.apexZ = state.apexZ;
        step.landZ = s.z;
        step.jumpUntilMs = state.jumpUntilMs;
        return step;
    }

    if (state.flying && !state.landed)
    {
        state.flying = false;
        state.landed = true;
        step.kind = Kind::Land;
        step.apexZ = state.apexZ;
        step.landZ = s.z;
        step.jumpUntilMs = state.jumpUntilMs;
        float const dx = s.x - state.x;
        float const dy = s.y - state.y;
        bool const whereTheFlightWas = s.mapId == state.mapId && s.instanceId == state.instanceId &&
            dx * dx + dy * dy <= kLandingToleranceYd * kLandingToleranceYd;
        step.chargesFall = whereTheFlightWas && !inWater();
    }
    return step;
}

// A bot landing more than this above the floor is grounded (the issue's ~3 yd): a step, a ledge lip or a slope is not a drop.
constexpr float kGroundAboveYd = 3.0f;

// What a bot stands on, read under its own x/y: a navmesh polygon within kSupportRangeYd horizontally (the mesh's rounding, not the
// eroded margin of a wall or edge) or a collision floor (a WMO deck, the terrain) within kSupportDepthYd under the feet. A polygon
// 1 yd to the side is a ledge's edge, not support: a bot that a knockback left just past a ledge is in the air and is dropped.
constexpr float kSupportRangeYd = 0.5f;
constexpr float kSupportDepthYd = 1.5f;

// A grounding fall that ended within this of its target arrived; further up it was interrupted (a stun, a stop, a new throw).
constexpr float kFallArrivedYd = 1.5f;

// A map-only floor (the height lookup misses WMO decks) is taken only with a navmesh polygon within this distance of it.
constexpr float kFloorNavRangeYd = 3.0f;

// A bot falling into water stops this far under the surface (swimming); it is not charged a fall.
constexpr float kWaterStopDepthYd = 1.0f;

// Why a landing was or was not grounded; the log line and the tests name it.
enum class Ground : uint8_t
{
    Drop,           // more than kGroundAboveYd above the floor: fall to groundZ
    OnFloor,        // within kGroundAboveYd of the floor, or no floor below it
    NotThisFlight,  // the flight ended elsewhere (teleport, another map) or in liquid: not a knockback landing
    Water,          // the bot is in water
    Transport,      // aboard a transport (its floor is the deck)
    TaxiFlight,     // on a flight path
    Dead,           // a corpse hanging is no stalled fight
    Hazard,         // the floor, or the liquid over it, is magma or slime: never dropped into it
    AlreadyFell,    // the flight that just ended was this fix's own fall: never chain a second one
    OpenWorld,      // not an instance map: a city or outdoor floor may lie under WMO decks the height lookup misses, so it is not grounded
    Supported,      // a navmesh polygon beside the bot sits at its feet: a wall or edge pinned it, it is not in the air
    NoSupport       // the map floor has no navmesh polygon near it (a WMO deck over terrain): refused rather than dropped through
};

// What the host reads below a landing. DecideGround asks for it only after every cheap guard has passed, so a landing
// that is refused costs no terrain read.
struct Floors
{
    bool probeFound = false;      // a walkable navmesh polygon at or under the feet, under the bot's own x/y
    float probeZ = 0.0f;
    bool mapFloorFound = false;   // the map's height lookup answered below the feet
    float mapFloorZ = 0.0f;
    bool mapFloorNav = false;     // a navmesh polygon within kFloorNavRangeYd of the map floor
    bool supportNearFeet = false; // the bot stands on a floor: IsSupported()
    bool liquidFound = false;     // liquid in the column at the bot's x/y
    float liquidLevel = 0.0f;     // its surface
    bool liquidDamaging = false;  // magma or slime
};

struct Landing
{
    bool ownLanding = false;      // Step::chargesFall: the flight's own landing, dry
    bool inWater = false;
    bool onTransport = false;
    bool onTaxi = false;
    bool alive = true;
    bool instanceMap = true;      // a dungeon or raid map (Map::IsDungeon): the only place the fix applies
    bool fromGroundFall = false;  // this flight was the fix's own fall
    float z = 0.0f;               // where the flight ended
    float jumpHeightLimit = 60.0f;
};

struct GroundStep
{
    Ground why = Ground::OnFloor;
    float groundZ = 0.0f;         // Drop only: where to fall to
    bool intoWater = false;       // Drop only: the fall ends in water (under the surface): no fall damage
};

// The floor a bot at `landZ` falls to, from the floors read below it. Pure; DecideGround adds the guards.
// A map-only floor needs a navmesh polygon near it (the height lookup misses WMO decks); an absent map floor is represented by the
// probe's floor, never by the bot's own z (that would hide a valid polygon below).
inline GroundStep FloorFor(float landZ, Floors const& f, float jumpHeightLimit)
{
    GroundStep out;
    if (f.supportNearFeet) { out.why = Ground::Supported; return out; }
    bool const mapUsable = f.mapFloorFound && f.mapFloorNav;
    if (!f.probeFound && f.mapFloorFound && !f.mapFloorNav && landZ - f.mapFloorZ > kGroundAboveYd)
    {
        // No navmesh at the map floor, but liquid between the feet and it: never the bed under the water. Magma and slime
        // refuse; water is fallen into (below its surface, no fall damage).
        if (f.liquidFound && f.liquidLevel < landZ && f.liquidLevel > f.mapFloorZ)
        {
            if (f.liquidDamaging) { out.why = Ground::Hazard; return out; }
            // The bed here has no navmesh, like any map-only floor: a surface deeper than the jump limit is a deck over a pool the
            // height lookup missed, not a landing (the same bound TeleportLandingZ applies to a map-only floor).
            if (landZ - f.liquidLevel > jumpHeightLimit)
            {
                out.why = Ground::NoSupport;
                return out;
            }
            out.why = Ground::Drop;
            out.groundZ = f.liquidLevel - kWaterStopDepthYd > f.mapFloorZ ? f.liquidLevel - kWaterStopDepthYd : f.mapFloorZ;
            out.intoWater = true;
            return out;
        }
        out.why = Ground::NoSupport;
        return out;
    }
    float const mapForPolicy = mapUsable ? f.mapFloorZ : (f.probeFound ? f.probeZ : landZ);
    // The teleport landing's own floor rule (the higher of the navmesh probe and the map floor; a map-only floor only
    // within the jump limit, so a deck over a deeper terrain is never dropped through). It answers the landing z itself
    // when there is no floor to fall to.
    float floorZ = ai::TeleportLandingPolicy::TeleportLandingZ(landZ, f.probeFound, f.probeZ, mapForPolicy, jumpHeightLimit);
    if (landZ - floorZ <= kGroundAboveYd) { out.why = Ground::OnFloor; return out; }
    out.why = Ground::Drop;
    out.groundZ = floorZ;
    if (f.liquidFound && f.liquidLevel < landZ && f.liquidLevel > floorZ)
    {
        // Liquid lies between the feet and the floor: never the bed under it. Damaging liquid is refused, water is fallen into.
        if (f.liquidDamaging) { out.why = Ground::Hazard; return out; }
        out.groundZ = f.liquidLevel - kWaterStopDepthYd > floorZ ? f.liquidLevel - kWaterStopDepthYd : floorZ;
        out.intoWater = true;
    }
    return out;
}

// `readFloors()` (a Floors) is called once, and `hazardAt(floorZ)` (bool: magma or slime at the chosen floor) once, both only
// after every cheap guard has passed.
template <class ReadFloors, class ReadHazard>
inline GroundStep DecideGround(Landing const& l, ReadFloors&& readFloors, ReadHazard&& hazardAt)
{
    GroundStep out;
    if (l.fromGroundFall) { out.why = Ground::AlreadyFell; return out; }
    if (!l.ownLanding)    { out.why = Ground::NotThisFlight; return out; }
    if (l.inWater)        { out.why = Ground::Water; return out; }
    if (l.onTransport)    { out.why = Ground::Transport; return out; }
    if (l.onTaxi)         { out.why = Ground::TaxiFlight; return out; }
    if (!l.alive)         { out.why = Ground::Dead; return out; }
    if (!l.instanceMap)   { out.why = Ground::OpenWorld; return out; }

    Floors const f = readFloors();
    out = FloorFor(l.z, f, l.jumpHeightLimit);
    if (out.why == Ground::Drop && !out.intoWater && hazardAt(out.groundZ))
    {
        out.why = Ground::Hazard;
        out.groundZ = 0.0f;
    }
    return out;
}

// A new throw replaced the fall in the air (sampled as the same flight): it starts from here, not from the interrupted flight's apex.
inline void RestartFlight(State& state, Sample const& s)
{
    state.apexZ = s.z;
    state.x = s.x;
    state.y = s.y;
}

// A new knockback replaced the fall's spline in the air while the bot stayed on the fall's column: the flight's x/y restart from here,
// but the highest point the interrupted fall reached still counts (the core keeps the highest z since the fall began,
// Player::UpdateFallInformationIfNeed), so the landing is never under-charged. An apex at or below 0 is as real as any other.
inline void RestartFlightKeepingApex(State& state, Sample const& s)
{
    float const apex = state.apexZ;
    RestartFlight(state, s);
    if (apex > state.apexZ)
        state.apexZ = apex;
}

// The bot's own footing, from what the host read under it: the nearest navmesh polygon (its horizontal offset from the bot and its z)
// and the collision floor under its x/y. Pure.
inline bool IsSupported(bool polyFound, float polyDxyYd, float polyZ, bool collisionFound, float collisionZ, float feetZ)
{
    bool const polyUnder = polyFound && polyDxyYd <= kSupportRangeYd && polyZ <= feetZ + 0.5f && polyZ >= feetZ - kSupportDepthYd;
    bool const collisionUnder = collisionFound && collisionZ <= feetZ + 0.5f && collisionZ >= feetZ - kSupportDepthYd;
    return polyUnder || collisionUnder;
}

// The fall ended on its target (a short fall's tolerance), or in the air after an interruption.
inline bool FallArrived(float landZ, float targetZ)
{
    float const d = landZ - targetZ;
    return (d < 0.0f ? -d : d) <= kFallArrivedYd;
}

// Free fall with the core's own constants (Movement::gravity = 19.2911 yd/s², terminal velocity = 60.148 yd/s): the distance
// fallen from rest after `ms`, gravity until the terminal speed and that speed after.
inline float FallDistanceYd(uint32_t ms)
{
    constexpr float kGravity = 19.2911f;
    constexpr float kTerminalVelocity = 60.148f;
    float const seconds = float(ms) / 1000.0f;
    float const terminalSeconds = kTerminalVelocity / kGravity;
    if (seconds <= terminalSeconds)
        return 0.5f * kGravity * seconds * seconds;
    float const terminalDrop = 0.5f * kGravity * terminalSeconds * terminalSeconds;
    return terminalDrop + kTerminalVelocity * (seconds - terminalSeconds);
}

// The bot is lower than any fall from `fromZ` could have taken it in `elapsedMs`: a teleport down was taken for the grounded fall.
// The bound is generous (half a second of extra fall plus the arrived tolerance), so a real fall is never dropped.
inline bool FasterThanAFall(float fromZ, float z, uint32_t elapsedMs)
{
    return fromZ - z > FallDistanceYd(elapsedMs + 500) + kFallArrivedYd;
}

// A new knockback replaced the grounding fall in the air: it carries the interrupted height, so its landing is charged from the
// higher apex (only ever under-charged before). A teleport, another map or instance, and the fall itself never carry.
inline bool RethrowCarriesApex(bool sameInstance, bool teleporting, bool flyingNow, bool fallSpline)
{
    return sameInstance && !teleporting && flyingNow && !fallSpline;
}

// A finished spline that still reads Falling (the core's DisableSpline only sets Done) keeps Unit::IsFalling() true, and the
// engine's CanMove refuses every walk: retire it once nothing of the watcher's own grounding is still to fly.
inline bool SpentFallBlocksMove(bool splineDone, bool splineFalling, bool groundPending, bool snapPending)
{
    return splineDone && splineFalling && !groundPending && !snapPending;
}

// A spent fall cut short is let go only where the ground is directly under the bot's own x/y: the collision floor within this depth
// below its feet (the grounding's own map height read), or liquid. A navmesh polygon that only lies beside it (a ledge's lip, the
// mesh's edge) is footing for a landing decision, not proof that the bot's own x/y is over ground: a teleport just past a ledge would
// otherwise lose the falling guard and walk off.
constexpr float kReleaseGroundYd = 2.0f;

// A height up to this above the feet is still the ground it stands on: the core's terrain height carries its own search offset and
// interpolates, so a surface above the feet is a ceiling, never ground below.
constexpr float kGroundAboveFeetYd = 0.5f;

inline bool GroundUnderFeet(bool collisionFound, float collisionZ, float feetZ)
{
    return collisionFound && collisionZ <= feetZ + kGroundAboveFeetYd && collisionZ >= feetZ - kReleaseGroundYd;
}

// How far (yd, in 3D) the bot may be from the spot its spline was last seen running before the move is a relocation (a teleport, a
// summon), not the spline's own landing. A teleport finalises the spline with its elapsed time untouched, so a spline that reads
// expired at the destination proves nothing about the ground there.
constexpr float kRelocationYd = 30.0f;

// Did the bot leave the spot its own spline was last seen at? Another map, or more than kRelocationYd away, is a relocation; a spline
// that was never seen running has no known landing spot, so it is never trusted.
inline bool Relocated(bool seen, uint32_t fromMapId, float fromX, float fromY, float fromZ, uint32_t mapId, float x, float y, float z)
{
    if (!seen || mapId != fromMapId)
        return true;
    float const dx = x - fromX;
    float const dy = y - fromY;
    float const dz = z - fromZ;
    return dx * dx + dy * dy + dz * dz > kRelocationYd * kRelocationYd;
}

// The bot may let go of a spent fall: the ground is right under it, it is swimming, or its spline ran out at the spot it was running
// (not after a relocation). Anything else keeps the block and is re-checked later.
inline bool SpentFallReleased(int32_t remainingMs, bool groundUnder, bool inWater, bool relocated)
{
    return groundUnder || inWater || (remainingMs <= 0 && !relocated);
}

// A stranded bot (a spent fall with no ground of its own) is probed again at most this often (ms), never on every visit: the watcher
// runs per bot per tick, and a bot left in the air would otherwise cost terrain reads forever. 0 is "never probed".
constexpr uint32_t kReleaseProbeMs = 1000;

inline bool ReleaseProbeDue(uint32_t nowMs, uint32_t lastMs)
{
    return lastMs == 0 || int32_t(nowMs - lastMs) >= int32_t(kReleaseProbeMs);
}

// Is the bot where its own grounding fall can be? The fall is vertical, from `fromZ` to `floorZ`, at the x/y it was grounded at: a
// bot anywhere else was moved by something else (a teleport above or below it, a summon, a new throw), and the grounding state is
// dropped instead of being taken for the fall's landing.
inline bool OnTheFallsPath(float x, float y, float z, float fromX, float fromY, float fromZ, float floorZ, float xyYd, float zYd)
{
    float const dx = x - fromX;
    float const dy = y - fromY;
    if (dx * dx + dy * dy > xyYd * xyYd)
        return false;
    float const high = fromZ > floorZ ? fromZ : floorZ;
    float const low = fromZ > floorZ ? floorZ : fromZ;
    return z <= high + zYd && z >= low - zYd;
}

// A grounding fall that was never seen flying but whose bot now stands on its target, below where it was grounded: the whole fall ran
// between two of the bot's turns, and its damage is still due.
inline bool FallRanUnseen(float z, float floorZ, float fromZ)
{
    return FallArrived(z, floorZ) && z < fromZ - kFallArrivedYd;
}
}
}
