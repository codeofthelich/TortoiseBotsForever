#include "playerbot/playerbot.h"
#include "RaidConsumableAction.h"
#include "host/TbItemCast.h"
#include "host/TbItemTemplateHelpers.h"
#include "host/TbRaidConsHelpers.h"
#include "playerbot/policy/raid/RaidConsumablePolicy.h"

using namespace ai;

namespace
{
// One refused use's cooldown key: the named prefix plus the item (mode 1) or the category word (mode 2).
std::string RetryKey(ai::raidcons::Category category, uint32 itemId)
{
    if (itemId)
        return std::string(ai::raidcons::kRefusedUseRetryKey) + std::to_string(itemId);
    return std::string(ai::raidcons::kRefusedUseRetryKey) + ai::raidcons::CategoryWord(category);
}

// The bags' copy of an item, skipping a stack offered in an open trade: a cast would consume the stack the trade shows.
Item* BagItemNotInTrade(Player* bot, uint32 itemId)
{
    Item* found = nullptr;
    bot->ForEachItem(ItemSearchLocation::Inventory, [&found, itemId](Item* item)
    {
        if (item->GetEntry() != itemId || item->IsInTrade())
            return ItemSearchCallbackResult::Continue;
        found = item;
        return ItemSearchCallbackResult::Stop;
    });
    return found;
}

// The bag item's first on-use spell, as a player's use sends it (0 when it has none the core can cast).
uint32 BagItemOnUseSpell(Item* item)
{
    if (!item)
        return 0;
    for (ItemEffectEntry const* effect : item->GetTemplate()->Effects)
        if (effect->TriggerType == ITEM_SPELLTRIGGER_ON_USE || effect->TriggerType == ITEM_SPELLTRIGGER_ON_NO_DELAY_USE)
        {
            uint32 const spellId = tbhost::GetItemEffectSpellId(effect);
            if (spellId && sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE))
                return spellId;
        }
    return 0;
}
}

bool RaidConsumableAction::RetryReady(int category, uint32 itemId) const
{
    ai::raidcons::RefusedUseRetry retry;
    retry.readyAt = static_cast<uint32>(context->GetValue<int32>("manual int",
        RetryKey(static_cast<ai::raidcons::Category>(category), itemId))->Get());
    return retry.Ready(WorldTimer::getMSTime());
}

void RaidConsumableAction::RetryRefused(int category, uint32 itemId)
{
    ai::raidcons::RefusedUseRetry retry;
    retry.Refused(WorldTimer::getMSTime());
    context->GetValue<int32>("manual int", RetryKey(static_cast<ai::raidcons::Category>(category), itemId))->Set(
        static_cast<int32>(retry.readyAt));
}

bool RaidConsumableAction::Pick()
{
    selectedItem = 0;
    selectedTarget = nullptr;
    selectedCategory = -1;
    if (!bot || !bot->IsAlive() || bot->IsInCombat() || bot->IsNonMeleeSpellCast(false, false, true))
        return false;

    ai::raidcons::Mode mode = ai::raidcons::Mode::Off;
    if (!ai::raidcons::ModeFromInt(static_cast<int>(TortoiseBots::raidcons::ModeFor(bot)), mode) || mode == ai::raidcons::Mode::Off)
        return false;

    // The host owns the due list (it already refuses the feature off, the wrong map, death, combat and a group without a
    // real player), so the action never restates a rule: a category that is held, or that a held flask or elixir covers,
    // is not on it.
    std::vector<int> const due = tbhost::raidcons::DueCategories(bot);
    if (due.empty())
        return false;
    if (mode == ai::raidcons::Mode::Free)
    {
        // A category whose last free cast the core refused waits on its cooldown; another due category still gets its turn.
        for (int category : due)
            if (RetryReady(category, 0))
                return true;
        return false;
    }
    for (int category : due)
    {
        // On the open-world levelling food path the table foods the bags hold are walked in order, each through the legacy
        // item precheck below: a food the game refuses, or one still on its refusal cooldown, must not hide another the bot
        // carries (#1074).
        std::vector<std::uint32_t> const foods =
            category == static_cast<int>(ai::raidcons::Category::Food) ? tbhost::raidcons::FoodBagItems(bot)
                                                                      : std::vector<std::uint32_t>();
        if (!foods.empty())
        {
            for (std::uint32_t item : foods)
            {
                if (!RetryReady(category, item))
                    continue;
                selectedItem = item;
                selectedTarget = nullptr;
                selectedCategory = category;
                if (UseItemIdAction::isPossible())
                    return true;
                // The precheck refused it (its own cooldown, the level or skill, no on-use spell): hold it like a refused
                // use, so the next pick offers the next food the bags hold.
                RetryRefused(category, item);
            }
            continue;
        }
        // The host also picks the target: a weapon row's item is used ON the main hand (and only when the row fits it), so
        // the cast can never run with no item target while the category stays due.
        ai::raidcons::BagUse const use = tbhost::raidcons::BagUseFor(bot, category);
        if (!use.item || !RetryReady(category, use.item))
            continue;
        selectedItem = use.item;
        selectedTarget = use.target;
        selectedCategory = category;
        return true;
    }
    return false;
}

