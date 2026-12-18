// Standalone test of the census pool composition (ai/playerbot/policy/world/PoolCompositionPolicy.h,
// `CensusCompositionAt`): 1000 picks, one per serial, follow the shares copied from forever/data/aotc (aotc.gg, read
// 2026-11-24) and only ever land on a race/class pair Forever offers (ForeverRacePairs.h,
// forever/data/forever-race-class-pairs.csv).
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_pool_census_policy.cpp -o /tmp/test_pool_census_policy && /tmp/test_pool_census_policy

#include "ai/playerbot/policy/world/PoolCompositionPolicy.h"

#include <cmath>
#include <cstdio>

namespace w = TortoiseBots::world;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static int const kClasses[] = { w::ClassWarrior, w::ClassPaladin, w::ClassHunter, w::ClassRogue, w::ClassPriest,
    w::ClassShaman, w::ClassMage, w::ClassWarlock, w::ClassDruid };
static int const kRaces[] = { w::RaceHuman, w::RaceNightElf, w::RaceDwarf, w::RaceGnome, w::RaceSkyborneAlliance,
    w::RaceUndead, w::RaceOrc, w::RaceTauren, w::RaceTroll, w::RaceSkyborneHorde };

int main()
{
    // Every pair of the Forever table passes, and only pairs of that table do.
    CHECK(w::kForeverRacePairCount == 56);
    for (std::size_t i = 0; i < w::kForeverRacePairCount; ++i)
    {
        w::ForeverRacePair const pair = w::kForeverRacePairs[i];
        CHECK(w::IsForeverPair(pair.race, pair.klass));
        CHECK((w::ForeverClassMask(pair.race) & (1u << pair.klass)) != 0);
    }

    // Forever's additions exist...
    CHECK(w::IsForeverPair(w::RaceUndead, w::ClassPaladin));         // Undead Paladin
    CHECK(w::IsForeverPair(w::RaceDwarf, w::ClassShaman));           // Dwarf Shaman
    CHECK(w::IsForeverPair(w::RaceTroll, w::ClassWarlock));          // Troll Warlock
    CHECK(w::IsForeverPair(w::RaceHuman, w::ClassHunter));
    CHECK(w::IsForeverPair(w::RaceOrc, w::ClassMage));
    CHECK(w::IsForeverPair(w::RaceGnome, w::ClassPriest));
    CHECK(w::IsForeverPair(w::RaceSkyborneAlliance, w::ClassDruid));
    CHECK(w::IsForeverPair(w::RaceSkyborneHorde, w::ClassShaman));
    // ...and the retail pairs Forever does not offer are refused.
    CHECK(!w::IsForeverPair(w::RaceTauren, w::ClassMage));
    CHECK(!w::IsForeverPair(w::RaceTauren, w::ClassRogue));
    CHECK(!w::IsForeverPair(w::RaceTauren, w::ClassPriest));
    CHECK(!w::IsForeverPair(w::RaceTauren, w::ClassPaladin));
    CHECK(!w::IsForeverPair(w::RaceTauren, w::ClassWarlock));
    CHECK(!w::IsForeverPair(w::RaceGnome, w::ClassPaladin));
    CHECK(!w::IsForeverPair(w::RaceGnome, w::ClassHunter));
    CHECK(!w::IsForeverPair(w::RaceNightElf, w::ClassShaman));
    CHECK(!w::IsForeverPair(w::RaceNightElf, w::ClassMage));
    CHECK(!w::IsForeverPair(w::RaceNightElf, w::ClassWarlock));
    CHECK(!w::IsForeverPair(w::RaceOrc, w::ClassPriest));
    CHECK(!w::IsForeverPair(w::RaceUndead, w::ClassHunter));
    CHECK(!w::IsForeverPair(w::RaceTroll, w::ClassDruid));
    CHECK(!w::IsForeverPair(w::RaceSkyborneHorde, w::ClassMage));    // 96: warrior, hunter, rogue, shaman, druid
    CHECK(!w::IsForeverPair(w::RaceSkyborneAlliance, w::ClassShaman));
    CHECK(!w::IsForeverPair(w::RaceHuman, w::ClassDruid));
    CHECK(!w::IsForeverPair(9, w::ClassWarrior));                    // goblin: never a pool race
    CHECK(!w::IsForeverPair(0, w::ClassWarrior));
    CHECK(!w::IsForeverPair(w::RaceHuman, 6));                       // death knight: never a Forever class

    // Every class has a race in both factions, so the race roll can never come out empty.
    for (int klass : kClasses)
    {
        bool alliance = false, horde = false;
        for (int race : kRaces)
        {
            if (!w::IsForeverPair(std::uint8_t(race), std::uint8_t(klass)))
                continue;
            (w::IsAllianceRace(std::uint8_t(race)) ? alliance : horde) = true;
        }
        CHECK(alliance && horde);
    }

    // 1000 characters: serial 0..999, three independent-looking rolls each (odd multipliers coprime with the moduli the
    // picker uses, so the sample is not a short cycle).
    int classCount[12] = {};
    int raceCount[97] = {};
    int genderCount[2] = {};
    int factionCount[2] = {};
    for (std::uint32_t serial = 0; serial < 1000; ++serial)
    {
        w::CensusPoolComposition const pick = w::CensusCompositionAt(
            serial, serial * 7919u + 13u, serial * 104729u + 7u, serial * 3571u + 11u);
        CHECK(w::IsCensusRace(pick.race));
        CHECK(w::IsForeverPair(pick.race, pick.klass));
        CHECK(pick.klass == w::ClassWarrior || pick.klass == w::ClassPaladin || pick.klass == w::ClassHunter
            || pick.klass == w::ClassRogue || pick.klass == w::ClassPriest || pick.klass == w::ClassShaman
            || pick.klass == w::ClassMage || pick.klass == w::ClassWarlock || pick.klass == w::ClassDruid);
        CHECK(pick.gender == 0 || pick.gender == 1);
        ++classCount[pick.klass];
        ++raceCount[pick.race];
        ++genderCount[pick.gender];
        ++factionCount[w::IsAllianceRace(pick.race) ? 0 : 1];
    }

    // The faction still alternates with the serial: 500/500, nothing else.
    CHECK(factionCount[0] == 500 && factionCount[1] == 500);

    // Class shares: the global census share is the average of the two faction shares, because the pool is half each. A few
    // points is 3 percentage points (30 per mille).
    for (int klass : kClasses)
    {
        double const expected = (w::CensusClassSharePm(0, std::uint8_t(klass)) + w::CensusClassSharePm(1, std::uint8_t(klass))) / 20.0;
        double const got = classCount[klass] / 10.0;
        CHECK(classCount[klass] > 0);
        CHECK(std::fabs(got - expected) <= 3.0);
        if (std::fabs(got - expected) > 3.0)
            std::printf("      class %d: pool %.1f%% census %.1f%%\n", klass, got, expected);
    }

    // Every census race still comes out, and only the Forever pairs restrict it.
    for (int race : kRaces)
    {
        CHECK(raceCount[race] > 0);
    }

    // Gender: the expected female share is the class shares weighted by the class female shares.
    double expectedFemale = 0.0;
    for (int klass : kClasses)
        expectedFemale += ((w::CensusClassSharePm(0, std::uint8_t(klass)) + w::CensusClassSharePm(1, std::uint8_t(klass))) / 2.0)
            * w::CensusFemaleSharePm(std::uint8_t(klass)) / 10000.0;
    double const gotFemale = genderCount[1] / 10.0;
    CHECK(genderCount[0] > 0 && genderCount[1] > 0);
    CHECK(std::fabs(gotFemale - expectedFemale) <= 3.0);

    // Many seeds and roll combinations never yield a pair Forever does not offer, in either faction.
    std::uint32_t const modulus = 65521u;   // large prime, so the rolls march across each table
    for (std::uint32_t seed = 0; seed < 200; ++seed)
    {
        for (std::uint32_t serial = seed; serial < seed + 50; ++serial)
        {
            w::CensusPoolComposition const pick = w::CensusCompositionAt(
                serial, seed * 7919u + serial * 13u, seed * 104729u + serial * 17u,
                seed * 3571u + serial * 19u);
            CHECK(w::IsForeverPair(pick.race, pick.klass));
            CHECK(w::IsAllianceRace(pick.race) == ((serial % 2u) == 0u));
        }
        (void)modulus;
    }

    // A retired race is never picked, and a class left with no race in its faction falls back to another allowed pair of
    // that faction rather than a forbidden pair.
    std::uint16_t const human = w::CompositionRaceBit(w::RaceHuman);
    for (std::uint32_t roll = 0; roll < 200; ++roll)
    {
        w::CensusPoolComposition const pick = w::CensusCompositionAt(0, 200, roll, 0, human);
        CHECK(pick.race != w::RaceHuman);
        CHECK(w::IsAllianceRace(pick.race));
        CHECK(w::IsForeverPair(pick.race, pick.klass));
    }
    w::CensusPoolComposition const noPaladin = w::CensusCompositionAt(0, 200, 0, 0,
        std::uint16_t(human | w::CompositionRaceBit(w::RaceDwarf)));   // alliance paladin is Human/Dwarf only
    CHECK(noPaladin.race != 0);
    CHECK(noPaladin.klass != w::ClassPaladin);
    CHECK(w::IsAllianceRace(noPaladin.race));
    CHECK(w::IsForeverPair(noPaladin.race, noPaladin.klass));
    w::CensusPoolComposition const noAlliance = w::CensusCompositionAt(0, 200, 0, 0,
        std::uint16_t(w::CompositionRaceBit(w::RaceHuman) | w::CompositionRaceBit(w::RaceDwarf)
            | w::CompositionRaceBit(w::RaceNightElf) | w::CompositionRaceBit(w::RaceGnome)
            | w::CompositionRaceBit(w::RaceSkyborneAlliance)));
    CHECK(noAlliance.race == 0);

    // Tauren's Forever mask: Warrior, Hunter, Shaman, Druid (1, 3, 7, 11).
    CHECK(w::ForeverClassMask(w::RaceTauren) == 0x88a);

    if (g_fail)
    {
        std::printf("RESULT: FAIL (%d of %d checks)\n", g_fail, g_checks);
        return 1;
    }
    std::printf("RESULT: PASS (%d checks)\n", g_checks);
    return 0;
}
