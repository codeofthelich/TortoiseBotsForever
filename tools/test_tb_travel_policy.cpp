#include "../ai/playerbot/policy/travel/TbTravelPolicy.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x << "\n"; \
        std::exit(1); \
    } \
} while (0)

int main()
{
    std::cout << "Starting TortoiseBots TbTravelPolicy tests...\n";

    // Test 1: Pre-flight validation order and acceptance
    {
        ai::TbTravelStartInputs valid;
        valid.isBot = true;
        valid.hasEngine = true;
        valid.alive = true;
        valid.validCoords = true;
        valid.sameMap = true;
        valid.hasGround = true;

        auto ok = ai::DecideTbTravelStart(valid);
        CHECK(ok.accepted);
        CHECK(ok.code == ai::TbTravelStartCode::Ok);
        CHECK(std::string(ok.codeText).empty());

        // Cross-map with a known route is accepted
        ai::TbTravelStartInputs crossOk = valid;
        crossOk.sameMap = false;
        crossOk.hasCrossMapRoute = true;
        CHECK(ai::DecideTbTravelStart(crossOk).accepted);

        // Refusal priority checks
        ai::TbTravelStartInputs bad = valid;
        bad.isBot = false;
        bad.alive = false;
        bad.hasGround = false;
        auto r = ai::DecideTbTravelStart(bad);
        CHECK(!r.accepted && r.code == ai::TbTravelStartCode::NotABot);
        CHECK(std::string(r.codeText) == "not-a-bot");

        bad = valid;
        bad.hasEngine = false;
        r = ai::DecideTbTravelStart(bad);
        CHECK(!r.accepted && r.code == ai::TbTravelStartCode::NoEngine);
        CHECK(std::string(r.codeText) == "no-engine");

        bad = valid;
        bad.alive = false;
        r = ai::DecideTbTravelStart(bad);
        CHECK(!r.accepted && r.code == ai::TbTravelStartCode::Dead);
        CHECK(std::string(r.codeText) == "dead");

        bad = valid;
        bad.beingTeleported = true;
        r = ai::DecideTbTravelStart(bad);
        CHECK(!r.accepted && r.code == ai::TbTravelStartCode::Teleporting);
        CHECK(std::string(r.codeText) == "teleporting");

        bad = valid;
        bad.inFlight = true;
        r = ai::DecideTbTravelStart(bad);
        CHECK(!r.accepted && r.code == ai::TbTravelStartCode::InFlight);
        CHECK(std::string(r.codeText) == "in-flight");

        bad = valid;
        bad.validCoords = false;
        r = ai::DecideTbTravelStart(bad);
        CHECK(!r.accepted && r.code == ai::TbTravelStartCode::BadCoords);
        CHECK(std::string(r.codeText) == "bad-argument");

        bad = valid;
        bad.sameMap = false;
        bad.hasCrossMapRoute = false;
        r = ai::DecideTbTravelStart(bad);
        CHECK(!r.accepted && r.code == ai::TbTravelStartCode::NoRoute);
        CHECK(std::string(r.codeText) == "no-route");

        bad = valid;
        bad.hasGround = false;
        r = ai::DecideTbTravelStart(bad);
        CHECK(!r.accepted && r.code == ai::TbTravelStartCode::NoGround);
        CHECK(std::string(r.codeText) == "no-ground");
    }
    std::cout << "  [PASS] Test 1: Pre-flight validation passed\n";

    // Test 2: 3D distance, rounding, and arrival gate
    {
        float const d = ai::TbTravelDistance3d(1595.0f, 291.0f, -40.0f, 1595.0f, 291.0f, 56.5f);
        CHECK(std::fabs(d - 96.5f) < 0.01f);
        CHECK(ai::TbTravelRoundedDistanceYd(d) == 97);
        CHECK(ai::TbTravelRoundedDistanceYd(-1.0f) == -1);
        CHECK(ai::TbTravelRoundedDistanceYd(std::numeric_limits<float>::quiet_NaN()) == -1);

        // Undercity bottom vs top: same X/Y, 96.5 yd Z difference must NOT count as arrived
        CHECK(!ai::TbTravelArrived(true, false, d));
        // Wrong map never arrives
        CHECK(!ai::TbTravelArrived(false, false, 1.0f));
        // Still riding transport/lift does not arrive until stepped off
        CHECK(!ai::TbTravelArrived(true, true, 2.0f));
        // Within 5 yd on same map off transport arrives
        CHECK(ai::TbTravelArrived(true, false, 5.0f));
        CHECK(ai::TbTravelArrived(true, false, 0.5f));
        CHECK(!ai::TbTravelArrived(true, false, 5.1f));
    }
    std::cout << "  [PASS] Test 2: Distance and arrival passed\n";

    // Test 3: Pinned protection and lift permission
    {
        CHECK(ai::TbTravelAllowsLift(true, true, false, false, false, false));
        CHECK(!ai::TbTravelAllowsLift(false, true, false, false, false, false));
        CHECK(!ai::TbTravelAllowsLift(true, false, false, false, false, false));
        CHECK(!ai::TbTravelAllowsLift(true, true, true, false, false, false));
        CHECK(!ai::TbTravelAllowsLift(true, true, false, true, false, false));
        CHECK(!ai::TbTravelAllowsLift(true, true, false, false, true, false));
        CHECK(!ai::TbTravelAllowsLift(true, true, false, false, false, true));

        CHECK(ai::TbTravelBlocksOtherTravel(true));
        CHECK(!ai::TbTravelBlocksOtherTravel(false));
        CHECK(ai::TbTravelBlocksRpg(true));
        CHECK(!ai::TbTravelBlocksRpg(false));
        CHECK(ai::TbTravelSuppressesShortcutTeleport(true));
        CHECK(!ai::TbTravelSuppressesShortcutTeleport(false));
        CHECK(ai::TbTravelSuppressesRescueTeleport(true));
        CHECK(!ai::TbTravelSuppressesRescueTeleport(false));
        CHECK(ai::TbTravelSuppressesGroupMovement(true));
        CHECK(!ai::TbTravelSuppressesGroupMovement(false));
        CHECK(!ai::TbTravelAllowsCatchUpTeleport(true));
        CHECK(ai::TbTravelAllowsCatchUpTeleport(false));
    }
    std::cout << "  [PASS] Test 3: Pinned protection and lift rules passed\n";

    std::cout << "All TbTravelPolicy tests passed!\n";
    return 0;
}
