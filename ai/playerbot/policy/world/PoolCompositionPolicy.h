#pragma once

// W0 (FOREVER-W0-W4-SPEC.md, round W0-A): the race and class of the next pool character, as a pure decision. Core-free, so
// forever/tools/test_pool_composition_policy.cpp checks it; TbPoolCreate static_asserts the ids are the core's.
//
// Two compositions share this file:
//
//  * `CompositionAt`, the balanced sequence of W0: the serial of the character (0, 1, 2 ... as the pool grows) picks the
//    faction (alternating) and the race (the four vanilla races of that faction in turn), so any even number of picks is
//    50/50 and every vanilla race appears as often as the rest (100 picks: 12 or 13 each). The class roll only picks within
//    the race's Forever class list (ForeverRacePairs.h), so a pair Forever does not offer never comes out.
//  * `CensusCompositionAt`, the live-server shares of aotc.gg (TortoiseBots.Pool.CensusComposition): the class by its share
//    of its faction, the race within the faction by its share and only among the Forever pairs the class can be, the gender
//    by the class's female share. The faction still alternates with the serial, so the pool stays 50/50.
//
// Race and class ids are the client's (SharedDefines.h): races 1 human, 2 orc, 3 dwarf, 4 night elf, 5 undead, 6 tauren,
// 7 gnome, 8 troll, 95 High Order Skyborne (Alliance), 96 Windshaper Skyborne (Horde); classes 1 warrior, 2 paladin,
// 3 hunter, 4 rogue, 5 priest, 7 shaman, 8 mage, 9 warlock, 11 druid. Other race ids are never pool races. The pairs
// themselves are the one table in ForeverRacePairs.h (forever/data/forever-race-class-pairs.csv).

#include "ai/playerbot/policy/world/ForeverRacePairs.h"

#include <cstddef>
#include <cstdint>

