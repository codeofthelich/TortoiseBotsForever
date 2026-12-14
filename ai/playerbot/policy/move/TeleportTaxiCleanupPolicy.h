#pragma once

// ForeverCore's Player::TeleportTo only calls DisableSpline() and
// MotionMaster::InterruptOnTeleport() (which merely sets DEACTIVATED on the
// top MovementGenerator without removing it). When a bot is on a taxi flight,
// the next MotionMaster::Update calls FlightPathMovementGenerator::DoReset,
// relaunching the taxi spline from the newly teleported coordinates.
//
// Calling Player::FinishTaxiFlight() before TeleportTo is also wrong for a
// coordinate teleport: FinishTaxiFlight removes FLIGHT_MOTION_TYPE with
// active=true, and FlightPathMovementGenerator::DoFinalize then calls
// TeleportTo(destNode), which hijacks or blocks the subsequent TeleportTo.
// Replacing the top generator first so FlightPathMovementGenerator finalizes
// inactive, then clearing MotionMaster to idle, running CleanupAfterTaxiFlight,
// and stopping any active spline lets the bot land and stand at the target.
//
// Core-free and header-only so tools/test_teleport_taxi_cleanup_policy.cpp
// compiles directly with C++17.

namespace ai
{

struct TeleportPreCleanFacts
{
    bool inFlight = false;
    bool hasTaxiPath = false;
    bool hasTaxiFlags = false;
    bool hasFlightGenerator = false;
    bool hasActiveMotion = false;
    bool splineActive = false;
};

struct TeleportPreCleanPlan
{
    bool suppressFlightFinalizeTeleport = false;
    bool cleanupTaxiFlight = false;
    bool clearMotionMaster = false;
    bool stopMoving = false;
};

inline TeleportPreCleanPlan PlanTeleportPreClean(TeleportPreCleanFacts const& facts)
{
    TeleportPreCleanPlan plan;
    bool const anyTaxi = facts.inFlight || facts.hasTaxiPath || facts.hasTaxiFlags || facts.hasFlightGenerator;
    plan.suppressFlightFinalizeTeleport = facts.hasFlightGenerator;
    plan.cleanupTaxiFlight = anyTaxi;
    plan.clearMotionMaster = anyTaxi || facts.hasActiveMotion;
    plan.stopMoving = anyTaxi || facts.hasActiveMotion || facts.splineActive;
    return plan;
}

} // namespace ai
