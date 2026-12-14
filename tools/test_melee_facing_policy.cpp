// Standalone check for ai/playerbot/policy/combat/MeleeFacingPolicy.h:
//   g++ -std=c++17 -Wall -Wextra tools/test_melee_facing_policy.cpp -o /tmp/test_melee_facing_policy
//   /tmp/test_melee_facing_policy
#include "../ai/playerbot/policy/combat/MeleeFacingPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai::melee_facing;

int main()
{
    std::cout << "Starting TortoiseBots melee facing policy tests...\n";

    // Only a live target that is the bot's armed melee swing victim, already in
    // melee reach and outside the front arc gets a turn; approaching targets,
    // targets already in front and bots not auto-attacking stay untouched.
    CHECK(NeedsTurn(true, true, false, true));
    CHECK(!NeedsTurn(true, true, true, true));
    CHECK(!NeedsTurn(true, false, false, true));
    CHECK(!NeedsTurn(false, true, false, true));
    CHECK(!NeedsTurn(true, true, false, false));
    CHECK(!NeedsTurn(false, false, false, false));

    // A fresh throttle is ready; the first turn arms the cooldown and the next
    // turn is refused until the interval elapses.
    CHECK(kTurnIntervalMs == 500);
    Throttle throttle;
    CHECK(TurnDue(throttle, 1234));
    NoteTurn(throttle, 1000);
    CHECK(!TurnDue(throttle, 1000));
    CHECK(!TurnDue(throttle, 1499));
    CHECK(TurnDue(throttle, 1500));

    // Clock wrap must not stall the turn forever.
    Throttle wrapped;
    NoteTurn(wrapped, 0xFFFFFF00u);
    CHECK(!TurnDue(wrapped, 0x00000010u)); // 272 ms later
    CHECK(TurnDue(wrapped, 0x00000100u));  // 512 ms later

    std::cout << "melee facing policy: all tests passed\n";
    return 0;
}
