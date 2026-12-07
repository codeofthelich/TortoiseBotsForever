#pragma once

// Finished guild-order rows stay in the table as history for a while after
// the bot takes its next order, so a finished sub-order or enchant order is
// still on the status list and the dashboard instead of vanishing with the
// row its bot reused. Header-only and free of core/database types on purpose:
// exercised standalone in tools/test_guild_order_history_policy.cpp. The
// store applies the split under its lock and writes the exact row keys this
// header decides are stale.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <utility>
#include <vector>

#include "GuildOrderContract.h"

namespace TortoiseBots
{
namespace GuildOrders
{

// How long a finished row stays visible after its last write. The dashboard
// keeps its step history for the same day; a longer window would grow the
// table without a player-visible use.
inline constexpr uint64_t kFinishedOrderRetentionSec = 24 * 60 * 60;

// A finished row worth keeping: terminal (a stocked keep watch still runs),
// not a cancelled refund stub, and carrying no guild gold the refund pass
// must still pay. Row writes set cancelled on a terminal row that holds gold.
inline bool RetainsFinishedRow(OrderRecord const& row)
{
    return !row.cancelled && row.guildGoldHeld == 0 && IsTerminal(row.state);
}

inline bool FinishedRowExpired(OrderRecord const& row, uint64_t nowSec)
{
    return RetainsFinishedRow(row) && nowSec > kFinishedOrderRetentionSec &&
        row.updatedAt < nowSec - kFinishedOrderRetentionSec;
}

// The loaded rows split by bot: the newest row of each bot is its live row;
// older retained terminal rows are history; everything else is stale and is
// deleted by its exact `(bot_guid, created_at)` key. The input is taken by
// value because the split sorts it.
struct LoadedOrderRows
{
    std::vector<OrderRecord> active;
    std::vector<OrderRecord> finished;
    std::vector<OrderRecord> stale;
};

inline LoadedOrderRows SplitLoadedOrderRows(std::vector<OrderRecord> rows, uint64_t nowSec)
{
    std::sort(rows.begin(), rows.end(), [](OrderRecord const& left, OrderRecord const& right)
    {
        if (left.botGuidLow != right.botGuidLow)
            return left.botGuidLow < right.botGuidLow;
        if (left.createdAt != right.createdAt)
            return left.createdAt < right.createdAt;
        return left.updatedAt < right.updatedAt;
    });

    LoadedOrderRows split;
    for (size_t first = 0; first < rows.size();)
    {
        size_t const next = first + 1;
        size_t end = next;
        while (end < rows.size() && rows[end].botGuidLow == rows[first].botGuidLow)
            ++end;
        for (size_t i = first; i + 1 < end; ++i)
        {
            if (RetainsFinishedRow(rows[i]) && !FinishedRowExpired(rows[i], nowSec))
                split.finished.push_back(std::move(rows[i]));
            else
                split.stale.push_back(std::move(rows[i]));
        }
        OrderRecord& newest = rows[end - 1];
        if (FinishedRowExpired(newest, nowSec))
            split.stale.push_back(std::move(newest));
        else
            split.active.push_back(std::move(newest));
        first = end;
    }
    return split;
}

// The status and addon rows: retained finished rows first, then the live
// rows. The addon keys its order table by bot, so a bot that took a next
// order keeps its live row as the last write for that bot; a finished row of
// a bot that was not reused still has no live row to hide it. A caller that
// wants the players' tree order sorts the live rows itself.
inline std::vector<OrderRecord> ListedOrderRows(std::vector<OrderRecord> active,
    std::vector<OrderRecord> finished, uint64_t nowSec)
{
    finished.erase(std::remove_if(finished.begin(), finished.end(),
        [nowSec](OrderRecord const& row) { return FinishedRowExpired(row, nowSec); }), finished.end());
    std::stable_sort(finished.begin(), finished.end(), [](OrderRecord const& left, OrderRecord const& right)
    {
        if (left.updatedAt != right.updatedAt)
            return left.updatedAt > right.updatedAt;
        if (left.botGuidLow != right.botGuidLow)
            return left.botGuidLow < right.botGuidLow;
        return left.createdAt < right.createdAt;
    });

    std::vector<OrderRecord> listed;
    listed.reserve(finished.size() + active.size());
    std::move(finished.begin(), finished.end(), std::back_inserter(listed));
    std::move(active.begin(), active.end(), std::back_inserter(listed));
    return listed;
}

} // namespace GuildOrders
} // namespace TortoiseBots
