#pragma once

#include <cstddef>
#include <cstdint>

// TBF gear rating and level-band helpers (issue #1284).
//
// The rating is per slot against the level norm (item level = bot level + 5,
// as in host/gear/TbGearPoolPure.h). A PvP item never inflates it: its slot
// counts as exactly the level norm, whatever its real item level. A non-PvP
// slot contributes its item level, capped at the norm so one strong piece
// cannot lift many weak slots. A bot is under-geared when its mean rated
// item level is below kGearRatingUnderGearedPercent of the norm.
//
// Pure and core-free; the host passes the TbGearSourceTier PvP classification
// in each slot sample.

namespace TortoiseBots
{
namespace gear
{
inline constexpr std::uint32_t kGearRatingNormOverLevel = 5;
inline constexpr std::uint32_t kGearRatingUnderGearedPercent = 85;
inline constexpr std::uint32_t kGearRatingBandCount = 7;

struct GearRatingSlot
{
    std::uint16_t itemLevel = 0;
    bool empty = true;
    bool pvp = false;
};

struct GearRating
{
    std::uint32_t slots = 0;
    std::uint32_t emptySlots = 0;
    std::uint32_t belowNormSlots = 0;
    std::uint32_t ratedIlvlSum = 0;
    std::uint32_t norm = 0;
};

inline std::uint32_t GearLevelNorm(std::uint32_t botLevel)
{
    return botLevel + kGearRatingNormOverLevel;
}

inline bool GearSlotBelowNorm(std::uint32_t itemLevel, bool empty, bool pvp, std::uint32_t norm)
{
    if (empty)
        return true;
    if (pvp)
        return false; // a PvP slot counts as the level norm
    return itemLevel < norm;
}

inline std::uint32_t GearSlotRatedIlvl(std::uint32_t itemLevel, bool empty, bool pvp,
    std::uint32_t norm)
{
    if (empty)
        return 0;
    if (pvp)
        return norm;
    return itemLevel < norm ? itemLevel : norm;
}

inline GearRating RateGearSlots(GearRatingSlot const* slots, std::size_t count,
    std::uint32_t botLevel)
{
    GearRating out;
    out.norm = GearLevelNorm(botLevel);
    if (!slots)
        return out;
    for (std::size_t i = 0; i < count; ++i)
    {
        GearRatingSlot const& slot = slots[i];
        ++out.slots;
        if (slot.empty)
            ++out.emptySlots;
        if (GearSlotBelowNorm(slot.itemLevel, slot.empty, slot.pvp, out.norm))
            ++out.belowNormSlots;
        out.ratedIlvlSum += GearSlotRatedIlvl(slot.itemLevel, slot.empty, slot.pvp, out.norm);
    }
    return out;
}

inline bool GearRatingUnderGeared(GearRating const& rating)
{
    if (!rating.slots || !rating.norm)
        return false;
    std::uint64_t const lhs = static_cast<std::uint64_t>(rating.ratedIlvlSum) * 100u;
    std::uint64_t const rhs = static_cast<std::uint64_t>(rating.norm) *
        kGearRatingUnderGearedPercent * rating.slots;
    return lhs < rhs;
}

// Level bands 1-9, 10-19, ..., 50-59 and 60.
inline std::uint32_t GearLevelBandIndex(std::uint32_t botLevel)
{
    if (botLevel >= 60)
        return 6;
    if (botLevel < 1)
        botLevel = 1;
    return botLevel / 10;
}

inline char const* GearLevelBandLabel(std::uint32_t bandIndex)
{
    switch (bandIndex)
    {
        case 0: return "1-9";
        case 1: return "10-19";
        case 2: return "20-29";
        case 3: return "30-39";
        case 4: return "40-49";
        case 5: return "50-59";
        case 6: return "60";
        default: return "";
    }
}
}
}
