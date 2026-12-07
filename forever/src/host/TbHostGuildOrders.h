#pragma once

#include "runtime/GuildOrderContract.h"
#include "runtime/GuildOrderRelistPolicy.h"
#include "ObjectGuid.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class Player;

namespace tbhost
{
namespace guild_orders
{

// Guarded characters-DB store for tortoise_bots_guild_order.
void LoadOrders();
// The order's own bag count: backpack and carried bags, never worn bags.
uint32_t BotBagItemCount(Player* bot, uint32_t itemId);
bool IsOrderStoreAvailable();
std::optional<TortoiseBots::GuildOrders::OrderRecord> FindOrder(uint32_t botGuidLow);
// Records a farm zone the death rule moved the leg out of (memory only).
// False when the remembered history is full.
bool FarmStoreNoteDeathZone(uint32_t botGuidLow, uint32_t farmItemId, uint32_t zoneId);
// A give was refused before it created a row: drop the bot's stale terminal
// row (last round's cant/done) so the addon does not show it against the
// refusal. Never drops a refund stub, a stocked keep watch or a live row.
bool ForgetFinishedOrder(uint32_t botGuidLow);
// A finished or cancelled order stays in the store until the giver collects it; only an open one keeps the bot busy.
bool HasOpenOrder(uint32_t botGuidLow);
// An order leg currently drives the bot: the work (farm/buy/craft) or the
// delivery walk. Free-will errands must stand down while one does, or they
// take its travel target and pause the engine that should walk and fight.
bool OrderLegDrivesBot(uint32_t botGuidLow);
// A bot working or watching a row that is not terminal: an open order, or a stocked keep order still watching the bank. The pool
// keeps such a bot online instead of ending its session or trimming it for a target cut.
bool OrderKeepsBotOnline(uint32_t botGuidLow);
// The bags filled up before the amount was reached: the next tick hands in
// what the bot carries instead of waiting for the order to reach its amount.
void NoteBagsFull(uint32_t botGuidLow);
std::vector<TortoiseBots::GuildOrders::OrderRecord> ListOrdersForGuild(uint32_t guildId);
bool GiveOrder(TortoiseBots::GuildOrders::OrderRecord record);
// Records one material the player must bring: merged by item id with the
// larger count winning, written only when the list changed. A working row
// drops its failed supply leg so the next tick re-plans around the item.
// A reassignment as one write: the destination row (and the refund carry a
// replaced target row needs), the children that follow it and the source's
// refund stub (or its removal) land in one transaction, and memory follows the
// rows only after they are read back as sent. A row the database cannot answer
// for is indeterminate, not "gone": the store reconciles the rows the move
// touched and answers from that second read.
enum class MoveRowResult : uint8_t
{
    Moved,      // the rows landed and read back as sent
    Refused,    // nothing was written (schema, input, refund ledger missing)
    Unresolved, // the write may have landed but the rows cannot be confirmed
};
MoveRowResult MoveOrderRow(TortoiseBots::GuildOrders::OrderRecord destination,
    std::optional<TortoiseBots::GuildOrders::OrderRecord> const& sourceStub,
    uint32_t sourceBotGuidLow, uint64_t sourceCreatedAt,
    std::vector<TortoiseBots::GuildOrders::OrderRecord> const& children);
// An unresolved move may have left the source stub and the destination row in
// the table while memory still holds either bot's older row; a stale row pays
// its held guild gold again after a restart pays the stub. Drop every row the
// move touched and re-read the refund ledger, so nothing unconfirmed stays
// payable.
void ForgetUnconfirmedMove(uint32_t destinationBotGuidLow, uint32_t sourceBotGuidLow,
    std::vector<TortoiseBots::GuildOrders::OrderRecord> const& children);
// `outDeliveryKept` (optional) tells a caller that the row was already
// carrying its quota: the cancel detached it into a final delivery instead of
// removing it, so the stock still reaches the guild.
bool CancelOrder(uint32_t botGuidLow, bool* outDeliveryKept = nullptr);
// True when the guild withdraw-gold right marks a giver: the right is read
// when an order is created and stored on the row.
bool GiverMayDrawGuildGold(uint32_t guildId, uint32_t giverGuidLow);
// True when the characters database carries the refund ledger: a move that
// may need it asks before writing its first row.
bool OrderRefundStoreAvailable();
// Guild gold the order drew from the bank for an auction visit, still in the
// bot's purse: the refund pass returns whatever a purchase did not consume.
// Returns false when the row could not record the debt: the copper is then put
// back at `bankerGuid`, or parked in the refund ledger when that deposit fails,
// so the guild never loses a withdrawal that no row accounts for.
bool NoteGuildGoldWithdrawn(uint32_t botGuidLow, Player* bot, ObjectGuid const& bankerGuid, uint32_t copper);
// Park `copper` of guild gold the bot holds but no order row can carry: the
// refund pass repays it at the next banker visit. False when the ledger itself
// cannot be written.
bool ParkGuildGoldRefund(uint32_t botGuidLow, uint32_t guildId, uint32_t copper);
// Keep a freshly withdrawn guild-gold purse out of the refund pass until the
// auction purchase it funds runs or is released.
void ReserveGuildGoldForPurchase(uint32_t botGuidLow);
// One purchase the order paid for, read from the bot's purse: guild gold in
// hand pays first, the rest is the bot's own gold, and the whole price counts
// against the order's cap.
void RecordOrderPurchase(uint32_t botGuidLow, uint32_t copper);
// True when the bot's current order row may refund its held guild gold now
// (cancelled stubs, finished orders, or active orders without a pending auction
// purchase reservation).
bool CanRefundOrderHeldGold(uint32_t botGuidLow);
// Unspent guild gold owed by `botGuidLow` to `guildId` in the durable refund
// ledger (preserved when an earlier order or stub was replaced).
uint32_t PendingGuildGoldRefund(uint32_t botGuidLow, uint32_t guildId);
// Record `moved` copper repaid against the bot's durable refund ledger debt
// for `guildId`. Returns false if the store update could not be persisted.
bool RecordGuildGoldRefunded(uint32_t botGuidLow, uint32_t guildId, uint32_t moved);
// A spawned shop sells the item for gold without a stock limit and no spawn
// sells it in limited stock: a farm order has nothing to farm and is refused
// up front.
bool IsUnlimitedShopItem(uint32_t itemId);

// Relist ledger, next to the order rows: one row per surplus stack the order
// posted on the auction house. A sale or an expired listing comes back by
// mail, often after the order is gone, and its value belongs to the guild
// until the bank trip pays it back. The table is read once at world start;
// the mail read and the bank drain only touch memory.
// A relist was posted: the statement is issued before the row is kept in
// memory, so a restart re-reads what was posted. False when the table is
// missing or lacks a column (the posting itself stands, untracked).
bool NoteRelistPosted(uint32_t botGuidLow, uint32_t guildId, uint32_t itemId, uint32_t count,
    uint32_t unitPrice, uint32_t bid, uint32_t buyout, uint32_t deposit, uint32_t durationSec);
// The bot's ledger rows, oldest first. Any thread (the mail read and the
// maintenance pass ask every bot).
std::vector<TortoiseBots::GuildOrders::RelistLedgerEntry> RelistEntries(uint32_t botGuidLow);
// A matched mail is about to be taken: the row names the mail and the value
// it promises. False when the row is gone or the ledger table is unavailable,
// so the mail is not taken.
bool NoteRelistClaimed(uint32_t botGuidLow, uint32_t seq, uint32_t mailId, uint32_t gold,
    uint32_t items);
// A claimed mail was collected: the value is in the bot's hands. False when
// the row is gone or the ledger table is unavailable; it then stays claimed.
bool NoteRelistReceived(uint32_t botGuidLow, uint32_t seq, uint32_t gold, uint32_t items);
// The rows a bank trip has to pay out, oldest first.
std::vector<TortoiseBots::GuildOrders::RelistLedgerEntry> RelistDeposits(uint32_t botGuidLow);
// One ledger row written/dropped as the bank drain reserves or pays it.
bool SaveRelistRow(TortoiseBots::GuildOrders::RelistLedgerEntry const& row);
bool DeleteRelistRow(uint32_t botGuidLow, uint32_t seq);

// Need list: what the bot cannot source and the giver may bring. The list is
// valid on a working row too, so AddNeedItem never parks; the row keeps
// sourcing its other components. SetNeedItems replaces the list and parks the
// row in waiting/needitems; ClearNeedItems drops it and resumes a parked row.
// All three write only on a real change (the tick calls AddNeedItem for the
// same missing reagent until it arrives). World thread only.
void AddNeedItem(uint32_t botGuidLow, uint32_t itemId, uint32_t count, bool bankDenied = false);
void SetNeedItems(uint32_t botGuidLow, std::vector<TortoiseBots::GuildOrders::NeedItem> const& items,
    bool bankDenied = false);
// Compare-and-set: the whole-tree walk pruned a snapshot, so a merge or clear
// in between wins. False leaves the caller's copy stale; it re-reads the row.
bool ReplaceNeedItems(uint32_t botGuidLow,
    std::vector<TortoiseBots::GuildOrders::NeedItem> const& expected,
    std::vector<TortoiseBots::GuildOrders::NeedItem> const& items);
void ClearNeedItems(uint32_t botGuidLow);
// One whisper per list the giver has not heard yet (a new item or a larger
// count); an offline giver is retried by the next tick. World thread only.
void FlushNeedWhisper(uint32_t botGuidLow);

// Fulfilment seams (Step 5): default implementations answer "cannot" (false)
// until W7 (gather/craft), W8 (auction buy), and W4 (travel/delivery) are wired.
class IGatherCraftProvider
{
public:
    virtual ~IGatherCraftProvider() = default;
    virtual bool CanGather(uint32_t botGuidLow, uint32_t itemId) const = 0;
    virtual bool CanCraft(uint32_t botGuidLow, uint32_t itemId) const = 0;
    virtual bool StepGatherOrCraft(uint32_t botGuidLow, uint32_t itemId, uint32_t wantCount, std::string& outReason,
        bool hasGoldCap = false, uint32_t remainingCopper = 0) = 0;
    // A farm order's own supply leg: bags, mailbox, fishing spot or a node in
    // sight. Never a craft, a vendor, the auction house or another bot.
    virtual bool CanFarm(uint32_t botGuidLow, uint32_t itemId) const = 0;
    virtual bool StepFarm(uint32_t botGuidLow, uint32_t itemId, std::string& outReason) = 0;
};

class IAuctionBuyProvider
{
public:
    virtual ~IAuctionBuyProvider() = default;
    virtual bool CanBuyOnAuction(uint32_t botGuidLow, uint32_t itemId, uint32_t maxCopper) const = 0;
    virtual bool StepBuyOnAuction(uint32_t botGuidLow, uint32_t itemId, uint32_t wantCount, uint32_t maxCopper, std::string& outReason) = 0;
    // The surplus an oversized purchase left and that is now in the bags, if
    // any. The order posts it before its next source step.
    virtual bool RelistReady(uint32_t /*botGuidLow*/, uint32_t& /*itemId*/, uint32_t& /*count*/) const { return false; }
    // Walk to the counter and post that surplus. False with "walking" while
    // travelling; a refusal drops it to the delivery leftover path.
    virtual bool StepRelistOnAuction(uint32_t /*botGuidLow*/, std::string& /*outReason*/) { return false; }
    // Called once per order tick before the step choice: an auction leg the
    // tick did not use is over, so its next entry is a fresh visit.
    virtual void NoteAuctionLegLeft(uint32_t /*botGuidLow*/) {}
    // A bot left the world: drop its per-round leg memory.
    virtual void ForgetBot(uint32_t /*botGuidLow*/) {}
};

class IDeliveryProvider
{
public:
    virtual ~IDeliveryProvider() = default;
    // A guild banker in reach and a bought tab the bot's rank may deposit into.
    virtual bool CanDeliverToBank(uint32_t botGuidLow, uint64_t guildId) const = 0;
    // A mailbox in reach and a recipient the order may mail to.
    virtual bool CanDeliverByMail(uint32_t botGuidLow, uint32_t recipientGuidLow) const = 0;
    virtual bool Deliver(uint32_t botGuidLow, uint64_t guildId, uint32_t recipientGuidLow, uint32_t itemId, uint32_t count, std::string& outReason) = 0;
};

IGatherCraftProvider& GatherCraft();
IAuctionBuyProvider& AuctionBuy();
IDeliveryProvider& Delivery();

void SetGatherCraftProvider(IGatherCraftProvider* provider);
void SetAuctionBuyProvider(IAuctionBuyProvider* provider);
void SetDeliveryProvider(IDeliveryProvider* provider);

// Per-tick order loop for `.tb guildorder work <bot> [id]`.
void SetOrderWorking(uint32_t botGuidLow, bool working);
bool IsOrderWorking(uint32_t botGuidLow);
// Counts the bot's turn while it works an order: the per-order clocks that end
// the order at its `hours` limit. Memory-only between minute flushes.
void TickOrderWorkClock(Player* bot, uint32_t elapsedMs);
void TickBotOrder(Player* bot);
// The relist ledger's idle pass, ticked from the bot manager beside the order
// pass: settle an auction sale or expiry mail into the bot's hands, then pay
// the guild back at a banker once the bot has no working order.
void TickRelistLedger(Player* bot);

// One on-demand guild-bank pass for a bot already beside a guild banker: repay held guild gold, finish a planned
// guild-gold withdrawal and deliver the carried order items, never a walk or a source step. `reason` names why none ran
// ("no-guild", "no-banker", "no-work") or the core's refusal for a delivery/withdrawal that did not land.
struct GuildBankVisit
{
    bool refunded = false;
    uint32_t refundCopper = 0;
    bool withdrewGuildGold = false;
    uint32_t withdrawnCopper = 0;
    bool delivered = false;
    uint32_t deliveredCount = 0;
    uint32_t itemId = 0;
    bool mailed = false;
    std::string reason;

