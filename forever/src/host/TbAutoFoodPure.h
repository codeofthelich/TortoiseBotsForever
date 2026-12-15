// Core-free vendor ration ladder (levels 1-60) for pool bots, free bots, hired companions and owned companions
// with a real-player master. Item entries match Classic vendor rations verified against ForeverCore's ItemSparse DB2
// and world npc_vendor.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace TortoiseBots
{
namespace autofood
{

// Which bots the AutoFood service feeds. Pool, free and hired bots keep their existing path; an owned
// companion (a player's own `.bot add` alt with a live real-player master) is the owner's bot too, not a
// server-run character, so it gets the same level-fitting rations when low.
struct RationBotFacts
{
    bool pool = false;
    bool free = false;
    bool hired = false;
    bool owned = false;
    bool masterIsRealPlayer = false;
};

inline bool RationBot(RationBotFacts const& facts)
{
    if (facts.pool || facts.free || facts.hired)
        return true;
    return facts.owned && facts.masterIsRealPlayer;
}

struct FoodTier
{
    uint8_t minLevel;
    std::array<uint32_t, 6> foodIds;
    uint32_t drinkId;
};

inline constexpr std::array<FoodTier, 6> kRationTiers = {{
    {  1, {{  117, 4540, 4536, 2070,   787, 4604 }},  159 },
    {  5, {{ 2287, 4541, 4537,  414,  4592, 4605 }}, 1179 },
    { 15, {{ 3770, 4542, 4538,  422,  4593, 4606 }}, 1205 },
    { 25, {{ 3771, 4544, 4539, 1707,  4594, 4607 }}, 1708 },
    { 35, {{ 4599, 4601, 4602, 3927, 21552, 4608 }}, 1645 },
    { 45, {{ 8952, 8950, 8953, 8932,  8957, 8948 }}, 8766 },
}};

inline std::size_t TierIndexForLevel(uint8_t level)
{
    std::size_t idx = 0;
    for (std::size_t i = 0; i < kRationTiers.size(); ++i)
    {
        if (level >= kRationTiers[i].minLevel)
            idx = i;
    }
    return idx;
}

inline uint32_t PickFoodItem(uint8_t level, uint32_t pick = 0)
{
    auto const& foods = kRationTiers[TierIndexForLevel(level)].foodIds;
    return foods[pick % foods.size()];
}

inline uint32_t PickDrinkItem(uint8_t level)
{
    return kRationTiers[TierIndexForLevel(level)].drinkId;
}

inline std::vector<uint32_t> StaleLadderFoodItems(uint8_t level)
{
    std::vector<uint32_t> stale;
    std::size_t const current = TierIndexForLevel(level);
    for (std::size_t i = 0; i < current; ++i)
        for (uint32_t id : kRationTiers[i].foodIds)
            stale.push_back(id);
    return stale;
}

inline std::vector<uint32_t> StaleLadderDrinkItems(uint8_t level)
{
    std::vector<uint32_t> stale;
    std::size_t const current = TierIndexForLevel(level);
    for (std::size_t i = 0; i < current; ++i)
        stale.push_back(kRationTiers[i].drinkId);
    return stale;
}

inline constexpr uint32_t kTopUpThreshold = 5;
inline constexpr uint32_t kMaxRationStack = 20;
inline constexpr uint64_t kTopUpIntervalMs = 60000;

inline bool NeedsTopUp(uint32_t haveCount, uint32_t minThreshold = kTopUpThreshold)
{
    return haveCount < minThreshold;
}

inline bool TopUpCooldownElapsed(uint64_t lastMs, uint64_t nowMs, uint64_t intervalMs = kTopUpIntervalMs)
{
    return lastMs == 0 || (nowMs >= lastMs && (nowMs - lastMs) >= intervalMs);
}

// A dungeon run's `rest` order tops a run member's rations up before it eats or drinks (maro-full-1105, 2026-12-09: a commanded
// run party is no pool, free or hired bot, so the ration ladder never stocked it, and a dry level-50 mage regained 33 % mana
// in the full rest's 60 s).
inline bool RunRestStocksRations(bool autoFoodOn, bool inRun, bool needMana, bool needHealth)
{
    return autoFoodOn && inRun && (needMana || needHealth);
}

// Which ladder lines that rest stocks: only what the member is short of, so a full-health mage with one free bag slot gets
// its water instead of food.
struct RunRestRations
{
    bool food;
    bool drink;
};

inline RunRestRations RunRestWants(bool needMana, bool needHealth)
{
    return RunRestRations{ needHealth, needMana };
}

// Water before food, and never the last bag slot for food while water is missing (Codex r2, fu-waitunread-all): a mana user
// asked for both lines stocks its drink first, and its food then stocks only once it carries water. A pack with one usable
// slot and no partial stacks gives that slot to the water, so a rest that was asked to fix mana does not end on passive
// regeneration. A bot that wants no drink, or has no mana, is not held by this.
inline bool DrinkStocksFirst(bool wantDrink, bool manaUser)
{
    return wantDrink && manaUser;
}

inline bool FoodMayStock(bool wantDrink, bool manaUser, uint32_t waterCarried)
{
    return !(DrinkStocksFirst(wantDrink, manaUser) && waterCarried == 0);
}

} // namespace autofood
} // namespace TortoiseBots
