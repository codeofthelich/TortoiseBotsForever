// Standalone test for runtime/GuildOrderHistoryPolicy.h: a finished
// sub-order and a finished enchant order stay in the loaded rows after their
// bots take the next order, and they reach the status/addon list. No core, no
// DB: feeds the policy plain rows.
#include "../runtime/GuildOrderHistoryPolicy.h"

#include <cstdio>
#include <vector>

using namespace TortoiseBots::GuildOrders;

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::printf("FAIL line %d: %s\n", __LINE__, #cond); } } while (0)

static OrderRecord Row(uint32_t botGuidLow, OrderType type, OrderState state,
    uint64_t createdAt, uint64_t updatedAt)
{
    OrderRecord row;
    row.botGuidLow = botGuidLow;
    row.guildId = 77;
    row.type = type;
    row.itemId = type == OrderType::Enchant ? 7418 : 2934;
    row.amount = 4;
    row.state = state;
    row.createdAt = createdAt;
    row.updatedAt = updatedAt;
    return row;
}

static bool HasRow(std::vector<OrderRecord> const& rows, uint32_t botGuidLow, OrderType type,
    OrderState state)
{
    for (OrderRecord const& row : rows)
        if (row.botGuidLow == botGuidLow && row.type == type && row.state == state)
            return true;
    return false;
}

int main()
{
    uint64_t const now = 1000000;
    // The reported run: a finished craft sub-order on one bot, a finished
    // enchant order on another bot, and each of those bots then reused for a
    // newer order. The newest row is the live one; the older finished row is
    // history, not a replacement to drop on load.
    OrderRecord subOrder = Row(18726, OrderType::Craft, OrderState::Mailed, now - 3000, now - 120);
    OrderRecord const enchant = Row(2996, OrderType::Enchant, OrderState::Done, now - 2000, now - 60);
    OrderRecord const root = Row(19500, OrderType::Craft, OrderState::Working, now - 1000, now - 10);
    OrderRecord const subOrderNext = Row(18726, OrderType::Craft, OrderState::Working, now - 200, now - 8);
    OrderRecord const enchanterNext = Row(2996, OrderType::Craft, OrderState::Working, now - 500, now - 5);
    // Old enough to leave the table: the retention pass deletes only this
    // exact key.
    OrderRecord expired = Row(4000, OrderType::Farm, OrderState::Done, now - 200000, now - 200000);

    // A replaced unfinished row is stale: only terminal rows become history.
    OrderRecord staleWorking = Row(6000, OrderType::Farm, OrderState::Working, now - 5000, now - 5000);
    OrderRecord staleWorkingNext = Row(6000, OrderType::Craft, OrderState::Working, now - 100, now - 50);

    // A cancelled refund stub is the bot's live row even though it is
    // terminal: its guild gold is still owed.
    OrderRecord refundStub = Row(7000, OrderType::Farm, OrderState::Cant, now - 10, now - 10);
    refundStub.cancelled = true;
    refundStub.guildGoldHeld = 35;

    subOrder.parentBotGuidLow = root.botGuidLow;
    std::vector<OrderRecord> loaded{ subOrder, enchant, root, subOrderNext, enchanterNext, expired,
        staleWorking, staleWorkingNext, refundStub };
    LoadedOrderRows const split = SplitLoadedOrderRows(loaded, now);

    CHECK(split.active.size() == 5);
    CHECK(split.finished.size() == 2);
    CHECK(split.stale.size() == 2);
    CHECK(HasRow(split.active, root.botGuidLow, OrderType::Craft, OrderState::Working));
    CHECK(HasRow(split.active, subOrderNext.botGuidLow, OrderType::Craft, OrderState::Working));
    CHECK(HasRow(split.active, enchanterNext.botGuidLow, OrderType::Craft, OrderState::Working));
    CHECK(HasRow(split.active, refundStub.botGuidLow, OrderType::Farm, OrderState::Cant));
    CHECK(HasRow(split.finished, subOrder.botGuidLow, OrderType::Craft, OrderState::Mailed));
    CHECK(HasRow(split.finished, enchant.botGuidLow, OrderType::Enchant, OrderState::Done));
    CHECK(HasRow(split.stale, expired.botGuidLow, OrderType::Farm, OrderState::Done));
    CHECK(HasRow(split.stale, staleWorking.botGuidLow, OrderType::Farm, OrderState::Working));

    // The status/addon rows carry both finished rows even though each of
    // their bots has a newer live row in the same guild.
    std::vector<OrderRecord> const listed = ListedOrderRows(split.active, split.finished, now);
    CHECK(listed.size() == 7);
    CHECK(HasRow(listed, subOrder.botGuidLow, OrderType::Craft, OrderState::Mailed));
    CHECK(HasRow(listed, enchant.botGuidLow, OrderType::Enchant, OrderState::Done));
    CHECK(HasRow(listed, root.botGuidLow, OrderType::Craft, OrderState::Working));
    CHECK(HasRow(listed, subOrderNext.botGuidLow, OrderType::Craft, OrderState::Working));
    CHECK(HasRow(listed, enchanterNext.botGuidLow, OrderType::Craft, OrderState::Working));
    // The reused enchanter keeps both its finished enchant row and its live
    // craft row. History comes first so a bot-keyed addon map ends on the live
    // row.
    CHECK(listed[0].botGuidLow == enchant.botGuidLow);
    CHECK(listed[1].botGuidLow == subOrder.botGuidLow);
    CHECK(listed[2].botGuidLow == enchanterNext.botGuidLow);

    // Retention boundary and the exclusions.
    CHECK(RetainsFinishedRow(subOrder));
    CHECK(RetainsFinishedRow(enchant));
    CHECK(!RetainsFinishedRow(refundStub));
    CHECK(!RetainsFinishedRow(staleWorking));
    OrderRecord kept = Row(100, OrderType::Farm, OrderState::Stocked, now - 200000, now - 200000);
    CHECK(!RetainsFinishedRow(kept));
    OrderRecord heldGold = Row(101, OrderType::Farm, OrderState::Done, now - 100, now - 100);
    heldGold.guildGoldHeld = 9;
    CHECK(!FinishedRowExpired(heldGold, now));

    OrderRecord atBoundary = Row(102, OrderType::Farm, OrderState::Done, now - 100, now - kFinishedOrderRetentionSec);
    CHECK(!FinishedRowExpired(atBoundary, now));
    OrderRecord onePast = atBoundary;
    --onePast.updatedAt;
    CHECK(FinishedRowExpired(onePast, now));
    CHECK(!FinishedRowExpired(atBoundary, kFinishedOrderRetentionSec)); // no negative cutoff
    CHECK(FinishedRowExpired(expired, now));

    // ListedOrderRows drops a finished row that passed retention even when a
    // caller hands one in.
    std::vector<OrderRecord> expiredFinished{ expired };
    std::vector<OrderRecord> const listedWithoutExpired =
        ListedOrderRows({ root }, expiredFinished, now);
    CHECK(listedWithoutExpired.size() == 1);
    CHECK(listedWithoutExpired[0].botGuidLow == root.botGuidLow);

    if (failures == 0)
        std::printf("test_guild_order_history_policy ok\n");
    return failures ? 1 : 0;
}
