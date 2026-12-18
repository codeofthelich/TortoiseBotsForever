#pragma once

// Pool-bot gear targeting (issue #350).
//
// On Forever an item's required level is about its item level minus five, so the old "level + 1" ceiling dressed a
// level-15 bot in gear a level-11 player would have had. The window below asks for gear of the bot's own level
// (item level = required level + 5), and widens a slot four item levels at a time only when nothing in the band fits.
// At level 60 the owner's `GearItemLevelCap` rule still decides the ceiling.
//
// The source index uses the same header for its two pool rules: a quest-only reward must come from a quest a player of
// the bot's level could realistically take (and holiday quests are not a source at all), and `.tb gear show` reads a
// bot's average item level out of its worn pieces.
//
// Pure and core-free, so forever/tools/test_gear_pool_pure.cpp exercises it directly.

#include "runtime/GearItemLevelCapPolicy.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace TortoiseBots
{
namespace gear
{

// Item level = required level + 5 on Forever, so level + 5 is gear of the bot's own level.
inline constexpr std::uint32_t kPoolIlvlOverLevel = 5;
// The target band is [max(level, max - 8), max]: a kit piece is never below the bot's own level in item level while
// such a piece exists (Sagiroth 2026-12-18: a level-40 bot wears at least item level 40). Widening below the level
// happens only for a slot with nothing in the band.
inline constexpr std::uint32_t kPoolIlvlWindow = 8;
// Widening step when a slot has nothing in the band.
inline constexpr std::uint32_t kPoolIlvlWidenStep = 4;
// A quest-only item is allowed when its lowest rewarding quest level is at most botLevel + 2.
inline constexpr std::uint32_t kQuestRewardLevelSlack = 2;

struct PoolIlvlWindow
{
    std::uint32_t minIlvl = 1;
    std::uint32_t maxIlvl = 1;
};

// level < 60: max = min(level + 5, globalMax); level >= 60: max = GearItemLevelCap(level, aboveLevel, globalMax)
// (the unchanged owner rule at 60: 61 by default). min = max(level, max - 8), never above max.
inline PoolIlvlWindow PoolGearWindow(std::uint32_t level, std::uint32_t aboveLevel, std::uint32_t globalMax)
{
    std::uint32_t const maxIlvl = level < 60
        ? std::min(level + kPoolIlvlOverLevel, globalMax)
        : GearItemLevelCap(level, aboveLevel, globalMax);
    std::uint32_t const bandMin = maxIlvl > kPoolIlvlWindow ? maxIlvl - kPoolIlvlWindow : 1;
    std::uint32_t const minIlvl = std::min(std::max<std::uint32_t>({ bandMin, level, 1 }), maxIlvl);
    return { minIlvl, maxIlvl };
}

// One widening step: min - 4, never below floorIlvl (the bracket minimum, level - 12 or 1). Returns the same value when
// already at the floor, which is the caller's stop.
inline std::uint32_t PoolWindowWidenedMin(std::uint32_t currentMin, std::uint32_t floorIlvl)
{
    std::uint32_t const widened = currentMin > kPoolIlvlWidenStep ? currentMin - kPoolIlvlWidenStep : 0;
    return std::max(widened, floorIlvl);
}

// The seasonal quest sorts (SharedDefines.h QuestSort, as the signed ids `Quest::GetZoneOrSort()` returns). This is
// `Quest::IsSeasonal()`'s list without its `!IsRepeatable()` clause: a repeatable holiday quest is a holiday quest.
inline constexpr std::int32_t kQuestSortSeasonal = -22;          // QUEST_SORT_SEASONAL
inline constexpr std::int32_t kQuestSortSpecial = -284;          // QUEST_SORT_SPECIAL
inline constexpr std::int32_t kQuestSortLunarFestival = -366;    // QUEST_SORT_LUNAR_FESTIVAL
inline constexpr std::int32_t kQuestSortMidsummer = -369;        // QUEST_SORT_MIDSUMMER
inline constexpr std::int32_t kQuestSortBrewfest = -370;         // QUEST_SORT_BREWFEST
inline constexpr std::int32_t kQuestSortNoblegarden = -374;      // QUEST_SORT_NOBLEGARDEN
inline constexpr std::int32_t kQuestSortLoveIsInTheAir = -376;   // QUEST_SORT_LOVE_IS_IN_THE_AIR

inline bool QuestSortIsSeasonal(std::int32_t sort)
{
    switch (sort)
    {
    case kQuestSortSeasonal:
    case kQuestSortSpecial:
    case kQuestSortLunarFestival:
    case kQuestSortMidsummer:
    case kQuestSortBrewfest:
    case kQuestSortNoblegarden:
    case kQuestSortLoveIsInTheAir:
        return true;
    default:
        return false;
    }
}

// A quest-only item is allowed when its lowest rewarding quest level is at most botLevel + 2. 0 = not quest-only.
inline bool QuestRewardFitsLevel(std::uint32_t questOnlyLevel, std::uint32_t botLevel)
{
    return questOnlyLevel == 0 || questOnlyLevel <= botLevel + kQuestRewardLevelSlack;
}

// Mean item level x10 (integer, rounded half up) of the given worn item levels; 0 for an empty list.
inline std::uint32_t MeanItemLevelX10(std::uint16_t const* ilvls, std::size_t count)
{
    if (!ilvls || count == 0)
        return 0;
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i < count; ++i)
        sum += ilvls[i];
    return static_cast<std::uint32_t>((sum * 10 + count / 2) / count);
}

} // namespace gear
} // namespace TortoiseBots
