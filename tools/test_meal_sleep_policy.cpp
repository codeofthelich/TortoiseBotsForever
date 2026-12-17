#include "../ai/playerbot/policy/combat/MealSleepPolicy.h"

#include <cstdint>
#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "FAIL line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai;

int main()
{
    // No meal sleep: never broken, never over.
    CHECK(!MealSleepBroken(0, 0, 5000, false));
    CHECK(!MealSleepOver(0, 0, 5000));

    // A 24 s meal sleep from t=1000.
    uint32_t const since = 1000, until = 25000;
    // Inside the grace the cast may still be landing.
    CHECK(!MealSleepBroken(since, until, 1000, false));
    CHECK(!MealSleepBroken(since, until, 2999, false));
    // After the grace a bot not seated on a meal wakes up.
    CHECK(MealSleepBroken(since, until, 3000, false));
    CHECK(MealSleepBroken(since, until, 20000, false));
    // A seated meal keeps sleeping.
    CHECK(!MealSleepBroken(since, until, 20000, true));
    // Past the end it is simply over.
    CHECK(!MealSleepBroken(since, until, 25000, false));
    CHECK(MealSleepOver(since, until, 25000));
    CHECK(!MealSleepOver(since, until, 24999));

    // A wrapping timer.
    uint32_t const wsince = 0xFFFFF000u, wuntil = wsince + 24000u;
    CHECK(!MealSleepBroken(wsince, wuntil, 0xFFFFF000u + 1000u, false));
    CHECK(MealSleepBroken(wsince, wuntil, wsince + 5000u, false));
    CHECK(!MealSleepOver(wsince, wuntil, wsince + 5000u));
    CHECK(MealSleepOver(wsince, wuntil, wsince + 24000u));

    // Movement orders wake; moving orders also stand the bot up.
    for (char const* v : { "follow", "come", "stay", "hold", "move-direct", "free" })
        CHECK(OrderWakesBot(v));
    for (char const* v : { "attack", "pull", "sell", "rest", "" })
        CHECK(!OrderWakesBot(v));
    CHECK(OrderStandsBot("follow") && OrderStandsBot("come") && OrderStandsBot("move-direct"));
    CHECK(!OrderStandsBot("stay") && !OrderStandsBot("hold") && !OrderStandsBot("free"));

    std::cout << "RESULT: PASS\n";
    return 0;
}
