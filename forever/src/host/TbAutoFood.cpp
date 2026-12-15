#include "host/TbAutoFood.h"

#include "host/TbAutoFoodPure.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <unordered_map>

#include "TbBotMgr.h"

#include "Config.h"
#include "ItemTemplate.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "SharedDefines.h"
#include "WorldSession.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
#include "runtime/HireLifecycle.h"
#endif

namespace TortoiseBots
{
namespace autofood
{
namespace
{

std::atomic<bool> g_enabled{ true };
std::unordered_map<uint64_t, uint64_t> g_lastTopUpMs;

// Pool and free bots feed themselves; a hired companion and an owned companion are live bots with a master and no
// pool record, so they need the same rations or they stop at the no-ration line. An owned companion counts only
// while its master is a live real player.
bool IsRationBot(ObjectGuid guid)
{
    BotMgr const& manager = BotMgr::Instance();
    RationBotFacts facts;
    facts.pool = manager.IsPoolBot(guid);
    facts.free = manager.IsFreeBot(guid);
    facts.owned = manager.IsOwnedBot(guid);
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    facts.hired = HireLifecycle::Instance().IsHired(guid);
#endif
    if (facts.owned && !facts.pool && !facts.free && !facts.hired)
    {
        ObjectGuid const masterGuid = manager.MasterOf(guid);
        if (!masterGuid.IsEmpty())
        {
            Player* master = ObjectAccessor::FindPlayer(masterGuid);
            facts.masterIsRealPlayer = master && master->IsInWorld() && master->GetSession() &&
                !master->GetSession()->IsBot();
        }
    }
    return RationBot(facts);
}

uint64_t NowSteadyMs()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

uint32_t StockItem(Player* bot, uint32_t itemId, std::vector<uint32_t> const& staleIds)
{
    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
    if (!proto)
        return 0;

    uint32_t const targetCount = std::min<uint32_t>(proto->GetMaxStackSize(), kMaxRationStack);
    uint32_t const have = bot->GetItemCount(itemId, false);
    if (have >= targetCount)
        return 0;

    uint32_t const needed = targetCount - have;
    if (!bot->StoreNewItemInBestSlots(itemId, needed, ItemContext::NONE))
        return 0;

    // After the store, never before: a full pack refuses the new stack, and destroying the old tiers first would then leave
    // the bot with neither.
    for (uint32_t oldId : staleIds)
    {
        if (uint32_t const oldCount = bot->GetItemCount(oldId, false))
            bot->DestroyItemCount(oldId, oldCount, true, false);
    }

    return needed;
}

uint32_t ApplyStock(Player* bot, bool onlyWhenLow, char const* why, bool food, bool drink, bool replaceStale)
{
    uint8_t const level = bot->GetLevel();
    std::vector<uint32_t> const noStale;
    uint32_t foodId = 0;
    uint32_t addedFood = 0;
    uint32_t drinkId = 0;
    uint32_t addedDrink = 0;
    bool const manaUser = bot->GetMaxPower(POWER_MANA) > 0;
    // Water first for a mana user, and its food only once it carries water: the last free slot never goes to food while
    // water is missing (DrinkStocksFirst, FoodMayStock).
    if (drink && manaUser)
    {
        drinkId = PickDrinkItem(level);
        if (!onlyWhenLow || NeedsTopUp(bot->GetItemCount(drinkId, false)))
            addedDrink = StockItem(bot, drinkId, replaceStale ? StaleLadderDrinkItems(level) : noStale);
    }
    if (food && FoodMayStock(drink, manaUser, drinkId ? bot->GetItemCount(drinkId, false) : 1))
    {
        foodId = PickFoodItem(level, bot->GetGUID().GetCounter());
        if (!onlyWhenLow || NeedsTopUp(bot->GetItemCount(foodId, false)))
            addedFood = StockItem(bot, foodId, replaceStale ? StaleLadderFoodItems(level) : noStale);
    }

    if (addedFood > 0 || addedDrink > 0)
    {
        TC_LOG_INFO("tortoisebots", "auto-food: {} (level {}) stocked food={}x{} drink={}x{} on {}",
            bot->GetName(), uint32_t(level), foodId, addedFood, drinkId, addedDrink, why ? why : "sync");
    }
    return addedFood + addedDrink;
}

} // namespace

uint32_t StockRations(Player* bot, bool onlyWhenLow, char const* why, bool food, bool drink, bool replaceStale)
{
    if (!bot)
        return 0;
    return ApplyStock(bot, onlyWhenLow, why, food, drink, replaceStale);
}

void LoadConfig()
{
    g_enabled = sConfigMgr->GetBoolDefault("TortoiseBots.AutoFood", true);
}

bool Enabled()
{
    return g_enabled.load(std::memory_order_relaxed);
}

void Sync(Player* bot, char const* why)
{
    if (!Enabled() || !bot)
        return;

    if (!IsRationBot(bot->GetGUID()))
        return;

    ApplyStock(bot, false, why, true, true, true);
}

void TickTopUp(Player* bot)
{
    if (!Enabled() || !bot || !bot->IsAlive() || !bot->IsInWorld())
        return;

    ObjectGuid const guid = bot->GetGUID();
    if (!IsRationBot(guid))
        return;

    uint64_t const nowMs = NowSteadyMs();
    uint64_t& lastMs = g_lastTopUpMs[guid.GetCounter()];
    if (!TopUpCooldownElapsed(lastMs, nowMs))
        return;
    lastMs = nowMs;

    ApplyStock(bot, true, "topup", true, true, true);
}

} // namespace autofood
} // namespace TortoiseBots