namespace TortoiseBots
{
namespace world
{

struct PoolComposition
{
    std::uint8_t race = 0;
    std::uint8_t klass = 0;
};

// A vanilla race (1-8), never a later expansion's.
inline bool IsVanillaRace(std::uint8_t race)
{
    return race >= RaceHuman && race <= RaceTroll;
}

inline bool IsAllianceRace(std::uint8_t race)
{
    return race == RaceHuman || race == RaceDwarf || race == RaceNightElf || race == RaceGnome || race == RaceSkyborneAlliance;
}

// The class list of a race in the Forever table, in the order the sequence visits them; `count` is 0 for a race outside
// the table. Every entry is a Forever pair (ForeverRacePairs.h).
inline std::uint8_t const* ClassesOfRace(std::uint8_t race, std::uint8_t& count)
{
    static std::uint8_t const human[] = { ClassWarrior, ClassPaladin, ClassHunter, ClassRogue, ClassPriest, ClassMage, ClassWarlock };
    static std::uint8_t const orc[] = { ClassWarrior, ClassHunter, ClassRogue, ClassShaman, ClassMage, ClassWarlock };
    static std::uint8_t const dwarf[] = { ClassWarrior, ClassPaladin, ClassHunter, ClassRogue, ClassPriest, ClassShaman };
    static std::uint8_t const nightElf[] = { ClassWarrior, ClassHunter, ClassRogue, ClassPriest, ClassDruid };
    static std::uint8_t const undead[] = { ClassWarrior, ClassPaladin, ClassRogue, ClassPriest, ClassMage, ClassWarlock };
    static std::uint8_t const tauren[] = { ClassWarrior, ClassHunter, ClassShaman, ClassDruid };
    static std::uint8_t const gnome[] = { ClassWarrior, ClassRogue, ClassPriest, ClassMage, ClassWarlock };
    static std::uint8_t const troll[] = { ClassWarrior, ClassHunter, ClassRogue, ClassPriest, ClassShaman, ClassMage, ClassWarlock };
    static std::uint8_t const skyborneAlliance[] = { ClassWarrior, ClassHunter, ClassRogue, ClassMage, ClassDruid };
    static std::uint8_t const skyborneHorde[] = { ClassWarrior, ClassHunter, ClassRogue, ClassShaman, ClassDruid };
    switch (race)
    {
        case RaceHuman:            count = sizeof(human) / sizeof(human[0]);                  return human;
        case RaceOrc:              count = sizeof(orc) / sizeof(orc[0]);                      return orc;
        case RaceDwarf:            count = sizeof(dwarf) / sizeof(dwarf[0]);                  return dwarf;
        case RaceNightElf:         count = sizeof(nightElf) / sizeof(nightElf[0]);            return nightElf;
        case RaceUndead:           count = sizeof(undead) / sizeof(undead[0]);                return undead;
        case RaceTauren:           count = sizeof(tauren) / sizeof(tauren[0]);                return tauren;
        case RaceGnome:            count = sizeof(gnome) / sizeof(gnome[0]);                  return gnome;
        case RaceTroll:            count = sizeof(troll) / sizeof(troll[0]);                  return troll;
        case RaceSkyborneAlliance: count = sizeof(skyborneAlliance) / sizeof(skyborneAlliance[0]); return skyborneAlliance;
        case RaceSkyborneHorde:    count = sizeof(skyborneHorde) / sizeof(skyborneHorde[0]);  return skyborneHorde;
        default:                   count = 0;                                                 return nullptr;
    }
}

// Every race a composition can roll, one bit each: the host retires a race whose character creation the core refused, for the
// rest of that job. 0 for a race outside the table.
inline std::uint16_t CompositionRaceBit(std::uint8_t race)
{
    static std::uint8_t const races[] = { RaceHuman, RaceDwarf, RaceNightElf, RaceGnome, RaceSkyborneAlliance,
        RaceOrc, RaceUndead, RaceTauren, RaceTroll, RaceSkyborneHorde };
    for (std::size_t i = 0; i < sizeof(races) / sizeof(races[0]); ++i)
        if (races[i] == race)
            return std::uint16_t(1u << i);
    return 0;
}

inline constexpr std::uint16_t kCompositionAllRaces = std::uint16_t((1u << 10) - 1u);

// The next character of the sequence: `serial` 0, 1, 2 ... (the pool's character count, so a restart continues it), and any
// class roll (it only chooses within the race's list). The faction alternates with the serial, so serials 0..99 are 50/50.
// A race in `retiredRaces` (the core refused to create it) is skipped for the next one of the faction's rotation; when every
// race of the faction is retired the composition has no race (0), and the caller skips it.
inline PoolComposition CompositionAt(std::uint32_t serial, std::uint32_t classRoll, std::uint16_t retiredRaces = 0)
{
    static std::uint8_t const alliance[] = { RaceHuman, RaceDwarf, RaceNightElf, RaceGnome };
    static std::uint8_t const horde[] = { RaceOrc, RaceUndead, RaceTauren, RaceTroll };
    bool const allianceSide = (serial % 2u) == 0u;
    std::uint8_t const (&races)[4] = allianceSide ? alliance : horde;
    PoolComposition pick;
    for (std::size_t i = 0; i < 4; ++i)
    {
        std::uint8_t const race = races[((serial / 2u) + i) % 4u];
        if (!(retiredRaces & CompositionRaceBit(race)))
        {
            pick.race = race;
            break;
        }
    }
    if (!pick.race)
        return pick;
    std::uint8_t count = 0;
    std::uint8_t const* classes = ClassesOfRace(pick.race, count);
    pick.klass = classes[classRoll % count];
    return pick;
}

// 0 male, 1 female (the two the client offers).
inline std::uint8_t GenderAt(std::uint32_t roll)
{
    return roll % 2u == 0u ? 0 : 1;
}

// --- Census composition ----------------------------------------------------------------------------------------------------
//
// Shares are per mille, copied from forever/data/aotc (aotc.gg, read 2026-11-24): the class tables from census-classes.csv
// (alliance and horde counts over each faction's total), the races from census-races.csv (`pct_of_faction`), the female
// share from census-class-gender.csv. `CensusCompositionAt` uses them as relative weights; rounding leaves some tables
// summing to 999 or 1001, which only changes the last digit of a pick's odds.
//
// The valid race/class pairs are the Forever client's character creation pairs (ForeverRacePairs.h, from
// forever/data/forever-race-class-pairs.csv): Forever lets a dwarf be a shaman and an undead a paladin, but not a tauren
// mage or a night elf warlock. Every most and least played pair of census-race-class-pairs.csv is in that table.

struct CensusShare
{
    std::uint8_t id;
    std::uint16_t permille;
};

inline constexpr CensusShare kCensusAllianceClasses[] = {
    { ClassHunter,    164 }, { ClassPaladin, 136 }, { ClassDruid, 119 }, { ClassWarrior, 111 }, { ClassMage, 119 },
    { ClassShaman,     77 }, { ClassWarlock,  86 }, { ClassPriest, 102 }, { ClassRogue,    87 },
};

inline constexpr CensusShare kCensusHordeClasses[] = {
    { ClassHunter,    136 }, { ClassPaladin, 133 }, { ClassDruid, 122 }, { ClassWarrior, 115 }, { ClassMage,  95 },
    { ClassShaman,    120 }, { ClassWarlock, 108 }, { ClassPriest,  89 }, { ClassRogue,   82 },
};

inline constexpr CensusShare kCensusAllianceRaces[] = {
    { RaceHuman,           367 }, { RaceNightElf,         221 }, { RaceDwarf,          178 },
    { RaceGnome,           130 }, { RaceSkyborneAlliance, 105 },
};

inline constexpr CensusShare kCensusHordeRaces[] = {
    { RaceUndead,          376 }, { RaceOrc,              192 }, { RaceTauren,         182 },
    { RaceTroll,           138 }, { RaceSkyborneHorde,    113 },
};

inline constexpr CensusShare kCensusFemaleShares[] = {
    { ClassWarrior, 228 }, { ClassPaladin, 240 }, { ClassHunter, 380 }, { ClassRogue, 373 }, { ClassPriest, 504 },
    { ClassShaman,  244 }, { ClassMage,    424 }, { ClassWarlock, 361 }, { ClassDruid, 450 },
};

inline bool IsCensusRace(std::uint8_t race)
{
    return IsVanillaRace(race) || race == RaceSkyborneAlliance || race == RaceSkyborneHorde;
}

// A class's share of its faction (0 Alliance, 1 Horde); 0 for an id outside the tables.
inline std::uint32_t CensusClassSharePm(std::uint8_t faction, std::uint8_t klass)
{
    CensusShare const* table = faction ? kCensusHordeClasses : kCensusAllianceClasses;
    std::size_t const count = faction ? sizeof(kCensusHordeClasses) / sizeof(kCensusHordeClasses[0])
                                      : sizeof(kCensusAllianceClasses) / sizeof(kCensusAllianceClasses[0]);
    for (std::size_t i = 0; i < count; ++i)
        if (table[i].id == klass)
            return table[i].permille;
    return 0;
}

// A race's share of its own faction; the whole pool is half each, so its share of all picks is half of this.
inline std::uint32_t CensusRaceSharePm(std::uint8_t race)
{
    for (CensusShare const& share : kCensusAllianceRaces)
        if (share.id == race)
            return share.permille;
    for (CensusShare const& share : kCensusHordeRaces)
        if (share.id == race)
            return share.permille;
    return 0;
}

inline std::uint32_t CensusFemaleSharePm(std::uint8_t klass)
{
    for (CensusShare const& share : kCensusFemaleShares)
        if (share.id == klass)
            return share.permille;
    return 0;
}

struct CensusPoolComposition
{
    std::uint8_t race = 0;
    std::uint8_t klass = 0;
    std::uint8_t gender = 0;        // 0 male, 1 female
};

// The next character in census order: class first (`classRoll`), then a race of the serial's faction that can be that class
// (`raceRoll`), then the gender from the class's female share (`genderRoll` in 0..999). Only Forever pairs come out
// (ForeverRacePairs.h): a class with no allowed race in the faction (with the retired ones skipped) is left out of the
// class roll, so another allowed pair of the faction is picked instead of a forbidden pair. When no pair of the faction is
// left the composition has no race (0) and the caller skips it. The faction still alternates with the serial, so any even
// pool is 50/50.
inline CensusPoolComposition CensusCompositionAt(std::uint32_t serial, std::uint32_t classRoll, std::uint32_t raceRoll,
    std::uint32_t genderRoll, std::uint16_t retiredRaces = 0)
{
    std::uint8_t const faction = (serial % 2u) == 0u ? 0 : 1;
    CensusShare const* classes = faction ? kCensusHordeClasses : kCensusAllianceClasses;
    std::size_t const classCount = faction ? sizeof(kCensusHordeClasses) / sizeof(kCensusHordeClasses[0])
                                           : sizeof(kCensusAllianceClasses) / sizeof(kCensusAllianceClasses[0]);
    CensusShare const* races = faction ? kCensusHordeRaces : kCensusAllianceRaces;
    std::size_t const raceCount = faction ? sizeof(kCensusHordeRaces) / sizeof(kCensusHordeRaces[0])
                                          : sizeof(kCensusAllianceRaces) / sizeof(kCensusAllianceRaces[0]);

    auto raceAllowed = [&](std::uint8_t race, std::uint8_t klass)
    {
        return IsForeverPair(race, klass) && !(retiredRaces & CompositionRaceBit(race));
    };
    auto raceTotalFor = [&](std::uint8_t klass)
    {
        std::uint32_t sum = 0;
        for (std::size_t i = 0; i < raceCount; ++i)
            if (raceAllowed(races[i].id, klass))
                sum += races[i].permille;
        return sum;
    };

    CensusPoolComposition pick;
    std::uint32_t total = 0;
    for (std::size_t i = 0; i < classCount; ++i)
        if (raceTotalFor(classes[i].id))
            total += classes[i].permille;
    if (total)
    {
        std::uint32_t roll = classRoll % total;
        for (std::size_t i = 0; i < classCount; ++i)
        {
            if (!raceTotalFor(classes[i].id))
                continue;
            if (roll < classes[i].permille)
            {
                pick.klass = classes[i].id;
                break;
            }
            roll -= classes[i].permille;
        }
    }

    if (pick.klass)
    {
        std::uint32_t const raceTotal = raceTotalFor(pick.klass);
        std::uint32_t roll = raceRoll % raceTotal;
        for (std::size_t i = 0; i < raceCount; ++i)
        {
            if (!raceAllowed(races[i].id, pick.klass))
                continue;
            if (roll < races[i].permille)
            {
                pick.race = races[i].id;
                break;
            }
            roll -= races[i].permille;
        }
    }

    pick.gender = (genderRoll % 1000u) < CensusFemaleSharePm(pick.klass) ? 1 : 0;
    return pick;
}

// --- Lineage succession -----------------------------------------------------------------------------------------------------
//
// A lineage alt keeps its parent's faction and takes a class the line does not have yet (runtime/LineagePolicy.h). The
// classes a faction can make are the union of its races' Forever pairs, and a race for the picked class is one of the
// faction's census races that can be it, so the pair is always one Forever offers.

// The classes Forever can make in a faction, as a bit mask of `1 << class` (0 = no race of the faction).
inline std::uint16_t CensusFactionClassMask(std::uint8_t faction)
{
    CensusShare const* races = faction ? kCensusHordeRaces : kCensusAllianceRaces;
    std::size_t const count = faction ? sizeof(kCensusHordeRaces) / sizeof(kCensusHordeRaces[0])
                                      : sizeof(kCensusAllianceRaces) / sizeof(kCensusAllianceRaces[0]);
    std::uint16_t mask = 0;
    for (std::size_t i = 0; i < count; ++i)
        mask = std::uint16_t(mask | ForeverClassMask(races[i].id));
    return mask;
}

// A race of the faction that can be this class, in the faction's census order; a race in `retiredRaces` (the core refused
// to create it) is skipped. 0 when the faction has no such race left.
inline std::uint8_t CensusRaceForClass(std::uint8_t faction, std::uint8_t klass, std::uint32_t roll, std::uint16_t retiredRaces = 0)
{
    if (!klass || klass >= 16)
        return 0;
    CensusShare const* races = faction ? kCensusHordeRaces : kCensusAllianceRaces;
    std::size_t const count = faction ? sizeof(kCensusHordeRaces) / sizeof(kCensusHordeRaces[0])
                                      : sizeof(kCensusAllianceRaces) / sizeof(kCensusAllianceRaces[0]);
    std::uint8_t valid[8];
    std::size_t validCount = 0;
    for (std::size_t i = 0; i < count; ++i)
    {
        std::uint8_t const race = races[i].id;
        if ((ForeverClassMask(race) & std::uint16_t(1u << klass)) && !(retiredRaces & CompositionRaceBit(race)))
            valid[validCount++] = race;
    }
    if (!validCount)
        return 0;
    return valid[roll % validCount];
}

} // namespace world
} // namespace TortoiseBots
