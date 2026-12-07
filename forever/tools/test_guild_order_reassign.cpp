// Behavioural checks of forever/src/host/TbHostGuildOrderReassign.cpp against
// forever/tools/guild_order_reassign_fakes: the fake store keeps the real
// move's replacement accounting (a replaced row holding guild gold needs the
// refund ledger), the single-transaction write (destination plus source stub
// or removal), and the lost read-back a reload follows.
// Build & run from repo root:
//   g++ -std=c++17 -O1 -Wall -Wextra -I forever/tools/guild_order_reassign_fakes
//       -I forever/src -I . forever/tools/test_guild_order_reassign.cpp
//       forever/src/host/TbHostGuildOrderReassign.cpp -o /tmp/test_guild_order_reassign
//   /tmp/test_guild_order_reassign

#include "ObjectAccessor.h"
#include "Player.h"
#include "host/TbHostGuildOrderAccess.h"
#include "host/TbHostGuildOrderReassign.h"
#include "host/TbHostGuildOrders.h"
#include "host/TbHostGuildOrderSupplyPure.h"

#include <cstdio>
#include <optional>
#include <unordered_map>

namespace
{
using namespace TortoiseBots::GuildOrders;

int g_failures = 0;
#define CHECK(cond)                                                                 \
    do                                                                              \
    {                                                                               \
        if (!(cond))                                                                \
        {                                                                           \
            ++g_failures;                                                           \
            std::printf("FAIL: %s (line %d)\n", #cond, __LINE__);                   \
        }                                                                           \
    } while (0)

struct FakeStore
{
    std::unordered_map<uint32_t, OrderRecord> orders;
    std::unordered_map<uint32_t, bool> working;
    std::unordered_map<uint64_t, uint32_t> refunds; // (bot << 32) | guild -> gold_owed
    std::unordered_map<uint64_t, uint32_t> bags;    // (bot << 32) | item -> carried count
    bool refundAvailable = true;
    uint32_t failNextGive = 0;   // GiveOrder (a child link) refuses
    uint32_t failNextMove = 0;   // the move refuses before writing anything
    uint32_t loseNextMove = 0;   // the move lands but its read-back is lost
    int gives = 0;
    int moves = 0;
    int deletes = 0;
    int forgets = 0;

    void Reset()
    {
        orders.clear();
        working.clear();
        refunds.clear();
        bags.clear();
        refundAvailable = true;
        failNextGive = 0;
        failNextMove = 0;
        loseNextMove = 0;
        gives = moves = deletes = forgets = 0;
    }
};

FakeStore& Store()
{
    static FakeStore s;
    return s;
}

uint64_t RefundKey(uint32_t botGuidLow, uint32_t guildId)
{
    return (uint64_t(botGuidLow) << 32) | guildId;
}

std::unordered_map<uint32_t, Player*>& Players()
{
    static std::unordered_map<uint32_t, Player*> players;
    return players;
}
} // namespace

namespace ObjectAccessor
{
Player* FindPlayer(ObjectGuid const& guid)
{
    auto const it = Players().find(guid.GetCounter());
    return it != Players().end() ? it->second : nullptr;
}
} // namespace ObjectAccessor

namespace tbhost
{
namespace guild_order_access
{
bool TakesGuildOrders(uint32_t guidLow)
{
    return guidLow == 200;
}
} // namespace guild_order_access

namespace guild_orders
{

std::optional<OrderRecord> FindOrder(uint32_t botGuidLow)
{
    auto const it = Store().orders.find(botGuidLow);
    if (it == Store().orders.end())
        return std::nullopt;
    return it->second;
}

uint32_t BotBagItemCount(Player* bot, uint32_t itemId)
{
    if (!bot || !itemId)
        return 0;
    uint64_t const key = (uint64_t(bot->GetGUID().GetCounter()) << 32) | itemId;
    auto const it = Store().bags.find(key);
    return it != Store().bags.end() ? it->second : 0;
}

bool WriteOrder(OrderRecord record)
{
    auto const it = Store().orders.find(record.botGuidLow);
    if (it != Store().orders.end())
    {
        OrderRecord const& existing = it->second;
        bool const replacing = guild_order_supply::IsOrderReplacement(
            existing.createdAt, existing.itemId, uint8_t(existing.type), existing.guildId, existing.cancelled,
            record.createdAt, record.itemId, uint8_t(record.type), record.guildId, record.cancelled);
        // The real store parks the replaced row's unspent gold in the refund
        // ledger, and refuses the write when that table is missing.
        if (replacing && existing.guildGoldHeld > 0)
        {
            if (!Store().refundAvailable)
                return false;
            Store().refunds[RefundKey(record.botGuidLow, existing.guildId)] += existing.guildGoldHeld;
        }
    }
    Store().orders[record.botGuidLow] = record;
    return true;
}

bool GiveOrder(OrderRecord record)
{
    ++Store().gives;
    if (Store().failNextGive == record.botGuidLow)
    {
        Store().failNextGive = 0;
        return false;
    }
    return WriteOrder(record);
}

MoveRowResult MoveOrderRow(OrderRecord destination, std::optional<OrderRecord> const& sourceStub,
    uint32_t sourceBotGuidLow, uint64_t sourceCreatedAt,
    std::vector<OrderRecord> const& children)
{
    (void)sourceCreatedAt;
    ++Store().moves;
    if (Store().failNextMove == destination.botGuidLow)
    {
        Store().failNextMove = 0;
        return MoveRowResult::Refused;
    }
    // The real store writes the destination, the children that follow it and
    // the refund carry (a replaced target row's unspent gold) in one
    // transaction with the source's stub or its removal; the fake keeps the
    // same replacement accounting.
    if (!WriteOrder(destination))
        return MoveRowResult::Refused;
    for (OrderRecord const& child : children)
        if (!WriteOrder(child))
            return MoveRowResult::Refused;
    if (sourceStub)
    {
        if (!WriteOrder(*sourceStub))
            return MoveRowResult::Refused;
    }
    else
    {
        ++Store().deletes;
        Store().orders.erase(sourceBotGuidLow);
    }
    // A lost read-back: every row landed, but the store cannot confirm them.
    if (Store().loseNextMove == destination.botGuidLow)
    {
        Store().loseNextMove = 0;
        return MoveRowResult::Unresolved;
    }
    return MoveRowResult::Moved;
}

void ForgetUnconfirmedMove(uint32_t destinationBotGuidLow, uint32_t sourceBotGuidLow,
    std::vector<OrderRecord> const& children)
{
    ++Store().forgets;
    Store().orders.erase(destinationBotGuidLow);
    Store().orders.erase(sourceBotGuidLow);
    for (OrderRecord const& child : children)
        Store().orders.erase(child.botGuidLow);
    // The real store re-reads the ledger; the fake has no table behind it, so
    // an unreadable ledger leaves it empty, which is the safe direction.
    Store().refunds.clear();
}

std::vector<OrderRecord> ListOrdersForGuild(uint32_t guildId)
{
    std::vector<OrderRecord> out;
    for (auto const& [_, rec] : Store().orders)
    {
        if (rec.guildId == guildId && !rec.cancelled)
            out.push_back(rec);
    }
    return out;
}

bool IsOrderWorking(uint32_t botGuidLow)
{
    auto const it = Store().working.find(botGuidLow);
    return it != Store().working.end() && it->second;
}

void SetOrderWorking(uint32_t botGuidLow, bool working)
{
    Store().working[botGuidLow] = working;
}

bool OrderRefundStoreAvailable()
{
    return Store().refundAvailable;
}

} // namespace guild_orders
} // namespace tbhost

namespace
{
using namespace tbhost::guild_orders;

OrderRecord SourceOrder()
{
    OrderRecord rec;
    rec.botGuidLow = 100;
    rec.guildId = 7;
    rec.giverGuidLow = 9;
    rec.rootGiverGuidLow = 9;
    rec.type = OrderType::Farm;
    rec.itemId = 1;
    rec.amount = 5;
    rec.hours = 1;
    rec.state = OrderState::Working;
    rec.reason = OrderReason::None;
    rec.createdAt = 111;
    rec.updatedAt = 112;
    return rec;
}

void SetupTarget()
{
    static Player target;
    target.guid = ObjectGuid::Create<HighGuid::Player>(200);
    target.guildId = 7;
    Players()[200] = &target;
}

void SetupSource()
{
    static Player source;
    source.guid = ObjectGuid::Create<HighGuid::Player>(100);
    source.guildId = 7;
    Players()[100] = &source;
}

void SetBags(uint32_t botGuidLow, uint32_t itemId, uint32_t count)
{
    Store().bags[(uint64_t(botGuidLow) << 32) | itemId] = count;
}

// A successful move parks the source's held gold as a refund stub and gives the
// target the order without the held gold.
void TestSuccessKeepsHeldGoldWithTheSource()
{
    Store().Reset();
    SetupTarget();
    OrderRecord source = SourceOrder();
    source.guildGoldHeld = 500;
    source.guildGoldWithdrawn = 800;
    Store().orders[100] = source;

    std::string code, detail;
    CHECK(ReassignOrder(100, 200, code, detail));
    CHECK(Store().refunds.empty());
    CHECK(Store().orders.count(100) == 1);
    if (Store().orders.count(100))
    {
        OrderRecord const& stub = Store().orders[100];
        CHECK(stub.cancelled);
        CHECK(stub.guildGoldHeld == 500);
    }
    CHECK(Store().orders.count(200) == 1);
    if (Store().orders.count(200))
    {
        OrderRecord const& moved = Store().orders[200];
        CHECK(moved.guildGoldHeld == 0);
        CHECK(moved.guildGoldWithdrawn == 300);
        CHECK(!moved.cancelled);
    }
}

// A move that never landed leaves both rows alone: the source keeps its held
// gold and the target's own earlier order row is not taken with it.
void TestRefusedMoveLeavesBothRowsAlone()
{
    Store().Reset();
    SetupTarget();
    OrderRecord targetOld = SourceOrder();
    targetOld.botGuidLow = 200;
    targetOld.itemId = 7;
    targetOld.createdAt = 900;
    targetOld.state = OrderState::Done;
    targetOld.delivered = 5;
    Store().orders[200] = targetOld;
    OrderRecord source = SourceOrder();
    source.guildGoldHeld = 500;
    source.guildGoldWithdrawn = 800;
    Store().orders[100] = source;
    Store().failNextMove = 200;

    std::string code, detail;
    CHECK(!ReassignOrder(100, 200, code, detail));
    CHECK(code == "store-write-failed");
    CHECK(Store().moves == 1);
    CHECK(Store().deletes == 0);
    CHECK(Store().refunds.empty());
    CHECK(Store().orders.count(200) == 1);
    if (Store().orders.count(200))
    {
        OrderRecord const& kept = Store().orders[200];
        CHECK(kept.itemId == 7);
        CHECK(kept.createdAt == 900);
        CHECK(kept.state == OrderState::Done);
    }
    CHECK(Store().orders.count(100) == 1);
    if (Store().orders.count(100))
    {
        OrderRecord const& kept = Store().orders[100];
        CHECK(!kept.cancelled);
        CHECK(kept.guildGoldHeld == 500);
        CHECK(kept.guildGoldWithdrawn == 800);
        CHECK(kept.state == OrderState::Working);
        CHECK(kept.itemId == 1);
        CHECK(kept.createdAt == 111);
    }
}

// A grandchild's parent link moves with the order in the same write, and a
// refused move leaves the link alone.
void TestChildLinksMoveWithTheOrder()
{
    Store().Reset();
    SetupTarget();
    Store().orders[100] = SourceOrder();
    OrderRecord child = SourceOrder();
    child.botGuidLow = 300;
    child.itemId = 2;
    child.createdAt = 555;
    child.parentBotGuidLow = 100;
    Store().orders[300] = child;

    std::string code, detail;
    CHECK(ReassignOrder(100, 200, code, detail));
    CHECK(Store().moves == 1);
    CHECK(Store().orders.count(300) == 1);
    if (Store().orders.count(300))
        CHECK(Store().orders[300].parentBotGuidLow == 200);

    Store().Reset();
    SetupTarget();
    Store().orders[100] = SourceOrder();
    Store().orders[300] = child;   // still points at 100 in this reset
    Store().failNextMove = 200;
    CHECK(!ReassignOrder(100, 200, code, detail));
    CHECK(Store().orders.count(300) == 1);
    if (Store().orders.count(300))
        CHECK(Store().orders[300].parentBotGuidLow == 100);
}

// A move without held gold removes the source row in the same write.
void TestMoveWithoutHeldGoldRemovesTheSource()
{
    Store().Reset();
    SetupTarget();
    OrderRecord source = SourceOrder();
    source.guildGoldWithdrawn = 300;
    Store().orders[100] = source;

    std::string code, detail;
    CHECK(ReassignOrder(100, 200, code, detail));
    CHECK(Store().moves == 1);
    CHECK(Store().deletes == 1);
    CHECK(Store().refunds.empty());
    CHECK(Store().orders.count(100) == 0);
    CHECK(Store().orders.count(200) == 1);
    if (Store().orders.count(200))
    {
        OrderRecord const& moved = Store().orders[200];
        CHECK(moved.botGuidLow == 200);
        CHECK(moved.itemId == 1);
        CHECK(moved.guildGoldHeld == 0);
        CHECK(moved.guildGoldWithdrawn == 300);
    }
}

// The rows may have landed but the store could not confirm them: every row the
// move touched is dropped and the ledger is re-read. The next load is the only
// authority on which of the two layouts the table holds.
void TestUnconfirmedMoveDropsTheRowsItTouched()
{
    Store().Reset();
    SetupTarget();
    OrderRecord source = SourceOrder();
    Store().orders[100] = source;
    Store().loseNextMove = 200;

    std::string code, detail;
    CHECK(!ReassignOrder(100, 200, code, detail));
    CHECK(code == "store-write-failed");
    CHECK(Store().deletes == 1);
    CHECK(Store().forgets == 1);
    CHECK(Store().orders.count(200) == 0);
    CHECK(Store().orders.count(100) == 0);
    CHECK(Store().refunds.empty());
}

// The same with held gold on both bots. The table now holds a source stub and
// a carried target debt; memory keeps neither, so nothing pays the source's
// held gold in this session and pays the carried stub again after a restart.
void TestUnconfirmedMoveWithHeldGoldLeavesNoStaleStubPayable()
{
    Store().Reset();
    SetupTarget();
    OrderRecord targetOld = SourceOrder();
    targetOld.botGuidLow = 200;
    targetOld.cancelled = true;
    targetOld.guildGoldHeld = 250;
    Store().orders[200] = targetOld;
    OrderRecord source = SourceOrder();
    source.guildGoldHeld = 500;
    source.guildGoldWithdrawn = 800;
    Store().orders[100] = source;
    Store().loseNextMove = 200;

    std::string code, detail;
    CHECK(!ReassignOrder(100, 200, code, detail));
    CHECK(code == "store-write-failed");
    CHECK(Store().forgets == 1);
    CHECK(Store().orders.count(100) == 0);
    CHECK(Store().orders.count(200) == 0);
    CHECK(Store().refunds.empty());
}

// A target row holding unspent gold loses it to the refund ledger in the same
// write that moves the order there.
void TestTargetDebtMovesIntoTheLedgerOnce()
{
    Store().Reset();
    SetupTarget();
    OrderRecord targetOld = SourceOrder();
    targetOld.botGuidLow = 200;
    targetOld.cancelled = true;
    targetOld.guildGoldHeld = 250;
    Store().orders[200] = targetOld;
    Store().orders[100] = SourceOrder();

    std::string code, detail;
    CHECK(ReassignOrder(100, 200, code, detail));
    CHECK(Store().refunds.size() == 1);
    CHECK(Store().refunds[RefundKey(200, 7)] == 250);
    CHECK(Store().orders.count(200) == 1);
    if (Store().orders.count(200))
    {
        OrderRecord const& moved = Store().orders[200];
        CHECK(moved.guildGoldHeld == 0);
        CHECK(!moved.cancelled);
    }
}

// A source row holding guild gold with no refund ledger behind it is left alone
// before the move: no stub, no moved row, no loss.
void TestMissingRefundSchemaWritesNothing()
{
    Store().Reset();
    SetupTarget();
    OrderRecord source = SourceOrder();
    source.guildGoldHeld = 500;
    source.guildGoldWithdrawn = 800;
    Store().orders[100] = source;
    Store().refundAvailable = false;

    std::string code, detail;
    CHECK(!ReassignOrder(100, 200, code, detail));
    CHECK(code == "store-write-failed");
    CHECK(Store().moves == 0);
    CHECK(Store().deletes == 0);
    CHECK(Store().orders.count(200) == 0);
    CHECK(Store().orders.count(100) == 1);
    if (Store().orders.count(100))
    {
        OrderRecord const& kept = Store().orders[100];
        CHECK(!kept.cancelled);
        CHECK(kept.guildGoldHeld == 500);
        CHECK(kept.guildGoldWithdrawn == 800);
    }
}

// The stock the old bot already made travels on its own delivery row: the row
// moves with that stock counted as supplied, the new bot does not make a
// second copy, and the old bot hands the first one to the giver.
void TestHeldStockMovesAsADeliveryStub()
{
    Store().Reset();
    SetupSource();
    SetupTarget();
    OrderRecord source = SourceOrder();
    source.itemId = 2996;
    source.amount = 3;
    source.delivered = 1;
    Store().orders[100] = source;
    SetBags(100, 2996, 1);

    std::string code, detail;
    CHECK(ReassignOrder(100, 200, code, detail));
    CHECK(Store().moves == 1);
    CHECK(Store().deletes == 0);
    CHECK(Store().orders.count(200) == 1);
    if (Store().orders.count(200))
    {
        OrderRecord const& moved = Store().orders[200];
        CHECK(moved.itemId == 2996);
        CHECK(moved.delivered == 2);   // the 1 handed over before + the 1 carried
        CHECK(moved.amount == 3);
        CHECK(!moved.cancelled);
        CHECK(moved.state == OrderState::Working);
    }
    CHECK(Store().orders.count(100) == 1);
    if (Store().orders.count(100))
    {
        OrderRecord const& stub = Store().orders[100];
        CHECK(!stub.cancelled);
        CHECK(stub.state == OrderState::Delivering);
        CHECK(stub.itemId == 2996);
        CHECK(stub.amount == 2);       // the 1 handed over before + the carried 1
        CHECK(stub.delivered == 1);
        CHECK(stub.giverGuidLow == 9);
        CHECK(stub.supplyStep == SupplyStep::Deliver);
    }
    CHECK(IsOrderWorking(100));        // the delivery stub keeps the old bot working
}

// A child's stock still goes to its parent: the stub keeps the parent link,
// so the branch keeps counting the item as covered while it travels.
void TestFullyHeldChildKeepsItsParentLinkOnTheStub()
{
    Store().Reset();
    SetupSource();
    SetupTarget();
    OrderRecord source = SourceOrder();
    source.type = OrderType::Craft;
    source.itemId = 2996;
    source.amount = 3;
    source.giverGuidLow = 300;
    source.parentBotGuidLow = 300;
    Store().orders[100] = source;
    SetBags(100, 2996, 3);

    std::string code, detail;
    CHECK(ReassignOrder(100, 200, code, detail));
    CHECK(Store().orders.count(200) == 1);
    if (Store().orders.count(200))
    {
        OrderRecord const& moved = Store().orders[200];
        CHECK(moved.delivered == 3);   // nothing left to make
        CHECK(moved.amount == 3);
        CHECK(moved.parentBotGuidLow == 300);
    }
    CHECK(Store().orders.count(100) == 1);
    if (Store().orders.count(100))
    {
        OrderRecord const& stub = Store().orders[100];
        CHECK(!stub.cancelled);
        CHECK(stub.state == OrderState::Delivering);
        CHECK(stub.amount == 3);
        CHECK(stub.delivered == 0);
        CHECK(stub.parentBotGuidLow == 300);
        CHECK(stub.giverGuidLow == 300);
    }
}

// Stock past the order's quota is not part of the move: only what the order
// still misses is handed over, the rest stays the old bot's.
void TestSurplusStockStaysWithTheOldBot()
{
    Store().Reset();
    SetupSource();
    SetupTarget();
    OrderRecord source = SourceOrder();
    source.itemId = 2996;
    source.amount = 2;
    Store().orders[100] = source;
    SetBags(100, 2996, 5);

    std::string code, detail;
    CHECK(ReassignOrder(100, 200, code, detail));
    CHECK(Store().orders.count(200) == 1);
    if (Store().orders.count(200))
        CHECK(Store().orders[200].delivered == 2);
    CHECK(Store().orders.count(100) == 1);
    if (Store().orders.count(100))
        CHECK(Store().orders[100].amount == 2);   // the quota, not the surplus
}

} // namespace

int main()
{
    TestSuccessKeepsHeldGoldWithTheSource();
    TestRefusedMoveLeavesBothRowsAlone();
    TestChildLinksMoveWithTheOrder();
    TestMoveWithoutHeldGoldRemovesTheSource();
    TestUnconfirmedMoveDropsTheRowsItTouched();
    TestUnconfirmedMoveWithHeldGoldLeavesNoStaleStubPayable();
    TestTargetDebtMovesIntoTheLedgerOnce();
    TestMissingRefundSchemaWritesNothing();
    TestHeldStockMovesAsADeliveryStub();
    TestFullyHeldChildKeepsItsParentLinkOnTheStub();
    TestSurplusStockStaysWithTheOldBot();

    if (g_failures == 0)
        std::printf("PASS: test_guild_order_reassign\n");
    else
        std::printf("FAIL: test_guild_order_reassign (%d failed)\n", g_failures);
    return g_failures ? 1 : 0;
}
