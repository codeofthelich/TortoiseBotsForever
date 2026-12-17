#pragma once

#include <cstdint>

namespace TortoiseBots::run
{
// The instance permits only one living Lyn. Other summon rows prove their
// result locally, so another pack with the same entry cannot satisfy them.
inline bool UniqueItemSummon(std::uint32_t map, std::uint32_t entry)
{
    return map == 2959 && entry == 247032;
}

inline bool LivingItemSummon(std::uint32_t map, std::uint32_t wanted, std::uint32_t entry, bool alive,
    float distance, float radius)
{
    return alive && entry == wanted && (UniqueItemSummon(map, wanted) || distance <= radius);
}

struct ItemPointProof
{
    bool read = false;
    bool up = false;

    // Called afresh for every BeginAct, including retries.
    template<class Result, class Cast>
    Result UseUnlessPresent(Result unread, Result present, Cast cast) const
    {
        if (up)
            return present;
        if (!read)
            return unread;
        return cast();
    }
};
}
