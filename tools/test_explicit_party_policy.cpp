// Standalone test of the explicit `.tb party` keep policy (ExplicitPartyPolicy.h),
// its interaction with the orphaned-party sweep (TbHostAbandonedPure.h), and free-bot
// leader gating (BotPartyLeaderTravelPolicy.h).
//
// Build and run:
//   g++ -std=c++17 -O1 -Wall -Wextra tools/test_explicit_party_policy.cpp -o /tmp/test_explicit_party_policy
//   /tmp/test_explicit_party_policy
#include "../ai/playerbot/policy/group/ExplicitPartyPolicy.h"
#include "../ai/playerbot/policy/travel/BotPartyLeaderTravelPolicy.h"
#include "../forever/src/host/TbHostAbandonedPure.h"

#include <cstdio>
#include <cstdlib>

namespace ab = tbhost::abandoned;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static ab::GroupFacts MakeBotOnlyGroupFacts(bool explicitParty)
{
    ab::GroupFacts f;
    f.headless = true;
    f.poolOrAutonomous = true;
    f.inWorld = true;
    f.inGroup = true;
    f.explicitParty = explicitParty;
    f.alive = true;
    return f;
}

static void TestMarkingRules()
{
    // Bot-only party formed by `.tb party` with at least one joined bot is marked.
    CHECK(ai::ShouldMarkExplicitParty(true, true, false));

    // Missing group, no join, or any real player in the group is never marked.
    CHECK(!ai::ShouldMarkExplicitParty(false, true, false));
    CHECK(!ai::ShouldMarkExplicitParty(true, false, false));
    CHECK(!ai::ShouldMarkExplicitParty(true, true, true));
    CHECK(!ai::ShouldMarkExplicitParty(false, false, false));
}

static void TestMembershipTransitions()
{
    // Adding or removing a bot keeps the explicit-party flag.
    CHECK(!ai::ShouldClearExplicitPartyOnMemberAdd(true));
    CHECK(!ai::ShouldClearExplicitPartyOnMemberRemove(true));

    // Adding or removing a real player clears the explicit-party flag.
    CHECK(ai::ShouldClearExplicitPartyOnMemberAdd(false));
    CHECK(ai::ShouldClearExplicitPartyOnMemberRemove(false));

    CHECK(ai::ShouldKeepExplicitParty(true));
    CHECK(!ai::ShouldKeepExplicitParty(false));
}

static void TestAbandonedSweepAndFreeLeader()
{
    // Without the explicit-party flag, a masterless pool/autonomous bot in a bot-only
    // party is swept; with the flag set, it is kept.
    CHECK(ab::IsOrphanedInBotGroup(MakeBotOnlyGroupFacts(false)));
    CHECK(!ab::IsOrphanedInBotGroup(MakeBotOnlyGroupFacts(true)));

    // Simulate a `.tb party` lifecycle:
    bool marked = ai::ShouldMarkExplicitParty(true, true, false);
    CHECK(marked);
    CHECK(!ab::IsOrphanedInBotGroup(MakeBotOnlyGroupFacts(marked)));

    // A bot member leaves a 3+ bot party: still marked, sweep still skips it.
    if (ai::ShouldClearExplicitPartyOnMemberRemove(true))
        marked = false;
    CHECK(marked);
    CHECK(!ab::IsOrphanedInBotGroup(MakeBotOnlyGroupFacts(marked)));

    // A real player joins, then later leaves: mark clears, and the abandoned sweep acts.
    if (ai::ShouldClearExplicitPartyOnMemberAdd(false))
        marked = false;
    CHECK(!marked);
    if (ai::ShouldClearExplicitPartyOnMemberRemove(false))
        marked = false;
    CHECK(!marked);
    CHECK(ab::IsOrphanedInBotGroup(MakeBotOnlyGroupFacts(marked)));

    // A free bot leading an explicit `.tb party` (without `.tb master`) keeps leading it.
    ai::BotPartyFacts leaderFacts;
    leaderFacts.inGroup = true;
    leaderFacts.isLeader = true;
    leaderFacts.freeBot = true;
    leaderFacts.leaderIsBot = true;
    CHECK(ai::IsInBotLedBotParty(leaderFacts));
    CHECK(ai::IsFreeBotLeadingBotParty(leaderFacts));

    // Once a real player joins, the bot is no longer leading a bot-only party.
    ai::BotPartyFacts withHuman = leaderFacts;
    withHuman.groupHasRealPlayer = true;
    CHECK(!ai::IsInBotLedBotParty(withHuman));
    CHECK(!ai::IsFreeBotLeadingBotParty(withHuman));
}

int main()
{
    TestMarkingRules();
    TestMembershipTransitions();
    TestAbandonedSweepAndFreeLeader();
    std::printf("explicit-party policy: %d checks passed\n", checks);
    return 0;
}
