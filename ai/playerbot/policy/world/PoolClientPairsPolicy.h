#pragma once

// The owner's pool pair filter (tortoisebots.conf, TortoiseBots.Pool.ClientPairs): the race/class pairs the client's
// character creation screen offers, so the pool never rolls a combination a player could not create.
//
// Kept out of PoolCompositionPolicy.h on purpose: that file, its two tests and the composition itself stay the upstream
// ones, and this is an addition the pool applies on top. On by default; `TortoiseBots.Pool.ClientPairs = 0` keeps the
// upstream composition as it is.
//
// The table is World of Warcraft: Forever's (build 1.60.1.71346, its CharBaseInfo): the vanilla pairs plus the six Forever
// additions (human hunter, orc mage, dwarf shaman, undead paladin, gnome priest, troll warlock) and the two Skyborne races.
// 56 pairs, 28 per faction.

#include "ai/playerbot/policy/world/PoolCompositionPolicy.h"

#include <cstdint>

namespace TortoiseBots
{
namespace world
{

// The classes a race can be in the client, as a bit mask of `1 << class id` (0 = no pair).
inline std::uint16_t ClientClassMask(std::uint8_t race)
{
    switch (race)
    {
        case RaceHuman:
            return std::uint16_t((1u << ClassWarrior) | (1u << ClassPaladin) | (1u << ClassHunter) | (1u << ClassRogue) |
                (1u << ClassPriest) | (1u << ClassMage) | (1u << ClassWarlock));
        case RaceOrc:
            return std::uint16_t((1u << ClassWarrior) | (1u << ClassHunter) | (1u << ClassRogue) | (1u << ClassShaman) |
                (1u << ClassMage) | (1u << ClassWarlock));
        case RaceDwarf:
            return std::uint16_t((1u << ClassWarrior) | (1u << ClassPaladin) | (1u << ClassHunter) | (1u << ClassRogue) |
                (1u << ClassPriest) | (1u << ClassShaman));
        case RaceNightElf:
            return std::uint16_t((1u << ClassWarrior) | (1u << ClassHunter) | (1u << ClassRogue) | (1u << ClassPriest) |
                (1u << ClassDruid));
        case RaceUndead:
            return std::uint16_t((1u << ClassWarrior) | (1u << ClassPaladin) | (1u << ClassRogue) | (1u << ClassPriest) |
                (1u << ClassMage) | (1u << ClassWarlock));
        case RaceTauren:
            return std::uint16_t((1u << ClassWarrior) | (1u << ClassHunter) | (1u << ClassShaman) | (1u << ClassDruid));
        case RaceGnome:
            return std::uint16_t((1u << ClassWarrior) | (1u << ClassRogue) | (1u << ClassPriest) | (1u << ClassMage) |
                (1u << ClassWarlock));
        case RaceTroll:
            return std::uint16_t((1u << ClassWarrior) | (1u << ClassHunter) | (1u << ClassRogue) | (1u << ClassPriest) |
                (1u << ClassShaman) | (1u << ClassMage) | (1u << ClassWarlock));
        case RaceSkyborneAlliance:
            return std::uint16_t((1u << ClassWarrior) | (1u << ClassHunter) | (1u << ClassRogue) | (1u << ClassMage) |
                (1u << ClassDruid));
        case RaceSkyborneHorde:
            return std::uint16_t((1u << ClassWarrior) | (1u << ClassHunter) | (1u << ClassRogue) | (1u << ClassShaman) |
                (1u << ClassDruid));
        default:
            return 0;
    }
}

// The pair the pool creates: `pick` when the client offers it, else the same race with a class the client gives it, chosen
// by `roll` so the sequence stays deterministic. A race outside the table is left to the core's own refusal.
inline PoolComposition ClientPair(PoolComposition pick, std::uint32_t roll)
{
    std::uint16_t const mask = ClientClassMask(pick.race);
    if (!mask || (pick.klass < 16 && (mask & (1u << pick.klass)) != 0))
        return pick;

    std::uint8_t count = 0;
    for (std::uint8_t klass = 1; klass < 16; ++klass)
        if (mask & (1u << klass))
            ++count;
    if (!count)
        return pick;

    std::uint32_t wanted = roll % count;
    for (std::uint8_t klass = 1; klass < 16; ++klass)
    {
        if (!(mask & (1u << klass)))
            continue;
        if (wanted == 0)
        {
            pick.klass = klass;
            return pick;
        }
        --wanted;
    }
    return pick;
}

} // namespace world
} // namespace TortoiseBots
