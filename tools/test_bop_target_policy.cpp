// Standalone test for the Blessing of Protection target choice (#1082). Build and run with:
//   g++ -std=c++17 -Wall -Wextra tools/test_bop_target_policy.cpp -o <out> && <out>
#include "../ai/playerbot/policy/class/BopTargetPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::BopCandidate;
using ai::PickBopTarget;
using ai::BopTargetAllowed;

static BopCandidate Make(float hp, float dist = 5.0f, bool tank = false, bool forb = false)
{
    BopCandidate c;
    c.healthPct = hp;
    c.distance = dist;
    c.isTank = tank;
    c.forbearance = forb;
    return c;
}

int main()
{
    std::cout << "Starting TortoiseBots Blessing of Protection target tests...\n";

    // The reported case: the tank at 10% is skipped; the dps at 20% is blessed.
    {
        std::vector<BopCandidate> v = { Make(10.0f, 5.0f, true), Make(20.0f) };
        CHECK(PickBopTarget(v) == 1);
    }
    // The lowest eligible ally wins, whatever the order.
    {
        std::vector<BopCandidate> v = { Make(25.0f), Make(12.0f), Make(18.0f) };
        CHECK(PickBopTarget(v) == 1);
    }
    // A Forbearance target is skipped even at the lowest health; the next eligible one is taken.
    {
        std::vector<BopCandidate> v = { Make(5.0f, 5.0f, false, true), Make(22.0f) };
        CHECK(PickBopTarget(v) == 1);
    }
    // No eligible ally: a tank only, or only Forbearance targets, or only allies above 30%: no cast.
    {
        std::vector<BopCandidate> tankOnly = { Make(4.0f, 5.0f, true) };
        CHECK(PickBopTarget(tankOnly) == -1);
        std::vector<BopCandidate> forbOnly = { Make(9.0f, 5.0f, false, true) };
        CHECK(PickBopTarget(forbOnly) == -1);
        std::vector<BopCandidate> healthy = { Make(31.0f), Make(90.0f) };
        CHECK(PickBopTarget(healthy) == -1);
        std::vector<BopCandidate> none;
        CHECK(PickBopTarget(none) == -1);
    }
    // The 30% threshold is inclusive; the 30-yard reach is inclusive.
    {
        std::vector<BopCandidate> edge = { Make(30.0f) };
        CHECK(PickBopTarget(edge) == 0);
        std::vector<BopCandidate> reach = { Make(20.0f, 30.0f) };
        CHECK(PickBopTarget(reach) == 0);
        std::vector<BopCandidate> far = { Make(20.0f, 30.5f) };
        CHECK(PickBopTarget(far) == -1);
    }
    // A raid main tank or main assist in a dps spec is a tank too (the value marks it): never picked at 25%.
    {
        std::vector<BopCandidate> markedMainTank = { Make(25.0f, 5.0f, true), Make(28.0f) };
        CHECK(PickBopTarget(markedMainTank) == 1);
        std::vector<BopCandidate> onlyMarked = { Make(25.0f, 5.0f, true) };
        CHECK(PickBopTarget(onlyMarked) == -1);
    }
    // The caster itself is a candidate when it is not the tank; as the tank it is never chosen.
    {
        std::vector<BopCandidate> self = { Make(15.0f) };
        CHECK(PickBopTarget(self) == 0);
        std::vector<BopCandidate> selfTank = { Make(15.0f, 0.0f, true) };
        CHECK(PickBopTarget(selfTank) == -1);
    }

    // Round 4: an encounter veto (a boss-duty victim, the only non-tank on the threat list) cannot be bypassed here.
    {
        BopCandidate puller = Make(10.0f);
        puller.encounterVeto = true;
        std::vector<BopCandidate> onlyPuller = { puller };
        CHECK(PickBopTarget(onlyPuller) == -1);
        std::vector<BopCandidate> pullerAndOther = { puller, Make(25.0f) };
        CHECK(PickBopTarget(pullerAndOther) == 1);
    }
    // Round 4: a victim that already carries the blessing (the cast would be refused) does not block the next one.
    {
        BopCandidate blessed = Make(5.0f);
        blessed.alreadyProtected = true;
        std::vector<BopCandidate> v = { blessed, Make(20.0f) };
        CHECK(PickBopTarget(v) == 1);
        std::vector<BopCandidate> only = { blessed };
        CHECK(PickBopTarget(only) == -1);
    }
    // Round 4: the lowest-health victim behind a corner or on another floor does not block a castable ally.
    {
        BopCandidate behindCorner = Make(8.0f);
        behindCorner.lineOfSight = false;
        BopCandidate otherFloor = Make(9.0f);
        otherFloor.zDelta = -20.0f;
        std::vector<BopCandidate> v = { behindCorner, otherFloor, Make(25.0f) };
        CHECK(PickBopTarget(v) == 2);
        std::vector<BopCandidate> twoVictims = { behindCorner, Make(27.0f) };
        CHECK(PickBopTarget(twoVictims) == 1);
        // Nobody castable now: no pick (no movement fallback).
        std::vector<BopCandidate> noneCastable = { behindCorner, otherFloor };
        CHECK(PickBopTarget(noneCastable) == -1);
        CHECK(!ai::BopCastableNow(behindCorner));
        CHECK(!ai::BopCastableNow(otherFloor));
        CHECK(ai::BopCastableNow(Make(10.0f)));
        BopCandidate edgeZ = Make(10.0f);
        edgeZ.zDelta = 8.0f;
        CHECK(ai::BopCastableNow(edgeZ));
        edgeZ.zDelta = 8.5f;
        CHECK(!ai::BopCastableNow(edgeZ));
    }
    // The cast-time recheck reads the same eligibility: a cached target that gained Forbearance, became a protected
    // tank, already carries the blessing, is in an encounter veto, or was topped up is no longer allowed. Reach is
    // the selector's own concern, so a distant candidate stays allowed here.
    {
        CHECK(BopTargetAllowed(Make(20.0f)));
        CHECK(BopTargetAllowed(Make(30.0f)));
        CHECK(BopTargetAllowed(Make(20.0f, 30.5f)));   // reach is not part of the cast-time rule
        CHECK(!BopTargetAllowed(Make(31.0f)));
        CHECK(!BopTargetAllowed(Make(20.0f, 5.0f, true)));
        CHECK(!BopTargetAllowed(Make(20.0f, 5.0f, false, true)));
        BopCandidate blessed = Make(20.0f);
        blessed.alreadyProtected = true;
        CHECK(!BopTargetAllowed(blessed));
        BopCandidate vetoed = Make(20.0f);
        vetoed.encounterVeto = true;
        CHECK(!BopTargetAllowed(vetoed));
    }

    // Round 4: the shared protected-tank predicate (both paths) refuses a marked main tank or assist whose role is dps.
    {
        CHECK(ai::IsProtectedTank(true, false, false, false));
        CHECK(ai::IsProtectedTank(false, true, false, false));   // marked Main Tank, dps role
        CHECK(ai::IsProtectedTank(false, false, true, false));   // marked Main Assist, dps role
        CHECK(ai::IsProtectedTank(false, false, false, true));   // the run's lead tank
        CHECK(!ai::IsProtectedTank(false, false, false, false));
        // The boss-escape gate refuses such a victim like the ordinary selector does.
        ai::VictimEscapeGuards open;
        bool const markedDps = ai::IsProtectedTank(false, true, false, false);
        CHECK(ai::VictimEscapeFor(true, markedDps, true, true, 5, ai::VictimEscapeReady(), open) == ai::VictimEscape::None);
        CHECK(ai::VictimEscapeFor(true, false, true, true, 5, ai::VictimEscapeReady(), open) == ai::VictimEscape::AskProtection);
        // The encounter veto is one function for both paths.
        ai::VictimEscapeGuards duty;
        duty.holdsDuty = true;
        ai::VictimEscapeGuards onlyTarget;
        onlyTarget.otherNonTankTarget = false;
        CHECK(ai::VictimEscapeEncounterVeto(duty));
        CHECK(ai::VictimEscapeEncounterVeto(onlyTarget));
        CHECK(!ai::VictimEscapeEncounterVeto(open));
        CHECK(ai::VictimEscapeFor(true, false, true, true, 5, ai::VictimEscapeReady(), duty) == ai::VictimEscape::None);
        CHECK(ai::VictimEscapeFor(true, false, true, true, 5, ai::VictimEscapeReady(), onlyTarget) == ai::VictimEscape::None);
    }

    std::cout << "All Blessing of Protection target tests passed.\n";
    return 0;
}