    bool AnyWork() const { return refunded || withdrewGuildGold || delivered; }
};
GuildBankVisit RunGuildBankVisit(Player* bot);
void OnBotLogout(uint32_t botGuidLow);
// A bot entering the world re-arms the live order its row names: the work
// flag is memory-only, so a logout, a relog or a world restart otherwise
// leaves the order inert until someone runs the work command again.
void OnBotLogin(Player* bot);

// Sub-orders between guild bots: a craft order that cannot source a reagent
// asks another guild bot to make or farm it. Requests queue under the store
// lock and place on the world thread (TickSubOrderPlacement), which enforces
// the configured depth and the branch loop guard; a rejected request lands on
// the parent's need list through NoteSubOrderFailed.
// World thread only. Returns false when sub-orders are off, the parent is
// finished or guildless; true when a request is queued or a direct child for
// the item already runs.
bool RequestSupply(uint32_t parentBotGuidLow, uint32_t itemId, uint32_t count);
// The parent took a direct sub-order's delivered stock (a guild-bank
// withdrawal): its finished rows stop covering the item, so a later shortage
// may delegate it again. True once per delivered row.
bool SubOrderDelivered(uint32_t parentBotGuidLow, uint32_t itemId);
// A queued request could not be placed, a child ended without delivering, or
// a child was cancelled: the item joins the parent's need list, and a craft
// parent keeps working (its supplier is re-planned) while a farm or buy
// parent parks. World thread only.
void NoteSubOrderFailed(uint32_t parentBotGuidLow, uint32_t itemId, uint32_t count);
// The bot itself and every sub-order below it (depth first, cancelled refund
// stubs included so a live grandchild is never orphaned).
std::vector<uint32_t> BranchBots(uint32_t botGuidLow);
// The bot's depth in its branch, counting the top-level order as 1.
uint32_t OrderDepth(uint32_t botGuidLow);
// Items already delegated to direct sub-orders: running rows plus delivered
// rows not yet taken, and queued requests still inside their staleness window.
std::vector<uint32_t> CoveredSubOrderItems(uint32_t botGuidLow);
// Delivered direct sub-orders waiting for the parent's bank withdrawal.
std::vector<uint32_t> CollectableSubOrderItems(uint32_t botGuidLow);
// Items whose direct child is still working, or whose request still sits in
// the queue inside its staleness window: the craft ladder skips these while it
// sources the other components.
std::vector<uint32_t> UnfinishedSubOrderItems(uint32_t botGuidLow);
// Whether a live bot can take a sub-order for `count` of the item now: its bags
// or mail already hold that many, it knows the recipe, or it can reach the item
// (farm it in sight, fish it, or take a delivery already waiting in its
// mailbox). `gathers` says the bot would farm it with its own gathering skill
// rather than craft it; `holdsItem` says the stock covers the ask on its own.
bool SubOrderCandidateUsable(Player* bot, uint32_t itemId, uint32_t count, bool& canMake, bool& canFarm,
    bool& gathers, bool& holdsItem);
// Wear off the reagent the craft leg just failed to source (set by the host
// provider); consumed once. World thread only.
bool TakeMissingReagentRequest(uint32_t botGuidLow, uint32_t& itemId, uint32_t& count);
// World thread, from the per-bot queue pass: place due sub-order requests on
// free guild bots, one roster scan slice and a bounded number of candidate
// evaluations per pass.
void TickSubOrderPlacement(uint32_t nowMs);

// Guild-wide form, for a path with no single bot to ask (the guild material
// mailer's sender, the auction trade-good policy): true when any open order
// of `guildId` reserves `itemId`, directly or through its reagent tree.
bool IsItemNeededByGuildOrder(uint64_t guildId, uint32_t itemId);
// The one "reserved for an order" check the sell, auction, destroy,
// disenchant, trade and personal-bank paths use: the item is the bot's order
// or supply item, sits in its reagent tree, need or bring= list, is a
// sub-order item, or waits in its disenchant drop-off queue.
bool IsItemReservedForOrder(Player const* bot, uint32_t itemId);

} // namespace guild_orders
} // namespace tbhost