bool RaidConsumableAction::isPossible()
{
    if (!Pick())
        return false;
    // Mode 1: the legacy item checks still apply (an on-use spell, the bot's level and skill, a cooldown), so an item the
    // core would refuse is never attempted every three seconds. Mode 2 has no item: the host's checked row decides.
    return selectedItem ? UseItemIdAction::isPossible() : true;
}

bool RaidConsumableAction::isUseful()
{
    // Every category the host calls due is one the ticket wants kept up, so a possible use is a wanted one. The legacy
    // item checks that guard ordered use (the skip list, guild-order stock) do not apply to upkeep.
    return Pick();
}

uint32 RaidConsumableAction::GetItemId()
{
    return selectedItem;
}

bool RaidConsumableAction::Execute(Event& event)
{
    if (!Pick())
        return false;

    ai::raidcons::Mode mode = ai::raidcons::Mode::Off;
    if (!ai::raidcons::ModeFromInt(static_cast<int>(TortoiseBots::raidcons::ModeFor(bot)), mode))
        return false;

    if (mode == ai::raidcons::Mode::Free)
    {
        // The first category the host accepts: ApplyFree re-checks the bot's own mode, the state and the due row, and
        // casts only a row of the checked index. A category with no row for this role, level or main hand is refused
        // there without a log line (a weapon slot with no weapon is the usual case).
        for (int category : tbhost::raidcons::DueCategories(bot))
        {
            if (!RetryReady(category, 0))
                continue;
            if (tbhost::raidcons::ApplyFree(bot, category))
                return true;
            RetryRefused(category, 0);
        }
        return false;
    }

    if (!selectedItem)
        return false;
    // The bags' own copy is cast as itself. The generic use path skips owning an item while the bot has the item cheat (the
    // pool's default list), which leaves the core's item cast without an Item* and refuses every ration the bot really
    // carries: mode 1 would never eat or drink (#1074). The item target stays the equipped main hand for a weapon row,
    // exactly as a player's client sends it. A refusal starts the named cooldown, so it is not repeated on the next trigger.
    Item* const bagItem = BagItemNotInTrade(bot, selectedItem);
    uint32 const spellId = BagItemOnUseSpell(bagItem);
    if (bagItem && spellId)
    {
        ItemTemplate const* const proto = bagItem->GetTemplate();
        // The shared item-use path's food and drink classifier: the core's own effect categories (food 11, drink 59), which
        // is what makes the cast stop the bot's movement for the meal.
        uint32 const effectCategory = tbhost::GetItemEffectCategory(tbhost::GetItemEffectBySlot(proto, 0));
        bool const foodOrDrink = proto->GetClass() == ITEM_CLASS_CONSUMABLE &&
            (effectCategory == 11 || effectCategory == 59);
        tbhost::itemcast::ItemSpellUse const use = tbhost::itemcast::CastItemSpell(ai, bot, spellId, selectedItem, 0,
            bagItem, nullptr, nullptr, selectedTarget, foodOrDrink);
        if (use.cast)
        {
            // The open-world levelling path starts its missing-boost wait here: the host holds the food when the boost
            // has not come 30 s after the meal (#1074 follow-up).
            if (selectedCategory == static_cast<int>(ai::raidcons::Category::Food) &&
                TortoiseBots::raidcons::OpenWorldLevellingFood(bot, ai::raidcons::Category::Food))
                TortoiseBots::raidcons::NoteLevellingMeal(bot);
            // The pause the ordinary item use applies: a moving bot must not walk off with the meal still in its mouth.
            SetDuration(use.castDuration);
            return true;
        }
    }
    RetryRefused(selectedCategory, selectedItem);
    return false;
}
