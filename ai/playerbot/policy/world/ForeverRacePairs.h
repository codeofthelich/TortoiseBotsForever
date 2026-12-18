#pragma once

// The race/class pairs World of Warcraft: Forever offers on its character creation screen (#1285). One table, one
// source of truth: forever/data/forever-race-class-pairs.csv (the client's CharBaseInfo.db2, 56 rows, read 2026-12-18).
// Header-only and free of core types: forever/tools/test_forever_race_pairs_wiring.py checks the table against that CSV,
// and PoolCompositionPolicy.h and every creation path take their pair from here.
//
// Race and class ids are the client's (SharedDefines.h): races 1 human, 2 orc, 3 dwarf, 4 night elf, 5 undead, 6 tauren,
// 7 gnome, 8 troll, 95 High Order Skyborne (Alliance), 96 Windshaper Skyborne (Horde); classes 1 warrior, 2 paladin,
// 3 hunter, 4 rogue, 5 priest, 7 shaman, 8 mage, 9 warlock, 11 druid.

#include <cstddef>
#include <cstdint>

namespace TortoiseBots
{
namespace world
{

inline constexpr std::uint8_t RaceHuman = 1;
inline constexpr std::uint8_t RaceOrc = 2;
inline constexpr std::uint8_t RaceDwarf = 3;
inline constexpr std::uint8_t RaceNightElf = 4;
inline constexpr std::uint8_t RaceUndead = 5;
inline constexpr std::uint8_t RaceTauren = 6;
inline constexpr std::uint8_t RaceGnome = 7;
inline constexpr std::uint8_t RaceTroll = 8;
inline constexpr std::uint8_t RaceSkyborneAlliance = 95;
inline constexpr std::uint8_t RaceSkyborneHorde = 96;

inline constexpr std::uint8_t ClassWarrior = 1;
inline constexpr std::uint8_t ClassPaladin = 2;
inline constexpr std::uint8_t ClassHunter = 3;
inline constexpr std::uint8_t ClassRogue = 4;
inline constexpr std::uint8_t ClassPriest = 5;
inline constexpr std::uint8_t ClassShaman = 7;
inline constexpr std::uint8_t ClassMage = 8;
inline constexpr std::uint8_t ClassWarlock = 9;
inline constexpr std::uint8_t ClassDruid = 11;

struct ForeverRacePair
{
    std::uint8_t race;
    std::uint8_t klass;
};

// In the CSV's order (race, then class id): 56 rows, 28 per faction.
inline constexpr ForeverRacePair kForeverRacePairs[] = {
    { RaceHuman, ClassWarrior },
    { RaceHuman, ClassPaladin },
    { RaceHuman, ClassHunter },
    { RaceHuman, ClassRogue },
    { RaceHuman, ClassPriest },
    { RaceHuman, ClassMage },
    { RaceHuman, ClassWarlock },
    { RaceOrc, ClassWarrior },
    { RaceOrc, ClassHunter },
    { RaceOrc, ClassRogue },
    { RaceOrc, ClassShaman },
    { RaceOrc, ClassMage },
    { RaceOrc, ClassWarlock },
    { RaceDwarf, ClassWarrior },
    { RaceDwarf, ClassPaladin },
    { RaceDwarf, ClassHunter },
    { RaceDwarf, ClassRogue },
    { RaceDwarf, ClassPriest },
    { RaceDwarf, ClassShaman },
    { RaceNightElf, ClassWarrior },
    { RaceNightElf, ClassHunter },
    { RaceNightElf, ClassRogue },
    { RaceNightElf, ClassPriest },
    { RaceNightElf, ClassDruid },
    { RaceUndead, ClassWarrior },
    { RaceUndead, ClassPaladin },
    { RaceUndead, ClassRogue },
    { RaceUndead, ClassPriest },
    { RaceUndead, ClassMage },
    { RaceUndead, ClassWarlock },
    { RaceTauren, ClassWarrior },
    { RaceTauren, ClassHunter },
    { RaceTauren, ClassShaman },
    { RaceTauren, ClassDruid },
    { RaceGnome, ClassWarrior },
    { RaceGnome, ClassRogue },
    { RaceGnome, ClassPriest },
    { RaceGnome, ClassMage },
    { RaceGnome, ClassWarlock },
    { RaceTroll, ClassWarrior },
    { RaceTroll, ClassHunter },
    { RaceTroll, ClassRogue },
    { RaceTroll, ClassPriest },
    { RaceTroll, ClassShaman },
    { RaceTroll, ClassMage },
    { RaceTroll, ClassWarlock },
    { RaceSkyborneAlliance, ClassWarrior },
    { RaceSkyborneAlliance, ClassHunter },
    { RaceSkyborneAlliance, ClassRogue },
    { RaceSkyborneAlliance, ClassMage },
    { RaceSkyborneAlliance, ClassDruid },
    { RaceSkyborneHorde, ClassWarrior },
    { RaceSkyborneHorde, ClassHunter },
    { RaceSkyborneHorde, ClassRogue },
    { RaceSkyborneHorde, ClassShaman },
    { RaceSkyborneHorde, ClassDruid },
};

inline constexpr std::size_t kForeverRacePairCount = sizeof(kForeverRacePairs) / sizeof(kForeverRacePairs[0]);

// Every race the table uses, in the client's race id order (1-8 then the two Skyborne races).
inline constexpr std::uint8_t kForeverRaces[] = {
    RaceHuman, RaceOrc, RaceDwarf, RaceNightElf, RaceUndead, RaceTauren, RaceGnome, RaceTroll,
    RaceSkyborneAlliance, RaceSkyborneHorde };
inline constexpr std::size_t kForeverRaceCount = sizeof(kForeverRaces) / sizeof(kForeverRaces[0]);

// The classes Forever offers for a race, as a bit mask of `1 << class id` (0 = no pair / unknown race).
inline constexpr std::uint16_t ForeverClassMask(std::uint8_t race)
{
    std::uint16_t mask = 0;
    for (std::size_t i = 0; i < kForeverRacePairCount; ++i)
        if (kForeverRacePairs[i].race == race && kForeverRacePairs[i].klass < 16)
            mask = std::uint16_t(mask | (1u << kForeverRacePairs[i].klass));
    return mask;
}

inline constexpr bool IsForeverPair(std::uint8_t race, std::uint8_t klass)
{
    return klass < 16 && (ForeverClassMask(race) & std::uint16_t(1u << klass)) != 0;
}

inline constexpr char const* ForeverRaceName(std::uint8_t race)
{
    switch (race)
    {
        case RaceHuman:            return "Human";
        case RaceOrc:              return "Orc";
        case RaceDwarf:            return "Dwarf";
        case RaceNightElf:         return "Night Elf";
        case RaceUndead:           return "Undead";
        case RaceTauren:           return "Tauren";
        case RaceGnome:            return "Gnome";
        case RaceTroll:            return "Troll";
        case RaceSkyborneAlliance: return "Skyborne Alliance";
        case RaceSkyborneHorde:    return "Skyborne Horde";
        default:                   return "Unknown";
    }
}

inline constexpr char const* ForeverClassName(std::uint8_t klass)
{
    switch (klass)
    {
        case ClassWarrior: return "Warrior";
        case ClassPaladin: return "Paladin";
        case ClassHunter:  return "Hunter";
        case ClassRogue:   return "Rogue";
        case ClassPriest:  return "Priest";
        case ClassShaman:  return "Shaman";
        case ClassMage:    return "Mage";
        case ClassWarlock: return "Warlock";
        case ClassDruid:   return "Druid";
        default:           return "Unknown";
    }
}

} // namespace world
} // namespace TortoiseBots
