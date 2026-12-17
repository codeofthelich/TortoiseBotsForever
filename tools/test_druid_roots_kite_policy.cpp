#include "../ai/playerbot/policy/class/DruidRootsKitePolicy.h"

#include <cstdint>
#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai;

int main()
{
    std::cout << "Starting TortoiseBots druid roots kite policy tests...\n";

    // A mob hitting the bot with every other gate clear is kite-rootable.
    CHECK(RootsKiteAllowed(true, 1, true, false, false));
    CHECK(RootsKiteAllowed(true, 3, true, false, false));

    // A mob hitting the tank (or anyone else) is never kite-rooted.
    CHECK(!RootsKiteAllowed(false, 1, true, false, false));
    CHECK(!RootsKiteAllowed(false, 3, true, false, false));
    std::cout << "  [PASS] only a mob whose victim is the bot is eligible\n";

    // Existing gates still hold on their own.
    CHECK(!RootsKiteAllowed(true, 4, true, false, false));
    CHECK(!RootsKiteAllowed(true, 1, false, false, false));
    CHECK(!RootsKiteAllowed(true, 1, true, true, false));
    CHECK(!RootsKiteAllowed(true, 1, true, false, true));
    std::cout << "  [PASS] attacker count, mana, own roots and debuff slot gates hold\n";

    std::cout << "All TortoiseBots druid roots kite policy tests passed.\n";
    return 0;
}
