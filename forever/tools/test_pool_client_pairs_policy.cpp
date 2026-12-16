// Standalone test of the client pair filter (ai/playerbot/policy/world/PoolClientPairsPolicy.h, TortoiseBots.Pool.ClientPairs):
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_pool_client_pairs_policy.cpp -o /tmp/test_pool_client_pairs_policy && /tmp/test_pool_client_pairs_policy
//
// With the key on, no pool character may be a pair the client cannot make: a census or balanced pick keeps its race, and a
// lineage alt keeps its class and still finds a race in its faction.
#include "ai/playerbot/policy/world/PoolClientPairsPolicy.h"

#include <cstdio>

namespace w = TortoiseBots::world;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static std::uint8_t const kRaces[] = { w::RaceHuman, w::RaceOrc, w::RaceDwarf, w::RaceNightElf, w::RaceUndead, w::RaceTauren,
                                       w::RaceGnome, w::RaceTroll, w::RaceSkyborneAlliance, w::RaceSkyborneHorde };
static std::uint8_t const kClasses[] = { w::ClassWarrior, w::ClassPaladin, w::ClassHunter, w::ClassRogue, w::ClassPriest,
                                         w::ClassShaman, w::ClassMage, w::ClassWarlock, w::ClassDruid };

static bool IsClientPair(std::uint8_t race, std::uint8_t klass)
{
    return (w::ClientClassMask(race) & (1u << klass)) != 0;
}

int main()
{
    // 56 pairs, each one the core can create (or the filter would roll refusals), and every vanilla pair is one of them.
    int pairs = 0;
    for (std::uint8_t race : kRaces)
        for (std::uint8_t klass : kClasses)
            if (IsClientPair(race, klass))
            {
                ++pairs;
                CHECK(w::IsCensusPair(race, klass));
            }
            else if (w::IsVanillaRace(race))
                CHECK(!w::IsVanillaPair(race, klass));
    CHECK(pairs == 56);
    CHECK(IsClientPair(w::RaceUndead, w::ClassPaladin) && IsClientPair(w::RaceDwarf, w::ClassShaman));
    CHECK(!IsClientPair(w::RaceTauren, w::ClassPaladin) && !IsClientPair(w::RaceNightElf, w::ClassMage));

    // Census and balanced picks: the race stays, the class becomes one the client offers it.
    for (std::uint8_t race : kRaces)
        for (std::uint8_t klass : kClasses)
            for (std::uint32_t roll = 0; roll < 32; ++roll)
            {
                w::PoolComposition pick;
                pick.race = race;
                pick.klass = klass;
                w::PoolComposition const out = w::ClientPair(pick, roll);
                CHECK(out.race == race);
                CHECK(IsClientPair(out.race, out.klass));
                if (IsClientPair(race, klass))
                    CHECK(out.klass == klass);
            }

    // Lineage: the class stays, and every class keeps a client race in each faction, on every roll.
    for (std::uint8_t faction = 0; faction < 2; ++faction)
        for (std::uint8_t klass : kClasses)
            for (std::uint32_t roll = 0; roll < 32; ++roll)
            {
                std::uint8_t const race = w::CensusRaceForClass(faction, klass, roll, w::NonClientRaceBits(klass));
                CHECK(race != 0);
                CHECK(IsClientPair(race, klass));
            }
    for (std::uint8_t klass : kClasses)
        for (std::uint8_t race : kRaces)
            CHECK(((w::NonClientRaceBits(klass) & w::CompositionRaceBit(race)) != 0) == !IsClientPair(race, klass));

    std::printf("%d checks, %d failed\nRESULT: %s\n", g_checks, g_fail, g_fail ? "FAIL" : "PASS");
    return g_fail ? 1 : 0;
}
