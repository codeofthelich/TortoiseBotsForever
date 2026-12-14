// Standalone test of issue #17's pure make-room policy (ai/playerbot/policy/bg/BgMakeRoomPolicy.h).
// Build and run:
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_bg_make_room_policy.cpp -o /tmp/test_bg_make_room_policy && /tmp/test_bg_make_room_policy
#include "ai/playerbot/policy/bg/BgMakeRoomPolicy.h"

#include <cstdio>
#include <vector>

namespace bg = TortoiseBots::bg;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static bg::BgRoomCandidate Bot(std::uint64_t guid, std::uint32_t hks = 0, std::uint32_t obj = 0, std::uint32_t joinedAtMs = 1000)
{
    bg::BgRoomCandidate c;
    c.guid = guid;
    c.freeBot = true;
    c.honorableKills = hks;
    c.objectives = obj;
    c.joinedAtMs = joinedAtMs;
    return c;
}

int main()
{
    // Seats to free: already has physical room -> 0 (core invites without eviction).
    CHECK(bg::BgSeatsToFree(6, 10, 1) == 0);
    CHECK(bg::BgSeatsToFree(9, 10, 1) == 0);
    CHECK(bg::BgSeatsToFree(5, 10, 5) == 0);
    CHECK(bg::BgSeatsToFree(10, 10, 1) == 1);
    CHECK(bg::BgSeatsToFree(8, 10, 3) == 1);
    CHECK(bg::BgSeatsToFree(10, 10, 5) == 5);
    CHECK(bg::BgSeatsToFree(11, 10, 1) == 2); // overfull side
    CHECK(bg::BgSeatsToFree(10, 10, 11) == 0); // impossible group size
    CHECK(bg::BgSeatsToFree(10, 10, 0) == 0);

    // Exclusions: bound, grouped with human, flag carrier, combat, leaving, teleporting are never evicted.
    {
        bg::BgRoomCandidate bound = Bot(1);
        bound.freeBot = false;
        CHECK(!bg::BgCanEvictBot(bound));

        bg::BgRoomCandidate grouped = Bot(2);
        grouped.groupedWithHuman = true;
        CHECK(!bg::BgCanEvictBot(grouped));

        bg::BgRoomCandidate carrier = Bot(3);
        carrier.flagCarrier = true;
        CHECK(!bg::BgCanEvictBot(carrier));

        bg::BgRoomCandidate combat = Bot(4);
        combat.inCombat = true;
        CHECK(!bg::BgCanEvictBot(combat));

        bg::BgRoomCandidate leaving = Bot(5);
        leaving.leaving = true;
        CHECK(!bg::BgCanEvictBot(leaving));

        bg::BgRoomCandidate teleporting = Bot(6);
        teleporting.teleporting = true;
        CHECK(!bg::BgCanEvictBot(teleporting));

        CHECK(bg::BgCanEvictBot(Bot(7)));
    }

    // Victim ordering:
    // 1) lowest score (honorable kills + objectives) first;
    // 2) most recent joiner (largest joinedAtMs) on tie;
    // 3) pending invite (not yet inside) before bots already playing inside;
    // 4) excluded bots skipped even with 0 score.
    {
        std::vector<bg::BgRoomCandidate> candidates;
        bg::BgRoomCandidate carrier = Bot(10, 0, 0, 9000);
        carrier.flagCarrier = true;
        candidates.push_back(carrier);

        bg::BgRoomCandidate combat = Bot(11, 0, 0, 8000);
        combat.inCombat = true;
        candidates.push_back(combat);

        bg::BgRoomCandidate grouped = Bot(12, 0, 0, 7000);
        grouped.groupedWithHuman = true;
        candidates.push_back(grouped);

        bg::BgRoomCandidate bound = Bot(13, 0, 0, 6000);
        bound.freeBot = false;
        candidates.push_back(bound);

        candidates.push_back(Bot(20, 3, 1, 5000)); // score 4
        candidates.push_back(Bot(21, 1, 0, 2000)); // score 1, older
        candidates.push_back(Bot(22, 0, 1, 4000)); // score 1, newer -> evicted before 21
        candidates.push_back(Bot(23, 0, 0, 3000)); // score 0, inside -> evicted after invited, before score 1

        bg::BgRoomCandidate invited = Bot(24, 0, 0, 1000);
        invited.invitedOnly = true; // pending invite -> evicted first of all
        candidates.push_back(invited);

        auto one = bg::BgPickVictims(candidates, 1);
        CHECK(one.size() == 1 && one[0] == 24);

        auto three = bg::BgPickVictims(candidates, 3);
        CHECK(three.size() == 3 && three[0] == 24 && three[1] == 23 && three[2] == 22);

        auto allFive = bg::BgPickVictims(candidates, 5);
        CHECK(allFive.size() == 5 && allFive[3] == 21 && allFive[4] == 20);

        // Group needs 6 seats, only 5 evictable: all-or-nothing returns empty.
        auto tooMany = bg::BgPickVictims(candidates, 6);
        CHECK(tooMany.empty());
    }

    // Instance selection:
    // - If one instance already has free physical room, pick it with seatsToFree = 0 (do not kick from the full one).
    {
        bg::BgInstanceRoomOption full{ 101, 2, 10, 10, 8, 8 };
        bg::BgInstanceRoomOption open{ 102, 0, 6, 10, 6, 6 };
        bg::BgInstancePick pick = bg::BgPickInstanceForTeam({ full, open }, 1);
        CHECK(pick.instanceId == 102 && pick.seatsToFree == 0 && !pick.waitForBot);
    }

    // - If all instances are full, pick the one with more real humans first (keep humans together).
    {
        bg::BgInstanceRoomOption botOnly{ 101, 0, 10, 10, 10, 10 };
        bg::BgInstanceRoomOption mixed{ 102, 4, 10, 10, 6, 6 };
        bg::BgInstancePick pick = bg::BgPickInstanceForTeam({ botOnly, mixed }, 1);
        CHECK(pick.instanceId == 102 && pick.seatsToFree == 1 && !pick.waitForBot);
    }

    // - Group of 3 when one instance has 9 humans + 1 bot (can't fit 3) and another has 0 humans + 10 bots: picks the bot one.
    {
        bg::BgInstanceRoomOption mostlyHumans{ 101, 9, 10, 10, 1, 1 };
        bg::BgInstanceRoomOption botOnly{ 102, 0, 10, 10, 10, 10 };
        bg::BgInstancePick pick = bg::BgPickInstanceForTeam({ mostlyHumans, botOnly }, 3);
        CHECK(pick.instanceId == 102 && pick.seatsToFree == 3 && !pick.waitForBot);
    }

    // - All bots on the team are in combat/carrying flag: waitForBot = true instead of opening a second instance.
    {
        bg::BgInstanceRoomOption allBusy{ 101, 0, 10, 10, 0, 10 };
        bg::BgInstancePick pick = bg::BgPickInstanceForTeam({ allBusy }, 1);
        CHECK(pick.instanceId == 0 && pick.seatsToFree == 0 && pick.waitForBot);
    }

    // - Team is full of real players (no bots on team): waitForBot = false so human fill opens a second instance.
    {
        bg::BgInstanceRoomOption allHumans{ 101, 10, 10, 10, 0, 0 };
        bg::BgInstancePick pick = bg::BgPickInstanceForTeam({ allHumans }, 1);
        CHECK(pick.instanceId == 0 && pick.seatsToFree == 0 && !pick.waitForBot);
    }

    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
