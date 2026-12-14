// Standalone test of ai/playerbot/policy/travel/IsolatedMapPortalPolicy.h: the gates of the exit trip off a map the
// travel graph cannot take a bot off, and the portal ranking (leaves the map, not an instance, the least hostile
// landing, capital, shorter walk).
//   g++ -std=c++17 -Wall -Wextra tools/test_isolated_map_portal_policy.cpp -o /tmp/test_isolated_map_portal_policy
//   /tmp/test_isolated_map_portal_policy

#include "../ai/playerbot/policy/travel/IsolatedMapPortalPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace ai::isolated_portal;

namespace
{
int checks = 0;

#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

PortalExitFacts Baseline()
{
    PortalExitFacts facts;
    facts.enabled = true;
    facts.freeBot = true;
    facts.alive = true;
    facts.inWorld = true;
    facts.mapIsolated = true;
    facts.leavingZone = true;
    facts.portalCount = 1;
    return facts;
}

void TestGates()
{
    CHECK(PortalExitApplies(Baseline()));

    PortalExitFacts facts = Baseline();
    facts.enabled = false;
    CHECK(!PortalExitApplies(facts));

    facts = Baseline();
    facts.freeBot = false;              // owned, hired or commanded bots stay with their player
    CHECK(!PortalExitApplies(facts));

    facts = Baseline();
    facts.inGroup = true;               // a free bot plays alone: never a party or raid member
    CHECK(!PortalExitApplies(facts));

    facts = Baseline();
    facts.alive = false;
    CHECK(!PortalExitApplies(facts));

    facts = Baseline();
    facts.inWorld = false;
    CHECK(!PortalExitApplies(facts));

    facts = Baseline();
    facts.beingTeleported = true;        // one use only: a pending teleport already left
    CHECK(!PortalExitApplies(facts));

    facts = Baseline();
    facts.inInstance = true;
    CHECK(!PortalExitApplies(facts));

    facts = Baseline();
    facts.battleground = true;
    CHECK(!PortalExitApplies(facts));

    facts = Baseline();
    facts.mapIsolated = false;           // a normal map: ordinary travel owns the exit
    CHECK(!PortalExitApplies(facts));

    facts = Baseline();
    facts.leavingZone = false;
    CHECK(!PortalExitApplies(facts));

    facts = Baseline();
    facts.portalCount = 0;
    CHECK(!PortalExitApplies(facts));
}

void TestNoCandidate()
{
    CHECK(ChooseExitPortal(2991, {}) == -1);

    // A portal that lands on the same map is no way off it.
    std::vector<PortalCandidate> candidates;
    candidates.push_back({ 800001, 2991, 40.0f, true, 0, false });
    CHECK(ChooseExitPortal(2991, candidates) == -1);

    // Nor is a dungeon portal.
    candidates.clear();
    candidates.push_back({ 800002, 33, 40.0f, false, 0, true });
    CHECK(ChooseExitPortal(2991, candidates) == -1);
}

void TestFactionChoice()
{
    // Zephras Isle's shape: two capital portals, and only the other side's city guards are hostile near each landing.
    std::vector<PortalCandidate> candidates;
    candidates.push_back({ 8380101, 0, 120.0f, true, 0, false });    // Stormwind: capital, no hostile for an Alliance bot
    candidates.push_back({ 8380102, 1, 90.0f, true, 60, false });    // Orgrimmar: capital, guards hostile to Alliance

    CHECK(ChooseExitPortal(2991, candidates) == 0);
    CHECK(ChooseExitPortal(2991, candidates) == 0);                  // stable across calls

    candidates[0].destHostileLevel = 60;
    candidates[1].destHostileLevel = 0;
    CHECK(ChooseExitPortal(2991, candidates) == 1);
}

void TestHostileOutranksCapital()
{
    // A hostile capital is worse than a friendly town: never drop a bot among the other side's guards for a capital flag.
    std::vector<PortalCandidate> candidates;
    candidates.push_back({ 1, 0, 10.0f, true, 60, false });    // close, capital, hostile
    candidates.push_back({ 2, 1, 400.0f, false, 0, false });   // far, no capital, friendly
    CHECK(ChooseExitPortal(2991, candidates) == 1);
}

void TestCapitalBeatsWalk()
{
    // Equal landing: the capital wins even when it is the longer walk.
    std::vector<PortalCandidate> candidates;
    candidates.push_back({ 10, 0, 80.0f, false, 0, false });
    candidates.push_back({ 11, 1, 500.0f, true, 0, false });
    CHECK(ChooseExitPortal(2991, candidates) == 1);
}

void TestWalkAndEntryTies()
{
    // Equal landing and capital: the shorter walk wins.
    std::vector<PortalCandidate> candidates;
    candidates.push_back({ 10, 0, 500.0f, true, 0, false });
    candidates.push_back({ 11, 1, 80.0f, true, 0, false });
    CHECK(ChooseExitPortal(2991, candidates) == 1);

    // Equal on everything: the lower entry wins, so the pick does not flip between ticks.
    candidates.clear();
    candidates.push_back({ 12, 0, 80.0f, true, 0, false });
    candidates.push_back({ 11, 1, 80.0f, true, 0, false });
    CHECK(ChooseExitPortal(2991, candidates) == 1);
}

void TestOrderMailBlockedExit()
{
    // A guild order holds the ordinary leave rule, but its own mail leg cannot leave an isolated map either.
    CHECK(!PortalExitLeaving(false, false));
    CHECK(PortalExitLeaving(true, false));
    CHECK(PortalExitLeaving(false, true));
    CHECK(PortalExitLeaving(true, true));

    PortalExitFacts facts = Baseline();
    facts.leavingZone = PortalExitLeaving(false, true);
    CHECK(PortalExitApplies(facts));   // the order mail leg's own route out

    facts = Baseline();
    facts.leavingZone = PortalExitLeaving(false, true);
    facts.inGroup = true;
    CHECK(!PortalExitApplies(facts));  // a grouped bot is still out, whatever starts the trip

    // Only the stuck signature sets the signal: the map must be isolated, own no mailbox at all, the order must be
    // allowed to drive the bot, and no route started (the caller reaches this after its mailbox search came back
    // empty). A failure on a normal map, a map with a mailbox, or a bot held by a player's stay/guard is not the
    // portal case.
    CHECK(MailLegStuckOnIsolatedMap(true, false, true, false));
    CHECK(!MailLegStuckOnIsolatedMap(false, false, true, false));
    CHECK(!MailLegStuckOnIsolatedMap(true, true, true, false));
    CHECK(!MailLegStuckOnIsolatedMap(true, false, false, false));
    CHECK(!MailLegStuckOnIsolatedMap(true, false, true, true));
}
}

int main()
{
    TestGates();
    TestNoCandidate();
    TestFactionChoice();
    TestHostileOutranksCapital();
    TestCapitalBeatsWalk();
    TestWalkAndEntryTies();
    TestOrderMailBlockedExit();

    std::printf("test_isolated_map_portal_policy: %d checks passed\n", checks);
    return 0;
}
