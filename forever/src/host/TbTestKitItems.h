// The item instances `.tb additem` creates, as the GUID low parts the test bench records at grant time: its teardown then removes exactly
// those instances and never one it did not create. This header holds no command and no reply: it is compiled in both builds, and the
// `.tb` row in TbScripts.cpp calls in.
#pragma once

#include "Item.h"
#include "Player.h"

#include <algorithm>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace h3
{
namespace items
{
// The GUID low parts of the instances of `entry` the character holds now: the equipment slots first, then the backpack and the worn bags,
// then the reagent bag (ForEachItem order), the same stores `Player::GetItemCount(entry, false)` counts.
inline std::vector<uint64> HeldInstances(Player const* player, uint32 entry)
{
    std::vector<uint64> counters;
    player->ForEachItem(ItemSearchLocation::Equipment | ItemSearchLocation::Inventory | ItemSearchLocation::ReagentBank,
        [entry, &counters](Item* item)
        {
            if (item->GetEntry() == entry)
                counters.push_back(item->GetGUID().GetCounter());
            return ItemSearchCallbackResult::Continue;
        });
    return counters;
}

// `Player::StoreNewItemInBestSlots` (Player.cpp:589: equip one by one, then the rest into the bags), answering the instances it created:
// a low part held after the call that the character did not hold before. A stack the store merged into was not created (the core keeps
// the old instance and its GUID), so it is not named. `stored` is false when bags refused the rest; any piece equipped first is still named.
inline std::vector<uint64> Grant(Player* player, uint32 entry, uint32 amount, ItemContext context, bool& stored)
{
    std::vector<uint64> const before = HeldInstances(player, entry);
    stored = player->StoreNewItemInBestSlots(entry, amount, context);
    std::vector<uint64> created;
    for (uint64 counter : HeldInstances(player, entry))
        if (std::find(before.begin(), before.end(), counter) == before.end())
            created.push_back(counter);
    return created;
}

// The reply's `created=` value: the low parts in order, `;` between them, and the empty value when the grant created no instance.
inline std::string CreatedValue(std::vector<uint64> const& created)
{
    std::string value;
    for (uint64 counter : created)
    {
        if (!value.empty())
            value += ';';
        value += std::to_string(counter);
    }
    return value;
}
}
}
}
