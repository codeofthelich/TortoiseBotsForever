#include "../ai/playerbot/policy/rpg/GroupHygienePolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::BotPartyFarAwayLeave;
using ai::FarAwayLeaveAllowed;
using ai::GroupFarAwayLeave;
using ai::RandomGroupInviteAllowed;
using ai::RepopLeavesGroup;
using ai::kBotPartyCrossMapLeaveSeconds;

static void TestHireNeverLeaves()
{
    // Issue #1014: a hire or a bot in a commanded group never leaves on its own.
    CHECK(FarAwayLeaveAllowed(false, false, false));
    CHECK(!FarAwayLeaveAllowed(true, false, false));
    CHECK(!FarAwayLeaveAllowed(false, true, false));
    CHECK(!FarAwayLeaveAllowed(true, true, false));
    std::cout << "  [PASS] hired or commanded bots never leave far away\n";
}

static void TestCrewNeverLeavesOrInvites()
{
    CHECK(!FarAwayLeaveAllowed(false, false, true));
    CHECK(RandomGroupInviteAllowed(false) && !RandomGroupInviteAllowed(true));
    std::cout << "  [PASS] a dungeon crew never leaves or invites\n";
}

static void TestCrewKeepsGroupOnRepop()
{
    CHECK(RepopLeavesGroup(false, false));
    CHECK(!RepopLeavesGroup(true, false));
    CHECK(!RepopLeavesGroup(false, true));
    CHECK(!RepopLeavesGroup(true, true));
    CHECK(!RepopLeavesGroup(false, false, true));
    std::cout << "  [PASS] a repop never takes a dungeon crew or bot-led party bot out of its group\n";
}

static void TestBotPartyFarAwayRule()
{
    // Leader never leaves far away from its own party.
    CHECK(!BotPartyFarAwayLeave(true, true, 0));
    CHECK(!BotPartyFarAwayLeave(true, false, kBotPartyCrossMapLeaveSeconds + 60));

    // Same-map members prefer following/catching up regardless of elapsed time.
    CHECK(!BotPartyFarAwayLeave(false, true, 0));
    CHECK(!BotPartyFarAwayLeave(false, true, kBotPartyCrossMapLeaveSeconds + 60));

    // Cross-map members stay during the grace window and only leave after a sustained split.
    CHECK(!BotPartyFarAwayLeave(false, false, 0));
    CHECK(!BotPartyFarAwayLeave(false, false, kBotPartyCrossMapLeaveSeconds - 1));
    CHECK(BotPartyFarAwayLeave(false, false, kBotPartyCrossMapLeaveSeconds));
    CHECK(BotPartyFarAwayLeave(false, false, kBotPartyCrossMapLeaveSeconds + 120));
    std::cout << "  [PASS] bot-led party members stay on same map and only leave after sustained cross-map split\n";
}

int main()
{
    std::cout << "Starting TortoiseBots group-hygiene gate tests...\n";

    // SOC-G2: cross-map groups always leave (no contribution possible).
    // The caller evaluates this above the member-safety veto loop, so a
    // cross-map master cannot veto its own leave.
    CHECK(GroupFarAwayLeave(false, 10.0f, 200.0f));
    CHECK(GroupFarAwayLeave(false, 0.0f, 200.0f));
    std::cout << "  [PASS] cross-map group leaves\n";

    // SOC-G2: same map, beyond twice the roam distance, leaves.
    CHECK(GroupFarAwayLeave(true, 400.0f, 200.0f));
    CHECK(GroupFarAwayLeave(true, 1000.0f, 200.0f));
    std::cout << "  [PASS] far same-map group leaves\n";

    // SOC-G2: same map, within reach, stays.
    CHECK(!GroupFarAwayLeave(true, 0.0f, 200.0f));
    CHECK(!GroupFarAwayLeave(true, 399.9f, 200.0f));
    std::cout << "  [PASS] nearby group stays\n";

    TestHireNeverLeaves();
    TestCrewNeverLeavesOrInvites();
    TestCrewKeepsGroupOnRepop();
    TestBotPartyFarAwayRule();

    std::cout << "All TortoiseBots group-hygiene gate tests passed.\n";
    return 0;
}
