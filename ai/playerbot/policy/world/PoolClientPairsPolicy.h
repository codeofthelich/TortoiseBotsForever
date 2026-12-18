#pragma once

// TortoiseBots.Pool.ClientPairs: kept for installations that set it, but the pool's pair source is now always the Forever
// table (ForeverRacePairs.h): every composition and every creation path already uses only pairs a player can create on
// the Forever client. This header remains as the pair filter for the creation sequence: the pool races that cannot be a
// lineage alt's fixed class, and the same-race class fallback (a no-op for an already allowed pair).
//
// The table is the one Forever table: 56 pairs, 28 per faction (forever/data/forever-race-class-pairs.csv).

#include "ai/playerbot/policy/world/ForeverRacePairs.h"
#include "ai/playerbot/policy/world/PoolCompositionPolicy.h"

#include <cstdint>

namespace TortoiseBots
{
namespace world
{

// The pool races the client does not offer this class, as `CompositionRaceBit`s: a lineage alt's class is fixed, so adding
// them to its retired races leaves only the client's races to roll.
inline std::uint16_t NonClientRaceBits(std::uint8_t klass)
{
    static constexpr std::uint8_t kRaces[] = { RaceHuman, RaceOrc, RaceDwarf, RaceNightElf, RaceUndead, RaceTauren, RaceGnome,
                                               RaceTroll, RaceSkyborneAlliance, RaceSkyborneHorde };
    std::uint16_t bits = 0;
    for (std::uint8_t race : kRaces)
        if (klass >= 16 || !(ForeverClassMask(race) & (1u << klass)))
            bits = std::uint16_t(bits | CompositionRaceBit(race));
    return bits;
}

// The pair the pool creates: `pick` when the client offers it, else the same race with a class the client gives it, chosen
// by `roll` so the sequence stays deterministic. A race outside the table is left to the core's own refusal.
inline PoolComposition ClientPair(PoolComposition pick, std::uint32_t roll)
{
    std::uint16_t const mask = ForeverClassMask(pick.race);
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
