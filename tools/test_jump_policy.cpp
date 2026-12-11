#include "../ai/playerbot/JumpPolicy.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

namespace
{
bool Near(float a, float b, float eps = 1e-2f)
{
    return std::fabs(a - b) <= eps;
}

// The jump a bot makes at the default speeds, from the take-off height to a landing `drop` yd lower. The module
// computes the horizontal distance as hSpeed * flight time and the collision settles the landing there; the core
// jump spline then receives either the horizontal speed (the old call) or the flight time (the fix).
void CheckJumpArc(float drop, float issueShownApex)
{
    constexpr float vSpeed = 7.96f;
    constexpr float hSpeed = 7.0f;
    float const zDiff = -drop;
    float const physicalApex = vSpeed * vSpeed / (2.0f * ai::JumpArc::kGravity);

    float const flightSec = ai::JumpArc::FlightTimeSec(vSpeed, zDiff);
    CHECK(flightSec > 0.0f);
    float const distance2d = hSpeed * flightSec;
    float const distance3d = std::sqrt(distance2d * distance2d + drop * drop);

    // The old call passes hSpeed, so the core flies the 3D distance at that speed: the flight lasts longer than
    // the physical one and the arc grows with its square. These are the issue's shown apex values.
    auto const oldDurationMs = static_cast<std::uint32_t>(distance3d / hSpeed * 1000.0f + 0.5f);
    float const oldApex = ai::JumpArc::ApexAboveTakeoff(zDiff,
        ai::JumpArc::ParabolicAmplitude(oldDurationMs), oldDurationMs);
    CHECK(Near(oldApex, issueShownApex));
    CHECK(oldDurationMs >= ai::JumpArc::SplineDurationMs(flightSec));

    // The fix passes the flight time as the duration: the core derives the 3D speed from it, so the flight is the
    // physical one and the arc is the physical apex above the take-off for every drop.
    std::uint32_t const durationMs = ai::JumpArc::SplineDurationMs(flightSec);
    float const durationSec = static_cast<float>(durationMs) / 1000.0f;
    float const newApex = ai::JumpArc::ApexAboveTakeoff(zDiff,
        ai::JumpArc::ParabolicAmplitude(durationMs), durationMs);
    CHECK(Near(newApex, physicalApex));
    CHECK(Near(distance2d / durationSec, hSpeed)); // horizontal speed the core derives: the landing is where computed
    if (drop > 0.0f)
        CHECK(newApex < oldApex); // the drop no longer lifts the arc
}
}

int main()
{
    std::cout << "Starting TortoiseBots jump policy tests...\n";

    // Dungeons and raids (Map::IsDungeon()): no jumping.
    CHECK(!ai::JumpAllowedOnMap(true, false));
    std::cout << "  [PASS] no automatic jumps in dungeons/raids\n";

    // An explicit player order still works there.
    CHECK(ai::JumpAllowedOnMap(true, true));
    std::cout << "  [PASS] explicit jump order allowed in dungeons\n";

    // Open world and battlegrounds: unchanged.
    CHECK(ai::JumpAllowedOnMap(false, false));
    CHECK(ai::JumpAllowedOnMap(false, true));
    std::cout << "  [PASS] jumps allowed elsewhere\n";

    // The kit gate: open-world bot without a real player master always passes.
    CHECK(ai::JumpKitAllowed(false, false, false, false));
    std::cout << "  [PASS] open-world bot with no real master\n";

    // A real player's companion needs JumpWithPlayer outside a battleground.
    CHECK(!ai::JumpKitAllowed(true, false, false, false));
    CHECK(ai::JumpKitAllowed(true, false, true, false));
    std::cout << "  [PASS] real-player master needs JumpWithPlayer\n";

    // A battleground needs JumpInBg, except that JumpWithPlayer already allows a real player's bot there.
    CHECK(!ai::JumpKitAllowed(false, true, false, false));
    CHECK(ai::JumpKitAllowed(false, true, false, true));
    CHECK(ai::JumpKitAllowed(true, true, true, false));
    CHECK(ai::JumpKitAllowed(true, true, true, true));
    std::cout << "  [PASS] battleground gated by JumpInBg/JumpWithPlayer\n";

    // The build-time chance roll: zero never passes, a pass needs roll < chance.
    CHECK(!ai::JumpChancePasses(0.0f, 0.0f));
    CHECK(!ai::JumpChancePasses(0.5f, 0.5f));
    CHECK(ai::JumpChancePasses(0.5f, 0.499f));
    CHECK(ai::JumpChancePasses(1.0f, 0.999f));
    std::cout << "  [PASS] chance roll\n";

    // The issue's table: landing 0, 5, 10 and 20 yd below the take-off. The old speed call showed 1.64, 2.77,
    // 6.03 and 19.36 yd above the take-off; with the flight time as the duration every one is the physical apex.
    CheckJumpArc(0.0f, 1.64f);
    CheckJumpArc(5.0f, 2.77f);
    CheckJumpArc(10.0f, 6.03f);
    CheckJumpArc(20.0f, 19.36f);
    std::cout << "  [PASS] jump spline arc matches the physical jump at any drop\n";

    // A jump that lands higher is the same parabola: the apex above the take-off does not change either.
    CheckJumpArc(-1.0f, 1.69f);
    std::cout << "  [PASS] jump spline arc matches a landing above the take-off\n";

    // The duration is a positive millisecond count; on flat ground it is the 0.825 s flight, rounded.
    CHECK(ai::JumpArc::SplineDurationMs(0.825251f) == 825);
    CHECK(ai::JumpArc::SplineDurationMs(0.0004f) == 1);
    CHECK(ai::JumpArc::SplineDurationMs(0.0f) == 1);
    CHECK(ai::JumpArc::SplineDurationMs(-1.0f) == 1);
    // With no drop the amplitude is the apex; the amplitude is the one the core clamps into [0.5, 1000].
    CHECK(Near(ai::JumpArc::ApexAboveTakeoff(0.0f, ai::JumpArc::ParabolicAmplitude(825), 825), 1.645f));
    CHECK(ai::JumpArc::ParabolicAmplitude(1) == ai::JumpArc::kAmplitudeMin);
    CHECK(ai::JumpArc::ParabolicAmplitude(60000) == ai::JumpArc::kAmplitudeMax);
    std::cout << "  [PASS] jump spline duration and amplitude\n";

    std::cout << "All TortoiseBots jump policy tests passed.\n";
    return 0;
}
