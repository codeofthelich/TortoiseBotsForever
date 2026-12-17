#include "../ai/playerbot/policy/combat/CombatIdlePolicy.h"

#include <cstdint>
#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::COMBAT_IDLE_EXIT_SECONDS;
using ai::STALE_COMBAT_FLAG_DROP_SECONDS;
using ai::CombatEndDue;
using ai::CombatIdleExitDue;
using ai::CombatOrderHolds;
using ai::StaleCombatFlagDropDue;
using ai::WalkedIntoFight;

int main()
{
    std::cout << "Starting TortoiseBots combat-idle policy tests...\n";

    CHECK(COMBAT_IDLE_EXIT_SECONDS == 30u);
    std::cout << "  [PASS] idle window is 30 seconds\n";

    // An order holds combat only while live-hostile AND engaged. A stale
    // order on a far, idle, unreachable or evading mob (live but not
    // engaged) stops vetoing combat end; a resolved-engaged pair holds.
    CHECK(CombatOrderHolds(true, true));
    CHECK(!CombatOrderHolds(true, false));
    CHECK(!CombatOrderHolds(false, true));
    CHECK(!CombatOrderHolds(false, false));
    std::cout << "  [PASS] only an engaged live order holds combat\n";

    // A real fight never exits: core combat, attackers, or an engaged
    // order each hold the engine in combat whatever the clock says.
    CHECK(!CombatIdleExitDue(true, false, false, 3600));
    CHECK(!CombatIdleExitDue(false, true, false, 3600));
    CHECK(!CombatIdleExitDue(false, false, true, 3600));
    CHECK(!CombatIdleExitDue(true, true, true, 3600));
    std::cout << "  [PASS] any fight sign holds combat\n";

    // Grin's latch: core quiet, no attackers, stale live-hostile order
    // that is not engaged. Short of the window the engine holds (pull
    // flight, CC landing, target switches); at the window it leaves and
    // the glue clears the orders with the switch.
    CHECK(!CombatIdleExitDue(false, false, false, 0));
    CHECK(!CombatIdleExitDue(false, false, false, 29));
    CHECK(CombatIdleExitDue(false, false, false, 30));
    CHECK(CombatIdleExitDue(false, false, false, 3600));
    std::cout << "  [PASS] stale unengaged order exits at the window\n";

    // A mob fighting someone else holds combat only while the bot is still
    // closing on it. Standing beside it (arrived chase, no victim) is not a
    // fight: the old unconditional hold latched issue #1190.
    CHECK(WalkedIntoFight(true, true, true, true));
    CHECK(!WalkedIntoFight(false, true, true, true));
    CHECK(!WalkedIntoFight(true, false, true, true));
    CHECK(!WalkedIntoFight(true, true, false, true));
    CHECK(!WalkedIntoFight(true, true, true, false));
    std::cout << "  [PASS] only a closing bot walks into someone else's fight\n";

    // The full veto: a foreign attacker or an engaged order holds whatever
    // the clock says; with neither, a stale order exits at the window and no
    // order at all exits at once. The bot's own order guids are filtered out
    // of "has attackers" by the glue before this call.
    CHECK(!CombatEndDue(true, false, false, false, 3600));
    CHECK(!CombatEndDue(false, true, true, false, 3600));
    CHECK(!CombatEndDue(true, true, true, true, 3600));
    CHECK(!CombatEndDue(false, false, true, true, 3600));
    CHECK(!CombatEndDue(false, false, true, false, 0));
    CHECK(!CombatEndDue(false, false, true, false, 29));
    CHECK(CombatEndDue(false, false, true, false, 30));
    CHECK(CombatEndDue(false, false, true, false, 3600));
    CHECK(CombatEndDue(false, false, false, false, 0));
    CHECK(CombatEndDue(false, false, false, true, 0));
    std::cout << "  [PASS] foreign attackers and engaged orders hold combat\n";

    // The core flag can outlive the engine's combat state (a mob only holding
    // the bot on its threat list, or one fighting a totem). The engine left
    // combat on its own, so only the flag keeps travel and orders parked.
    CHECK(STALE_COMBAT_FLAG_DROP_SECONDS == 15u);
    CHECK(!StaleCombatFlagDropDue(true, false, false, false, 0));
    CHECK(!StaleCombatFlagDropDue(true, false, false, false, 14));
    CHECK(StaleCombatFlagDropDue(true, false, false, false, 15));
    CHECK(StaleCombatFlagDropDue(true, false, false, false, 3600));
    std::cout << "  [PASS] a stale flag drops at the window\n";

    // A real fight, a still-fighting engine, a missing flag, or a combat the
    // AI must not touch (dungeon, battleground, duel) each veto the drop.
    CHECK(!StaleCombatFlagDropDue(false, false, false, false, 3600));
    CHECK(!StaleCombatFlagDropDue(true, true, false, false, 3600));
    CHECK(!StaleCombatFlagDropDue(true, false, true, false, 3600));
    CHECK(!StaleCombatFlagDropDue(true, false, false, true, 3600));
    CHECK(!StaleCombatFlagDropDue(true, true, true, true, 3600));
    std::cout << "  [PASS] only an idle out-of-combat flag drops\n";

    // Unfightable holders (the hidden intro Arugal of Shadowfang Keep, 2026-12-14).
    // args: creature, alive, hasVictim, hidden, immuneToPC, attackable, boss
    CHECK(ai::UnfightableCombatHolder(true, true, false, true, true, false, false));    // hidden Arugal
    CHECK(ai::UnfightableCombatHolder(true, true, false, true, false, true, true));     // hidden, even a boss
    CHECK(ai::UnfightableCombatHolder(true, true, false, false, true, false, false));   // visible, immune to players
    CHECK(!ai::UnfightableCombatHolder(true, true, false, false, true, false, true));   // visible boss in an immune phase
    CHECK(!ai::UnfightableCombatHolder(true, true, true, true, true, false, false));    // it attacks someone
    CHECK(!ai::UnfightableCombatHolder(true, true, false, false, false, true, false));  // an ordinary mob
    CHECK(!ai::UnfightableCombatHolder(false, true, false, true, true, false, false));  // not a creature
    CHECK(!ai::UnfightableCombatHolder(true, false, false, true, true, false, false));  // dead
    CHECK(!ai::UnfightableCombatDropDue(0, true, true, false, 3600));
    CHECK(!ai::UnfightableCombatDropDue(1, false, true, false, 3600));
    CHECK(!ai::UnfightableCombatDropDue(1, true, true, true, 3600));
    CHECK(!ai::UnfightableCombatDropDue(1, true, true, false, 4));
    CHECK(ai::UnfightableCombatDropDue(1, true, true, false, 5));
    CHECK(!ai::UnfightableCombatDropDue(2, true, false, false, 29));
    CHECK(ai::UnfightableCombatDropDue(2, true, false, false, 30));
    std::cout << "  [PASS] unfightable holders end combat (hidden 5 s, visible 30 s, bosses kept)\n";

    std::cout << "combat-idle policy: OK\n";
    return 0;
}
