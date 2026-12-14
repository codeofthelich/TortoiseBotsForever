// Standalone check for ai/playerbot/policy/move/TeleportTaxiCleanupPolicy.h:
//   g++ -std=c++17 -Wall -Wextra -I. tools/test_teleport_taxi_cleanup_policy.cpp -o /tmp/test_teleport_taxi_cleanup_policy && /tmp/test_teleport_taxi_cleanup_policy
#include "ai/playerbot/policy/move/TeleportTaxiCleanupPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::PlanTeleportPreClean;
using ai::TeleportPreCleanFacts;
using ai::TeleportPreCleanPlan;

static void TestIdleBotNeedsNoCleanup()
{
    TeleportPreCleanFacts facts;
    TeleportPreCleanPlan const plan = PlanTeleportPreClean(facts);
    CHECK(!plan.suppressFlightFinalizeTeleport);
    CHECK(!plan.cleanupTaxiFlight);
    CHECK(!plan.clearMotionMaster);
    CHECK(!plan.stopMoving);
}

static void TestActiveTaxiFlightSuppressesDestTeleportAndCleansAll()
{
    TeleportPreCleanFacts facts;
    facts.inFlight = true;
    facts.hasTaxiPath = true;
    facts.hasTaxiFlags = true;
    facts.hasFlightGenerator = true;
    facts.hasActiveMotion = true;
    facts.splineActive = true;

    TeleportPreCleanPlan const plan = PlanTeleportPreClean(facts);
    CHECK(plan.suppressFlightFinalizeTeleport);
    CHECK(plan.cleanupTaxiFlight);
    CHECK(plan.clearMotionMaster);
    CHECK(plan.stopMoving);
}

static void TestPartialOrStaleTaxiStateStillCleansWithoutFlightGen()
{
    for (int mode = 0; mode < 3; ++mode)
    {
        TeleportPreCleanFacts facts;
        if (mode == 0) facts.inFlight = true;
        if (mode == 1) facts.hasTaxiPath = true;
        if (mode == 2) facts.hasTaxiFlags = true;

        TeleportPreCleanPlan const plan = PlanTeleportPreClean(facts);
        CHECK(!plan.suppressFlightFinalizeTeleport);
        CHECK(plan.cleanupTaxiFlight);
        CHECK(plan.clearMotionMaster);
        CHECK(plan.stopMoving);
    }
}

static void TestFlightGeneratorWithoutUnitStateStillSuppressesFinalizeTeleport()
{
    TeleportPreCleanFacts facts;
    facts.hasFlightGenerator = true;

    TeleportPreCleanPlan const plan = PlanTeleportPreClean(facts);
    CHECK(plan.suppressFlightFinalizeTeleport);
    CHECK(plan.cleanupTaxiFlight);
    CHECK(plan.clearMotionMaster);
    CHECK(plan.stopMoving);
}

static void TestNonTaxiMovementClearsMotionAndStopsSpline()
{
    TeleportPreCleanFacts facts;
    facts.hasActiveMotion = true;
    facts.splineActive = true;

    TeleportPreCleanPlan const plan = PlanTeleportPreClean(facts);
    CHECK(!plan.suppressFlightFinalizeTeleport);
    CHECK(!plan.cleanupTaxiFlight);
    CHECK(plan.clearMotionMaster);
    CHECK(plan.stopMoving);
}

static void TestBareSplineWithoutActiveGeneratorStopsMovingOnly()
{
    TeleportPreCleanFacts facts;
    facts.splineActive = true;

    TeleportPreCleanPlan const plan = PlanTeleportPreClean(facts);
    CHECK(!plan.suppressFlightFinalizeTeleport);
    CHECK(!plan.cleanupTaxiFlight);
    CHECK(!plan.clearMotionMaster);
    CHECK(plan.stopMoving);
}

int main()
{
    TestIdleBotNeedsNoCleanup();
    TestActiveTaxiFlightSuppressesDestTeleportAndCleansAll();
    TestPartialOrStaleTaxiStateStillCleansWithoutFlightGen();
    TestFlightGeneratorWithoutUnitStateStillSuppressesFinalizeTeleport();
    TestNonTaxiMovementClearsMotionAndStopsSpline();
    TestBareSplineWithoutActiveGeneratorStopsMovingOnly();
    std::cout << "test_teleport_taxi_cleanup_policy: all checks passed\n";
    return 0;
}
