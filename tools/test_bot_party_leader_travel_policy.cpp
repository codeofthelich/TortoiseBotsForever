// Standalone test of the bot-only party leader travel policy
// (BotPartyLeaderTravelPolicy.h): gating to free bots leading a bot-only party,
// member waiting on distance or map splits, and local travel distance caps.
//
//   g++ -std=c++17 -O1 -Wall -Wextra -I. tools/test_bot_party_leader_travel_policy.cpp -o /tmp/test_bot_party_leader_travel_policy
//   /tmp/test_bot_party_leader_travel_policy
#include "../ai/playerbot/policy/travel/BotPartyLeaderTravelPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::BotPartyFacts;
using ai::IsFreeBotLeadingBotParty;
using ai::IsInBotLedBotParty;
using ai::LeaderShouldWaitForMember;
using ai::PartyLeaderCapTravelDistance;
using ai::kPartyLeaderMaxTravelDistanceYd;
using ai::kPartyLeaderWaitDistanceYd;

static void TestPartyGating()
{
    BotPartyFacts leader;
    leader.inGroup = true;
    leader.isLeader = true;
    leader.freeBot = true;
    leader.leaderIsBot = true;
    CHECK(IsInBotLedBotParty(leader));
    CHECK(IsFreeBotLeadingBotParty(leader));

    // Bound or free member of a bot-led bot-only party is in the party, not its leader.
    BotPartyFacts boundMember = leader;
    boundMember.isLeader = false;
    boundMember.freeBot = false;
    CHECK(IsInBotLedBotParty(boundMember));
    CHECK(!IsFreeBotLeadingBotParty(boundMember));

    BotPartyFacts freeMember = leader;
    freeMember.isLeader = false;
    CHECK(IsInBotLedBotParty(freeMember));
    CHECK(!IsFreeBotLeadingBotParty(freeMember));

    // Solo free bots keep the full solo travel kit.
    BotPartyFacts solo = leader;
    solo.inGroup = false;
    CHECK(!IsInBotLedBotParty(solo));
    CHECK(!IsFreeBotLeadingBotParty(solo));

    // Any real player (as master, leader, or group member) disables the mode.
    BotPartyFacts withRealMember = leader;
    withRealMember.groupHasRealPlayer = true;
    CHECK(!IsInBotLedBotParty(withRealMember));
    CHECK(!IsFreeBotLeadingBotParty(withRealMember));

    BotPartyFacts withRealMaster = leader;
    withRealMaster.hasRealPlayerMaster = true;
    CHECK(!IsInBotLedBotParty(withRealMaster));
    CHECK(!IsFreeBotLeadingBotParty(withRealMaster));

    BotPartyFacts humanLead = leader;
    humanLead.isLeader = false;
    humanLead.leaderIsBot = false;
    CHECK(!IsInBotLedBotParty(humanLead));
    CHECK(!IsFreeBotLeadingBotParty(humanLead));

    // Commanded groups, dungeon crews, and battlegrounds keep their own rules.
    BotPartyFacts commanded = leader;
    commanded.inCommandedGroup = true;
    CHECK(!IsInBotLedBotParty(commanded));
    CHECK(!IsFreeBotLeadingBotParty(commanded));

    BotPartyFacts crew = leader;
    crew.dungeonCrew = true;
    CHECK(!IsInBotLedBotParty(crew));
    CHECK(!IsFreeBotLeadingBotParty(crew));

    BotPartyFacts bg = leader;
    bg.inBattleground = true;
    CHECK(!IsInBotLedBotParty(bg));
    CHECK(!IsFreeBotLeadingBotParty(bg));

    // Non-free leader stays gated out.
    BotPartyFacts nonFreeLead = leader;
    nonFreeLead.freeBot = false;
    CHECK(IsInBotLedBotParty(nonFreeLead));
    CHECK(!IsFreeBotLeadingBotParty(nonFreeLead));

    std::cout << "  [PASS] party leader and member gating\n";
}

static void TestWaitForMembers()
{
    CHECK(!LeaderShouldWaitForMember(true, true, true, 0.0f));
    CHECK(!LeaderShouldWaitForMember(true, true, true, kPartyLeaderWaitDistanceYd - 0.1f));
    CHECK(LeaderShouldWaitForMember(true, true, true, kPartyLeaderWaitDistanceYd));
    CHECK(LeaderShouldWaitForMember(true, true, true, 500.0f));

    // Cross-map living follower triggers wait regardless of distance.
    CHECK(LeaderShouldWaitForMember(false, true, true, 0.0f));

    // Dead or non-following (stay/guard) members do not stall the party.
    CHECK(!LeaderShouldWaitForMember(true, false, true, 500.0f));
    CHECK(!LeaderShouldWaitForMember(false, false, true, 0.0f));
    CHECK(!LeaderShouldWaitForMember(true, true, false, 500.0f));
    CHECK(!LeaderShouldWaitForMember(false, true, false, 0.0f));

    std::cout << "  [PASS] leader waits for falling-behind or cross-map followers\n";
}

static void TestDistanceCap()
{
    CHECK(PartyLeaderCapTravelDistance(true, false, 10000.0f) == kPartyLeaderMaxTravelDistanceYd);
    CHECK(PartyLeaderCapTravelDistance(true, false, 1500.0f) == 1500.0f);
    // Outgrown-zone migration keeps its wide search even while leading.
    CHECK(PartyLeaderCapTravelDistance(true, true, 10000.0f) == 10000.0f);
    // Solo bots keep the full requested search distance.
    CHECK(PartyLeaderCapTravelDistance(false, false, 10000.0f) == 10000.0f);

    std::cout << "  [PASS] party leader travel distance cap\n";
}

int main()
{
    std::cout << "Starting TortoiseBots bot-party-leader travel policy tests...\n";
    TestPartyGating();
    TestWaitForMembers();
    TestDistanceCap();
    std::cout << "All TortoiseBots bot-party-leader travel policy tests passed.\n";
    return 0;
}
