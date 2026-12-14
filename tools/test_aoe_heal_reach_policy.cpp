// Area-heal reach gates: hurt allies must stand inside the spell's own
// radius of its own centre, not the bot's 30-yard scan.
// Decision lives in ai/playerbot/policy/heal/AoeHealReachPolicy.h.

#include "../ai/playerbot/policy/heal/AoeHealReachPolicy.h"

#include <cstdlib>
#include <iostream>
#include <vector>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::AoeAllyReach;
using ai::CountHurtAlliesInReach;
using ai::IsHurtInAoeReach;

int main()
{
    std::cout << "Starting TortoiseBots AoE-heal reach policy tests...\n";

    // Chain Heal jump radius: only allies inside the jump reach count.
    {
        AoeAllyReach const allies[] = {
            {12.4f, 40.0f, true},   // inside, hurt: counts
            {12.5f, 40.0f, true},   // boundary is inclusive
            {12.6f, 40.0f, true},   // outside: does not
            {3.0f, 70.0f, true},    // at the health line: counts
            {3.0f, 70.1f, true},    // just above: does not
            {3.0f, 90.0f, true},
            {3.0f, 10.0f, false},   // dead: does not
        };
        CHECK(CountHurtAlliesInReach(allies, 7, 12.5f, 70.0f) == 3);
        std::cout << "  [PASS] chain-heal reach: 12.5 yd around the target, medium band\n";
    }

    // Wild Growth radius around the target: a 30 yd planner scan is not it.
    {
        std::vector<AoeAllyReach> const allies = {
            {0.0f, 20.0f, true},    // the target itself
            {14.9f, 60.0f, true},
            {15.0f, 60.0f, true},
            {15.1f, 60.0f, true},
        };
        CHECK(CountHurtAlliesInReach(allies.data(), allies.size(), 15.0f, 70.0f) == 3);
        CHECK(CountHurtAlliesInReach(allies.data(), allies.size(), 30.0f, 70.0f) == 4);
        std::cout << "  [PASS] wild-growth reach: 15 yd around the target\n";
    }

    // Prayer of Healing: 40 yd around the target, and nothing else.
    {
        AoeAllyReach const allies[] = {
            {39.9f, 65.0f, true},
            {40.0f, 65.0f, true},
            {40.1f, 65.0f, true},
            {5.0f, 80.0f, true},
        };
        CHECK(CountHurtAlliesInReach(allies, 4, 40.0f, 70.0f) == 2);
        std::cout << "  [PASS] prayer-of-healing reach: 40 yd around the target\n";
    }

    // Zero samples and all-dead lists must not count.
    {
        CHECK(CountHurtAlliesInReach(nullptr, 0, 10.0f, 70.0f) == 0);
        AoeAllyReach const dead[] = {{1.0f, 5.0f, false}, {2.0f, 5.0f, false}};
        CHECK(CountHurtAlliesInReach(dead, 2, 40.0f, 70.0f) == 0);
        CHECK(IsHurtInAoeReach({0.0f, 100.0f, true}, 10.0f, 70.0f) == false);
        std::cout << "  [PASS] empty, dead and full-health allies do not count\n";
    }

    std::cout << "All AoE-heal reach policy tests passed.\n";
    return 0;
}
