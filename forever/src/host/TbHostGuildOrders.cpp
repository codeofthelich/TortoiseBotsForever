#include "host/TbHostCraftOrderPure.h"
#include "host/TbHostGuildOrderEnchant.h"
#include "host/TbHostGuildOrderDeliver.h"
#include "host/TbHostGuildOrderFarm.h"
#include "host/TbHostGuildOrderFish.h"
#include "host/TbHostGuildOrderSkin.h"
#include "host/TbHostFishing.h"
#include "host/TbHostGuildOrders.h"
#include "host/TbHostGuildOrderAccess.h"
#include "host/TbHostGuildOrderBankerLeg.h"
#include "host/TbHostGuildOrderReassign.h"
#include "host/TbHostGuildOrderDisenchant.h"
#include "host/TbHostGuildOrderQueues.h"
#include "host/TbHostGuildOrderSupplyPure.h"
#include "host/TbBackpackSlots.h"

#include "SpellInfo.h"
#include "SpellMgr.h"

#include "TbBotMgr.h"
#include "host/TbCharStore.h"
#include "ObjectMgr.h"
#include "host/TbSqlNames.h"
#include "host/TbH3.h"
#include "host/TbHostAuction.h"
#include "host/TbHostGuild.h"
#include "host/TbHostGuildOrderRead.h"
#include "host/TbHostGuildPure.h"
#include "host/TbHostProfession.h"
#include "host/TbHostTown.h"
#include "host/TbText.h"
#include "host/travel/TbTravelCore.h"

#include "AuctionHouseMgr.h"
#include "Bag.h"
#include "CellImpl.h"
#include "CreatureData.h"
#include "CharacterCache.h"
#include "Chat.h"
#include "Creature.h"
#include "DB2Stores.h"
#include "DatabaseEnv.h"
#include "GameObject.h"
#include "GameTime.h"
#include "Group.h"
#include "Guild.h"
#include "GuildMgr.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Item.h"
#include "ItemDefines.h"
#include "ItemTemplate.h"
#include "Log.h"
#include "Map.h"
#include "MotionMaster.h"
#include "ObjectAccessor.h"
#include "ObjectDefines.h"
#include "Player.h"
#include "StringFormat.h"
#include "TradeData.h"
#include "TradePackets.h"
#include "World.h"
#include "WorldPacket.h"

#include "playerbot/policy/ah/AhBuyPolicy.h"
#include "playerbot/policy/travel/IsolatedMapPortalPolicy.h"
#include "playerbot/GuildOrderSources.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/RandomBotFacade.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/TravelNode.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "PlayerbotAIStorage.h"
#include "runtime/AltBotService.h"
#include "runtime/GuildOrderAuctionPolicy.h"
#include "runtime/GuildOrderReadPolicy.h"
#include "runtime/GuildOrderAuctionTravelPolicy.h"
#include "runtime/GuildOrderBankPolicy.h"
#include "runtime/GuildOrderBringPolicy.h"
#include "runtime/GuildOrderCancelDepositPolicy.h"
#include "runtime/GuildOrderContract.h"
#include "runtime/GuildOrderDeliveryPolicy.h"
#include "runtime/GuildOrderGiveUpPolicy.h"
#include "runtime/GuildOrderHandOffPolicy.h"
#include "runtime/GuildOrderHistoryPolicy.h"
#include "runtime/GuildOrderKeepPolicy.h"
#include "runtime/GuildOrderNeedPolicy.h"
#include "runtime/GuildOrderPreviewPolicy.h"
#include "runtime/GuildOrderProtectedItems.h"
#include "runtime/GuildOrderRelistPolicy.h"
#include "runtime/GuildOrderSourcesPolicy.h"
#include "runtime/GuildOrderStore.h"
#include "runtime/GuildOrderStoreColumns.h"
#include "runtime/GuildOrderSubOrderQueue.h"
#include "runtime/GuildOrderWorkPolicy.h"
#include "runtime/policy/guild/EnchantCapitalPolicy.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <ctime>
#include <list>
#include <mutex>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

// The engine's room-making pass (ai/playerbot/strategy/actions/LootRollAction.cpp).
// Declared here, not included: that header pulls the bot-brain tree and the cmangos
// compat shim, whose function-like macros also rename host calls (GetLeaderGuid).
namespace ai
{
bool MakeRoomForGuildOrderLoot(PlayerbotAI* ai, Player* bot, uint32 itemId, uint32 count);
// The relist mail read (ai/playerbot/strategy/actions/MailAction.cpp): claims
// and takes a matching sale or expiry mail, then records the value in hand.
uint32_t TakeRelistMail(PlayerbotAI* ai);
}

namespace tbhost
{
namespace guild_orders
{

namespace
{
using namespace TortoiseBots::GuildOrders;

constexpr char const* kOrderTable = "tortoise_bots_guild_order";
constexpr char const* kRefundTable = "tortoise_bots_guild_order_refund";
constexpr char const* kRelistTable = "tortoise_bots_guild_relist";

// Worked seconds are flushed to the row at most this often: the clocks are
// memory-only between flushes, so one order costs one row write a minute.
constexpr uint32_t kWorkClockFlushMs = 60000;

// The finished-row retention pass runs at most hourly, from the bot tick that
// happens to arrive first.
constexpr uint64_t kFinishedPruneIntervalSec = 60 * 60;

constexpr char const* kRefundCreate =
    "CREATE TABLE IF NOT EXISTS `tortoise_bots_guild_order_refund` ("
    "`bot_guid` int unsigned NOT NULL,"
    "`guild_id` int unsigned NOT NULL,"
    "`gold_owed` int unsigned NOT NULL DEFAULT '0',"
    "`updated_at` bigint unsigned NOT NULL DEFAULT '0',"
    "PRIMARY KEY (`bot_guid`, `guild_id`),"
    "KEY `idx_guild` (`guild_id`)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";

// The relist ledger (forever/sql/characters/2026_11_30_01_tb_guild_relist.sql).
// A server whose updater did not apply the file gets the table from here, so a
// posting is never left untracked for a missing migration.
constexpr char const* kRelistCreate =
    "CREATE TABLE IF NOT EXISTS `tortoise_bots_guild_relist` ("
    "`bot_guid` int unsigned NOT NULL,"
    "`seq` int unsigned NOT NULL,"
    "`guild_id` int unsigned NOT NULL,"
    "`item_id` int unsigned NOT NULL,"
    "`count` int unsigned NOT NULL,"
    "`unit_price` int unsigned NOT NULL,"
    "`bid` int unsigned NOT NULL DEFAULT '0',"
    "`buyout` int unsigned NOT NULL DEFAULT '0',"
    "`deposit` int unsigned NOT NULL DEFAULT '0',"
    "`posted_at` int unsigned NOT NULL,"
    "`expires_at` int unsigned NOT NULL DEFAULT '0',"
    "`state` tinyint unsigned NOT NULL DEFAULT '0',"
    "`claim_mail` int unsigned NOT NULL DEFAULT '0',"
    "`held_gold` int unsigned NOT NULL DEFAULT '0',"
    "`held_count` int unsigned NOT NULL DEFAULT '0',"
    "PRIMARY KEY (`bot_guid`, `seq`),"
    "KEY `idx_guild` (`guild_id`)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";

struct RefundEntry
{
    uint32_t botGuidLow = 0;
    uint32_t guildId = 0;
    uint32_t goldOwed = 0;
    uint64_t updatedAt = 0;
};

uint64_t RefundKey(uint32_t botGuidLow, uint32_t guildId)
{
    return (uint64_t(botGuidLow) << 32) | uint64_t(guildId);
}

// The worked-time clocks of one order between row writes: whole seconds wait
// here until the minute flush, so a per-bot turn never writes the row.
struct OrderWorkClock
{
    uint64_t lastTickMs = 0;
    uint32_t carryMs = 0;
    uint32_t pendingSec = 0;
    uint64_t lastFlushMs = 0;
};

struct OrderDeathPlace
{
    uint32_t mapId = 0;
    float x = 0.0f;
    float y = 0.0f;
    uint32_t atMs = 0;
    // The bot stood in the order's planned farm zone when it died. False
    // means the cluster is an approach verdict: the road or graveyard before
    // the zone is what keeps killing it.
    bool inFarmZone = false;
};

// A delivery walk's road deaths: the last place, whether this walk already
// changed to a flight, and how many deaths since that change. Kept apart from
// the farm death place so a full-bags delivery does not inherit the farm
// zone's death count.
struct DeliveryDeathPlace
{
    uint32_t mapId = 0;
    float x = 0.0f;
    float y = 0.0f;
    uint32_t atMs = 0;
    uint32_t count = 0;
    bool rerouted = false;
};

struct StoreState
{
    std::mutex mutex;
    std::atomic<uint32_t> workingCount{0};
    bool loaded = false;
    bool available = false;
    bool warned = false;
    bool refundCreateTried = false;
    bool refundAvailable = false;
    bool refundWarned = false;
    bool relistCreateTried = false;
    bool relistAvailable = false;
    bool relistWarned = false;
    std::unordered_map<uint32_t, OrderRecord> orders;
    // Terminal rows a bot took a new order over: kept for the list and the
    // dashboard, never for work. The table keys them by (bot_guid, created_at).
    std::vector<OrderRecord> finishedOrders;
    uint64_t nextFinishedPruneSec = 0;
    std::unordered_map<uint64_t, RefundEntry> refunds;
    std::unordered_map<uint32_t, std::vector<RelistLedgerEntry>> relists;
    std::unordered_set<uint32_t> workingBots;
    std::unordered_set<uint32_t> pendingAuctionGold;
    std::unordered_map<uint32_t, OrderProtectedSet> protectedSets;
    // When each bot logged in and its row was re-armed: the first ticks run
    // before the engine exists, so a source verdict taken then waits instead.
    std::unordered_map<uint32_t, uint32_t> sourceWaitFromMs;
    std::unordered_map<uint32_t, OrderWorkClock> workClocks;
    std::unordered_map<uint32_t, tbhost::guild::OrderTickThrottleState> tickThrottle;
    // Farm-leg zones that proved unreachable, per bot and zone (dead target
    // points or a stalled trip): key (botGuidLow << 32) | zoneId. Memory only
    // (a restart forgets them).
    std::unordered_map<uint64_t, std::vector<FarmZoneTargetFailure>> farmZoneFailures;
    // Where each bot's last counted farm-order death happened (memory only):
    // the death rule groups by place, so a death on the road to the plan is
    // counted like one inside the zone.
    std::unordered_map<uint32_t, OrderDeathPlace> farmDeathPlaces;
    // Every hunting ground that killed the bot on the current farm leg, for
    // the order's lifetime (memory only): the spot picker refuses a
    // destination inside one, so a camp the leg keeps dying in is worked at
    // another cluster instead of being reclaimed. Cleared with the order row.
    std::unordered_map<uint32_t, OrderLegDeathSpots> farmLegDeathSpots;
    // When each bot's last death was counted (WorldTimer ms): the AI's OnDeath
    // hook and the host's [W1] death line see the same death, and one death
    // counts once (DeathCountsOnce, runtime/GuildOrderGiveUpPolicy.h).
    std::unordered_map<uint32_t, uint32_t> deathCountedMs;
    // A delivery walk's road deaths, kept per bot while the leg runs (memory
    // only). The delivery trip clears it when the walk ends.
    std::unordered_map<uint32_t, DeliveryDeathPlace> deliveryDeathPlaces;
    SubOrderQueue subOrders;
    uint32_t nextSubOrderScanMs = 0;
};

StoreState& State()
{
    static StoreState s;
    return s;
}

uint32_t SaturatingAdd(uint32_t value, uint32_t add)
{
    return value > UINT32_MAX - add ? UINT32_MAX : value + add;
}

// Adds the clock's unflushed whole seconds to the row and returns that row to
// write, or nothing when no second waits or the minute flush is not due.
// Caller holds the store lock.
std::optional<OrderRecord> FlushWorkedLocked(StoreState& s, uint32_t botGuidLow, uint64_t nowMs, bool force)
{
    auto clockIt = s.workClocks.find(botGuidLow);
    if (clockIt == s.workClocks.end() || !clockIt->second.pendingSec)
        return std::nullopt;
    if (!force && nowMs - clockIt->second.lastFlushMs < kWorkClockFlushMs)
        return std::nullopt;
    auto orderIt = s.orders.find(botGuidLow);
    if (orderIt == s.orders.end())
    {
        s.workClocks.erase(clockIt);
        return std::nullopt;
    }
    OrderRecord& record = orderIt->second;
    uint32_t const seconds = clockIt->second.pendingSec;
    record.workedTotalSec = SaturatingAdd(record.workedTotalSec, seconds);
    record.workedSinceNewItemSec = SaturatingAdd(record.workedSinceNewItemSec, seconds);
    record.workedNoGainSec = SaturatingAdd(record.workedNoGainSec, seconds);
    clockIt->second.pendingSec = 0;
    clockIt->second.lastFlushMs = nowMs;
    return record;
}

std::set<std::string> const& RequiredColumns()
{
    static std::set<std::string> const cols = []()
    {
        std::set<std::string> s;
        for (size_t i = 0; i < StoreColumns::kCount; ++i)
            s.insert(StoreColumns::kSelect[i]);
        s.insert("ah_gold_spent");
        return s;
    }();
    return cols;
}

std::set<std::string> const& RequiredRefundColumns()
{
    static std::set<std::string> const cols = {
        "bot_guid", "guild_id", "gold_owed", "updated_at"
    };
    return cols;
}

bool EnsureSchema(StoreState& s)
{
    if (s.available)
        return true;
    // The giver's right arrived with 2026_11_27_02. A server whose updater did
    // not apply it keeps the whole order store (and every row still holding
    // guild gold) off until the file is applied by hand, so the module adds
    // the one column itself, asked from information_schema first exactly as
    // the migration does.
    if (TbCharStore::HasColumns(kOrderTable, { "bot_guid" }) &&
        !TbCharStore::HasColumns(kOrderTable, { "giver_can_withdraw" }))
    {
        TbCharStore::Execute(
            "ALTER TABLE `tortoise_bots_guild_order` ADD COLUMN `giver_can_withdraw` "
            "tinyint unsigned NOT NULL DEFAULT '0' AFTER `given`");
        TC_LOG_INFO("tortoisebots", "TortoiseBots: added `giver_can_withdraw` to `{}`", kOrderTable);
    }
    if (!TbCharStore::HasColumns(kOrderTable, RequiredColumns()))
    {
        if (!s.warned)
        {
            s.warned = true;
            TC_LOG_WARN("tortoisebots", "TortoiseBots: `{}` is missing or lacks columns; guild orders are disabled. Apply forever/sql/characters/2026_11_20_01_tb_guild_orders.sql.", kOrderTable);
        }
        return false;
    }
    s.available = true;
    return true;
}

bool EnsureRefundSchema(StoreState& s)
{
    if (s.refundAvailable)
        return true;
    if (!s.refundCreateTried)
    {
        s.refundCreateTried = true;
        TbCharStore::Execute(kRefundCreate);
    }
    if (!TbCharStore::HasColumns(kRefundTable, RequiredRefundColumns()))
    {
        if (!s.refundWarned)
        {
            s.refundWarned = true;
            TC_LOG_WARN("tortoisebots", "TortoiseBots: `{}` is missing or lacks columns; order replacement while guild gold is held will be refused. Apply forever/sql/characters/2026_11_27_01_tb_guild_order_refund.sql.", kRefundTable);
        }
        return false;
    }
    s.refundAvailable = true;
    return true;
}

std::set<std::string> const& RequiredRelistColumns()
{
    static std::set<std::string> const cols = {
        "bot_guid", "seq", "guild_id", "item_id", "count", "unit_price", "bid", "buyout",
        "deposit", "posted_at", "expires_at", "state", "claim_mail", "held_gold", "held_count"
    };
    return cols;
}

bool EnsureRelistSchema(StoreState& s)
{
    if (s.relistAvailable)
        return true;
    if (!s.relistCreateTried)
    {
        s.relistCreateTried = true;
        TbCharStore::Execute(kRelistCreate);
    }
    if (!TbCharStore::HasColumns(kRelistTable, RequiredRelistColumns()))
    {
        if (!s.relistWarned)
        {
            s.relistWarned = true;
            TC_LOG_WARN("tortoisebots", "TortoiseBots: `{}` is missing or lacks columns; a guild order's auction surplus is posted but its value is not tracked. Apply forever/sql/characters/2026_11_30_01_tb_guild_relist.sql.", kRelistTable);
        }
        return false;
    }
    s.relistAvailable = true;
    return true;
}

QueryResult GuildRefundQueryCompat(std::string const& sql);
QueryResult GuildRelistQueryCompat(std::string const& sql);

// Replace the in-memory ledger with the table's rows. An unreadable table
// leaves it empty: paying no debt is safe until the next load, paying a debt
// the table no longer has is not.
void ReloadRefundsLocked(StoreState& s)
{
    s.refunds.clear();
    if (!EnsureRefundSchema(s))
        return;
    std::string const sql =
        "SELECT `bot_guid`, `guild_id`, `gold_owed`, `updated_at` FROM `tortoise_bots_guild_order_refund`";
    QueryResult result = GuildRefundQueryCompat(sql);
    if (!result)
    {
        TC_LOG_WARN("tortoisebots", "TortoiseBots: the guild order refund ledger could not be re-read");
        return;
    }
    do
    {
        Field* fields = result->Fetch();
        RefundEntry entry;
        entry.botGuidLow = fields[0].GetUInt32();
        entry.guildId = fields[1].GetUInt32();
        entry.goldOwed = fields[2].GetUInt32();
        entry.updatedAt = fields[3].GetUInt64();
        if (entry.botGuidLow && entry.guildId && entry.goldOwed)
            s.refunds[RefundKey(entry.botGuidLow, entry.guildId)] = entry;
    } while (result->NextRow());
}

// Replace the in-memory ledger with the table's rows, oldest first per bot.
// An unreadable table leaves it empty: a posting whose row cannot be read is
// left to normal mail handling instead of settling against a guessed row.
void ReloadRelistsLocked(StoreState& s)
{
    s.relists.clear();
    if (!EnsureRelistSchema(s))
        return;
    std::string const sql =
        "SELECT `bot_guid`, `seq`, `guild_id`, `item_id`, `count`, `unit_price`, `bid`, `buyout`, "
        "`deposit`, `posted_at`, `expires_at`, `state`, `claim_mail`, `held_gold`, `held_count` "
        "FROM `tortoise_bots_guild_relist` ORDER BY `bot_guid`, `seq`";
    QueryResult result = GuildRelistQueryCompat(sql);
    if (!result)
    {
        TC_LOG_WARN("tortoisebots", "TortoiseBots: the guild relist ledger could not be re-read");
        return;
    }
    do
    {
        Field* fields = result->Fetch();
        RelistLedgerEntry entry;
        entry.botGuidLow = fields[0].GetUInt32();
        entry.seq = fields[1].GetUInt32();
        entry.guildId = fields[2].GetUInt32();
        entry.itemId = fields[3].GetUInt32();
        entry.count = fields[4].GetUInt32();
        entry.unitPrice = fields[5].GetUInt32();
        entry.bid = fields[6].GetUInt32();
        entry.buyout = fields[7].GetUInt32();
        entry.deposit = fields[8].GetUInt32();
        entry.postedAtSec = fields[9].GetUInt64();
        entry.expiresAtSec = fields[10].GetUInt64();
        entry.state = RelistStateFromDb(fields[11].GetUInt32());
        entry.claimMailId = fields[12].GetUInt32();
        entry.heldGold = fields[13].GetUInt32();
        entry.heldCount = fields[14].GetUInt32();
        if (entry.botGuidLow && entry.seq && entry.guildId && entry.itemId && entry.count)
            s.relists[entry.botGuidLow].push_back(entry);
    } while (result->NextRow());
    uint32_t total = 0;
    for (auto const& rows : s.relists)
        total += uint32_t(rows.second.size());
    TC_LOG_INFO("tortoisebots", "[W9] loaded {} guild relist row(s)", total);
}

QueryResult GuildOrderQueryCompat(std::string const& sql)
{
    std::string table;
    std::set<std::string> columns;
    if (!TbSqlNames::SelectNames(sql, table, columns) || table != kOrderTable)
    {
        TC_LOG_ERROR("tortoisebots", "TortoiseBots: guild order query refused: {}", sql);
        return QueryResult();
    }
    if (!TbCharStore::HasColumns(table, columns))
        return QueryResult();
    return TbCharStore::Query(sql);
}

QueryResult GuildRefundQueryCompat(std::string const& sql)
{
    std::string table;
    std::set<std::string> columns;
    if (!TbSqlNames::SelectNames(sql, table, columns) || table != kRefundTable)
    {
        TC_LOG_ERROR("tortoisebots", "TortoiseBots: guild order refund query refused: {}", sql);
        return QueryResult();
    }
    if (!TbCharStore::HasColumns(table, columns))
        return QueryResult();
    return TbCharStore::Query(sql);
}

QueryResult GuildRelistQueryCompat(std::string const& sql)
{
    std::string table;
    std::set<std::string> columns;
    if (!TbSqlNames::SelectNames(sql, table, columns) || table != kRelistTable)
    {
        TC_LOG_ERROR("tortoisebots", "TortoiseBots: guild relist query refused: {}", sql);
        return QueryResult();
    }
    if (!TbCharStore::HasColumns(table, columns))
        return QueryResult();
    return TbCharStore::Query(sql);
}

void ReserveAuctionGold(uint32_t botGuidLow)
{
    if (!botGuidLow)
        return;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.pendingAuctionGold.insert(botGuidLow);
}

void ReleaseAuctionGold(uint32_t botGuidLow)
{
    if (!botGuidLow)
        return;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.pendingAuctionGold.erase(botGuidLow);
}

std::string EscapeSql(std::string value)
{
    CharacterDatabase.EscapeString(value);
    return value;
}

constexpr float kW2MaxVisitDistYd = 300.0f;

Player* FindOnlineBot(uint32_t botGuidLow)
{
    if (!botGuidLow)
        return nullptr;
    Player* bot = ObjectAccessor::FindPlayer(ObjectGuid::Create<HighGuid::Player>(botGuidLow));
    if (!bot || !bot->IsInWorld() || !bot->FindMap())
        return nullptr;
    return bot;
}

// The right stored when the order was given no longer suffices on its own: a
// demotion or a departure between giving and the banker visit must stop the
// draw. The stored bit still gates rows written before the right was recorded.
bool GiverStillMayDraw(OrderRecord const& row)
{
    return row.giverCanWithdrawGold && GiverMayDrawGuildGold(row.guildId, row.giverGuidLow);
}

GameObject* FindNearestGameObjectByType(Player* bot, GameobjectTypes type, float maxDistYd)
{
    if (!bot || !bot->IsInWorld() || !bot->FindMap())
        return nullptr;
    std::list<GameObject*> objects;
    Trinity::GameObjectInRangeCheck check(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), maxDistYd, 0);
    Trinity::GameObjectListSearcher<Trinity::GameObjectInRangeCheck> searcher(bot, objects, check);
    Cell::VisitGridObjects(bot, searcher, maxDistYd);

    GameObject* best = nullptr;
    float bestDist = maxDistYd + 1.0f;
    uint32 const botZone = bot->GetZoneId();
    for (GameObject* go : objects)
    {
        if (!go || !go->isSpawned() || go->GetGoType() != type)
            continue;
        if (go->GetZoneId() != botZone)
            continue;
        float const d = bot->GetDistance(go);
        if (d <= maxDistYd && d < bestDist)
        {
            bestDist = d;
            best = go;
        }
    }
    return best;
}

Item* FindBagItemByEntry(Player* bot, uint32_t itemId)
{
    if (!bot || !itemId)
        return nullptr;
    Item* best = nullptr;
    auto checkItem = [&](Item* item)
    {
        if (!item || item->GetEntry() != itemId)
            return;
        if (!best || item->GetCount() < best->GetCount())
            best = item;
    };
    for (uint8_t slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(bot); ++slot)
        checkItem(bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));
    for (uint8_t bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
    {
        if (Bag* pBag = bot->GetBagByPos(bag))
        {
            for (uint32_t slot = 0; slot < pBag->GetBagSize(); ++slot)
                checkItem(pBag->GetItemByPos(slot));
        }
    }
    return best;
}

// Items the order can hand over: the backpack and the bags' contents, never the bags the bot wears (GetItemCount counts those too,
// so a Linen Bag order was "done" while every bag was equipped).
uint32_t BagItemCount(Player* bot, uint32_t itemId)
{
    if (!bot || !itemId)
        return 0;
    uint32_t total = 0;
    auto add = [&](Item* item)
    {
        if (item && item->GetEntry() == itemId)
            total += item->GetCount();
    };
    for (uint8_t slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(bot); ++slot)
        add(bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));
    for (uint8_t bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
        if (Bag* pBag = bot->GetBagByPos(bag))
            for (uint32_t slot = 0; slot < pBag->GetBagSize(); ++slot)
                add(pBag->GetItemByPos(slot));
    return total;
}

// The order item waiting in the bot's mailbox: bought stock the order paid
// for. Counted with the bags for the row's carry figure.
uint32_t MailItemCount(Player* bot, uint32_t itemId)
{
    if (!bot || !itemId || !bot->GetMailSize())
        return 0;
    uint32_t total = 0;
    for (tbhost::town::MailView const& mail : tbhost::town::GetMails(bot))
        for (auto const& entry : mail.items)
            if (tbhost::guild_order_supply::MailOffersOrderItem(mail.state, mail.cod, entry.second, itemId))
                ++total;
    return total;
}

// Every carried stack of the item, smallest first, so a delivery pass empties
// one-item stacks before it splits a full one.
void CollectBagStacks(Player* bot, uint32_t itemId, std::vector<Item*>& out)
{
    out.clear();
    if (!bot || !itemId)
        return;
    auto add = [&](Item* item)
    {
        if (item && item->GetEntry() == itemId)
            out.push_back(item);
    };
    for (uint8_t slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(bot); ++slot)
        add(bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));
    for (uint8_t bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
        if (Bag* pBag = bot->GetBagByPos(bag))
            for (uint32_t slot = 0; slot < pBag->GetBagSize(); ++slot)
                add(pBag->GetItemByPos(slot));
    std::stable_sort(out.begin(), out.end(), [](Item const* left, Item const* right)
    {
        return left->GetCount() < right->GetCount();
    });
}

// One more of `itemId` fits: a free slot, or a stack of it that can grow.
// CanStoreNewItem also refuses on unique-count and other eligibility rules,
// which are not "bags full".
bool HasBagRoomForItem(Player* bot, uint32_t itemId)
{
    if (!bot || !itemId)
        return false;
    auto hasRoom = [&](Item* item) -> bool
    {
        return !item || (item->GetEntry() == itemId && item->GetCount() < item->GetMaxStackCount());
    };
    for (uint8_t slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(bot); ++slot)
        if (hasRoom(bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot)))
            return true;
    for (uint8_t bagSlot = INVENTORY_SLOT_BAG_START; bagSlot < INVENTORY_SLOT_BAG_END; ++bagSlot)
        if (Bag* bag = bot->GetBagByPos(bagSlot))
            for (uint32_t slot = 0; slot < bag->GetBagSize(); ++slot)
                if (hasRoom(bag->GetItemByPos(slot)))
                    return true;
    return false;
}

// The order's mail leg owns the bot's travel, which keeps the ordinary leave rule (and so the portal exit) off it.
// The one case it cannot route is an isolated map with mail and no mailbox on it: record it for the portal exit, and
// clear it as soon as the leg can walk to a mailbox or stops trying.
static void SetOrderMailBlocked(Player* bot, bool blocked)
{
    PlayerbotAI* ai = bot ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr;
    ai::AiObjectContext* context = ai ? ai->GetAiObjectContext() : nullptr;
    if (!context)
        return;

    if (ai::Value<bool>* value = context->GetValue<bool>("manual bool",
            ai::isolated_portal::kOrderMailBlockedValue))
        value->Set(blocked);
}

class HostGatherCraftProvider final : public IGatherCraftProvider
{
    struct PendingStep
    {
        uint32_t itemId = 0;
        uint32_t beforeCount = 0;
        bool isCraft = false;
        bool isFish = false;
    };
    struct MissingReagent
    {
        uint32_t itemId = 0;
        uint32_t count = 0;
    };
    std::unordered_map<uint32_t, PendingStep> _pending;
    std::unordered_map<uint32_t, uint32_t> _pendingAhMail;
    // The reagent the craft leg just found no source for: the order tick asks
    // this after a "missing-reagents" result and queues a sub-order for it.
    std::unordered_map<uint32_t, MissingReagent> _missingReagent;

    static bool HasMailWithItem(Player* bot, uint32_t itemId, bool deliverableOnly = false)
    {
        if (!bot || !itemId)
            return false;
        time_t const now = std::time(nullptr);
        for (tbhost::town::MailView const& mv : tbhost::town::GetMails(bot))
        {
            for (auto const& [itemGuid, itemTemplate] : mv.items)
            {
                if (!guild_order_supply::MailOffersOrderItem(mv.state, mv.cod, itemTemplate, itemId))
                    continue;
                if (deliverableOnly && now < mv.deliverTime)
                    continue;
                return true;
            }
        }
        return false;
    }

    static bool HasDeliverableMailWithItem(Player* bot, uint32_t itemId)
    {
        return HasMailWithItem(bot, itemId, true);
    }

    // Walk to a mailbox and take every attachment of `mailItemId`. Returns
    // true when the call did something (walking or taking); `outCollected`
    // says an attachment reached the bags. `trackPending` keeps the pending
    // map of an auction delivery in step: the farm leg reads mail it never
    // ordered, so it passes false.
    bool TryCollectMailItem(Player* bot, uint32_t botGuidLow, uint32_t mailItemId, std::string& outReason,
        bool& outCollected, bool trackPending)
    {
        outCollected = false;
        if (!bot || !mailItemId)
        {
            if (trackPending)
                _pendingAhMail.erase(botGuidLow);
            return false;
        }
        time_t const now = std::time(nullptr);
        bool anyMatchingMail = false;
        bool anyDeliverable = false;
        for (tbhost::town::MailView const& mv : tbhost::town::GetMails(bot))
        {
            for (auto const& [itemGuid, itemTemplate] : mv.items)
            {
                if (!guild_order_supply::MailOffersOrderItem(mv.state, mv.cod, itemTemplate, mailItemId))
                    continue;
                anyMatchingMail = true;
                if (now >= mv.deliverTime)
                    anyDeliverable = true;
            }
        }
        if (!anyMatchingMail)
        {
            SetOrderMailBlocked(bot, false);
            tbhost::guild_order_deliver::ClearTrip(bot);
            if (trackPending)
                _pendingAhMail.erase(botGuidLow);
            return false;
        }
        if (!anyDeliverable)
        {
            // A player mail sits undelivered for an hour; the caller decides
            // whether to keep waiting on it or use what the bags already hold.
            SetOrderMailBlocked(bot, false);
            outReason = "mail-in-transit";
            return true;
        }

        GameObject* mailbox = tbhost::town::FindNearestMailbox(bot);
        if (!mailbox)
            mailbox = tbhost::town::FindNearestMailbox(bot, kW2MaxVisitDistYd);
        if (!mailbox)
        {
            // A sub-order mails an interim reagent to the crafting bot, which
            // may stand anywhere on the continent: walk to a mailbox like a
            // finished delivery instead of refusing the pickup.
            std::optional<OrderRecord> const order = FindOrder(botGuidLow);
            std::string travelReason;
            bool const travelStarted = order && tbhost::guild_order_deliver::StepTravel(bot, botGuidLow, order->guildId,
                mailItemId, travelReason, tbhost::guild_order_deliver::TravelMode::MailboxOnly);
            if (travelStarted)
            {
                SetOrderMailBlocked(bot, false);
                outReason = "walking";
                return true;
            }
            PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
            bool const mapIsolated = sTravelNodeMap.IsMapIsolated(bot->GetMapId());
            bool const mapHasMailbox = mapIsolated &&
                tbhost::guild_order_deliver::HasMailboxOnCurrentMap(bot);
            SetOrderMailBlocked(bot, ai::isolated_portal::MailLegStuckOnIsolatedMap(
                mapIsolated, mapHasMailbox, tbhost::guild_order_farm::CanDriveFarmTrip(ai), travelStarted));
            if (trackPending)
                _pendingAhMail.erase(botGuidLow);
            outReason = "cannot: travel";
            return true;
        }
        SetOrderMailBlocked(bot, false);
        if (!bot->GetGameObjectIfCanInteractWith(mailbox->GetGUID(), GAMEOBJECT_TYPE_MAILBOX))
        {
            bot->GetMotionMaster()->MovePoint(0, mailbox->GetPositionX(), mailbox->GetPositionY(), mailbox->GetPositionZ());
            outReason = "walking";
            return true;
        }

        bool tookAny = false;
        for (tbhost::town::MailView const& mv : tbhost::town::GetMails(bot))
        {
            if (now < mv.deliverTime)
                continue;
            for (auto const& [itemGuid, itemTemplate] : mv.items)
            {
                if (!guild_order_supply::MailOffersOrderItem(mv.state, mv.cod, itemTemplate, mailItemId))
                    continue;
                if (tbhost::town::TakeMailItem(bot, mailbox->GetGUID(), mv.messageId, itemGuid))
                    tookAny = true;
            }
        }
        if (trackPending)
            _pendingAhMail.erase(botGuidLow);
        if (tookAny)
        {
            tbhost::guild_order_deliver::ClearTrip(bot);
            outCollected = true;
            outReason = "mail-collected";
            return true;
        }
        outReason = "mail-collect-failed";
        return true;
    }

    bool TryCollectPendingAhMail(Player* bot, uint32_t botGuidLow, uint32_t mailItemId, std::string& outReason,
        bool& outCollected)
    {
        return TryCollectMailItem(bot, botGuidLow, mailItemId, outReason, outCollected, true);
    }

    // Reads the outcome of the gather/craft/fish step started on an earlier
    // tick. nullopt: no step is open. Otherwise the step's own result.
    std::optional<bool> ResolvePendingStep(Player* bot, uint32_t botGuidLow, std::string& outReason)
    {
        auto it = _pending.find(botGuidLow);
        if (it == _pending.end())
            return std::nullopt;
        PendingStep const pending = it->second;
        _pending.erase(it);
        uint32_t const afterCount = BagItemCount(bot, pending.itemId);
        if (pending.isFish && tbhost::fishing::TakeCaught(bot))
        {
            outReason = "fishing";
            return true;
        }
        tbhost::craft_order::PendingStepOutcome const outcome =
            tbhost::craft_order::EvaluatePendingStep(pending.beforeCount, afterCount, pending.isCraft);
        outReason = outcome.reason;
        return outcome.ok;
    }

public:
    struct FarmAbility
    {
        bool canFarm = false;
        bool gathers = false;
        // The source planner has a zone this bot can work the item in. Unlike
        // canFarm it excludes the mail fallback, so the sub-order pick can tell
        // a real source from a stack already waiting in a mailbox.
        bool planFarm = false;
    };

    // What the farm leg could use for the item right now: a takeable mail
    // delivery, a node in sight or a fishing spot, plus a farm zone. The bot's
    // own order asks its running trip (HasFarmPlan also checks the bot can be
    // moved); the sub-order scan probes an idle candidate, which has no trip
    // yet, so it asks the source planner instead. `gathers` means the bot's
    // own gathering skill or tool can yield the item; a plan that only offers
    // mob drops stays a farm with `gathers` false, so the pick ranks it below
    // a bot with the matching profession.
    static FarmAbility FarmAbilityFor(Player* bot, uint32_t itemId, bool idleCandidate = false)
    {
        FarmAbility out;
        if (!bot || !itemId)
            return out;
        uint8_t planSources = 0;
        bool const planned = idleCandidate
            ? tbhost::guild_order_farm::CanFarmItem(bot, itemId, &planSources)
            : tbhost::guild_order_farm::HasFarmPlan(bot, itemId);
        out.gathers = tbhost::prof::HasGatherableNodeInSight(bot, 150.0f, itemId) ||
            tbhost::fishing::CanFishOrder(bot, itemId) ||
            (planSources & (SourceHerb | SourceOre | SourceSkin | SourceFish)) != 0;
        out.planFarm = planned;
        // Mail counts only once it can be taken and a mailbox can be reached;
        // otherwise the order would wait on a fetch it cannot make instead of
        // ending its verdict.
        out.canFarm = out.gathers || out.planFarm ||
            guild_order_supply::FarmDefersToMail(HasDeliverableMailWithItem(bot, itemId),
                tbhost::town::FindNearestMailbox(bot) || tbhost::town::FindNearestMailbox(bot, kW2MaxVisitDistYd));
        return out;
    }

    void ClearPending(uint32_t botGuidLow)
    {
        _pending.erase(botGuidLow);
        _pendingAhMail.erase(botGuidLow);
        _missingReagent.erase(botGuidLow);
        SetOrderMailBlocked(FindOnlineBot(botGuidLow), false);
    }

    // The craft leg's last "missing-reagents" item, consumed by the order
    // tick; a later tick without a request does not see a stale one.
    bool TakeMissingReagent(uint32_t botGuidLow, uint32_t& itemId, uint32_t& count)
    {
        auto const it = _missingReagent.find(botGuidLow);
        if (it == _missingReagent.end())
            return false;
        itemId = it->second.itemId;
        count = it->second.count;
        _missingReagent.erase(it);
        return itemId != 0 && count != 0;
    }

    // A won auction leaves the bought stock in the mailbox. The order tick
    // asks this before choosing another source, so a finished item's purchase
    // is taken like a farm or craft leg's mail instead of bought again. False
    // when the box holds no mail for the item.
    bool CollectOrderAhMail(uint32_t botGuidLow, uint32_t itemId, std::string& outReason, bool& outCollected)
    {
        Player* bot = FindOnlineBot(botGuidLow);
        if (!bot || !itemId)
            return false;
        auto const pending = _pendingAhMail.find(botGuidLow);
        bool const track = pending != _pendingAhMail.end() && pending->second == itemId;
        return TryCollectMailItem(bot, botGuidLow, itemId, outReason, outCollected, track);
    }

    // The order-level buy records what it purchased; the next tick collects
    // it from the mailbox.
    void NoteOrderAhMail(uint32_t botGuidLow, uint32_t itemId)
    {
        if (botGuidLow && itemId)
            _pendingAhMail[botGuidLow] = itemId;
    }

    bool CanGather(uint32_t botGuidLow, uint32_t itemId) const override
    {
        Player* bot = FindOnlineBot(botGuidLow);
        return bot && (tbhost::prof::HasGatherableNodeInSight(bot, 150.0f, itemId) ||
            tbhost::fishing::CanFishOrder(bot, itemId));
    }

    bool CanCraft(uint32_t botGuidLow, uint32_t itemId) const override
    {
        Player* bot = FindOnlineBot(botGuidLow);
        // The recipe, not a cast that could start: a missing reagent is what
        // the craft leg sources.
        return bot && tbhost::prof::FindCraftRecipeForItem(bot, itemId) != 0;
    }

    bool StepGatherOrCraft(uint32_t botGuidLow, uint32_t itemId, uint32_t wantCount, std::string& outReason,
        bool hasGoldCap = false, uint32_t remainingCopper = 0) override
    {
        Player* bot = FindOnlineBot(botGuidLow);
        if (!bot)
        {
            ClearPending(botGuidLow);
            outReason = "not-in-world";
            return false;
        }
        _missingReagent.erase(botGuidLow);

        if (tbhost::prof::HasActiveErrand(bot))
        {
            outReason = tbhost::prof::ActiveErrandPhase(bot);
            return false;
        }

        if (std::optional<bool> const done = ResolvePendingStep(bot, botGuidLow, outReason))
        {
            ReleaseAuctionGold(botGuidLow);
            return *done;
        }

        if (auto mit = _pendingAhMail.find(botGuidLow); mit != _pendingAhMail.end())
        {
            // The mail adds nothing while the bags already hold the item: it
            // can sit undelivered for an hour, and waiting on it kept the craft
            // leg from using what the player had just traded over.
            bool collected = false;
            if (BagItemCount(bot, mit->second) == 0 &&
                TryCollectPendingAhMail(bot, botGuidLow, mit->second, outReason, collected))
                return collected;
        }

        uint32_t const beforeCount = BagItemCount(bot, itemId);
        // The recipe, not a cast that could start: a missing reagent is what
        // this leg exists to source.
        if (uint32_t const spellId = tbhost::prof::FindCraftRecipeForItem(bot, itemId))
        {
            auto hasAllReagents = [&](uint32_t checkSpellId) -> bool
            {
                SpellInfo const* csi = sSpellMgr->GetSpellInfo(checkSpellId, DIFFICULTY_NONE);
                if (!csi)
                    return false;
                for (uint32_t i = 0; i < MAX_SPELL_REAGENTS; ++i)
                {
                    if (csi->Reagent[i] > 0 && csi->ReagentCount[i] > 0)
                    {
                        if (BagItemCount(bot, uint32_t(csi->Reagent[i])) < uint32_t(csi->ReagentCount[i]))
                            return false;
                    }
                }
                return true;
            };

            if (SpellInfo const* si = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE))
            {
                std::optional<OrderRecord> const order = FindOrder(botGuidLow);
                bool bankLane = false;
                if (order && order->guildId && sPlayerbotAIConfig.guildOrderBankWithdraw &&
                    tbhost::guild::GetGuildId(bot) == order->guildId)
                {
                    uint32_t const nowMs = uint32_t(GameTime::GetGameTimeMS());
                    bankLane = !TortoiseBots::GuildOrders::BankLaneBlocked(
                        order->needBankDenied, nowMs, order->bankEmptyMs);
                }
                std::vector<uint32_t> const activeSubOrders = UnfinishedSubOrderItems(botGuidLow);
                std::vector<tbhost::craft_order::ReagentRequirement> reqs;
                tbhost::craft_order::CraftAhBudget const ahBudget =
                    tbhost::craft_order::ResolveCraftAhBudget(hasGoldCap, remainingCopper);
                for (uint32_t i = 0; i < MAX_SPELL_REAGENTS; ++i)
                {
                    if (si->Reagent[i] <= 0 || si->ReagentCount[i] <= 0)
                        continue;
                    uint32_t const rId = uint32_t(si->Reagent[i]);
                    uint32_t const need = uint32_t(si->ReagentCount[i]);
                    uint32_t const have = BagItemCount(bot, rId);
                    if (have < need && HasMailWithItem(bot, rId))
                    {
                        _pendingAhMail[botGuidLow] = rId;
                        bool collected = false;
                        if (TryCollectPendingAhMail(bot, botGuidLow, rId, outReason, collected))
                            return collected;
                    }
                    tbhost::craft_order::ReagentRequirement r;
                    r.itemId = rId;
                    r.needPerCraft = need;
                    r.inBags = have;
                    // A ticked (bring=) reagent is the giver's to supply: no
                    // sub-craft, node or auction leg may fetch it. The bank
                    // stays open, because a delivery through the guild bank is
                    // collected like any other need item; bags and mail are
                    // counted above.
                    bool const giverBrings = order && BringTickedBlocksLeg(order->bringItems, rId);
                    if (have < need)
                    {
                        if (!giverBrings)
                        {
                            uint32_t const subSpell = tbhost::prof::FindCraftSpellForItem(bot, rId);
                            r.canCraftSub = (subSpell != 0 && hasAllReagents(subSpell));
                            r.canGather = tbhost::prof::HasGatherableNodeInSight(bot, 150.0f, rId);
                            r.canBuyAh = ahBudget.canBuy && AuctionBuy().CanBuyOnAuction(botGuidLow, rId, ahBudget.maxCopper);
                        }
                        r.canBank = bankLane && order &&
                            tbhost::guild::BankItemCount(order->guildId, rId) > 0;
                        r.blocked = (order && NeedListHas(order->needItems, rId)) ||
                            std::find(activeSubOrders.begin(), activeSubOrders.end(), rId) != activeSubOrders.end();
                    }
                    reqs.push_back(r);
                }

                tbhost::craft_order::CraftReagentDecision rdec =
                    tbhost::craft_order::DecideCraftReagentStep(reqs);
                if (rdec.action == tbhost::craft_order::CraftReagentAction::WithdrawBank && order)
                {
                    // The bank leg is tried first; a refusal (or no banker in
                    // reach) hands the tick back to the normal legs below.
                    bool walking = false;
                    bool const banked = TryWithdrawFromBank(bot, botGuidLow, *order, rdec.reagentItemId,
                        rdec.missingCount, outReason, walking);
                    if (walking)
                        return false;
                    if (banked)
                    {
                        // A direct sub-order delivered this reagent to the
                        // bank: the row stops covering the item now that it
                        // reached the parent's bags.
                        SubOrderDelivered(botGuidLow, rdec.reagentItemId);
                        ReleaseAuctionGold(botGuidLow);
                        return true;
                    }
                    // The bank look failed (no banker, a refused tab or a
                    // stale empty count): the bank lane is off for this pass,
                    // and this component steps aside so the ladder can work
                    // the others. A later tick retries the bank.
                    for (tbhost::craft_order::ReagentRequirement& r : reqs)
                        r.canBank = false;
                    for (tbhost::craft_order::ReagentRequirement& r : reqs)
                        if (r.itemId == rdec.reagentItemId)
                            r.blocked = true;
                    rdec = tbhost::craft_order::DecideCraftReagentStep(reqs);
                }

                // A missing reagent none of the legs can reach is the giver's
                // to bring, unless a guild supplier can make or farm it: the
                // craft leg reports that one and the order tick queues the
                // sub-order. Only a reagent no supplier can take, or one whose
                // delegation already failed (it is on the need list or a child
                // already covers it), parks the parent on the need list.
                bool anySourceable = false;
                bool anyDelegatable = false;
                bool anySubOrder = false;
                std::vector<NeedItem> blocked;
                bool const canDelegate = order && order->guildId && sPlayerbotAIConfig.guildOrderSubOrders;
                for (tbhost::craft_order::ReagentRequirement const& r : reqs)
                {
                    if (r.needPerCraft == 0 || r.inBags >= r.needPerCraft)
                        continue;
                    if (r.canBank || r.canCraftSub || r.canBuyAh || r.canGather)
                    {
                        anySourceable = true;
                        continue;
                    }
                    // Supplied elsewhere (the player's list or a running
                    // sub-order): the ladder skips it and it must not park
                    // the parent.
                    if (r.blocked)
                    {
                        if (std::find(activeSubOrders.begin(), activeSubOrders.end(), r.itemId) != activeSubOrders.end())
                            anySubOrder = true;
                        continue;
                    }
                    if (canDelegate && !BringTickedBlocksLeg(order->bringItems, r.itemId))
                    {
                        anyDelegatable = true;
                        continue;
                    }
                    blocked.push_back(NeedItem{ r.itemId, r.needPerCraft - r.inBags });
                }
                if (!blocked.empty())
                {
                    bool const bankDenied = order && order->needBankDenied;
                    if (!anySourceable && !anyDelegatable && !anySubOrder && order)
                    {
                        std::vector<NeedItem> list = order->needItems;
                        for (NeedItem const& need : blocked)
                            MergeNeedItem(list, need.itemId, need.count);
                        tbhost::guild_orders::SetNeedItems(botGuidLow, list, bankDenied);
                        FlushNeedWhisper(botGuidLow);
                        ReleaseAuctionGold(botGuidLow);
                        outReason = "needitems";
                        return false;
                    }
                    for (NeedItem const& need : blocked)
                        AddNeedItem(botGuidLow, need.itemId, need.count, bankDenied);
                    FlushNeedWhisper(botGuidLow);
                    for (tbhost::craft_order::ReagentRequirement& r : reqs)
                        for (NeedItem const& need : blocked)
                            if (r.itemId == need.itemId)
                                r.inBags = r.needPerCraft;
                    rdec = tbhost::craft_order::DecideCraftReagentStep(reqs);
                }
                if (rdec.action == tbhost::craft_order::CraftReagentAction::CraftSub)
                {
                    ReleaseAuctionGold(botGuidLow);
                    uint32_t const subSpell = tbhost::prof::FindCraftSpellForItem(bot, rdec.reagentItemId);
                    std::string stateOut, detail;
                    if (subSpell && tbhost::prof::StartCraft(bot, subSpell, 1, 0, stateOut, detail))
                    {
                        _pending[botGuidLow] = { rdec.reagentItemId, BagItemCount(bot, rdec.reagentItemId), true };
                        outReason = "casting";
                        return false;
                    }
                    outReason = stateOut.empty() ? "craft-failed" : stateOut;
                    return false;
                }
                if (rdec.action == tbhost::craft_order::CraftReagentAction::Gather)
                {
                    ReleaseAuctionGold(botGuidLow);
                    std::string stateOut, detail;
                    if (tbhost::prof::StartGatherNearest(bot, 150.0f, 0, stateOut, detail, rdec.reagentItemId))
                    {
                        _pending[botGuidLow] = { rdec.reagentItemId, BagItemCount(bot, rdec.reagentItemId), false };
                        outReason = tbhost::prof::ActiveErrandPhase(bot);
                        return false;
                    }
                    outReason = stateOut.empty() ? "gather-failed" : stateOut;
                    return false;
                }
                if (rdec.action == tbhost::craft_order::CraftReagentAction::BuyAh)
                {
                    if (AuctionBuy().StepBuyOnAuction(botGuidLow, rdec.reagentItemId, rdec.missingCount, ahBudget.maxCopper, outReason))
                    {
                        _pendingAhMail[botGuidLow] = rdec.reagentItemId;
                        outReason = "walking";
                    }
                    return false;
                }
                if (rdec.action == tbhost::craft_order::CraftReagentAction::MissingReagents)
                {
                    ReleaseAuctionGold(botGuidLow);
                    // The craft leg asks for the whole remaining run, not one
                    // craft's share: a child (or the giver) then fetches the
                    // reagent once instead of round after round.
                    uint32_t requestCount = rdec.missingCount;
                    for (tbhost::craft_order::ReagentRequirement const& r : reqs)
                        if (r.itemId == rdec.reagentItemId)
                        {
                            requestCount = tbhost::craft_order::ReagentRunShortfall(r.needPerCraft, r.inBags,
                                wantCount);
                            break;
                        }
                    // A ticked reagent nothing local could supply is the
                    // giver's remainder: it joins the need list so the player
                    // sees the count, instead of delegating or spinning on it.
                    if (order && BringTickedBlocksLeg(order->bringItems, rdec.reagentItemId))
                        AddNeedItem(botGuidLow, rdec.reagentItemId, requestCount);
                    else
                        _missingReagent[botGuidLow] = { rdec.reagentItemId, requestCount };
                    outReason = "missing-reagents";
                    return false;
                }
            }

            ReleaseAuctionGold(botGuidLow);
            std::string stateOut, detail;
            if (tbhost::prof::StartCraft(bot, spellId, 1, 0, stateOut, detail))
            {
                _pending[botGuidLow] = { itemId, beforeCount, true };
                outReason = "casting";
                return false;
            }
            outReason = stateOut.empty() ? "craft-failed" : stateOut;
            return false;
        }

        ReleaseAuctionGold(botGuidLow);
        return StepFarmItem(bot, botGuidLow, itemId, outReason);
    }

    bool CanFarm(uint32_t botGuidLow, uint32_t itemId) const override
    {
        Player* bot = FindOnlineBot(botGuidLow);
        return bot && FarmAbilityFor(bot, itemId).canFarm;
    }

    bool StepFarm(uint32_t botGuidLow, uint32_t itemId, std::string& outReason) override
    {
        Player* bot = FindOnlineBot(botGuidLow);
        if (!bot)
        {
            ClearPending(botGuidLow);
            outReason = "not-in-world";
            return false;
        }
        if (tbhost::prof::HasActiveErrand(bot))
        {
            outReason = tbhost::prof::ActiveErrandPhase(bot);
            return false;
        }
        if (std::optional<bool> const done = ResolvePendingStep(bot, botGuidLow, outReason))
        {
            // The last local node attempt ended without the item: one miss
            // sends the next tick to the planned zone instead of the same
            // spot the bot may not be able to reach.
            if (!*done && outReason == "gather-no-item")
                tbhost::guild_order_farm::NoteGatherMiss(botGuidLow, itemId);
            return *done;
        }
        return StepFarmItem(bot, botGuidLow, itemId, outReason);
    }

private:
    // Take the missing reagent from the guild bank. A banker within reach is
    // walked to (outWalking) and a refused tab keeps the bank lane off this
    // order for the retry window; both answers leave the normal legs to run
    // once the helper returns false. True with outReason "bank-withdraw" when
    // stock reached the bags.
    bool TryWithdrawFromBank(Player* bot, uint32_t botGuidLow, OrderRecord const& order, uint32_t itemId,
        uint32_t want, std::string& outReason, bool& outWalking)
    {
        outWalking = false;
        if (!want || !order.guildId || tbhost::guild::GetGuildId(bot) != order.guildId)
            return false;
        // No bought tab and no withdrawal right for the bot's rank means the
        // core would refuse the move; do not walk to a vault for it.
        if (!tbhost::guild_order_access::HasUsableGuildBank(bot, order.guildId,
                tbhost::guild_order_access::GuildBankOp::Withdraw))
        {
            outReason = "no-bank";
            return false;
        }
        GameObject* banker = tbhost::guild::FindGuildBanker(bot, kW2MaxVisitDistYd);
        if (!banker)
        {
            // The reagent is in the bank but no banker is in sight: a craft
            // order standing in the field must walk to one, exactly like a
            // finished delivery, or the banked reagent never reaches its bags.
            std::string travelReason;
            if (tbhost::guild_order_deliver::StepTravel(bot, botGuidLow, order.guildId, itemId, travelReason,
                    tbhost::guild_order_deliver::TravelMode::BankerOnly))
            {
                outReason = travelReason.empty() ? "walking" : travelReason;
                outWalking = true;
                return false;
            }
            outReason = "no-banker"; // the normal legs run here
            return false;
        }
        if (!bot->GetGameObjectIfCanInteractWith(banker->GetGUID(), GAMEOBJECT_TYPE_GUILD_BANK))
        {
            bot->GetMotionMaster()->MovePoint(0, banker->GetPositionX(), banker->GetPositionY(), banker->GetPositionZ());
            outReason = "walking";
            outWalking = true;
            return false;
        }

        std::vector<tbhost::guild::BankItemStack> const stacks = tbhost::guild::BankItemStacks(order.guildId, itemId);
        if (stacks.empty())
        {
            // The cached count outlived the stack: an empty look is not a
            // rank refusal, so the lane stays open and the normal legs run.
            tbhost::guild_order_deliver::ClearTrip(bot);
            outReason = "bank-empty";
            return false;
        }

        uint32_t moved = 0;
        uint32_t remaining = want;
        bool refused = false;
        for (tbhost::guild::BankItemStack const& stack : stacks)
        {
            if (!remaining)
                break;
            uint32_t const take = std::min(stack.count, remaining);
            std::string failReason;
            uint32_t const got = tbhost::guild::WithdrawItem(bot, banker->GetGUID(), stack.tabId, stack.slotId,
                itemId, take, &failReason);
            if (!got)
            {
                if (failReason == "bags-full")
                {
                    outReason = failReason;
                    break;
                }
                // This tab refused (rank right or daily slot budget). Another
                // stack may sit in a tab the rank can use, so try it before
                // the lane is called refused.
                refused = true;
                continue;
            }
            moved += got;
            remaining = got >= remaining ? 0 : remaining - got;
        }

        if (!moved)
        {
            tbhost::guild_order_deliver::ClearTrip(bot);
            if (!refused)
                return false;
            // One refusal keeps the bank lane off the order for the retry
            // window: one probe per ten minutes, never one per tick.
            uint32_t const nowMs = uint32_t(GameTime::GetGameTimeMS());
            if (std::optional<OrderRecord> row = FindOrder(botGuidLow))
            {
                row->needBankDenied = true;
                row->bankEmptyItemId = itemId;
                row->bankEmptyMs = nowMs;
                GiveOrder(*row);
            }
            outReason = "bank-denied";
            TC_LOG_INFO("tortoisebots", "[W9] bank-denied bot={} guild={} item={}: the tabs refused the withdraw; the normal legs run",
                bot->GetName(), order.guildId, itemId);
            return false;
        }
        // Stock reached the bags: a stale denial must not keep the rest of the
        // order off a lane that now works.
        if (order.needBankDenied || order.bankEmptyItemId)
        {
            if (std::optional<OrderRecord> row = FindOrder(botGuidLow))
            {
                row->needBankDenied = false;
                row->bankEmptyItemId = 0;
                row->bankEmptyMs = 0;
                GiveOrder(*row);
            }
        }
        outReason = "bank-withdraw";
        tbhost::guild_order_deliver::ClearTrip(bot);
        return true;
    }

    // The farm leg's whole supply: the mailbox, a fishing spot or a node in
    // sight. A farm order never crafts, never buys and never delegates.
    bool StepFarmItem(Player* bot, uint32_t botGuidLow, uint32_t itemId, std::string& outReason)
    {
        uint32_t const beforeCount = BagItemCount(bot, itemId);

        // A mob that pulled the bot is the bot's fight: the order waits it out instead
        // of walking the bot off the spot (or off a mailbox run).
        if (bot->IsInCombat())
        {
            outReason = "fighting";
            return false;
        }

        // Three deaths in the zone the bot stands in move it to the next plan
        // entry, before it recovers or looks for a node: the travel step alone
        // only ran when nothing was in reach, so a bot gathering beside the
        // mobs that killed it never met the rule.
        if (tbhost::guild_order_farm::DeathMovesFarmZone(bot, botGuidLow, itemId))
        {
            outReason = "zone-move";
            return false;
        }

        // Mail still in transit is not supply yet: waiting on it would park the
        // order for up to an hour, so the farm leg gathers instead.
        if (HasDeliverableMailWithItem(bot, itemId))
        {
            // The mailbox leg owns the bot while it lasts: a farm trip would
            // fight it for the same move.
            tbhost::guild_order_farm::ClearTrip(bot);
            bool collected = false;
            std::string mailReason;
            bool const touched = TryCollectMailItem(bot, botGuidLow, itemId, mailReason, collected, false);
            if (touched && collected)
            {
                outReason = mailReason;
                return true;
            }
            if (touched && mailReason == "walking")
            {
                outReason = mailReason;
                return false;
            }
            // No mailbox in reach right now: the farm leg gathers instead of
            // parking the order on mail it cannot fetch.
        }

        // Back from the spirit healer (or hurt to half or less: the core's
        // corpse reclaim revives at exactly 50%) the bot rests and starts no
        // fight (the AI's own gate), but it does not wait out the sickness in
        // the camp that killed it: with the plan elsewhere the travel leg
        // walks or flies it there while it heals.
        if (bot->IsAlive() && !bot->IsInCombat() &&
            OrderNeedsRecovery(bot->HasAura(SPELL_ID_PASSIVE_RESURRECTION_SICKNESS),
                bot->GetHealthPct()))
        {
            std::optional<OrderRecord> const row = FindOrder(botGuidLow);
            if (row && row->farmZoneId &&
                tbhost::guild_order_farm::BotFarmZoneId(bot) != row->farmZoneId)
            {
                std::string travelReason;
                if (tbhost::guild_order_farm::StepTravel(bot, botGuidLow, itemId, travelReason))
                {
                    outReason = "recovering";
                    return false;
                }
            }
            tbhost::guild_order_farm::ClearTrip(bot);
            outReason = "recovering";
            return false;
        }

        // Junk fishing pools carry herbs too (Peacebloom): fish only when no
        // node or planned farm zone can supply the item.
        if (!tbhost::prof::HasGatherableNodeInSight(bot, 150.0f, itemId) &&
            !tbhost::guild_order_farm::HasFarmPlan(bot, itemId) &&
            tbhost::fishing::CanFishOrder(bot, itemId))
        {
            tbhost::guild_order_farm::ClearTrip(bot);
            std::string fishReason;
            if (tbhost::fishing::StartOrderErrand(bot, itemId, fishReason))
            {
                _pending[botGuidLow] = { itemId, beforeCount, false, true };
                outReason = "fishing";
                return false;
            }
            // The item is fishing loot, not a node: do not fall through to
            // the gather search that cannot find it and would hide the reason.
            outReason = fishReason.empty() ? "no-water" : fishReason;
            return false;
        }

        std::string stateOut, detail;
        bool const localBlocked = tbhost::guild_order_farm::LocalGatherBlocked(botGuidLow, itemId);
        // A local node is the planned zone's work. While the order's zone is
        // elsewhere the trip to it owns the bot: a node in sight on the way
        // chained the bot across the continent (a Stonetalon order walked
        // 2,000 yd the wrong way through Desolace), and a node it could not
        // reach kept the leg from ever travelling (the Azshara plateau).
        std::optional<OrderRecord> const zoneRow = FindOrder(botGuidLow);
        bool const inFarmZone = !zoneRow || FarmZoneOwnsLocalGather(zoneRow->farmZoneId,
            tbhost::guild_order_farm::BotFarmZoneId(bot));
        if (!localBlocked && inFarmZone &&
            tbhost::prof::StartGatherNearest(bot, 150.0f, 0, stateOut, detail, itemId))
        {
            // A landed node serves the planned zone: the failed-search streak
            // starts over.
            TortoiseBots::GuildOrders::NoteSearchLanded(botGuidLow);
            tbhost::guild_order_farm::NoteGatherLanded(botGuidLow, itemId);
            _pending[botGuidLow] = { itemId, beforeCount, false };
            outReason = tbhost::prof::ActiveErrandPhase(bot);
            return false;
        }

        // No node in reach: walk to the planned farm zone (or the next spawn
        // point of the one the order already works).
        std::string travelReason;
        if (tbhost::guild_order_farm::StepTravel(bot, botGuidLow, itemId, travelReason))
        {
            outReason = "walking";
            return false;
        }
        outReason = travelReason.empty() ? "cannot: travel" : travelReason;
        return false;
    }
};

// A real player in the bot's group: a move must not pull the bot away from it
// (the same gate the enchant capital trip uses).
bool GroupedWithRealPlayer(Player* bot)
{
    Group* group = bot ? bot->GetGroup() : nullptr;
    if (!group)
        return false;
    for (GroupReference const& ref : group->GetMembers())
    {
        Player* member = ref.GetSource();
        if (member && member != bot && member->GetSession() && !member->GetSession()->IsBot())
            return true;
    }
    return false;
}

// The bot's own travel plan would walk it away from the counter it was just
// flown to: the order tick owns the trip until the purchase lands.
void DropTravelTarget(Player* bot)
{
    PlayerbotAI* ai = bot ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr;
    ai::AiObjectContext* context = ai ? ai->GetAiObjectContext() : nullptr;
    ai::Value<ai::TravelTarget*>* holder = context ? context->GetValue<ai::TravelTarget*>("travel target") : nullptr;
    ai::TravelTarget* target = holder ? holder->Get() : nullptr;
    if (!target)
        return;
    sTravelMgr.SetNullTravelTarget(target);
    target->SetStatus(ai::TravelStatus::TRAVEL_STATUS_EXPIRED);
    target->SetExpireIn(1000);
}

uint32_t BotFactionGroupMask(Player* bot)
{
    FactionTemplateEntry const* faction = bot ? sFactionTemplateStore.LookupEntry(bot->GetFaction()) : nullptr;
    return faction ? uint32_t(faction->FactionGroup) : 0;
}

// The bot may run its own trip: an autonomous alt travels like a pool bot; an
// owned companion or a hire follows its player instead (the gate the farm
// leg's travel and the enchant trip answer to).
bool OrderBotMayFly(Player* bot)
{
    if (!bot)
        return false;
    if (TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID()))
        return true;
    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!ai || ai->HasRealPlayerMaster())
        return false;
    return sRandomBotFacade.IsFreeBot(bot);
}

// Whether the bot may be flown to a counter right now: alive, alone and out
// of combat/instances/taxis (the enchant capital trip's gates), allowed its
// own travel (a master-bound bot follows its player), and its house has a
// spawn to go to. Read by the probe so a bot that cannot travel is not
// offered an auction leg it never reaches.
bool MayFlyToAuctioneer(Player* bot)
{
    if (!bot || !bot->GetSession() || bot->IsBeingTeleported())
        return false;
    if (!OrderBotMayFly(bot))
        return false;
    using namespace TortoiseBots::EnchantCapital;
    Map* map = bot->GetMap();
    bool const inInstance = map && (map->IsDungeon() || map->IsRaid() || map->IsBattlegroundOrArena());
    if (CanTeleportNow(bot->IsInCombat(), inInstance, GroupedWithRealPlayer(bot), bot->IsAlive(),
            bot->IsInFlight()) != TeleportWait::Ok)
        return false;
    AuctionHouseObject* house = sAuctionMgr->GetAuctionsMap(bot->GetFaction());
    uint32_t const houseId = house ? house->GetAuctionHouseId() : 0;
    return TortoiseBots::GuildOrders::NearestAuctioneerSpawn(tbhost::travel::AuctionHouseSpawns(),
        bot->GetMapId(), houseId, BotFactionGroupMask(bot), bot->GetPositionX(),
        bot->GetPositionY()).has_value();
}

// An order bot can stand anywhere in the world when its order needs the
// auction house: fly it to the nearest counter of the house it buys from
// instead of waiting out a walk the ladder never plans for. Returns false
// when the bot may not move now (the leg then keeps its normal clocks).
bool TeleportToAuctioneer(Player* bot)
{
    if (!MayFlyToAuctioneer(bot))
        return false;
    AuctionHouseObject* house = sAuctionMgr->GetAuctionsMap(bot->GetFaction());
    uint32_t const houseId = house ? house->GetAuctionHouseId() : 0;
    auto const& spawns = tbhost::travel::AuctionHouseSpawns();
    std::optional<std::size_t> const pick = TortoiseBots::GuildOrders::NearestAuctioneerSpawn(spawns,
        bot->GetMapId(), houseId, BotFactionGroupMask(bot), bot->GetPositionX(), bot->GetPositionY());
    if (!pick)
        return false;
    TortoiseBots::GuildOrders::AuctioneerSpawn const& spawn = spawns[*pick];
    if (bot->IsMounted())
        bot->Dismount();
    bot->StopMoving();
    tbhost::guild_order_farm::ClearTrip(bot);
    DropTravelTarget(bot);
    bool const moved = bot->TeleportTo(spawn.mapId, spawn.x, spawn.y, spawn.z, spawn.o);
    if (moved)
        TC_LOG_INFO("tortoisebots", "[W9] auction-trip bot={} map={} x={} y={} z={}: no auctioneer in reach, flying to the house",
            bot->GetName(), spawn.mapId, spawn.x, spawn.y, spawn.z);
    return moved;
}

class HostAuctionBuyProvider final : public IAuctionBuyProvider
{
    struct GoldTopUpFailure
    {
        uint32_t auctionId = 0;
        uint64_t atMs = 0;
    };

    // One auction leg in progress. `legStartedMs` is the travel cap, started
    // when the leg opens; `reachStartedMs` is the 120 s reach clock, started
    // only once an auctioneer is in sight. Both clear when the bot reaches a
    // counter. `usedSinceCheck` lets the order tick close a leg the previous
    // tick did not use, which is what makes a new entry a new visit.
    // `teleported` keeps the leg from flying to the house twice.
    struct LegVisit
    {
        uint32_t itemId = 0;
        uint32_t legStartedMs = 0;
        uint32_t reachStartedMs = 0;
        bool open = false;
        bool usedSinceCheck = false;
        bool teleported = false;
    };

    // Per bot, memory only: a restart starts a fresh round. The ledger rows
    // and the surplus the auction house is holding are the durable half.
    struct AuctionMemory
    {
        uint64_t roundCreatedAt = 0;
        std::unordered_map<uint32_t, AuctionLegCycle> cycles; // per reagent
        LegVisit visit;
        uint32_t relistItemId = 0;
        uint32_t relistCount = 0;
        uint32_t relistUnitPrice = 0;
    };

    enum class CounterResult : uint8_t
    {
        Reached,
        Walking,
        Unreachable,
    };

    // The reach clock starts once a counter is this close, not the moment the
    // 300 yd visit search finds the city's house.
    static constexpr float kAuctionCityYd = 100.0f;

    AuctionMemory& MemoryFor(uint32_t botGuidLow)
    {
        std::optional<OrderRecord> const row = FindOrder(botGuidLow);
        uint64_t const round = row ? row->createdAt : 0;
        AuctionMemory& mem = _memory[botGuidLow];
        if (mem.roundCreatedAt != round)
        {
            mem = AuctionMemory{};
            mem.roundCreatedAt = round;
        }
        return mem;
    }

    AuctionMemory const* FindMemory(uint32_t botGuidLow) const
    {
        auto const it = _memory.find(botGuidLow);
        return it != _memory.end() ? &it->second : nullptr;
    }

    static bool LegOpenFor(AuctionMemory const& mem, uint32_t itemId)
    {
        return mem.visit.open && mem.visit.itemId == itemId;
    }

    static AuctionLegCycle& CycleFor(AuctionMemory& mem, uint32_t itemId)
    {
        return mem.cycles[itemId];
    }

    // The leg is over: the ladder may try the reagent's counter once more,
    // and nothing is timed any further.
    static void CloseVisit(AuctionMemory& mem)
    {
        if (mem.visit.open)
            NoteAuctionLadderEnd(CycleFor(mem, mem.visit.itemId), mem.visit.itemId);
        mem.visit = LegVisit{};
    }

    // The hand-off cause goes on the order row under the auction leg, so
    // `.tb guildorder steps` names whether the counter was unreachable or had
    // nothing that fit.
    static void NoteAuctionHandoff(uint32_t botGuidLow, uint32_t itemId, OrderReason reason)
    {
        std::optional<OrderRecord> row = FindOrder(botGuidLow);
        if (!row || row->cancelled || row->state != OrderState::Working || row->reason == reason)
            return;
        row->reason = reason;
        row->supplyStep = SupplyStep::AuctionHouse;
        row->supplyItemId = itemId;
        GiveOrder(*row);
    }

    // The two clocks of the auction leg. A counter in interact range clears
    // them; a house in sight starts the reach clock; the travel cap bounds the
    // walk from the leg's entry.
    static CounterResult ReachCounter(Player* bot, AuctionMemory& mem, uint32_t nowMs,
        Creature*& auctioneer, std::string& outReason)
    {
        auctioneer = tbhost::ah::FindNearestFactionAuctioneer(bot, kW2MaxVisitDistYd);
        if (!auctioneer)
        {
            // Nothing in reach: an order bot can be anywhere in the world, so
            // the leg flies to its house's counter once. Without this the
            // ladder would hand a reagent that is plainly on the auction
            // house to a sub-order or the need list without ever trying.
            if (!mem.visit.teleported && TeleportToAuctioneer(bot))
            {
                mem.visit.teleported = true;
                mem.visit.usedSinceCheck = true;
                outReason = "walking";
                return CounterResult::Walking;
            }
            if (AuctionLegTravelCapped(mem.visit.legStartedMs, nowMs))
            {
                outReason = "noauctioneer";
                return CounterResult::Unreachable;
            }
            outReason = "cannot: travel";
            return CounterResult::Walking;
        }
        if (!tbhost::ah::NpcIfCanInteract(bot, auctioneer->GetGUID()))
        {
            if (bot->GetDistance(auctioneer) <= kAuctionCityYd && !mem.visit.reachStartedMs)
                mem.visit.reachStartedMs = nowMs;
            if (AuctionUnreachableElapsed(mem.visit.reachStartedMs, nowMs) ||
                AuctionLegTravelCapped(mem.visit.legStartedMs, nowMs))
            {
                outReason = "noauctioneer";
                return CounterResult::Unreachable;
            }
            bot->GetMotionMaster()->MovePoint(0, auctioneer->GetPositionX(), auctioneer->GetPositionY(),
                auctioneer->GetPositionZ());
            outReason = "walking";
            return CounterResult::Walking;
        }
        mem.visit.legStartedMs = 0;
        mem.visit.reachStartedMs = 0;
        mem.visit.usedSinceCheck = true;
        return CounterResult::Reached;
    }

    // Listings as the pick policy sees them. A commodity can be bought for
    // exactly the miss, so a listing that covers it is priced for the miss; a
    // plain item auction is bought whole and may leave a surplus.
    std::vector<AuctionListing> CandidatesFrom(Player* bot, uint32_t botGuidLow,
        std::vector<tbhost::ah::AhListingView> const& listings, uint32_t missing, uint32_t maxCopper,
        uint64_t drawable) const
    {
        std::vector<AuctionListing> out;
        for (tbhost::ah::AhListingView const& l : listings)
        {
            if (l.isOwn || l.unitPrice == 0 || !l.count)
                continue;
            uint64_t unit = l.unitPrice;
            uint32_t count = l.count;
            uint64_t buyout = l.buyoutPrice;
            if (l.isCommodity)
            {
                count = std::min<uint32_t>(l.count, missing);
                if (!count)
                    continue;
                buyout = l.unitPrice * uint64_t(count);
            }
            else
                unit = l.buyoutPrice / l.count;
            uint64_t const budget = SpendableFor(botGuidLow, bot, maxCopper, l.auctionId, drawable);
            if (buyout > budget)
                continue;
            uint64_t const ceiling = PriceCeiling(l.itemId);
            if (ceiling && unit > ceiling)
                continue;
            out.push_back(AuctionListing{ l.auctionId, l.itemId,
                uint32_t(std::min<uint64_t>(buyout, UINT32_MAX)), count });
        }
        return out;
    }

    static uint32_t LowestListingUnitPrice(Player* bot, Creature* auctioneer, uint32_t itemId)
    {
        uint32_t lowest = 0;
        for (tbhost::ah::AhListingView const& l : tbhost::ah::QueryMarketByItemId(bot, auctioneer, itemId))
        {
            if (!l.unitPrice || l.isOwn)
                continue;
            uint32_t const unit = uint32_t(std::min<uint64_t>(l.unitPrice, UINT32_MAX));
            if (!lowest || unit < lowest)
                lowest = unit;
        }
        return lowest;
    }

    // The listing a banker leg last failed for, and whether its cooldown still
    // runs: the rank right, the daily limit and the bank's balance do not
    // change tick to tick, so neither leg is worth repeating.
    uint32_t FailedAuctionId(uint32_t botGuidLow) const
    {
        auto const it = _goldTopUpFailed.find(botGuidLow);
        return it != _goldTopUpFailed.end() ? it->second.auctionId : 0;
    }

    bool GoldTopUpCooling(uint32_t botGuidLow) const
    {
        auto const it = _goldTopUpFailed.find(botGuidLow);
        return it != _goldTopUpFailed.end() &&
            guild_order_supply::BankTopUpCoolingDown(GameTime::GetGameTimeMS(), it->second.atMs);
    }

    // Guild gold the next banker visit could still add for this order: the cap
    // less what the bot already holds. The bank's balance and the daily limit
    // are the core's answer when the withdrawal runs.
    uint64_t GuildGoldDrawable(uint32_t botGuidLow, Player* bot) const
    {
        if (!sPlayerbotAIConfig.guildOrderBankGold)
            return 0;
        std::optional<OrderRecord> const row = FindOrder(botGuidLow);
        if (!row || row->cancelled || !row->guildId || row->guildId != bot->GetGuildId() ||
            !row->hasGoldCap || !GiverStillMayDraw(*row))
            return 0;
        bool const giverMayDraw = GiverStillMayDraw(*row);
        uint32_t const capLeft = guild_order_supply::OrderCapRemaining(row->hasGoldCap, row->goldCap,
            row->ahGoldSpent, row->guildGoldWithdrawn, row->guildGoldHeld);
        Guild* guild = sGuildMgr->GetGuildById(row->guildId);
        uint64_t const bankMoney = guild ? guild->GetBankMoney() : 0;
        return guild_order_supply::GuildGoldDrawableAmount(row->giverCanWithdrawGold,
            giverMayDraw, row->hasGoldCap, capLeft, row->guildGoldHeld, bankMoney);
    }

    // What a listing may cost: the purse plus what a banker trip could add for
    // it, never past the order's cap (0 maxCopper = no cap). A listing whose
    // banker leg already moved nothing gets the purse alone, and unrefunded
    // guild gold owed from an earlier order is kept out of the budget.
    uint64_t SpendableFor(uint32_t botGuidLow, Player* bot, uint32_t maxCopper, uint32_t auctionId,
        uint64_t drawable) const
    {
        bool const legSpent = auctionId != 0 && FailedAuctionId(botGuidLow) == auctionId;
        uint64_t const guildAdd = (drawable && !legSpent && !GoldTopUpCooling(botGuidLow)) ? drawable : 0;
        uint32_t const priorDebt = PendingGuildGoldRefund(botGuidLow, bot->GetGuildId());
        uint64_t const purse = bot->GetMoney();
        uint64_t const usablePurse = purse > priorDebt ? purse - priorDebt : 0;
        uint64_t spendable = usablePurse + guildAdd;
        if (maxCopper > 0)
            spendable = std::min<uint64_t>(spendable, maxCopper);
        return spendable;
    }

    // The highest unit price the order will pay: the item's market/vendor
    // reference, so an uncapped order never pays an absurd listing.
    static uint64_t PriceCeiling(uint32_t itemId)
    {
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
        if (!proto)
            return 0;
        return ai::AhComputeMaxUnitPrice(tbhost::ah::UnitValue(proto), proto->GetBuyPrice(), proto->GetSellPrice());
    }

public:
    bool CanBuyOnAuction(uint32_t botGuidLow, uint32_t itemId, uint32_t maxCopper) const override
    {
        Player* bot = FindOnlineBot(botGuidLow);
        if (!bot)
            return false;
        // A surplus ready to relist needs the counter, not a listing: the trip
        // posts the stack the order already owns.
        AuctionMemory const* mem = FindMemory(botGuidLow);
        bool const relistPending = mem && mem->relistItemId == itemId && mem->relistCount;
        if (relistPending)
            return BagItemCount(bot, itemId) >= mem->relistCount;
        // A banker leg under way owns the tick: the auctioneer is out of reach
        // for the whole walk, so a precheck that asks the counter here would
        // turn the bot back before it ever resumed the leg. The leg ends on its
        // own trip budget (StepBuyOnAuction drops an ineligible one).
        if (HasBankerLeg(botGuidLow))
            return true;
        // A leg that is open keeps its visit; a closed one may only be tried
        // again while the reagent's cycle allows it.
        if (mem && !LegOpenFor(*mem, itemId))
        {
            auto const cycle = mem->cycles.find(itemId);
            if (cycle != mem->cycles.end() && !AuctionReentryAllowed(cycle->second, itemId))
                return false;
        }
        // The counter need not stand in reach: the house the bot's own
        // auctioneers sell in is priced here, and the leg flies to one of
        // those counters when it is picked (ReachCounter). With a counter in
        // sight the nearby house is read instead, as before. A bot that can
        // neither walk to a counter nor fly to one (a master-bound bot, a
        // dungeon) is not offered the leg: the ladder hands the item on.
        Creature* auctioneer = tbhost::ah::FindNearestFactionAuctioneer(bot, kW2MaxVisitDistYd);
        if (!auctioneer && !MayFlyToAuctioneer(bot))
            return false;
        auto const listings = tbhost::ah::QueryMarketByItemId(bot, auctioneer, itemId);
        if (listings.empty())
            return false;
        // The probe asks whether one unit is affordable; the step itself buys
        // what the miss and the purse allow.
        uint64_t const drawable = GuildGoldDrawable(botGuidLow, bot);
        return !CandidatesFrom(bot, botGuidLow, listings, 1, maxCopper, drawable).empty();
    }

    bool StepBuyOnAuction(uint32_t botGuidLow, uint32_t itemId, uint32_t wantCount, uint32_t maxCopper, std::string& outReason) override
    {
        Player* bot = FindOnlineBot(botGuidLow);
        if (!bot)
        {
            ForgetBot(botGuidLow);
            ReleaseAuctionGold(botGuidLow);
            outReason = "not-in-world";
            return false;
        }
        AuctionMemory& mem = MemoryFor(botGuidLow);

        // The surplus of an oversized purchase is not supply: buy nothing more
        // of the item until the relist trip has posted what the order owns.
        if (mem.relistItemId == itemId && mem.relistCount)
        {
            ReleaseAuctionGold(botGuidLow);
            outReason = "walking";
            return false;
        }

        // A banker leg already under way keeps the tick: the auctioneer is out
        // of reach for the whole walk to the bank, so the check below would
        // turn the bot back before it ever withdrew. Its trip budget ends a
        // walk that cannot reach the bank, and the bot then returns to the
        // counter with its own purse.
        if (HasBankerLeg(botGuidLow))
        {
            std::optional<OrderRecord> const row = FindOrder(botGuidLow);
            if (!row || row->cancelled || !row->guildId || row->guildId != bot->GetGuildId() ||
                !row->hasGoldCap || !GiverStillMayDraw(*row) || !sPlayerbotAIConfig.guildOrderBankGold)
            {
                ForgetBankerLeg(botGuidLow);
                // A right or a cap that went away releases the purse: the
                // refund pass returns whatever the order already holds.
                ReleaseAuctionGold(botGuidLow);
            }
            else
            {
                uint32_t const capLeft = guild_order_supply::OrderCapRemaining(row->hasGoldCap,
                    row->goldCap, row->ahGoldSpent, row->guildGoldWithdrawn, row->guildGoldHeld);
                BankerLegTick const leg = ResumeBankerLeg(botGuidLow, bot, row->guildGoldHeld,
                    capLeft, GameTime::GetGameTimeMS());
                if (leg.result == BankerLegResult::Walking)
                {
                    if (row->guildGoldHeld > 0)
                        ReserveAuctionGold(botGuidLow);
                    outReason = "walking";
                    return false;
                }
                if (leg.result == BankerLegResult::Withdrawn &&
                    !NoteGuildGoldWithdrawn(botGuidLow, bot, leg.bankerGuid, leg.copper))
                {
                    NoteGoldTopUpFailed(botGuidLow, leg.auctionId);
                    outReason = "bank-record-failed";
                    return false;
                }
                else if (leg.result == BankerLegResult::GaveUp)
                    GiveUpBankerLeg(botGuidLow, leg.auctionId, leg.failedTrips, outReason);
                // Either way the auctioneer check below walks the bot back to
                // the counter before it buys.
            }
        }

        if (!wantCount)
        {
            CloseVisit(mem);
            ReleaseAuctionGold(botGuidLow);
            outReason = "done";
            return false;
        }

        // One visit per entry: a leg the previous tick did not use is over,
        // and the reagent's cycle only has two entries a round.
        if (!LegOpenFor(mem, itemId))
        {
            if (!AuctionReentryAllowed(CycleFor(mem, itemId), itemId))
            {
                outReason = "no-listing";
                return false;
            }
            NoteAuctionLegEntered(CycleFor(mem, itemId), itemId);
            mem.visit = LegVisit{};
            mem.visit.itemId = itemId;
            mem.visit.open = true;
            mem.visit.legStartedMs = uint32_t(GameTime::GetGameTimeMS());
        }
        // The leg is used by this tick whether it reached the counter or only
        // walked: the next tick must not mistake the walk for a finished leg.
        mem.visit.usedSinceCheck = true;

        Creature* auctioneer = nullptr;
        CounterResult const reach =
            ReachCounter(bot, mem, uint32_t(GameTime::GetGameTimeMS()), auctioneer, outReason);
        if (reach == CounterResult::Unreachable)
        {
            CloseVisit(mem);
            ReleaseAuctionGold(botGuidLow);
            NoteAuctionHandoff(botGuidLow, itemId, OrderReason::NoAuctioneer);
            return false;
        }
        if (reach == CounterResult::Walking)
        {
            if (auto const row = FindOrder(botGuidLow); row && row->guildGoldHeld > 0)
                ReserveAuctionGold(botGuidLow);
            return false;
        }

        std::vector<tbhost::ah::AhListingView> listings =
            tbhost::ah::QueryMarketByItemId(bot, auctioneer, itemId);
        if (listings.empty())
        {
            CloseVisit(mem);
            ReleaseAuctionGold(botGuidLow);
            NoteAuctionHandoff(botGuidLow, itemId, OrderReason::NoListing);
            outReason = "no-listing";
            return false;
        }

        // Guild gold funds the whole visit once: one banker trip, however many
        // listings the miss takes.
        {
            uint64_t const drawable = GuildGoldDrawable(botGuidLow, bot);
            std::vector<AuctionListing> const planned =
                CandidatesFrom(bot, botGuidLow, listings, wantCount, maxCopper, drawable);
            std::size_t const pick = PickAuctionListing(planned, wantCount);
            if (pick != kNoAuctionListing)
            {
                uint64_t const visitCost = PlannedAuctionVisitCost(planned, wantCount);
                if (visitCost && StepGuildGoldTopUp(botGuidLow, bot, planned[pick].auctionId,
                        uint32_t(std::min<uint64_t>(visitCost, UINT32_MAX)), outReason))
                    return false;
            }
        }

        bool boughtAny = false;
        uint32_t missing = wantCount;
        while (missing)
        {
            uint64_t const drawable = GuildGoldDrawable(botGuidLow, bot);
            std::vector<AuctionListing> const candidates =
                CandidatesFrom(bot, botGuidLow, listings, missing, maxCopper, drawable);
            std::size_t const pick = PickAuctionListing(candidates, missing);
            if (pick == kNoAuctionListing)
                break;
            AuctionListing const& best = candidates[pick];
            auto const viewIt = std::find_if(listings.begin(), listings.end(),
                [&best](tbhost::ah::AhListingView const& l) { return l.auctionId == best.auctionId; });
            if (viewIt == listings.end())
                break;
            tbhost::ah::AhListingView const view = *viewIt;

            uint32_t const units = view.isCommodity ? std::min<uint32_t>(best.count, missing) : best.count;
            uint64_t const moneyBefore = bot->GetMoney();
            std::string failReason;
            bool const ok = view.isCommodity
                ? tbhost::ah::BuyCommodity(bot, auctioneer, view.itemId, units, &failReason)
                : tbhost::ah::BuyItem(bot, auctioneer, view.auctionId, view.buyoutPrice, &failReason);
            if (!ok)
                break;

            // The order paid: guild gold in hand first, the rest own gold.
            uint64_t const after = bot->GetMoney();
            if (moneyBefore > after)
                RecordOrderPurchase(botGuidLow,
                    uint32_t(std::min<uint64_t>(moneyBefore - after, UINT32_MAX)));
            _goldTopUpFailed.erase(botGuidLow);
            boughtAny = true;

            uint32_t const surplus = BuySurplus(units, missing);
            if (surplus)
            {
                // A stack larger than the miss: the surplus goes back to the
                // counter once the bought stack is in the bags.
                mem.relistItemId = itemId;
                mem.relistCount = surplus;
                mem.relistUnitPrice = AuctionUnitPrice(
                    uint32_t(std::min<uint64_t>(view.buyoutPrice, UINT32_MAX)),
                    view.count ? view.count : 1);
            }
            missing = units >= missing ? 0 : missing - units;
            // One search per visit: the picks come off the same snapshot, so
            // a counter that had nothing cannot be camped with re-scans.
            listings.erase(viewIt);
            if (surplus)
                break;
        }

        // Any purchase is progress the caller collects by mail; a visit that
        // bought nothing is the counter's dead end, and the next entry needs
        // the cycle's leave.
        CloseVisit(mem);
        if (boughtAny)
        {
            outReason = "bought";
            return true;
        }
        ReleaseAuctionGold(botGuidLow);
        NoteAuctionHandoff(botGuidLow, itemId, OrderReason::NoListing);
        outReason = "no-affordable-listing";
        return false;
    }

    bool RelistReady(uint32_t botGuidLow, uint32_t& itemId, uint32_t& count) const override
    {
        Player* bot = FindOnlineBot(botGuidLow);
        if (!bot)
            return false;
        AuctionMemory const* mem = FindMemory(botGuidLow);
        if (!mem || !mem->relistItemId || !mem->relistCount ||
            BagItemCount(bot, mem->relistItemId) < mem->relistCount)
            return false;
        itemId = mem->relistItemId;
        count = mem->relistCount;
        return true;
    }

    bool StepRelistOnAuction(uint32_t botGuidLow, std::string& outReason) override
    {
        Player* bot = FindOnlineBot(botGuidLow);
        if (!bot)
        {
            ForgetBot(botGuidLow);
            outReason = "not-in-world";
            return false;
        }
        AuctionMemory& mem = MemoryFor(botGuidLow);
        if (!mem.relistItemId || !mem.relistCount)
        {
            outReason = "no-relist";
            return false;
        }
        uint32_t const itemId = mem.relistItemId;

        // A relist trip is the same purchase's bookkeeping, not a search of
        // the counter: it uses the leg's clocks but never counts a visit.
        if (!LegOpenFor(mem, itemId))
        {
            mem.visit = LegVisit{};
            mem.visit.itemId = itemId;
            mem.visit.open = true;
            mem.visit.legStartedMs = uint32_t(GameTime::GetGameTimeMS());
        }
        mem.visit.usedSinceCheck = true;

        Creature* auctioneer = nullptr;
        CounterResult const reach =
            ReachCounter(bot, mem, uint32_t(GameTime::GetGameTimeMS()), auctioneer, outReason);
        if (reach == CounterResult::Walking)
            return false;
        if (reach == CounterResult::Unreachable)
        {
            // The counter is out of reach: the surplus stays in the bags for
            // the order's delivery leftover path.
            CloseVisit(mem);
            mem.relistItemId = 0;
            mem.relistCount = 0;
            mem.relistUnitPrice = 0;
            NoteAuctionHandoff(botGuidLow, itemId, OrderReason::NoAuctioneer);
            return false;
        }

        auto dropRelist = [&mem, &outReason](char const* reason)
        {
            mem.relistItemId = 0;
            mem.relistCount = 0;
            mem.relistUnitPrice = 0;
            outReason = reason;
            return false;
        };
        Item* stack = FindBagItemByEntry(bot, itemId);
        if (!stack)
            return dropRelist("no-items");
        uint32_t const postCount = std::min<uint32_t>(mem.relistCount, stack->GetCount());
        if (!postCount)
            return dropRelist("no-items");

        uint32_t const unitPrice =
            RelistUnitPriceFromUnit(mem.relistUnitPrice, LowestListingUnitPrice(bot, auctioneer, itemId));
        uint32_t const buyout = RelistTotal(unitPrice, postCount);
        if (!buyout)
            return dropRelist("relist-price");
        uint32_t const deposit = uint32_t(std::min<uint64_t>(
            tbhost::ah::GetDeposit(bot, auctioneer, stack, postCount, kRelistDurationMinutes, true),
            UINT32_MAX));
        // The core scales the listing's run time by Rate.Auction.Time, so the
        // row's expiry has to follow the same clock for the expiry mail to
        // match. The deposit itself is charged on the unscaled run time.
        double const rate = sWorld ? double(sWorld->getRate(RATE_AUCTION_TIME)) : 1.0;
        uint32_t const durationSec = uint32_t(std::min<double>(
            double(kRelistDurationMinutes) * 60.0 * rate, double(UINT32_MAX)));

        std::string failReason;
        if (!tbhost::ah::PostCommodity(bot, auctioneer, stack, postCount, unitPrice,
                kRelistDurationMinutes, &failReason))
            return dropRelist(failReason.empty() ? "relist-failed" : failReason.c_str());

        NoteRelistPosted(botGuidLow, bot->GetGuildId(), itemId, postCount, unitPrice, 0, buyout,
            deposit, durationSec);
        mem.relistCount = postCount >= mem.relistCount ? 0 : mem.relistCount - postCount;
        if (!mem.relistCount) {
            mem.relistItemId = 0;
            mem.relistUnitPrice = 0;
        }
        CloseVisit(mem);
        outReason = "relisted";
        return true;
    }

    void NoteAuctionLegLeft(uint32_t botGuidLow) override
    {
        // Also starts a fresh cycle when the bot's order row was replaced: the
        // tick calls this before any probe, so a new order never inherits the
        // old round's spent visits.
        AuctionMemory& mem = MemoryFor(botGuidLow);
        if (mem.visit.open && !mem.visit.usedSinceCheck)
            CloseVisit(mem);
        mem.visit.usedSinceCheck = false;
    }

    void ForgetBot(uint32_t botGuidLow) override
    {
        _memory.erase(botGuidLow);
        _goldTopUpFailed.erase(botGuidLow);
    }

private:
    // One banker trip funds the visit from the guild bank: the guild pays
    // first, within the order's cap. True while the buy waits for the leg.
    bool StepGuildGoldTopUp(uint32_t botGuidLow, Player* bot, uint32_t auctionId, uint32_t plannedCost,
        std::string& outReason)
    {
        if (!sPlayerbotAIConfig.guildOrderBankGold || !plannedCost)
            return false;
        std::optional<OrderRecord> const row = FindOrder(botGuidLow);
        if (!row || row->cancelled || !row->guildId || row->guildId != bot->GetGuildId())
            return false;
        // Giving orders needs officer notes; spending the bank's gold needs the
        // giver's withdraw-gold right (held when the order was created and
        // still held now) and a gold= cap that bounds the bank's exposure.
        if (!guild_order_supply::GuildGoldFundsOrder(sPlayerbotAIConfig.guildOrderBankGold,
                row->giverCanWithdrawGold, GiverStillMayDraw(*row), row->hasGoldCap))
            return false;
        uint32_t const capLeft = guild_order_supply::OrderCapRemaining(row->hasGoldCap, row->goldCap,
            row->ahGoldSpent, row->guildGoldWithdrawn, row->guildGoldHeld);
        uint32_t const wanted = guild_order_supply::GuildGoldWithdrawPlan(plannedCost, row->guildGoldHeld, capLeft);
        if (!guild_order_supply::GuildGoldTopUpAllowed(auctionId, FailedAuctionId(botGuidLow), wanted,
                sPlayerbotAIConfig.guildOrderBankGold) || GoldTopUpCooling(botGuidLow))
            return false;

        BankerLegTick const leg = StartBankerLeg(botGuidLow, bot, auctionId, plannedCost,
            row->guildGoldHeld, capLeft, GameTime::GetGameTimeMS());
        if (leg.result == BankerLegResult::Walking)
        {
            if (row->guildGoldHeld > 0)
                ReserveAuctionGold(botGuidLow);
            outReason = "walking";
            return true;
        }
        if (leg.result == BankerLegResult::Withdrawn)
        {
            if (!NoteGuildGoldWithdrawn(botGuidLow, bot, leg.bankerGuid, leg.copper))
            {
                // The withdrawal is back in the bank or parked as a refund
                // debt: this listing buys with the purse alone.
                NoteGoldTopUpFailed(botGuidLow, auctionId);
                outReason = "bank-record-failed";
                return false;
            }
            outReason = "bank-gold";
            return true;
        }
        if (leg.result == BankerLegResult::GaveUp)
            GiveUpBankerLeg(botGuidLow, leg.auctionId, leg.failedTrips, outReason);
        return false;
    }

    // The banker leg spent its trip budget: the listing keeps its guild-gold
    // ban, the order says why, and the buy goes ahead with the bot's own gold.
    // Logged once per give-up.
    void GiveUpBankerLeg(uint32_t botGuidLow, uint32_t auctionId, uint32_t failedTrips,
        std::string& outReason)
    {
        NoteGoldTopUpFailed(botGuidLow, auctionId);
        if (std::optional<OrderRecord> row = FindOrder(botGuidLow);
            row && !row->cancelled && row->reason != OrderReason::BankDenied)
        {
            row->reason = OrderReason::BankDenied;
            GiveOrder(*row);
        }
        TC_LOG_WARN("tortoisebots", "[W9] bank-gold blocked bot={} listing={} trips={}: the order pays from its own purse",
            botGuidLow, auctionId, failedTrips);
        outReason = "bank-blocked";
    }

    void NoteGoldTopUpFailed(uint32_t botGuidLow, uint32_t auctionId)
    {
        _goldTopUpFailed[botGuidLow] = GoldTopUpFailure{ auctionId, GameTime::GetGameTimeMS() };
    }

    std::unordered_map<uint32_t, GoldTopUpFailure> _goldTopUpFailed;
    std::unordered_map<uint32_t, AuctionMemory> _memory;
};

// The fastest hand-off for an interim reagent from a sub-order bot to its
// crafting parent: a trade window at arm's length, a mailbox the child can
// walk to, or a guild bank both bots can use. The guild bank stays the
// primary path; only a closer trade or mailbox outranks it.
TortoiseBots::GuildOrders::ReagentHandOff PickReagentHandOff(Player* child, uint64_t guildId,
    uint32_t parentBotGuidLow, tbhost::guild_order_deliver::HandOffDistances& outDistances)
{
    outDistances = tbhost::guild_order_deliver::NearestHandOffDistances(child, guildId);
    Player* parent = FindOnlineBot(parentBotGuidLow);
    TortoiseBots::GuildOrders::ReagentHandOffInput in;
    // The parent is normally online while its order runs; when it is not, the
    // shared bot rank is the same one the child holds, so ask the child.
    Player* withdrawer = parent ? parent : child;
    in.bankUsable = sPlayerbotAIConfig.guildOrderBankWithdraw && child && withdrawer && guildId &&
        tbhost::guild_order_deliver::HasUsableBankTab(child, guildId) &&
        tbhost::guild_order_deliver::HasWithdrawableBankTab(withdrawer, guildId);
    in.mailReachable = outDistances.mailYd != TortoiseBots::GuildOrders::kNoHandOffDistance;
    in.bankYd = outDistances.bankYd;
    in.mailYd = outDistances.mailYd;
    if (child && parent && parent != child && child->IsInWorld() && parent->IsInWorld() &&
        child->GetMapId() == parent->GetMapId() && child->IsWithinDistInMap(parent, TRADE_DISTANCE, false))
    {
        in.tradeReachable = true;
        in.tradeYd = child->GetDistance(parent);
    }
    return TortoiseBots::GuildOrders::ChooseReagentHandOff(in);
}

class HostDeliveryProvider final : public IDeliveryProvider
{
    static uint32_t ResolveMailTarget(Player const* bot, uint64_t guildId, uint32_t giverGuidLow, std::string& outReason)
    {
        uint32_t const botGuidLow = bot->GetGUID().GetCounter();
        uint32_t const leaderLow = tbhost::guild::GetLeaderGuid(guildId).GetCounter();
        uint32_t const probeGuidLow = (giverGuidLow != 0 && giverGuidLow != botGuidLow) ? giverGuidLow : leaderLow;
        bool const targetIsBot = probeGuidLow != 0 &&
            TortoiseBots::BotMgr::Instance().IsBot(ObjectGuid::Create<HighGuid::Player>(probeGuidLow));
        tbhost::guild::MailRecipientDecision const dec =
            tbhost::guild::DecideMailRecipient(botGuidLow, giverGuidLow, leaderLow, targetIsBot, guildId);
        if (!dec.allowed)
        {
            outReason = dec.reason;
            return 0;
        }
        return dec.targetGuidLow;
    }

    static Item* SplitDeliveryStack(Player* bot, uint32_t itemId, Item* item, uint32_t missingCount, std::string& outReason)
    {
        tbhost::guild::DeliveryStackPlan const plan = tbhost::guild::PlanDeliveryStack(item->GetCount(), missingCount);
        if (plan.deliverCount == 0)
        {
            outReason = "done";
            return nullptr;
        }
        if (!plan.needSplit)
            return item;

        uint16 const srcPos = (uint16(item->GetBagSlot()) << 8) | item->GetSlot();
        auto trySlot = [&](uint8_t dstBag, uint8_t dstSlot) -> Item*
        {
            if (bot->GetItemByPos(dstBag, dstSlot))
                return nullptr;
            uint16 const dstPos = (uint16(dstBag) << 8) | dstSlot;
            bot->SplitItem(srcPos, dstPos, plan.splitCount);
            Item* split = bot->GetItemByPos(dstBag, dstSlot);
            if (split && split->GetEntry() == itemId && split->GetCount() == plan.splitCount)
                return split;
            return nullptr;
        };

        for (uint8_t slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(bot); ++slot)
        {
            if (Item* split = trySlot(INVENTORY_SLOT_BAG_0, slot))
                return split;
        }
        for (uint8_t bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
        {
            if (Bag* pBag = bot->GetBagByPos(bag))
            {
                for (uint32_t slot = 0; slot < pBag->GetBagSize(); ++slot)
                {
                    if (Item* split = trySlot(bag, static_cast<uint8_t>(slot)))
                        return split;
                }
            }
        }
        outReason = "bags-full";
        return nullptr;
    }

    // Hand `count` of `itemId` to another bot through the core's trade
    // window. Both sides are headless bots on the world thread, so the window
    // is opened, filled and accepted in one call instead of waiting on an AI
    // tick; a step that fails cancels the window and leaves the stock in the
    // child's bags for the bank or mail path.
    static bool TradeToBot(Player* bot, Player* target, uint32_t itemId, uint32_t count, std::string& outReason)
    {
        if (!bot || !target || bot == target || !bot->GetSession() || !target->GetSession())
            return false;
        if (!bot->IsInWorld() || !target->IsInWorld() || !bot->IsAlive() || !target->IsAlive())
            return false;
        if (bot->GetTradeData() || target->GetTradeData())
        {
            outReason = "trade-busy";
            return false;
        }
        if (bot->GetMapId() != target->GetMapId() ||
            !bot->IsWithinDistInMap(target, TRADE_DISTANCE, false))
        {
            outReason = "trade-far";
            return false;
        }

        std::vector<Item*> stacks;
        CollectBagStacks(bot, itemId, stacks);
        if (stacks.empty())
            return false;
        Item* item = SplitDeliveryStack(bot, itemId, stacks.front(), count, outReason);
        if (!item)
            return false;

        WorldPackets::Trade::InitiateTrade initiate{ WorldPacket(CMSG_INITIATE_TRADE) };
        initiate.Guid = target->GetGUID();
        bot->GetSession()->HandleInitiateTradeOpcode(initiate);
        TradeData* mine = bot->GetTradeData();
        TradeData* theirs = target->GetTradeData();
        if (!mine || !theirs || mine->GetTrader() != target || theirs->GetTrader() != bot)
        {
            outReason = "trade-refused";
            return false;
        }

        WorldPackets::Trade::SetTradeItem setItem{ WorldPacket(CMSG_SET_TRADE_ITEM) };
        setItem.TradeSlot = 0;
        setItem.PackSlot = item->GetBagSlot();
        setItem.ItemSlotInPack = item->GetSlot();
        bot->GetSession()->HandleSetTradeItemOpcode(setItem);
        if (!mine->HasItem(item->GetGUID()))
        {
            outReason = "trade-refused";
            return false;
        }

        uint32_t const before = BagItemCount(target, itemId);
        // The partner accepts against the child's post-placement state; the
        // child's own accept then completes the window on the partner's.
        WorldPackets::Trade::AcceptTrade partnerAccept{ WorldPacket(CMSG_ACCEPT_TRADE) };
        partnerAccept.StateIndex = mine->GetServerStateIndex();
        target->GetSession()->HandleAcceptTradeOpcode(partnerAccept);
        mine = bot->GetTradeData();
        theirs = target->GetTradeData();
        if (!mine || !theirs)
            return BagItemCount(target, itemId) > before;
        WorldPackets::Trade::AcceptTrade selfAccept{ WorldPacket(CMSG_ACCEPT_TRADE) };
        selfAccept.StateIndex = theirs->GetServerStateIndex();
        bot->GetSession()->HandleAcceptTradeOpcode(selfAccept);
        if (BagItemCount(target, itemId) <= before)
        {
            // A refused window leaves both trade rows behind: cancel them so
            // neither bot is stuck for the next source leg.
            if (bot->GetTradeData())
                bot->TradeCancel(true);
            outReason = "trade-refused";
            return false;
        }
        outReason = "traded";
        return true;
    }

public:
    bool CanDeliverToBank(uint32_t botGuidLow, uint64_t guildId) const override
    {
        Player* bot = FindOnlineBot(botGuidLow);
        if (!bot || !guildId || tbhost::guild::GetGuildId(bot) != guildId)
            return false;
        // A banker in reach is not enough: a rank without a deposit right on
        // any bought tab has nowhere to put the stock, and walking to the
        // vault first only delays the mail that takes it.
        if (!tbhost::guild_order_deliver::HasUsableBankTab(bot, guildId))
            return false;
        return FindNearestGameObjectByType(bot, GAMEOBJECT_TYPE_GUILD_BANK, kW2MaxVisitDistYd) != nullptr;
    }

    bool CanDeliverByMail(uint32_t botGuidLow, uint32_t recipientGuidLow) const override
    {
        Player* bot = FindOnlineBot(botGuidLow);
        if (!bot)
            return false;
        uint64_t const guildId = tbhost::guild::GetGuildId(bot);
        std::string ignoreReason;
        if (!ResolveMailTarget(bot, guildId, recipientGuidLow, ignoreReason))
            return false;
        return tbhost::town::FindNearestMailbox(bot, kW2MaxVisitDistYd) != nullptr;
    }

    bool Deliver(uint32_t botGuidLow, uint64_t guildId, uint32_t recipientGuidLow, uint32_t itemId, uint32_t count, std::string& outReason) override
    {
        Player* bot = FindOnlineBot(botGuidLow);
        if (!bot)
        {
            outReason = "not-in-world";
            return false;
        }
        if (count == 0)
        {
            outReason = "done";
            return false;
        }
        uint32_t const startCount = BagItemCount(bot, itemId);
        if (!startCount)
        {
            outReason = "no-items";
            return false;
        }
        auto movedSoFar = [&]() -> uint32_t
        {
            uint32_t const nowCount = BagItemCount(bot, itemId);
            return startCount > nowCount ? startCount - nowCount : 0u;
        };
        auto missingNow = [&]() -> uint32_t
        {
            uint32_t const moved = movedSoFar();
            return moved >= count ? 0u : count - moved;
        };

        // A sub-order's giver is the parent bot. When the bank lane is off a
        // delivered reagent could never be taken back out, so the child mails
        // it to the parent instead of parking the branch in a bank it cannot
        // withdraw from.
        bool const recipientIsBot = recipientGuidLow != 0 &&
            TortoiseBots::BotMgr::Instance().IsBot(ObjectGuid::Create<HighGuid::Player>(recipientGuidLow));
        bool const mailOnly = recipientIsBot && !sPlayerbotAIConfig.guildOrderBankWithdraw;
        bool const bankUsable = guildId != 0 && tbhost::guild::GetGuildId(bot) == guildId &&
            tbhost::guild_order_deliver::HasUsableBankTab(bot, guildId);
        // Interim materials pick the fastest way to the crafting bot: a trade
        // window at arm's length, a mailbox sooner than the bank, or the bank
        // itself. The finished product (a player recipient) keeps bank-first.
        TortoiseBots::GuildOrders::ReagentHandOff handOff = TortoiseBots::GuildOrders::ReagentHandOff::Bank;
        if (recipientIsBot)
        {
            tbhost::guild_order_deliver::HandOffDistances distances;
            handOff = PickReagentHandOff(bot, guildId, recipientGuidLow, distances);
        }
        bool const preferMail = recipientIsBot && handOff == TortoiseBots::GuildOrders::ReagentHandOff::Mail;
        bool const preferBank = recipientIsBot && handOff == TortoiseBots::GuildOrders::ReagentHandOff::Bank;
        // A cancelled order hands the stock over where the bot stands: neither
        // a vault nor a box it must walk to first, just the instant mail.
        std::optional<OrderRecord> const row = FindOrder(botGuidLow);
        bool const handOverAtOnce = row && row->deliverNow;
        bool bankRefused = false;
        bool mailedAny = false;
        // A delivery that moved part of the stock still counts: the row keeps
        // the rest and the next tick resumes from the smaller number.
        auto fail = [&](std::string const& reason) -> bool
        {
            if (movedSoFar() == 0)
            {
                outReason = reason.empty() ? "delivery-failed" : reason;
                return false;
            }
            outReason = mailedAny ? (bankRefused ? "mailed-bank-denied" : "mailed") : "bank";
            return true;
        };

        std::vector<Item*> stacks;
        std::vector<uint32_t> stackCounts;
        auto planPass = [&](uint32_t missing) -> tbhost::guild::DeliveryPassPlan
        {
            CollectBagStacks(bot, itemId, stacks);
            stackCounts.clear();
            stackCounts.reserve(stacks.size());
            for (Item* stack : stacks)
                stackCounts.push_back(stack->GetCount());
            return tbhost::guild::PlanDeliveryPass(stackCounts, missing);
        };

        // The crafting bot is close enough for a window: hand the reagent
        // over now, before any walk. A refused window falls through to the
        // bank or mail path with the stock still in the bags.
        if (recipientIsBot && !handOverAtOnce && handOff == TortoiseBots::GuildOrders::ReagentHandOff::Trade)
        {
            if (Player* parent = FindOnlineBot(recipientGuidLow))
            {
                if (TradeToBot(bot, parent, itemId, missingNow(), outReason))
                    return true;
            }
        }

        if (!mailOnly && !preferMail && bankUsable && !handOverAtOnce)
        if (GameObject* banker = FindNearestGameObjectByType(bot, GAMEOBJECT_TYPE_GUILD_BANK, kW2MaxVisitDistYd))
        {
            // Walk to the vault only when no mailbox can take the delivery where the bot stands: a guild without bank tabs (or a
            // vault the bot cannot reach) otherwise sent it walking to the bank every tick and the order never mailed.
            bool const mailHere = tbhost::town::FindNearestMailbox(bot) != nullptr;
            if (!bot->GetGameObjectIfCanInteractWith(banker->GetGUID(), GAMEOBJECT_TYPE_GUILD_BANK) &&
                (preferBank || !mailHere))
            {
                bot->GetMotionMaster()->MovePoint(0, banker->GetPositionX(), banker->GetPositionY(), banker->GetPositionZ());
                outReason = "walking";
                return false;
            }
            tbhost::guild::DeliveryPassPlan const plan = planPass(missingNow());
            for (size_t i = 0; i < plan.takes.size(); ++i)
            {
                Item* deliveryItem = SplitDeliveryStack(bot, itemId, stacks[i], plan.takes[i], outReason);
                if (!deliveryItem)
                    break;
                bool deposited = false;
                for (uint8_t tab = 0; tab < kDeliveryTabCount && bot->GetGameObjectIfCanInteractWith(banker->GetGUID(), GAMEOBJECT_TYPE_GUILD_BANK); ++tab)
                {
                    std::string failReason;
                    if (tbhost::guild::DepositItem(bot, banker->GetGUID(), tab, deliveryItem, &failReason))
                    {
                        deposited = true;
                        break;
                    }
                    if (failReason == "bank-refused")
                        bankRefused = true;
                }
                if (!deposited)
                    break;
            }
            if (missingNow() == 0)
            {
                outReason = "bank";
                return true;
            }
        }

        uint32_t const targetLow = ResolveMailTarget(bot, guildId, recipientGuidLow, outReason);
        if (!targetLow)
            return fail(outReason.empty() ? "no-recipient" : outReason);

        // A mailbox the core accepts right here wins; the far search can name one the bot never reaches (two spawns on one spot,
        // a box behind geometry), and walking to it every tick kept the bot from mailing at the box it stood at.
        GameObject* mailbox = handOverAtOnce ? nullptr : tbhost::town::FindNearestMailbox(bot);
        if (!mailbox && !handOverAtOnce)
            mailbox = tbhost::town::FindNearestMailbox(bot, kW2MaxVisitDistYd);
        // With no mailbox at all the hand-over still goes out from where the
        // bot stands: a bot that already holds the order's stock must never be
        // refused for travel.
        if (mailbox && !bot->GetGameObjectIfCanInteractWith(mailbox->GetGUID(), GAMEOBJECT_TYPE_MAILBOX))
        {
            bot->GetMotionMaster()->MovePoint(0, mailbox->GetPositionX(), mailbox->GetPositionY(), mailbox->GetPositionZ());
            return fail("walking");
        }

        std::string targetName;
        if (!sCharacterCache->GetCharacterNameByGuid(ObjectGuid::Create<HighGuid::Player>(targetLow), targetName))
            return fail("no-recipient");

        // One stack per mail, but every stack the order still misses leaves in
        // this pass: a hand-over split over several stacks used to wait a tick
        // (and a mailbox walk) per stack, and often stalled on the first.
        while (missingNow() > 0)
        {
            tbhost::guild::DeliveryPassPlan const plan = planPass(missingNow());
            if (plan.takes.empty())
                break;
            Item* deliveryItem = SplitDeliveryStack(bot, itemId, stacks.front(), plan.takes.front(), outReason);
            if (!deliveryItem)
                return fail(outReason);
            uint32_t const beforeMail = movedSoFar();
            std::vector<ObjectGuid> attachments;
            attachments.push_back(deliveryItem->GetGUID());
            std::string failReason;
            if (!tbhost::guild::SendMailNow(bot, targetName, "Guild Order", "", attachments, &failReason))
                return fail(failReason.empty() ? "mail-failed" : failReason);
            if (movedSoFar() <= beforeMail)
                return fail("mail-refused");
            mailedAny = true;
        }
        if (missingNow() == 0)
        {
            // Keep one reason on the row when the bank refused and the mail took
            // the stock; a plain mailbox delivery stays `mailed`.
            outReason = bankRefused ? "mailed-bank-denied" : "mailed";
            return true;
        }
        return fail("no-items");
    }
};

HostGatherCraftProvider g_hostGatherCraft;
HostAuctionBuyProvider g_hostAuctionBuy;
HostDeliveryProvider g_hostDelivery;

IGatherCraftProvider* g_gatherCraft = &g_hostGatherCraft;
IAuctionBuyProvider* g_auctionBuy = &g_hostAuctionBuy;
IDeliveryProvider* g_delivery = &g_hostDelivery;

} // namespace

uint32_t BotBagItemCount(Player* bot, uint32_t itemId)
{
    return BagItemCount(bot, itemId);
}

bool TakeMissingReagentRequest(uint32_t botGuidLow, uint32_t& itemId, uint32_t& count)
{
    return g_hostGatherCraft.TakeMissingReagent(botGuidLow, itemId, count);
}

bool SubOrderCandidateUsable(Player* bot, uint32_t itemId, uint32_t count, bool& canMake, bool& canFarm,
    bool& gathers, bool& holdsItem)
{
    canMake = false;
    canFarm = false;
    gathers = false;
    holdsItem = false;
    if (!bot || !bot->IsInWorld() || !itemId)
        return false;
    // Stock already in the bags or the mailbox covers the ask and goes over
    // without a source. Less than the ask still needs a leg to finish it, so
    // only the full amount makes the bot a candidate on the stock alone.
    uint32_t const held = BagItemCount(bot, itemId) + MailItemCount(bot, itemId);
    holdsItem = count != 0 && held >= count;
    // The recipe, not a cast that could start: the child's own craft leg
    // sources its missing reagents, exactly like the parent's.
    canMake = tbhost::prof::FindCraftRecipeForItem(bot, itemId) != 0;
    // The farm probe walks the grid and the mailbox list: a maker without a
    // gathering skill can never outrank its own recipe, so it skips the probe.
    if (canMake && !bot->HasSkill(SKILL_SKINNING) && !bot->HasSkill(SKILL_HERBALISM) &&
        !bot->HasSkill(SKILL_MINING) && !bot->HasSkill(SKILL_FISHING))
        return true;
    HostGatherCraftProvider::FarmAbility const farm = HostGatherCraftProvider::FarmAbilityFor(bot, itemId, true);
    // A mail stack alone is a source only when bags and mail cover the whole
    // ask (holdsItem); a partial stack would end the child short and drop the
    // rest on the parent's need list. A gather or a real plan covers any count.
    canFarm = farm.gathers || farm.planFarm;
    gathers = farm.gathers;
    return canMake || canFarm || holdsItem;
}

namespace
{
// Every item a spawned shop sells for gold, and the ones some spawned shop
// sells in limited stock. Built once from the core's loaded vendor store: a
// farm order has nothing to gather for an item only shops supply. A template
// with no spawn sells nothing, and a currency or condition-gated row is not
// stock on every shop's shelf.
struct ShopStock
{
    std::unordered_set<uint32_t> sold;
    std::unordered_set<uint32_t> limited;
};

ShopStock const& ShopStockIndex()
{
    static ShopStock const stock = []()
    {
        ShopStock built;
        if (!sObjectMgr)
            return built;

        std::unordered_set<uint32_t> spawnedEntries;
        for (auto const& entry : sObjectMgr->GetAllCreatureData())
            spawnedEntries.insert(entry.second.id);

        for (uint32_t entry : spawnedEntries)
        {
            VendorItemData const* items = sObjectMgr->GetNpcVendorItemList(entry);
            if (!items)
                continue;
            for (VendorItem const& vendorItem : items->m_items)
            {
                if (!vendorItem.item)
                    continue;
                if (!guild_order_supply::VendorRowSellsForGold(vendorItem.Type == ITEM_VENDOR_TYPE_ITEM,
                        vendorItem.ExtendedCost, vendorItem.PlayerConditionId))
                    continue;
                built.sold.insert(vendorItem.item);
                if (vendorItem.maxcount > 0)
                    built.limited.insert(vendorItem.item);
            }
        }
        return built;
    }();
    return stock;
}
} // namespace

bool IsUnlimitedShopItem(uint32_t itemId)
{
    if (!itemId)
        return false;
    ShopStock const& stock = ShopStockIndex();
    return stock.sold.count(itemId) != 0 && stock.limited.count(itemId) == 0;
}

namespace
{
// One row of `tortoise_bots_guild_order` in the store's column order: the load
// and the read-back a reassignment uses before it trusts a write share it.
OrderRecord ParseOrderRow(Field* fields)
{
    OrderRecord record;
    record.botGuidLow = fields[StoreColumns::ColBotGuid].GetUInt32();
    record.guildId = fields[StoreColumns::ColGuildId].GetUInt32();
    record.giverGuidLow = fields[StoreColumns::ColGiverGuid].GetUInt32();
    record.parentBotGuidLow = fields[StoreColumns::ColParentBot].GetUInt32();
    record.rootGiverGuidLow = fields[StoreColumns::ColRootGiver].GetUInt32();
    ParseType(fields[StoreColumns::ColType].GetString(), record.type);
    record.itemId = fields[StoreColumns::ColItemId].GetUInt32();
    record.amount = fields[StoreColumns::ColAmount].GetUInt32();
    record.hours = fields[StoreColumns::ColHours].GetUInt32();
    record.delivered = fields[StoreColumns::ColDelivered].GetUInt32();
    ParseState(fields[StoreColumns::ColState].GetString(), record.state);
    ParseReason(fields[StoreColumns::ColReason].GetString(), record.reason);
    record.farmZoneId = fields[StoreColumns::ColFarmZone].GetUInt32();
    record.farmChance = static_cast<uint8_t>(fields[StoreColumns::ColFarmChance].GetUInt32());
    record.farmItemId = fields[StoreColumns::ColFarmItem].GetUInt32();
    record.zoneIndex = fields[StoreColumns::ColZoneIndex].GetUInt32();
    record.deathsInZone = fields[StoreColumns::ColDeathsInZone].GetUInt32();
    record.workedSinceNewItemSec = fields[StoreColumns::ColWorkedSec].GetUInt32();
    record.workedTotalSec = fields[StoreColumns::ColWorkedTotal].GetUInt32();
    record.workedNoGainSec = fields[StoreColumns::ColWorkedNoGain].GetUInt32();
    record.reportedHave = fields[StoreColumns::ColReported].GetUInt32();
    record.farmRest = fields[StoreColumns::ColFarmRest].GetUInt32() != 0;
    record.keep = fields[StoreColumns::ColKeep].GetUInt32() != 0;
    record.goldCap = fields[StoreColumns::ColGoldCap].GetUInt32();
    record.hasGoldCap = fields[StoreColumns::ColGoldCapSet].GetUInt32() != 0;
    record.guildGoldWithdrawn = fields[StoreColumns::ColGuildGoldWithdrawn].GetUInt32();
    record.guildGoldHeld = fields[StoreColumns::ColGuildGoldHeld].GetUInt32();
    record.cancelled = fields[StoreColumns::ColCancelled].GetUInt32() != 0;
    ParseSupplyStep(fields[StoreColumns::ColSupplyStep].GetString(), record.supplyStep);
    ParseSupplyStep(fields[StoreColumns::ColSupplyReturnStep].GetString(), record.supplyReturnStep);
    record.supplyItemId = fields[StoreColumns::ColSupplyItem].GetUInt32();
    record.supplyCount = fields[StoreColumns::ColSupplyCount].GetUInt32();
    record.supplyGoldCount = fields[StoreColumns::ColSupplyGoldCount].GetUInt32();
    record.needItems = ParseNeedItems(fields[StoreColumns::ColNeedItems].GetString());
    record.needWhispered = fields[StoreColumns::ColNeedWhispered].GetUInt32() != 0;
    record.lastNeedWhisper = fields[StoreColumns::ColLastNeedWhisper].GetString();
    record.needBankDenied = fields[StoreColumns::ColNeedBankDenied].GetUInt32() != 0;
    record.stockTarget = fields[StoreColumns::ColStockTarget].GetUInt32();
    record.lastBankCheckMs = fields[StoreColumns::ColLastBankCheck].GetUInt32();
    record.createdAt = fields[StoreColumns::ColCreatedAt].GetUInt64();
    record.updatedAt = fields[StoreColumns::ColUpdatedAt].GetUInt64();
    record.reportedCarry = fields[StoreColumns::ColCarried].GetUInt32();
    record.bringItems = ParseBringItemsToken(fields[StoreColumns::ColBring].GetString());
    record.given = ParseGivenItems(fields[StoreColumns::ColGiven].GetString());
    record.giverCanWithdrawGold = fields[StoreColumns::ColGiverCanWithdraw].GetUInt32() != 0;
    record.ahGoldSpent = fields[StoreColumns::kCount].GetUInt32();
    return record;
}

std::string OrderDeleteSql(uint32_t botGuidLow)
{
    return Trinity::StringFormat(
        "DELETE FROM `tortoise_bots_guild_order` WHERE `bot_guid` = {}", botGuidLow);
}

// One order row: the table now holds history rows for the same bot.
std::string OrderDeleteKeySql(uint32_t botGuidLow, uint64_t createdAt)
{
    return Trinity::StringFormat(
        "DELETE FROM `tortoise_bots_guild_order` WHERE `bot_guid` = {} AND `created_at` = {}",
        botGuidLow, createdAt);
}

void RememberFinishedLocked(StoreState& s, OrderRecord const& row)
{
    for (OrderRecord& kept : s.finishedOrders)
        if (kept.botGuidLow == row.botGuidLow && kept.createdAt == row.createdAt)
        {
            kept = row;
            return;
        }
    s.finishedOrders.push_back(row);
}

// A new order needs its own key, above every row the bot still has: the row it
// replaces becomes history, and load treats the newest key as the live row. A
// same-second give or a move carrying an older key would otherwise overwrite
// the row it is meant to preserve, or hide the live row on the next restart.
uint64_t FreshOrderKeyLocked(StoreState& s, uint32_t botGuidLow, uint64_t preferred, uint64_t nowSec)
{
    uint64_t newest = 0;
    if (auto const active = s.orders.find(botGuidLow); active != s.orders.end())
        newest = active->second.createdAt;
    for (OrderRecord const& row : s.finishedOrders)
        if (row.botGuidLow == botGuidLow)
            newest = std::max(newest, row.createdAt);
    uint64_t key = preferred ? preferred : nowSec;
    if (newest >= key)
        key = newest + 1;
    return key;
}

void ForgetOrderMemoryLocked(StoreState& s, uint32_t botGuidLow)
{
    s.orders.erase(botGuidLow);
    s.pendingAuctionGold.erase(botGuidLow);
    s.deliveryDeathPlaces.erase(botGuidLow);
    s.farmLegDeathSpots.erase(botGuidLow);
    s.subOrders.Clear(botGuidLow);
    TortoiseBots::h3::guild_read::ForgetOrderHistory(botGuidLow);
}

// The retention pass the table expects after the composite-key migration:
// terminal rows past the window, never a stocked watch or a refund stub.
std::string FinishedPruneSql(uint64_t nowSec)
{
    if (nowSec <= kFinishedOrderRetentionSec)
        return {};
    return Trinity::StringFormat(
        "DELETE FROM `{}` WHERE `cancelled` = 0 AND `guild_gold_held` = 0 "
        "AND `updated_at` < {} AND `state` IN ('done', 'mailed', 'noskill', 'cant')",
        kOrderTable, nowSec - kFinishedOrderRetentionSec);
}

void PruneFinishedOrdersLocked(StoreState& s, uint64_t nowSec)
{
    s.finishedOrders.erase(std::remove_if(s.finishedOrders.begin(), s.finishedOrders.end(),
        [nowSec](OrderRecord const& row) { return FinishedRowExpired(row, nowSec); }),
        s.finishedOrders.end());

    std::vector<uint32_t> expired;
    for (auto const& [botGuidLow, row] : s.orders)
        if (FinishedRowExpired(row, nowSec))
            expired.push_back(botGuidLow);
    for (uint32_t botGuidLow : expired)
        ForgetOrderMemoryLocked(s, botGuidLow);

    std::string const sql = FinishedPruneSql(nowSec);
    if (!sql.empty())
        TbCharStore::Execute(sql);
}
} // namespace

void LoadOrders()
{
    tbhost::guild_order_fish::LoadFishingSources();
    tbhost::guild_order_skin::LoadSkinSources();

    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    uint64_t const now = uint64_t(std::time(nullptr));
    s.orders.clear();
    s.finishedOrders.clear();
    s.nextFinishedPruneSec = now + kFinishedPruneIntervalSec;
    s.refunds.clear();
    s.pendingAuctionGold.clear();
    s.subOrders.ClearAll();
    s.nextSubOrderScanMs = 0;
    TortoiseBots::h3::guild_read::ForgetAllOrderHistory();
    s.loaded = true;
    s.available = false;
    s.refundAvailable = false;

    if (EnsureRefundSchema(s))
    {
        ReloadRefundsLocked(s);
        TC_LOG_INFO("tortoisebots", "[W9] loaded {} guild order refund(s)", uint32_t(s.refunds.size()));
    }

    ReloadRelistsLocked(s);

    if (!EnsureSchema(s))
        return;

    std::string const sql = "SELECT " + StoreColumns::SelectList() + ", `ah_gold_spent` FROM `tortoise_bots_guild_order`";
    QueryResult result = GuildOrderQueryCompat(sql);
    if (!result)
        return;

    std::vector<OrderRecord> loaded;
    std::vector<uint32_t> orphans;
    do
    {
        OrderRecord record = ParseOrderRow(result->Fetch());
        if (!record.botGuidLow || !record.itemId || !record.amount)
            continue;
        // A row whose bot is gone from the characters table can never run
        // and cannot be cancelled by name; the cache holds only live
        // characters, so a miss is a deleted bot. Drop every row of it.
        std::string name;
        if (!sCharacterCache->GetCharacterNameByGuid(
                ObjectGuid::Create<HighGuid::Player>(record.botGuidLow), name))
        {
            orphans.push_back(record.botGuidLow);
            continue;
        }
        loaded.push_back(std::move(record));
    } while (result->NextRow());

    // One bot can have a live row and retained finished rows: the newest row
    // is the live order, older terminal rows stay as the list's history, and
    // older non-terminal rows (or rows past the retention window) are stale.
    LoadedOrderRows split = SplitLoadedOrderRows(std::move(loaded), now);

    // After the result set is done: the deletes use the store's connection.
    for (uint32_t botGuidLow : orphans)
    {
        TbCharStore::Execute(OrderDeleteSql(botGuidLow));
        TC_LOG_INFO("tortoisebots", "[W9] dropped guild order of missing bot={}", botGuidLow);
    }
    for (OrderRecord const& stale : split.stale)
    {
        TbCharStore::Execute(OrderDeleteKeySql(stale.botGuidLow, stale.createdAt));
        TC_LOG_INFO("tortoisebots", "[W9] dropped stale guild order bot={} created={}",
            stale.botGuidLow, stale.createdAt);
    }
    for (OrderRecord& row : split.active)
    {
        uint32_t const botGuidLow = row.botGuidLow;
        s.orders.emplace(botGuidLow, std::move(row));
    }
    s.finishedOrders = std::move(split.finished);

    // The keep set's vendor rule is built once here, not on the first bot
    // that asks under the store lock.
    (void)ShopStockIndex();
    TC_LOG_INFO("tortoisebots", "[W9] loaded {} guild orders ({} finished)",
        uint32_t(s.orders.size()), uint32_t(s.finishedOrders.size()));
}

bool IsOrderStoreAvailable()
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!s.loaded)
        return EnsureSchema(s);
    return s.available;
}

std::optional<OrderRecord> FindOrder(uint32_t botGuidLow)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end())
        return std::nullopt;
    return it->second;
}

bool HasOpenOrder(uint32_t botGuidLow)
{
    std::optional<OrderRecord> const order = FindOrder(botGuidLow);
    return order && !order->cancelled && !IsFinished(order->state);
}

bool OrderLegDrivesBot(uint32_t botGuidLow)
{
    std::optional<OrderRecord> const order = FindOrder(botGuidLow);
    if (!order)
        return false;
    // A cancelled order's final delivery still owns the bot; only the work
    // leg of a cancelled row is over.
    return order->state == OrderState::Delivering ||
        (!order->cancelled && order->state == OrderState::Working);
}

bool OrderKeepsBotOnline(uint32_t botGuidLow)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end())
        return false;
    // A cancelled row is free for a new order, except its final delivery: that
    // leg still owns the bot until the carried stock is handed over.
    return OrderBotBusy(true, it->second.cancelled, it->second.state) ||
        CancelledDeliveryRuns(it->second.cancelled, it->second.state);
}

void NoteBagsFull(uint32_t botGuidLow)
{
    std::optional<OrderRecord> record = FindOrder(botGuidLow);
    if (!record || IsFinished(record->state) || record->state == OrderState::Delivering)
        return;
    record->state = OrderState::Delivering;
    record->reason = OrderReason::BagsFull;
    record->supplyStep = SupplyStep::Deliver;
    record->supplyItemId = record->itemId;
    record->supplyCount = 0;
    record->supplyGoldCount = 0;
    GiveOrder(*record);
}

static std::vector<OrderRecord> AllOrders()
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    std::vector<OrderRecord> out;
    out.reserve(s.orders.size());
    for (auto const& [_, rec] : s.orders)
        if (!rec.cancelled)
            out.push_back(rec);
    return out;
}

std::vector<OrderRecord> ListOrdersForGuild(uint32_t guildId)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    std::vector<OrderRecord> active;
    std::unordered_map<uint32_t, OrderRecord const*> byBot;
    for (auto const& [_, rec] : s.orders)
    {
        if (rec.guildId == guildId && !rec.cancelled)
        {
            active.push_back(rec);
            byBot.emplace(rec.botGuidLow, &rec);
        }
    }

    // A branch reads top first, then each child under its parent, so the
    // status and addon views can indent a sub-order by its depth without
    // sorting again. A row whose parent is not in the list (another guild,
    // removed) counts as a top-level row.
    auto rootAndDepth = [&byBot](uint32_t botGuidLow, uint32_t& root, uint32_t& depth)
    {
        root = botGuidLow;
        depth = 0;
        uint32_t current = botGuidLow;
        for (uint32_t guard = 0; guard < 64 && current; ++guard)
        {
            auto const found = byBot.find(current);
            if (found == byBot.end())
                break;
            ++depth;
            root = current;
            current = found->second->parentBotGuidLow;
        }
    };
    std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>> order;
    order.reserve(active.size());
    for (OrderRecord const& rec : active)
    {
        uint32_t root = rec.botGuidLow;
        uint32_t depth = 1;
        rootAndDepth(rec.botGuidLow, root, depth);
        order.emplace(rec.botGuidLow, std::make_pair(root, depth));
    }
    std::stable_sort(active.begin(), active.end(), [&order](OrderRecord const& left, OrderRecord const& right)
    {
        auto const l = order.find(left.botGuidLow);
        auto const r = order.find(right.botGuidLow);
        if (l == order.end() || r == order.end())
            return left.botGuidLow < right.botGuidLow;
        if (l->second.first != r->second.first)
            return l->second.first < r->second.first;
        if (l->second.second != r->second.second)
            return l->second.second < r->second.second;
        return left.botGuidLow < right.botGuidLow;
    });

    std::vector<OrderRecord> finished;
    for (OrderRecord const& rec : s.finishedOrders)
        if (rec.guildId == guildId && !rec.cancelled)
            finished.push_back(rec);

    return ListedOrderRows(std::move(active), std::move(finished), uint64_t(std::time(nullptr)));
}

namespace
{
void ClearSupplyLeg(OrderRecord& record)
{
    record.supplyStep = SupplyStep::None;
    record.supplyReturnStep = SupplyStep::None;
    record.supplyItemId = 0;
    record.supplyCount = 0;
    record.supplyGoldCount = 0;
}
} // namespace

void AddNeedItem(uint32_t botGuidLow, uint32_t itemId, uint32_t count, bool bankDenied)
{
    if (!botGuidLow || !itemId || !count)
        return;
    std::optional<OrderRecord> record = FindOrder(botGuidLow);
    if (!record || record->cancelled || IsTerminal(record->state))
        return;

    std::vector<NeedItem> merged = record->needItems;
    MergeNeedItem(merged, itemId, count);
    bool const grew = !NeedItemsEqual(merged, record->needItems);
    bool const denialChanged = bankDenied && !record->needBankDenied;
    // A working row drops the leg that failed for this item: the ladder
    // re-plans around the material the giver will bring, and the dead-end
    // reason that leg produced must not drop the next candidate's sources.
    OrderReason const reason = record->state == OrderState::Working
        ? ResetDeadEndReasonOnWorking(record->reason) : record->reason;
    bool const legClears = record->state == OrderState::Working &&
        (record->supplyStep != SupplyStep::None || record->supplyReturnStep != SupplyStep::None ||
         record->supplyItemId != 0 || record->supplyCount != 0 || record->supplyGoldCount != 0 ||
         record->reason != reason);
    if (!grew && !denialChanged && !legClears)
        return;

    record->needItems = std::move(merged);
    if (bankDenied)
        record->needBankDenied = true;
    if (record->state == OrderState::Working)
    {
        record->reason = reason;
        ClearSupplyLeg(*record);
    }
    record->needWhispered = !NeedListNeedsWhisper(record->lastNeedWhisper, record->needItems);
    GiveOrder(*record);
}

void SetNeedItems(uint32_t botGuidLow, std::vector<NeedItem> const& items, bool bankDenied)
{
    if (!botGuidLow)
        return;
    if (items.empty())
    {
        ClearNeedItems(botGuidLow);
        return;
    }
    std::optional<OrderRecord> record = FindOrder(botGuidLow);
    if (!record || record->cancelled || IsFinished(record->state))
        return;
    bool const parked = record->state == OrderState::Waiting && record->reason == OrderReason::NeedItems;
    if (parked && record->supplyStep == SupplyStep::Need && record->needBankDenied == bankDenied &&
        NeedItemsEqual(record->needItems, items))
        return;

    record->needItems = items;
    record->state = OrderState::Waiting;
    record->reason = OrderReason::NeedItems;
    record->supplyStep = SupplyStep::Need;
    record->supplyReturnStep = SupplyStep::None;
    record->supplyItemId = 0;
    record->supplyCount = 0;
    record->supplyGoldCount = 0;
    record->needBankDenied = bankDenied;
    record->needWhispered = !NeedListNeedsWhisper(record->lastNeedWhisper, record->needItems);
    // The slow ladder check starts at the park: an immediate retry would
    // re-plan every tick.
    record->lastBankCheckMs = uint32_t(GameTime::GetGameTimeMS());
    GiveOrder(*record);
}

bool ReplaceNeedItems(uint32_t botGuidLow, std::vector<NeedItem> const& expected,
    std::vector<NeedItem> const& items)
{
    std::optional<OrderRecord> record = FindOrder(botGuidLow);
    if (!record || record->cancelled || IsFinished(record->state))
        return false;
    if (!NeedItemsEqual(record->needItems, expected))
        return false;
    if (NeedItemsEqual(record->needItems, items))
        return true;
    record->needItems = items;
    record->needWhispered = !NeedListNeedsWhisper(record->lastNeedWhisper, record->needItems);
    GiveOrder(*record);
    return true;
}

void ClearNeedItems(uint32_t botGuidLow)
{
    std::optional<OrderRecord> record = FindOrder(botGuidLow);
    if (!record || record->cancelled || IsFinished(record->state))
        return;
    bool const parked = record->state == OrderState::Waiting && record->reason == OrderReason::NeedItems;
    if (record->needItems.empty() && !parked && !record->needBankDenied)
        return;

    record->needItems.clear();
    record->needBankDenied = false;
    record->needWhispered = true;
    if (parked)
    {
        record->state = OrderState::Working;
        record->reason = OrderReason::None;
        ClearSupplyLeg(*record);
        record->lastBankCheckMs = 0;
    }
    GiveOrder(*record);
}

void FlushNeedWhisper(uint32_t botGuidLow)
{
    std::optional<OrderRecord> record = FindOrder(botGuidLow);
    if (!record || record->cancelled || IsFinished(record->state))
        return;
    if (!NeedWhisperDue(record->state, record->reason, !record->needItems.empty(), record->needWhispered))
        return;

    Player* bot = FindOnlineBot(botGuidLow);
    uint32_t const giverGuidLow = record->rootGiverGuidLow ? record->rootGiverGuidLow : record->giverGuidLow;
    Player* giver = FindOnlineBot(giverGuidLow);
    if (!bot || !giver || bot == giver)
        return;

    std::string listed;
    for (NeedItem const& need : record->needItems)
    {
        ItemTemplate const* tpl = sObjectMgr->GetItemTemplate(need.itemId);
        std::string const name = tpl
            ? std::string(tpl->GetName(sWorld->GetDefaultDbcLocale())) : std::to_string(need.itemId);
        if (!listed.empty())
            listed += ", ";
        listed += std::to_string(need.count) + " " + name;
    }
    if (listed.empty())
        return;

    TortoiseBots::tbtext::Whisper(bot, giver, "tb_guildorder_need", { listed });
    record->needWhispered = true;
    record->lastNeedWhisper = NeedWhisperTokenUnion(record->lastNeedWhisper, record->needItems);
    GiveOrder(*record);
}

namespace
{
std::string OrderUpsertSql(OrderRecord const& record)
{
    return Trinity::StringFormat(
        "REPLACE INTO `tortoise_bots_guild_order` ({}, `ah_gold_spent`) VALUES "
        "({}, {}, {}, {}, {}, '{}', {}, {}, {}, {}, '{}', '{}', {}, {}, {}, {}, {}, "
        "{}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, '{}', '{}', {}, {}, {}, '{}', {}, '{}', {}, {}, {}, "
        "{}, {}, {}, '{}', '{}', {}, {})",
        StoreColumns::SelectList(),
        record.botGuidLow, record.guildId, record.giverGuidLow, record.parentBotGuidLow, record.rootGiverGuidLow,
        TypeToken(record.type), record.itemId, record.amount, record.hours, record.delivered,
        StateToken(record.state), ReasonToken(record.reason),
        record.farmZoneId, uint32_t(record.farmChance), record.farmItemId, record.zoneIndex, record.deathsInZone,
        record.workedSinceNewItemSec, record.workedTotalSec, record.workedNoGainSec, record.reportedHave,
        record.farmRest ? 1u : 0u, record.keep ? 1u : 0u, record.goldCap, record.hasGoldCap ? 1u : 0u,
        record.guildGoldWithdrawn, record.guildGoldHeld, record.cancelled ? 1u : 0u,
        SupplyStepToken(record.supplyStep), SupplyStepToken(record.supplyReturnStep),
        record.supplyItemId, record.supplyCount, record.supplyGoldCount,
        EscapeSql(NeedItemsToken(record.needItems)), record.needWhispered ? 1u : 0u,
        EscapeSql(record.lastNeedWhisper), record.needBankDenied ? 1u : 0u,
        record.stockTarget, record.lastBankCheckMs,
        record.createdAt, record.updatedAt,
        record.reportedCarry, EscapeSql(BringItemsToken(record.bringItems)), EscapeSql(GivenItemsToken(record.given)),
        record.giverCanWithdrawGold ? 1u : 0u, record.ahGoldSpent);
}

// The row as the table has it now, or nothing when it is not readable. Only a
// synchronous write may be trusted this way: the caller just committed it.
std::optional<OrderRecord> ReadOrderRow(uint32_t botGuidLow, uint64_t createdAt)
{
    std::string const sql = "SELECT " + StoreColumns::SelectList() +
        ", `ah_gold_spent` FROM `tortoise_bots_guild_order` WHERE `bot_guid` = " +
        std::to_string(botGuidLow) + " AND `created_at` = " + std::to_string(createdAt);
    QueryResult result = GuildOrderQueryCompat(sql);
    if (!result)
        return std::nullopt;
    OrderRecord record = ParseOrderRow(result->Fetch());
    if (record.botGuidLow != botGuidLow || record.createdAt != createdAt)
        return std::nullopt;
    return record;
}

std::optional<uint32_t> ReadRefundOwed(uint32_t botGuidLow, uint32_t guildId)
{
    std::string const sql = Trinity::StringFormat(
        "SELECT `bot_guid`, `guild_id`, `gold_owed`, `updated_at` FROM `tortoise_bots_guild_order_refund` "
        "WHERE `bot_guid` = {} AND `guild_id` = {}",
        botGuidLow, guildId);
    QueryResult result = GuildRefundQueryCompat(sql);
    if (!result)
        return std::nullopt;
    return result->Fetch()[2].GetUInt32();
}

bool SameNeedItems(std::vector<NeedItem> const& left, std::vector<NeedItem> const& right)
{
    if (left.size() != right.size())
        return false;
    for (size_t i = 0; i < left.size(); ++i)
        if (left[i].itemId != right[i].itemId || left[i].count != right[i].count)
            return false;
    return true;
}

// Everything the row carries, so a read-back row proves the write landed as
// sent rather than merely that some earlier row is still there.
bool SameStoredOrder(OrderRecord const& want, OrderRecord const& got)
{
    return got.botGuidLow == want.botGuidLow && got.guildId == want.guildId &&
        got.giverGuidLow == want.giverGuidLow && got.parentBotGuidLow == want.parentBotGuidLow &&
        got.rootGiverGuidLow == want.rootGiverGuidLow && got.type == want.type &&
        got.itemId == want.itemId && got.amount == want.amount && got.hours == want.hours &&
        got.delivered == want.delivered && got.state == want.state && got.reason == want.reason &&
        got.farmZoneId == want.farmZoneId && got.farmChance == want.farmChance &&
        got.farmItemId == want.farmItemId && got.zoneIndex == want.zoneIndex &&
        got.deathsInZone == want.deathsInZone &&
        got.workedSinceNewItemSec == want.workedSinceNewItemSec &&
        got.workedTotalSec == want.workedTotalSec && got.workedNoGainSec == want.workedNoGainSec &&
        got.reportedHave == want.reportedHave && got.farmRest == want.farmRest && got.keep == want.keep &&
        got.goldCap == want.goldCap && got.hasGoldCap == want.hasGoldCap &&
        got.guildGoldWithdrawn == want.guildGoldWithdrawn && got.guildGoldHeld == want.guildGoldHeld &&
        got.cancelled == want.cancelled && got.supplyStep == want.supplyStep &&
        got.supplyReturnStep == want.supplyReturnStep && got.supplyItemId == want.supplyItemId &&
        got.supplyCount == want.supplyCount && got.supplyGoldCount == want.supplyGoldCount &&
        SameNeedItems(got.needItems, want.needItems) && got.needWhispered == want.needWhispered &&
        got.lastNeedWhisper == want.lastNeedWhisper && got.needBankDenied == want.needBankDenied &&
        got.stockTarget == want.stockTarget && got.lastBankCheckMs == want.lastBankCheckMs &&
        got.createdAt == want.createdAt && got.updatedAt == want.updatedAt &&
        got.reportedCarry == want.reportedCarry && got.bringItems == want.bringItems &&
        SameNeedItems(got.given, want.given) && got.giverCanWithdrawGold == want.giverCanWithdrawGold &&
        got.ahGoldSpent == want.ahGoldSpent;
}

enum class RowPresence : uint8_t { Absent, Present, Unknown };

// Whether the table holds this exact order row. A count answers 0 or 1
// whenever the database answers at all, so a failed read is never taken for
// "no row" (an empty SELECT result cannot be told apart from a failed one).
// The key carries created_at: the bot may still have finished history rows.
RowPresence OrderRowPresence(uint32_t botGuidLow, uint64_t createdAt)
{
    std::string const sql = "SELECT COUNT(*) FROM `tortoise_bots_guild_order` WHERE `bot_guid` = " +
        std::to_string(botGuidLow) + " AND `created_at` = " + std::to_string(createdAt);
    QueryResult result = GuildOrderQueryCompat(sql);
    if (!result)
        return RowPresence::Unknown;
    return result->Fetch()[0].GetUInt64() ? RowPresence::Present : RowPresence::Absent;
}

bool GiveOrderImpl(OrderRecord record)
{
    if (!record.botGuidLow || !record.itemId || !record.amount)
        return false;

    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!EnsureSchema(s))
        return false;

    uint64_t const now = uint64_t(std::time(nullptr));
    bool replacing = false;
    bool hadExisting = false;
    std::optional<OrderRecord> finishedReplaced;
    std::optional<uint64_t> replacedKey;
    uint32_t carryGuildId = 0;
    uint32_t carryGold = 0;
    if (auto const existingIt = s.orders.find(record.botGuidLow); existingIt != s.orders.end())
    {
        OrderRecord const& existing = existingIt->second;
        hadExisting = true;
        replacing = guild_order_supply::IsOrderReplacement(
            existing.createdAt, existing.itemId, uint8_t(existing.type), existing.guildId, existing.cancelled,
            record.createdAt, record.itemId, uint8_t(record.type), record.guildId, record.cancelled);
        if (replacing)
        {
            replacedKey = existing.createdAt;
            if (RetainsFinishedRow(existing) && !FinishedRowExpired(existing, now))
                finishedReplaced = existing;
            if (existing.guildGoldHeld > 0)
            {
                if (!existing.guildId || !EnsureRefundSchema(s))
                    return false;
                carryGuildId = existing.guildId;
                carryGold = existing.guildGoldHeld;
            }
        }
    }

    if (!record.createdAt)
        record.createdAt = now;
    // A new row gets a key above the row it replaces (kept as history) and any
    // older history row, so load keeps this row live. A tick on the same row
    // keeps its key.
    if (replacing || !hadExisting)
        record.createdAt = FreshOrderKeyLocked(s, record.botGuidLow, record.createdAt, now);
    record.updatedAt = now;
    // A replaced order no longer needs the components the old one asked for:
    // dropping its outgoing requests also keeps a stale child off the roster.
    if (replacing)
        s.subOrders.Clear(record.botGuidLow);
    // Unspent guild gold outlives the order: the row parks as a refund stub
    // instead of disappearing, and the refund pass pays it from any banker
    // visit, then deletes the stub. A stocked row is not over: it keeps
    // watching the bank and can still repay at the next banker.
    if (IsTerminal(record.state) && record.guildGoldHeld > 0)
        record.cancelled = true;

    // Every order row write runs synchronously on the caller's thread: a
    // queued row write could land after a later direct one, which is exactly
    // how a move the store confirmed could be undone by a stale snapshot.
    // The order tick writes a row at most once every few seconds.
    std::vector<std::string> statements;
    std::optional<RefundEntry> carryRefund;
    // The old row stays in the table only when it becomes history; otherwise
    // its exact key goes before the new row lands.
    if (replacedKey && !finishedReplaced)
        statements.push_back(OrderDeleteKeySql(record.botGuidLow, *replacedKey));
    if (carryGold > 0)
    {
        uint64_t const key = RefundKey(record.botGuidLow, carryGuildId);
        uint32_t const currentOwed = s.refunds.count(key) ? s.refunds[key].goldOwed : 0u;
        uint32_t const nextOwed = (carryGold > UINT32_MAX - currentOwed) ? UINT32_MAX : (currentOwed + carryGold);
        statements.push_back(Trinity::StringFormat(
            "REPLACE INTO `tortoise_bots_guild_order_refund` (`bot_guid`, `guild_id`, `gold_owed`, `updated_at`) "
            "VALUES ({}, {}, {}, {})",
            record.botGuidLow, carryGuildId, nextOwed, now));
        carryRefund = RefundEntry{ record.botGuidLow, carryGuildId, nextOwed, now };
    }
    statements.push_back(OrderUpsertSql(record));
    TbCharStore::Transaction(statements);

    if (finishedReplaced)
    {
        RememberFinishedLocked(s, *finishedReplaced);
        TC_LOG_INFO("tortoisebots", "[W9] kept finished guild order bot={} created={} state={}",
            finishedReplaced->botGuidLow, finishedReplaced->createdAt, StateToken(finishedReplaced->state));
    }
    if (carryRefund)
    {
        s.refunds[RefundKey(carryRefund->botGuidLow, carryRefund->guildId)] = *carryRefund;
        TC_LOG_INFO("tortoisebots", "[W9] preserved guild gold debt on replace bot={} guild={} moved={} owed={}",
            carryRefund->botGuidLow, carryRefund->guildId, carryGold, carryRefund->goldOwed);
    }
    if (replacing)
        s.pendingAuctionGold.erase(record.botGuidLow);

    bool fresh = true;
    if (auto const existing = s.orders.find(record.botGuidLow); existing != s.orders.end())
    {
        fresh = existing->second.createdAt != record.createdAt ||
            existing->second.itemId != record.itemId || existing->second.type != record.type;
    }
    TortoiseBots::h3::guild_read::NoteOrderHistory(record, fresh);

    s.orders[record.botGuidLow] = std::move(record);
    return true;
}

// The bot's row goes, in the same synchronous way as every other order row
// write of the store. Caller holds the store lock.
bool DeleteOrderRowLocked(StoreState& s, uint32_t botGuidLow)
{
    if (!EnsureSchema(s))
        return false;

    auto const active = s.orders.find(botGuidLow);
    if (active != s.orders.end())
    {
        uint64_t const createdAt = active->second.createdAt;
        TbCharStore::Execute(OrderDeleteKeySql(botGuidLow, createdAt));
        s.finishedOrders.erase(std::remove_if(s.finishedOrders.begin(), s.finishedOrders.end(),
            [botGuidLow, createdAt](OrderRecord const& row)
            {
                return row.botGuidLow == botGuidLow && row.createdAt == createdAt;
            }), s.finishedOrders.end());
    }
    else
    {
        // No live row in memory: this is a stale-cache cleanup, so remove the
        // bot's remaining rows (its history included) as before.
        TbCharStore::Execute(OrderDeleteSql(botGuidLow));
        s.finishedOrders.erase(std::remove_if(s.finishedOrders.begin(), s.finishedOrders.end(),
            [botGuidLow](OrderRecord const& row) { return row.botGuidLow == botGuidLow; }),
            s.finishedOrders.end());
    }

    ForgetOrderMemoryLocked(s, botGuidLow);
    return true;
}

bool DeleteOrderRow(uint32_t botGuidLow)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    return DeleteOrderRowLocked(s, botGuidLow);
}

// The rows of a move as the table now has them, replacing only those keys in
// memory: a failed verification must not drop unrelated orders or their
// auction reservations. Caller holds the store lock.
void ReconcileMoveRowsLocked(StoreState& s, uint32_t destinationBotGuidLow, uint64_t destinationCreatedAt,
    uint32_t sourceBotGuidLow, uint64_t sourceCreatedAt,
    std::vector<OrderRecord> const& children, std::optional<RefundEntry> const& carryRefund)
{
    auto reconcileOrder = [&s](uint32_t botGuidLow, uint64_t createdAt)
    {
        RowPresence const presence = OrderRowPresence(botGuidLow, createdAt);
        if (presence == RowPresence::Unknown)
            return;
        if (presence == RowPresence::Absent)
        {
            s.orders.erase(botGuidLow);
            TortoiseBots::h3::guild_read::ForgetOrderHistory(botGuidLow);
            return;
        }
        std::optional<OrderRecord> const row = ReadOrderRow(botGuidLow, createdAt);
        if (!row)
            return;
        s.orders[botGuidLow] = *row;
        TortoiseBots::h3::guild_read::NoteOrderHistory(*row, false);
    };
    reconcileOrder(destinationBotGuidLow, destinationCreatedAt);
    reconcileOrder(sourceBotGuidLow, sourceCreatedAt);
    for (OrderRecord const& child : children)
        reconcileOrder(child.botGuidLow, child.createdAt);

    if (!carryRefund)
        return;
    std::string const countSql = Trinity::StringFormat(
        "SELECT COUNT(*) FROM `tortoise_bots_guild_order_refund` WHERE `bot_guid` = {} AND `guild_id` = {}",
        carryRefund->botGuidLow, carryRefund->guildId);
    QueryResult const count = GuildRefundQueryCompat(countSql);
    if (!count)
        return;
    uint64_t const key = RefundKey(carryRefund->botGuidLow, carryRefund->guildId);
    if (!count->Fetch()[0].GetUInt64())
    {
        s.refunds.erase(key);
        return;
    }
    std::optional<uint32_t> const owed = ReadRefundOwed(carryRefund->botGuidLow, carryRefund->guildId);
    if (owed)
        s.refunds[key] = RefundEntry{ carryRefund->botGuidLow, carryRefund->guildId, *owed, carryRefund->updatedAt };
}
} // namespace

// A refused give must not leave the bot's previous terminal row on the list:
// the addon shows every row of the guild, so a stale cant/done reads as the
// result of the give just refused. Rows that still carry value are kept: a
// cancelled refund stub, a stocked keep watch, and any live row.
bool ForgetFinishedOrder(uint32_t botGuidLow)
{
    if (!botGuidLow)
        return false;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end())
        return false;
    OrderRecord const& row = it->second;
    if (!RefusedGiveForgetsRow(row.cancelled, row.guildGoldHeld, row.state))
        return false;
    return DeleteOrderRowLocked(s, botGuidLow);
}

bool GiveOrder(OrderRecord record)
{
    return GiveOrderImpl(std::move(record));
}

MoveRowResult MoveOrderRow(OrderRecord destination, std::optional<OrderRecord> const& sourceStub,
    uint32_t sourceBotGuidLow, uint64_t sourceCreatedAt, std::vector<OrderRecord> const& children)
{
    if (!destination.botGuidLow || !destination.itemId || !destination.amount || !sourceBotGuidLow ||
        !sourceCreatedAt || destination.botGuidLow == sourceBotGuidLow)
        return MoveRowResult::Refused;

    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!EnsureSchema(s))
        return MoveRowResult::Refused;

    uint64_t const now = uint64_t(std::time(nullptr));
    bool replacing = false;
    bool hadExisting = false;
    std::optional<OrderRecord> finishedReplaced;
    std::optional<uint64_t> replacedKey;
    uint32_t carryGuildId = 0;
    uint32_t carryGold = 0;
    if (auto const existingIt = s.orders.find(destination.botGuidLow); existingIt != s.orders.end())
    {
        OrderRecord const& existing = existingIt->second;
        hadExisting = true;
        replacing = guild_order_supply::IsOrderReplacement(
            existing.createdAt, existing.itemId, uint8_t(existing.type), existing.guildId,
            existing.cancelled, destination.createdAt, destination.itemId, uint8_t(destination.type),
            destination.guildId, destination.cancelled);
        if (replacing)
        {
            replacedKey = existing.createdAt;
            if (RetainsFinishedRow(existing) && !FinishedRowExpired(existing, now))
                finishedReplaced = existing;
            if (existing.guildGoldHeld > 0)
            {
                if (!existing.guildId || !EnsureRefundSchema(s))
                    return MoveRowResult::Refused;
                carryGuildId = existing.guildId;
                carryGold = existing.guildGoldHeld;
            }
        }
    }

    if (!destination.createdAt)
        destination.createdAt = now;
    // The moved row keeps its identity; only a destination that already holds
    // an order (or a history row at that key) needs a fresh key so neither row
    // is overwritten.
    if (replacing || !hadExisting)
        destination.createdAt = FreshOrderKeyLocked(s, destination.botGuidLow, destination.createdAt, now);
    destination.updatedAt = now;
    if (IsTerminal(destination.state) && destination.guildGoldHeld > 0)
        destination.cancelled = true;

    std::vector<OrderRecord> childRows = children;
    for (OrderRecord& child : childRows)
        child.updatedAt = now;

    std::vector<std::string> statements;
    std::optional<RefundEntry> carryRefund;
    if (replacedKey && !finishedReplaced)
        statements.push_back(OrderDeleteKeySql(destination.botGuidLow, *replacedKey));
    if (carryGold > 0)
    {
        uint64_t const key = RefundKey(destination.botGuidLow, carryGuildId);
        uint32_t const currentOwed = s.refunds.count(key) ? s.refunds[key].goldOwed : 0u;
        uint32_t const nextOwed = (carryGold > UINT32_MAX - currentOwed) ? UINT32_MAX : (currentOwed + carryGold);
        statements.push_back(Trinity::StringFormat(
            "REPLACE INTO `tortoise_bots_guild_order_refund` (`bot_guid`, `guild_id`, `gold_owed`, `updated_at`) "
            "VALUES ({}, {}, {}, {})",
            destination.botGuidLow, carryGuildId, nextOwed, now));
        carryRefund = RefundEntry{ destination.botGuidLow, carryGuildId, nextOwed, now };
    }
    statements.push_back(OrderUpsertSql(destination));
    // Grandchildren follow the moved row in the same write, so completion and
    // failure still resolve a parent however the write landed.
    for (OrderRecord const& child : childRows)
        statements.push_back(OrderUpsertSql(child));
    if (sourceStub)
        statements.push_back(OrderUpsertSql(*sourceStub));
    else
        statements.push_back(OrderDeleteKeySql(sourceBotGuidLow, sourceCreatedAt));

    TbCharStore::Transaction(statements);

    // Read back what was written. A row the database cannot answer for is not
    // "gone": a wrong guess here is an order that returns after a restart.
    auto rowsMatch = [&]() -> bool
    {
        std::optional<OrderRecord> const stored = ReadOrderRow(destination.botGuidLow, destination.createdAt);
        if (!stored || !SameStoredOrder(destination, *stored))
            return false;
        for (OrderRecord const& child : childRows)
        {
            std::optional<OrderRecord> const storedChild = ReadOrderRow(child.botGuidLow, child.createdAt);
            if (!storedChild || !SameStoredOrder(child, *storedChild))
                return false;
        }
        if (sourceStub)
        {
            std::optional<OrderRecord> const storedSource = ReadOrderRow(sourceBotGuidLow, sourceCreatedAt);
            if (!storedSource || !SameStoredOrder(*sourceStub, *storedSource))
                return false;
        }
        else if (OrderRowPresence(sourceBotGuidLow, sourceCreatedAt) != RowPresence::Absent)
            return false;
        if (carryRefund)
        {
            std::optional<uint32_t> const owed = ReadRefundOwed(carryRefund->botGuidLow, carryRefund->guildId);
            if (!owed || *owed != carryRefund->goldOwed)
                return false;
        }
        return true;
    };

    if (!rowsMatch())
    {
        // The rows may have landed and only the read failed. Reconcile the
        // keys this move touched from the table (other orders and their
        // auction reservations stay as they are) and let a second read decide.
        TC_LOG_WARN("tortoisebots", "[W9] move bot={} -> bot={} could not be read back: reconciling its rows",
            sourceBotGuidLow, destination.botGuidLow);
        ReconcileMoveRowsLocked(s, destination.botGuidLow, destination.createdAt,
            sourceBotGuidLow, sourceCreatedAt, childRows, carryRefund);
        if (!rowsMatch())
        {
            TC_LOG_ERROR("tortoisebots", "[W9] move bot={} -> bot={} is unresolved: the affected rows were "
                "reconciled from the table", sourceBotGuidLow, destination.botGuidLow);
            return MoveRowResult::Unresolved;
        }
    }

    if (carryRefund)
    {
        s.refunds[RefundKey(carryRefund->botGuidLow, carryRefund->guildId)] = *carryRefund;
        TC_LOG_INFO("tortoisebots", "[W9] preserved guild gold debt on move bot={} guild={} moved={} owed={}",
            carryRefund->botGuidLow, carryRefund->guildId, carryGold, carryRefund->goldOwed);
    }
    if (replacing)
        s.pendingAuctionGold.erase(destination.botGuidLow);
    if (finishedReplaced)
    {
        RememberFinishedLocked(s, *finishedReplaced);
        TC_LOG_INFO("tortoisebots", "[W9] kept finished guild order bot={} created={} state={}",
            finishedReplaced->botGuidLow, finishedReplaced->createdAt, StateToken(finishedReplaced->state));
    }

    bool fresh = true;
    if (auto const existing = s.orders.find(destination.botGuidLow); existing != s.orders.end())
    {
        fresh = existing->second.createdAt != destination.createdAt ||
            existing->second.itemId != destination.itemId ||
            existing->second.type != destination.type;
    }
    TortoiseBots::h3::guild_read::NoteOrderHistory(destination, fresh);
    s.orders[destination.botGuidLow] = destination;

    for (OrderRecord const& child : childRows)
    {
        TortoiseBots::h3::guild_read::NoteOrderHistory(child, false);
        s.orders[child.botGuidLow] = child;
    }

    if (sourceStub)
    {
        TortoiseBots::h3::guild_read::NoteOrderHistory(*sourceStub, false);
        s.orders[sourceBotGuidLow] = *sourceStub;
    }
    else
    {
        s.orders.erase(sourceBotGuidLow);
        s.pendingAuctionGold.erase(sourceBotGuidLow);
        TortoiseBots::h3::guild_read::ForgetOrderHistory(sourceBotGuidLow);
    }
    return MoveRowResult::Moved;
}

void ForgetUnconfirmedMove(uint32_t destinationBotGuidLow, uint32_t sourceBotGuidLow,
    std::vector<OrderRecord> const& children)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto forget = [&s](uint32_t botGuidLow)
    {
        s.orders.erase(botGuidLow);
        s.pendingAuctionGold.erase(botGuidLow);
        TortoiseBots::h3::guild_read::ForgetOrderHistory(botGuidLow);
    };
    forget(destinationBotGuidLow);
    forget(sourceBotGuidLow);
    for (OrderRecord const& child : children)
        forget(child.botGuidLow);
    ReloadRefundsLocked(s);
    TC_LOG_ERROR("tortoisebots", "[W9] unconfirmed move bot={} -> bot={}: its rows stay off until the next load",
        sourceBotGuidLow, destinationBotGuidLow);
}

bool OrderRefundStoreAvailable()
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    return EnsureRefundSchema(s);
}

bool GiverMayDrawGuildGold(uint32_t guildId, uint32_t giverGuidLow)
{
    if (!guildId || !giverGuidLow)
        return false;
    return tbhost::guild::HasAnyRankRight(guildId,
        ObjectGuid::Create<HighGuid::Player>(giverGuidLow), GR_RIGHT_WITHDRAW_GOLD);
}

namespace
{
// The rows below `botGuidLow` (itself first), cancelled refund stubs included so
// a live grandchild under one is still reached by a branch cancel. Caller holds
// the store lock.
std::vector<OrderRecord> BranchRowsLocked(StoreState& s, uint32_t botGuidLow)
{
    std::vector<OrderRecord> out;
    auto const root = s.orders.find(botGuidLow);
    if (root == s.orders.end())
        return out;
    out.push_back(root->second);
    for (size_t i = 0; i < out.size(); ++i)
        for (auto const& [guid, row] : s.orders)
            if (row.parentBotGuidLow == out[i].botGuidLow)
                out.push_back(row);
    return out;
}

// A cancelled child that already carries its quota detaches into a final
// top-level delivery: the branch stops, the stock still reaches the bank (or
// the giver by mail), and the normal delivery path owns the row from here.
void DetachForFinalDelivery(OrderRecord& row)
{
    uint32_t const rootGiver = row.rootGiverGuidLow ? row.rootGiverGuidLow : row.giverGuidLow;
    row.parentBotGuidLow = 0;
    row.rootGiverGuidLow = rootGiver;
    row.giverGuidLow = rootGiver;
    // The row stays cancelled: this is the cancelled order's last hand-over,
    // not a new order. Its delivery drain ends it instead of sending it back
    // to work when one stack has moved.
    row.cancelled = true;
    row.state = OrderState::Delivering;
    row.reason = OrderReason::None;
    row.supplyStep = SupplyStep::Deliver;
    row.supplyReturnStep = SupplyStep::None;
    row.supplyItemId = row.itemId;
    row.supplyCount = 0;
    row.supplyGoldCount = 0;
    row.needItems.clear();
    row.needWhispered = false;
    row.needBankDenied = false;
    row.handedOver = false;
    // A cancel is the player saying stop: the stock still owed goes out from
    // where the bot stands on the next tick, no walk to a mailbox.
    row.deliverNow = true;
}

// One cancelled row: unspent guild gold stays a refund stub, a carrying
// delivery detaches, and anything else is removed. Returns false only when the
// row write failed.
bool CancelBranchRow(OrderRecord const& row, std::string& outAction)
{
    // A cancelled row is usually a refund stub the pass is done with. A
    // cancelled delivery is not: it still carries the stock, so a second
    // cancel must leave the hand-over running instead of deleting it.
    if (row.cancelled)
    {
        if (CancelledDeliveryRuns(row.cancelled, row.state))
        {
            outAction = "delivering";
            return true;
        }
        outAction = "removed";
        return DeleteOrderRow(row.botGuidLow);
    }
    // Unspent guild gold outlives the order: cancelling parks the row as a
    // refund stub the refund pass pays at the next banker visit, instead of
    // dropping a debt the guild is still owed.
    if (row.guildGoldHeld > 0)
    {
        OrderRecord stub = row;
        stub.cancelled = true;
        stub.state = OrderState::Working;
        stub.reason = OrderReason::None;
        stub.supplyStep = SupplyStep::None;
        stub.supplyReturnStep = SupplyStep::None;
        stub.supplyItemId = 0;
        stub.supplyCount = 0;
        stub.supplyGoldCount = 0;
        stub.needItems.clear();
        stub.needWhispered = false;
        stub.needBankDenied = false;
        stub.reportedHave = 0;
        outAction = "refund-stub";
        return GiveOrder(stub);
    }

    Player* bot = FindOnlineBot(row.botGuidLow);
    uint32_t const bagCount = bot ? BagItemCount(bot, row.itemId) : 0;
    if (CancelledChildDeposits(row.state, row.reason, row.delivered, bagCount, 0, row.amount))
    {
        OrderRecord live = row;
        DetachForFinalDelivery(live);
        outAction = "delivering";
        if (!GiveOrder(live))
            return false;
        // The row now delivers on its own; a handler that clears the work
        // flag after a cancel must not strand it (TickBotOrder also picks a
        // detached delivery up without the flag).
        SetOrderWorking(row.botGuidLow, true);
        return true;
    }
    outAction = "removed";
    return DeleteOrderRow(row.botGuidLow);
}
} // namespace

bool CancelOrder(uint32_t botGuidLow, bool* outDeliveryKept)
{
    if (outDeliveryKept)
        *outDeliveryKept = false;
    if (!botGuidLow)
        return false;
    ForgetBankerLeg(botGuidLow);

    std::optional<OrderRecord> target;
    std::vector<OrderRecord> branch;
    {
        StoreState& s = State();
        std::lock_guard<std::mutex> lock(s.mutex);
        if (!EnsureSchema(s))
            return false;
        auto const it = s.orders.find(botGuidLow);
        if (it == s.orders.end())
            return false;
        target = it->second;
        branch = BranchRowsLocked(s, botGuidLow);
        for (OrderRecord const& row : branch)
            s.subOrders.Clear(row.botGuidLow);
    }

    // Cancelling a parent cancels its whole branch first: the children stop,
    // and a child already carrying its quota detaches so its delivery still
    // lands. Only the row the caller named can fail the branch.
    std::string action;
    for (size_t i = 1; i < branch.size(); ++i)
    {
        if (!CancelBranchRow(branch[i], action))
            TC_LOG_WARN("tortoisebots", "[W9] branch cancel could not write bot={} action={}",
                branch[i].botGuidLow, action);
        else
            TC_LOG_INFO("tortoisebots", "[W9] branch cancel bot={} parent={} item={} action={}",
                branch[i].botGuidLow, branch[i].parentBotGuidLow, branch[i].itemId, action);
    }

    if (!CancelBranchRow(*target, action))
        return false;

    // A cancelled child leaves its item on the parent's need list; a parent
    // cancelled with the branch has no parent to tell.
    if (target->parentBotGuidLow)
    {
        uint32_t const missing = target->amount > target->delivered ? target->amount - target->delivered : target->amount;
        NoteSubOrderFailed(target->parentBotGuidLow, target->itemId, missing);
    }
    // A branch row that was cancelled by its parent and is now live again
    // (detached) must not be taken for a removed target above.
    bool const deliveryKept = action == "delivering";
    if (outDeliveryKept)
        *outDeliveryKept = deliveryKept;
    if (!deliveryKept)
        SetOrderWorking(botGuidLow, false);
    return true;
}

void ReserveGuildGoldForPurchase(uint32_t botGuidLow)
{
    ReserveAuctionGold(botGuidLow);
}

// The copper the bot holds but no order row can carry becomes a refund-ledger
// debt, so the guild gets it back at the next banker visit instead of the
// withdrawal vanishing with the row it could not update.
bool ParkGuildGoldRefund(uint32_t botGuidLow, uint32_t guildId, uint32_t copper)
{
    if (!botGuidLow || !guildId || !copper)
        return false;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!EnsureRefundSchema(s))
        return false;

    uint64_t const key = RefundKey(botGuidLow, guildId);
    uint32_t const currentOwed = s.refunds.count(key) ? s.refunds[key].goldOwed : 0u;
    uint32_t const nextOwed = (copper > UINT32_MAX - currentOwed) ? UINT32_MAX : (currentOwed + copper);
    uint64_t const now = uint64_t(std::time(nullptr));
    TbCharStore::Execute(Trinity::StringFormat(
        "REPLACE INTO `tortoise_bots_guild_order_refund` (`bot_guid`, `guild_id`, `gold_owed`, `updated_at`) "
        "VALUES ({}, {}, {}, {})",
        botGuidLow, guildId, nextOwed, now));
    s.refunds[key] = RefundEntry{ botGuidLow, guildId, nextOwed, now };
    TC_LOG_WARN("tortoisebots", "[W9] parked guild gold debt bot={} guild={} copper={} owed={}",
        botGuidLow, guildId, copper, nextOwed);
    return true;
}

void RecordOrderPurchase(uint32_t botGuidLow, uint32_t copper)
{
    if (!botGuidLow || !copper)
        return;
    std::optional<OrderRecord> row = FindOrder(botGuidLow);
    if (!row)
        return;
    guild_order_supply::ApplyOrderPurchase(copper, row->guildGoldHeld, row->ahGoldSpent);
    GiveOrder(*row);
}

bool CanRefundOrderHeldGold(uint32_t botGuidLow)
{
    if (!botGuidLow)
        return false;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end())
        return false;
    OrderRecord const& ord = it->second;
    bool const working = s.workingBots.count(botGuidLow) > 0;
    bool const pendingAh = s.pendingAuctionGold.count(botGuidLow) > 0;
    return guild_order_supply::RefundAllowedForOrder(
        true, ord.cancelled, IsFinished(ord.state), working, pendingAh);
}

uint32_t PendingGuildGoldRefund(uint32_t botGuidLow, uint32_t guildId)
{
    if (!botGuidLow || !guildId)
        return 0;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.refunds.find(RefundKey(botGuidLow, guildId));
    return it != s.refunds.end() ? it->second.goldOwed : 0;
}

bool RecordGuildGoldRefunded(uint32_t botGuidLow, uint32_t guildId, uint32_t moved)
{
    if (!botGuidLow || !guildId || !moved)
        return false;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    uint64_t const key = RefundKey(botGuidLow, guildId);
    auto it = s.refunds.find(key);
    if (it == s.refunds.end() || it->second.goldOwed == 0)
        return false;
    if (!EnsureRefundSchema(s))
        return false;

    uint32_t const left = moved >= it->second.goldOwed ? 0 : (it->second.goldOwed - moved);
    uint64_t const now = uint64_t(std::time(nullptr));
    if (left == 0)
    {
        TbCharStore::Execute(Trinity::StringFormat(
            "DELETE FROM `tortoise_bots_guild_order_refund` WHERE `bot_guid` = {} AND `guild_id` = {}",
            botGuidLow, guildId));
    }
    else
    {
        TbCharStore::Execute(Trinity::StringFormat(
            "REPLACE INTO `tortoise_bots_guild_order_refund` (`bot_guid`, `guild_id`, `gold_owed`, `updated_at`) "
            "VALUES ({}, {}, {}, {})",
            botGuidLow, guildId, left, now));
    }

    if (left == 0)
        s.refunds.erase(it);
    else
    {
        it->second.goldOwed = left;
        it->second.updatedAt = now;
    }
    return true;
}

bool NoteRelistPosted(uint32_t botGuidLow, uint32_t guildId, uint32_t itemId, uint32_t count,
    uint32_t unitPrice, uint32_t bid, uint32_t buyout, uint32_t deposit, uint32_t durationSec)
{
    if (!botGuidLow || !guildId || !itemId || !count)
        return false;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!EnsureRelistSchema(s))
        return false;

    RelistLedgerEntry entry;
    entry.botGuidLow = botGuidLow;
    entry.guildId = guildId;
    entry.itemId = itemId;
    entry.count = count;
    entry.unitPrice = unitPrice;
    entry.bid = bid;
    entry.buyout = buyout;
    entry.deposit = deposit;
    entry.postedAtSec = uint64_t(std::time(nullptr));
    entry.expiresAtSec = entry.postedAtSec + durationSec;
    std::vector<RelistLedgerEntry>& rows = s.relists[botGuidLow];
    entry.seq = 1;
    for (RelistLedgerEntry const& row : rows)
        if (row.seq >= entry.seq)
            entry.seq = row.seq + 1;

    TbCharStore::Execute(Trinity::StringFormat(
        "REPLACE INTO `tortoise_bots_guild_relist` (`bot_guid`, `seq`, `guild_id`, `item_id`, "
        "`count`, `unit_price`, `bid`, `buyout`, `deposit`, `posted_at`, `expires_at`, `state`, "
        "`claim_mail`, `held_gold`, `held_count`) "
        "VALUES ({}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, 0, 0, 0, 0)",
        entry.botGuidLow, entry.seq, entry.guildId, entry.itemId, entry.count, entry.unitPrice,
        entry.bid, entry.buyout, entry.deposit, uint32_t(entry.postedAtSec),
        uint32_t(entry.expiresAtSec)));
    rows.push_back(entry);
    TC_LOG_INFO("tortoisebots", "[W9] relist posted bot={} guild={} item={} count={} unit={} buyout={} deposit={}",
        botGuidLow, guildId, itemId, count, unitPrice, buyout, deposit);
    return true;
}

std::vector<RelistLedgerEntry> RelistEntries(uint32_t botGuidLow)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.relists.find(botGuidLow);
    return it != s.relists.end() ? it->second : std::vector<RelistLedgerEntry>();
}

// One state change of a ledger row: the statement is issued before memory
// changes, so the table and the store never disagree about a claimed mail.
bool WriteRelistState(uint32_t botGuidLow, uint32_t seq, RelistState state, uint32_t mailId,
    uint32_t gold, uint32_t items)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!EnsureRelistSchema(s))
        return false;
    auto const mapIt = s.relists.find(botGuidLow);
    if (mapIt == s.relists.end())
        return false;
    auto const rowIt = std::find_if(mapIt->second.begin(), mapIt->second.end(),
        [seq](RelistLedgerEntry const& row) { return row.seq == seq; });
    if (rowIt == mapIt->second.end())
        return false;
    TbCharStore::Execute(Trinity::StringFormat(
        "UPDATE `tortoise_bots_guild_relist` SET `state` = {}, `claim_mail` = {}, `held_gold` = {}, "
        "`held_count` = {} WHERE `bot_guid` = {} AND `seq` = {}",
        uint32_t(state), mailId, gold, items, botGuidLow, seq));
    rowIt->state = state;
    rowIt->claimMailId = mailId;
    rowIt->heldGold = gold;
    rowIt->heldCount = items;
    return true;
}

bool NoteRelistClaimed(uint32_t botGuidLow, uint32_t seq, uint32_t mailId, uint32_t gold,
    uint32_t items)
{
    if (!mailId)
        return false;
    return WriteRelistState(botGuidLow, seq, RelistState::Claimed, mailId, gold, items);
}

bool NoteRelistReceived(uint32_t botGuidLow, uint32_t seq, uint32_t gold, uint32_t items)
{
    return WriteRelistState(botGuidLow, seq, RelistState::Received, 0, gold, items);
}

bool SaveRelistRow(RelistLedgerEntry const& row)
{
    if (!row.botGuidLow || !row.seq)
        return false;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!EnsureRelistSchema(s))
        return false;
    TbCharStore::Execute(Trinity::StringFormat(
        "REPLACE INTO `tortoise_bots_guild_relist` (`bot_guid`, `seq`, `guild_id`, `item_id`, "
        "`count`, `unit_price`, `bid`, `buyout`, `deposit`, `posted_at`, `expires_at`, `state`, "
        "`claim_mail`, `held_gold`, `held_count`) "
        "VALUES ({}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {})",
        row.botGuidLow, row.seq, row.guildId, row.itemId, row.count, row.unitPrice, row.bid,
        row.buyout, row.deposit, uint32_t(row.postedAtSec), uint32_t(row.expiresAtSec),
        uint32_t(row.state), row.claimMailId, row.heldGold, row.heldCount));
    std::vector<RelistLedgerEntry>& rows = s.relists[row.botGuidLow];
    auto const it = std::find_if(rows.begin(), rows.end(),
        [&row](RelistLedgerEntry const& existing) { return existing.seq == row.seq; });
    if (it == rows.end())
        rows.push_back(row);
    else
        *it = row;
    return true;
}

bool DeleteRelistRow(uint32_t botGuidLow, uint32_t seq)
{
    if (!botGuidLow || !seq)
        return false;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!EnsureRelistSchema(s))
        return false;
    TbCharStore::Execute(Trinity::StringFormat(
        "DELETE FROM `tortoise_bots_guild_relist` WHERE `bot_guid` = {} AND `seq` = {}",
        botGuidLow, seq));
    auto const mapIt = s.relists.find(botGuidLow);
    if (mapIt == s.relists.end())
        return true;
    std::vector<RelistLedgerEntry>& rows = mapIt->second;
    rows.erase(std::remove_if(rows.begin(), rows.end(),
        [seq](RelistLedgerEntry const& row) { return row.seq == seq; }), rows.end());
    if (rows.empty())
        s.relists.erase(mapIt);
    return true;
}

std::vector<RelistLedgerEntry> RelistDeposits(uint32_t botGuidLow)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    std::vector<RelistLedgerEntry> due;
    auto const it = s.relists.find(botGuidLow);
    if (it == s.relists.end())
        return due;
    for (RelistLedgerEntry const& row : it->second)
        if (RelistNeedsDeposit(row))
            due.push_back(row);
    return due;
}

namespace
{
// The relist ledger's mail and banker scan cadence: the mail waits in the box
// for a while and a row for days, so five seconds is plenty.
constexpr uint64_t kRelistScanIntervalSec = 5;

std::unordered_map<uint32_t, uint64_t>& RelistScanTimes()
{
    static std::unordered_map<uint32_t, uint64_t> next;
    return next;
}

// The stack a returned relist put back in the bags. An expired listing returns
// the posted stack whole, so the largest stack of that item is the one the bank
// takes; a short one is left to the bot's own leftover handling.
Item* FindRelistBagStack(Player* bot, uint32_t itemId)
{
    Item* best = nullptr;
    auto consider = [&](Item* item)
    {
        if (!item || item->GetEntry() != itemId)
            return;
        if (!best || item->GetCount() > best->GetCount())
            best = item;
    };
    for (uint8_t slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(bot); ++slot)
        consider(bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));
    for (uint8_t bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
        if (Bag* pBag = bot->GetBagByPos(bag))
            for (uint32_t slot = 0; slot < pBag->GetBagSize(); ++slot)
                consider(pBag->GetItemByPos(uint8_t(slot)));
    return best;
}

// One received ledger row paid at the banker: the reserve is written before
// the bank is asked, so a crash between the two loses the value rather than
// paying it twice. Whatever the bank refused goes back on the row.
void PayRelistRow(Player* bot, RelistLedgerEntry const& row, ObjectGuid const& bankerGuid)
{
    uint32_t const botGuidLow = bot->GetGUID().GetCounter();
    if (row.guildId != bot->GetGuildId())
    {
        // The bot left the row's guild: the value is not that guild's any more.
        DeleteRelistRow(botGuidLow, row.seq);
        return;
    }
    uint32_t gold = row.heldGold;
    if (uint64_t(gold) > bot->GetMoney())
        gold = uint32_t(bot->GetMoney());
    Item* stack = row.heldCount ? FindRelistBagStack(bot, row.itemId) : nullptr;
    // Only a whole returned stack is banked here; a short one is the bot's own
    // leftover to hand in with the order.
    uint32_t const items = (stack && stack->GetCount() <= row.heldCount) ? stack->GetCount() : 0;
    if (!gold && !items)
        return;

    RelistLedgerEntry reserved = row;
    reserved.heldGold -= gold;
    reserved.heldCount -= items;
    bool const reservedOk = RelistNeedsDeposit(reserved)
        ? tbhost::guild_orders::SaveRelistRow(reserved) : DeleteRelistRow(botGuidLow, row.seq);
    if (!reservedOk)
        return;

    uint32_t paidGold = 0;
    if (gold)
    {
        uint64_t const before = bot->GetMoney();
        std::string failReason;
        if (tbhost::guild::DepositMoney(bot, bankerGuid, gold, &failReason))
        {
            uint64_t const after = bot->GetMoney();
            if (before > after)
                paidGold = uint32_t(std::min<uint64_t>(before - after, UINT32_MAX));
        }
    }
    uint32_t paidItems = 0;
    if (items && stack)
    {
        for (uint8_t tab = 0; tab < kDeliveryTabCount; ++tab)
        {
            std::string failReason;
            if (tbhost::guild::DepositItem(bot, bankerGuid, tab, stack, &failReason))
            {
                paidItems = items;
                break;
            }
        }
    }
    if (paidGold != gold || paidItems != items)
    {
        RelistLedgerEntry owed = row;
        owed.heldGold -= paidGold;
        owed.heldCount -= paidItems;
        if (RelistNeedsDeposit(owed))
            tbhost::guild_orders::SaveRelistRow(owed);
        else
            DeleteRelistRow(botGuidLow, row.seq);
    }
    TC_LOG_INFO("tortoisebots", "[W9] relist bank bot={} guild={} item={} gold={} items={}",
        botGuidLow, row.guildId, row.itemId, paidGold, paidItems);
}
} // namespace

void TickRelistLedger(Player* bot)
{
    if (!bot || !bot->IsInWorld() || !bot->FindMap() || !bot->GetGuildId())
        return;
    uint32_t const botGuidLow = bot->GetGUID().GetCounter();
    uint64_t const nowSec = uint64_t(std::time(nullptr));
    uint64_t& nextScan = RelistScanTimes()[botGuidLow];
    if (nowSec < nextScan)
        return;
    nextScan = nowSec + kRelistScanIntervalSec;
    // The cadence is checked before the store: a bot without a ledger row
    // costs one map lookup per scan, not a row copy on every tick.
    std::vector<RelistLedgerEntry> const rows = RelistEntries(botGuidLow);
    if (rows.empty())
        return;
    if (bot->isDead() || bot->IsInCombat())
        return;

    // A sale or an expiry notification is guild-funded value: settle it into
    // the bot's hands where it stands (the read never walks the bot). A row
    // whose mail was taken but not recorded also settles here, without mail.
    if (RelistClaimPending(rows) || !bot->GetMails().empty())
    {
        if (PlayerbotAI* botAI = PlayerbotAIStorage::Instance().GetAI(bot))
            ai::TakeRelistMail(botAI);
    }

    // Paying the guild back is the idle pass's errand: a working order owns the
    // bot's movement, and its own mailbox and banker steps come first.
    if (IsOrderWorking(botGuidLow))
        return;
    std::vector<RelistLedgerEntry> const due = RelistDeposits(botGuidLow);
    if (due.empty())
        return;
    GameObject* banker = tbhost::guild::FindGuildBanker(bot, kW2MaxVisitDistYd);
    if (!banker)
        return;
    if (!bot->GetGameObjectIfCanInteractWith(banker->GetGUID(), GAMEOBJECT_TYPE_GUILD_BANK))
    {
        bot->GetMotionMaster()->MovePoint(0, banker->GetPositionX(), banker->GetPositionY(),
            banker->GetPositionZ());
        return;
    }
    for (RelistLedgerEntry const& row : due)
        PayRelistRow(bot, row, banker->GetGUID());
}

IGatherCraftProvider& GatherCraft() { return *g_gatherCraft; }
IAuctionBuyProvider& AuctionBuy() { return *g_auctionBuy; }
IDeliveryProvider& Delivery() { return *g_delivery; }

void SetGatherCraftProvider(IGatherCraftProvider* provider) { g_gatherCraft = provider ? provider : &g_hostGatherCraft; }
void SetAuctionBuyProvider(IAuctionBuyProvider* provider) { g_auctionBuy = provider ? provider : &g_hostAuctionBuy; }
void SetDeliveryProvider(IDeliveryProvider* provider) { g_delivery = provider ? provider : &g_hostDelivery; }

void SetOrderWorking(uint32_t botGuidLow, bool working)
{
    if (!botGuidLow)
        return;
    {
        StoreState& s = State();
        std::lock_guard<std::mutex> lock(s.mutex);
        s.workClocks.erase(botGuidLow);
        if (working)
        {
            if (s.workingBots.insert(botGuidLow).second)
                s.workingCount.fetch_add(1, std::memory_order_relaxed);
            s.tickThrottle.erase(botGuidLow);
        }
        else
        {
            if (s.workingBots.erase(botGuidLow))
                s.workingCount.fetch_sub(1, std::memory_order_relaxed);
            s.pendingAuctionGold.erase(botGuidLow);
            // A bot that stopped working places no more children: its pending
            // requests would otherwise wake up against an order nobody runs.
            s.subOrders.Clear(botGuidLow);
        }
    }
    // An order that starts, stops or is replaced must not keep the previous
    // farm trip's travel target: the new leg plans its own zone.
    if (Player* bot = ObjectAccessor::FindPlayer(ObjectGuid::Create<HighGuid::Player>(botGuidLow)))
    {
        tbhost::guild_order_farm::ClearTrip(bot);
        tbhost::guild_order_deliver::ClearTrip(bot);
    }
}

void TickOrderWorkClock(Player* bot, uint32_t elapsedMs)
{
    if (!bot || !bot->IsInWorld() || !bot->IsAlive() || bot->GetGroup() || !elapsedMs)
        return;
    StoreState& s = State();
    if (!s.workingCount.load(std::memory_order_relaxed))
        return;
    uint32_t const botGuidLow = bot->GetGUID().GetCounter();
    if (!botGuidLow)
        return;
    std::optional<OrderRecord> flush;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (!s.workingBots.count(botGuidLow))
        {
            s.workClocks.erase(botGuidLow);
            return;
        }
        auto const orderIt = s.orders.find(botGuidLow);
        uint64_t const nowMs = GameTime::GetGameTimeMS();
        if (orderIt == s.orders.end() || orderIt->second.cancelled ||
            orderIt->second.state != OrderState::Working)
        {
            // Leaving the working state (delivery, cancellation, finish):
            // bank the seconds worked so far before the clock goes.
            flush = FlushWorkedLocked(s, botGuidLow, nowMs, true);
            s.workClocks.erase(botGuidLow);
        }
        else
        {
            OrderWorkClock& clock = s.workClocks[botGuidLow];
            if (!clock.lastTickMs)
            {
                clock.lastTickMs = nowMs;
                clock.lastFlushMs = nowMs;
                return;
            }
            clock.lastTickMs = nowMs;
            uint64_t const carry = uint64_t(clock.carryMs) + std::min<uint32_t>(elapsedMs, 2 * kWorkClockFlushMs);
            if (carry >= 1000)
            {
                clock.pendingSec = SaturatingAdd(clock.pendingSec, uint32_t(carry / 1000));
                clock.carryMs = uint32_t(carry % 1000);
            }
            else
                clock.carryMs = uint32_t(carry);
            // The limit is reached even if the bot never stands still long
            // enough for the step tick: the row moves to its last delivery
            // here, and the next idle tick hands the stock over.
            OrderRecord& record = orderIt->second;
            uint32_t const wouldBeTotal = SaturatingAdd(record.workedTotalSec, clock.pendingSec);
            if (clock.pendingSec && IsOrderTimeout(wouldBeTotal, record.hours))
            {
                flush = FlushWorkedLocked(s, botGuidLow, nowMs, true);
                // The sourcing leg stops with the clock: its pending step is
                // not part of the last delivery.
                g_hostGatherCraft.ClearPending(botGuidLow);
                record.state = OrderState::Delivering;
                record.reason = OrderReason::Timeout;
                record.supplyStep = SupplyStep::Deliver;
                record.supplyReturnStep = SupplyStep::None;
                record.supplyItemId = record.itemId;
                record.supplyCount = 0;
                record.supplyGoldCount = 0;
                flush = record;
            }
            else
                flush = FlushWorkedLocked(s, botGuidLow, nowMs, false);
        }
    }
    if (flush)
        GiveOrder(*flush);
}

static uint32_t PendingWorkedSeconds(uint32_t botGuidLow)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.workClocks.find(botGuidLow);
    return it == s.workClocks.end() ? 0 : it->second.pendingSec;
}

static void TakePendingWorkedSeconds(uint32_t botGuidLow)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.workClocks.find(botGuidLow);
    if (it != s.workClocks.end())
        it->second.pendingSec = 0;
}

// Memory only: the minute work flush and every other row write persist the
// counters, so a farm grind costs no extra DB write as its bags fill.
static void NoteOrderProgress(uint32_t botGuidLow, uint32_t reportedHave, uint32_t reportedCarry)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end() || it->second.state != OrderState::Working)
        return;
    OrderRecord& record = it->second;
    if (!WorkingProgressMoved(record.reportedCarry, record.reportedHave, reportedCarry, reportedHave))
        return;
    record.reportedCarry = reportedCarry;
    if (reportedHave > record.reportedHave)
        record.reportedHave = reportedHave;
}

void OnBotLogout(uint32_t botGuidLow)
{
    if (!botGuidLow)
        return;
    DisenchantForgetBot(botGuidLow);
    ForgetGuildOrderQueueSession(botGuidLow);
    ForgetEnchantOrder(botGuidLow);
    ForgetBankerLeg(botGuidLow);
    tbhost::guild_order_farm::ForgetTrip(botGuidLow);
    tbhost::guild_order_deliver::ForgetTrip(botGuidLow);
    g_hostAuctionBuy.ForgetBot(botGuidLow);
    RelistScanTimes().erase(botGuidLow);
    g_hostGatherCraft.ClearPending(botGuidLow);
    StoreState& s = State();
    std::optional<OrderRecord> flush;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        flush = FlushWorkedLocked(s, botGuidLow, GameTime::GetGameTimeMS(), true);
        if (s.workingBots.erase(botGuidLow))
            s.workingCount.fetch_sub(1, std::memory_order_relaxed);
        s.pendingAuctionGold.erase(botGuidLow);
        s.tickThrottle.erase(botGuidLow);
        s.sourceWaitFromMs.erase(botGuidLow);
        s.workClocks.erase(botGuidLow);
    }
    if (flush)
        GiveOrder(*flush);
}

namespace
{
// A resumed row records when its bot logged in, so the ticks that run before
// the engine attaches wait for it instead of reading an empty source plan as
// a verdict. The stamp is memory-only and dies with the row's session.
void NoteLoginSourceWait(uint32_t botGuidLow)
{
    if (!botGuidLow)
        return;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.sourceWaitFromMs[botGuidLow] = uint32_t(GameTime::GetGameTimeMS());
}

bool LoginSourceWaitActive(uint32_t botGuidLow, uint32_t nowMs)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.sourceWaitFromMs.find(botGuidLow);
    return it != s.sourceWaitFromMs.end() &&
        nowMs - it->second < TortoiseBots::GuildOrders::kSourceWaitAfterLoginMs;
}
} // namespace

void OnBotLogin(Player* bot)
{
    if (!bot)
        return;
    uint32_t const botGuidLow = bot->GetGUID().GetCounter();
    std::optional<OrderRecord> const row = FindOrder(botGuidLow);
    if (!row || row->cancelled)
        return;
    switch (row->state)
    {
        case OrderState::Working:
        case OrderState::Waiting:
        case OrderState::Stocked:
        case OrderState::Delivering:
            SetOrderWorking(botGuidLow, true);
            NoteLoginSourceWait(botGuidLow);
            return;
        default:
            return;
    }
}

bool IsOrderWorking(uint32_t botGuidLow)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    return s.workingBots.count(botGuidLow) > 0;
}

namespace
{
// Depth of a branch: the top-level order counts 1, each parent link one more.
size_t BranchDepthLocked(StoreState& s, uint32_t botGuidLow)
{
    size_t depth = 0;
    uint32_t current = botGuidLow;
    for (uint32_t guard = 0; guard < 64 && current; ++guard)
    {
        auto const it = s.orders.find(current);
        if (it == s.orders.end())
            break;
        ++depth;
        current = it->second.parentBotGuidLow;
    }
    return depth;
}

std::vector<uint32_t> BranchBotsLocked(StoreState& s, uint32_t botGuidLow)
{
    std::vector<uint32_t> out;
    if (s.orders.find(botGuidLow) == s.orders.end())
        return out;
    out.push_back(botGuidLow);
    for (size_t i = 0; i < out.size(); ++i)
        for (auto const& [guid, row] : s.orders)
            if (row.parentBotGuidLow == out[i])
                out.push_back(guid);
    return out;
}

uint32_t SubOrderMaxDepth()
{
    uint32_t maxDepth = sPlayerbotAIConfig.guildOrderSubOrderDepth;
    if (maxDepth < 1 || maxDepth > 16)
        maxDepth = kSubOrderDefaultDepth;
    return maxDepth;
}

// Only a running row or a stocked keep watch makes a candidate busy; a
// finished row or a parked refund stub may be replaced.
bool SubOrderRowBusy(OrderRecord const* row)
{
    return row && !row->cancelled && (!IsFinished(row->state) || row->state == OrderState::Stocked);
}
} // namespace

bool RequestSupply(uint32_t parentBotGuidLow, uint32_t itemId, uint32_t count)
{
    if (!sPlayerbotAIConfig.guildOrderSubOrders || !parentBotGuidLow || !itemId || !count)
        return false;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const parent = s.orders.find(parentBotGuidLow);
    if (parent == s.orders.end() || parent->second.cancelled || IsFinished(parent->second.state))
        return false;
    // A personal craft order has no guild roster to ask.
    if (!parent->second.guildId)
        return false;
    // The depth limit and the branch loop guard are the placer's call: an
    // over-deep or repeating request still queues so the failure lands on
    // this parent's need list instead of silently stalling it.
    // Only a direct child can feed this parent: a deeper delivery goes to its
    // own parent, so it must not make this request look covered.
    for (auto const& [childGuid, row] : s.orders)
    {
        if (row.parentBotGuidLow != parentBotGuidLow || row.cancelled || row.itemId != itemId)
            continue;
        if (!IsFinished(row.state))
            return true;
    }
    return s.subOrders.Queue(parentBotGuidLow, itemId, count, uint32_t(GameTime::GetGameTimeMS()));
}

bool SubOrderDelivered(uint32_t parentBotGuidLow, uint32_t itemId)
{
    if (!parentBotGuidLow || !itemId)
        return false;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    bool any = false;
    for (auto& [_, row] : s.orders)
    {
        if (row.parentBotGuidLow != parentBotGuidLow || row.itemId != itemId || row.cancelled || row.handedOver)
            continue;
        if (row.state == OrderState::Done || row.state == OrderState::Stocked)
        {
            row.handedOver = true;
            any = true;
        }
    }
    return any;
}

void NoteSubOrderFailed(uint32_t parentBotGuidLow, uint32_t itemId, uint32_t count)
{
    if (!parentBotGuidLow || !itemId || !count)
        return;
    OrderRecord row;
    {
        StoreState& s = State();
        std::lock_guard<std::mutex> lock(s.mutex);
        auto const it = s.orders.find(parentBotGuidLow);
        if (it == s.orders.end() || it->second.cancelled || IsFinished(it->second.state))
            return;
        // A parent already handing its finished stock over no longer needs a
        // component, and a late child failure must not put one on its list.
        if (it->second.state == OrderState::Delivering)
            return;
        row = it->second;
    }
    // The failed supplier leaves its item on the parent's need list. #610 owns
    // the whisper and park rules; this only keeps the list current and lets a
    // craft parent plan its other components instead of retrying the dead one.
    MergeNeedItem(row.needItems, itemId, count);
    row.needWhispered = !NeedListNeedsWhisper(row.lastNeedWhisper, row.needItems);
    if (row.type == OrderType::Craft)
    {
        if (row.state == OrderState::Working && !KeepLegOnNeedClear(row.supplyItemId, row.needItems))
        {
            row.reason = ResetDeadEndReasonOnWorking(row.reason);
            row.supplyStep = SupplyStep::None;
            row.supplyReturnStep = SupplyStep::None;
            row.supplyItemId = 0;
            row.supplyCount = 0;
            row.supplyGoldCount = 0;
        }
    }
    else
    {
        row.state = OrderState::Waiting;
        row.reason = OrderReason::NeedItems;
        row.supplyStep = SupplyStep::Need;
        row.supplyReturnStep = SupplyStep::None;
        row.supplyGoldCount = 0;
    }
    GiveOrder(row);
    if (!row.needWhispered)
        FlushNeedWhisper(parentBotGuidLow);
}

std::vector<uint32_t> BranchBots(uint32_t botGuidLow)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    return BranchBotsLocked(s, botGuidLow);
}

uint32_t OrderDepth(uint32_t botGuidLow)
{
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    return uint32_t(BranchDepthLocked(s, botGuidLow));
}

std::vector<uint32_t> CoveredSubOrderItems(uint32_t botGuidLow)
{
    std::vector<uint32_t> out;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    for (auto const& [_, row] : s.orders)
    {
        if (row.parentBotGuidLow != botGuidLow || row.cancelled || !row.itemId)
            continue;
        if (!IsFinished(row.state))
        {
            out.push_back(row.itemId);
            continue;
        }
        // A delivered row covers the item until the parent fetches it; after
        // that a later shortage may delegate again instead of bouncing off the
        // same finished row.
        if ((row.state == OrderState::Done || row.state == OrderState::Stocked) && !row.handedOver)
            out.push_back(row.itemId);
    }
    uint32_t const nowMs = uint32_t(GameTime::GetGameTimeMS());
    for (uint32_t itemId : s.subOrders.FreshItems(botGuidLow, nowMs))
        out.push_back(itemId);
    return out;
}

std::vector<uint32_t> CollectableSubOrderItems(uint32_t botGuidLow)
{
    std::vector<uint32_t> out;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    for (auto const& [_, row] : s.orders)
    {
        if (row.parentBotGuidLow != botGuidLow || row.cancelled || !row.itemId || row.handedOver)
            continue;
        if (row.state == OrderState::Done || row.state == OrderState::Stocked)
            out.push_back(row.itemId);
    }
    return out;
}

std::vector<uint32_t> UnfinishedSubOrderItems(uint32_t botGuidLow)
{
    std::vector<uint32_t> out;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    for (auto const& [_, row] : s.orders)
    {
        if (row.parentBotGuidLow != botGuidLow || row.cancelled || !row.itemId)
            continue;
        if (!IsFinished(row.state))
            out.push_back(row.itemId);
    }
    uint32_t const nowMs = uint32_t(GameTime::GetGameTimeMS());
    for (uint32_t itemId : s.subOrders.FreshItems(botGuidLow, nowMs))
        out.push_back(itemId);
    return out;
}

void TickSubOrderPlacement(uint32_t nowMs)
{
    if (!sPlayerbotAIConfig.guildOrderSubOrders)
        return;

    std::vector<QueuedSubOrder> due;
    {
        StoreState& s = State();
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.subOrders.Empty())
            return;
        // The roster scan is world work shared by every idle bot's pass: one
        // slice per second, never one scan per bot per pass.
        if (int32_t(s.nextSubOrderScanMs - nowMs) > 0)
            return;
        s.nextSubOrderScanMs = nowMs + kSubOrderSliceRetryMs;
        due = s.subOrders.TakeDue(nowMs);
    }
    if (due.empty())
        return;

    uint32_t const maxDepth = SubOrderMaxDepth();
    std::vector<OrderRecord> rows = AllOrders();
    std::unordered_map<uint32_t, OrderRecord const*> byBot;
    auto refreshRows = [&rows, &byBot]()
    {
        byBot.clear();
        byBot.reserve(rows.size());
        for (OrderRecord const& row : rows)
            byBot.emplace(row.botGuidLow, &row);
    };
    refreshRows();
    auto depthOf = [&byBot](uint32_t botGuidLow)
    {
        size_t depth = 0;
        uint32_t current = botGuidLow;
        for (uint32_t guard = 0; guard < 64 && current; ++guard)
        {
            auto const found = byBot.find(current);
            if (found == byBot.end())
                break;
            ++depth;
            current = found->second->parentBotGuidLow;
        }
        return depth;
    };
    auto branchItems = [&byBot](uint32_t parentBotGuidLow)
    {
        std::vector<uint32_t> items;
        uint32_t current = parentBotGuidLow;
        for (uint32_t guard = 0; guard < 64 && current; ++guard)
        {
            auto const found = byBot.find(current);
            if (found == byBot.end())
                break;
            items.push_back(found->second->itemId);
            current = found->second->parentBotGuidLow;
        }
        return items;
    };

    std::unordered_map<uint32_t, std::vector<uint32_t>> rosterByGuild;
    auto rosterFor = [&rosterByGuild](uint32_t guildId, uint32_t parentBotGuidLow)
        -> std::vector<uint32_t> const&
    {
        auto const cached = rosterByGuild.find(guildId);
        if (cached != rosterByGuild.end())
            return cached->second;
        std::vector<uint32_t> roster;
        Guild* guild = sGuildMgr->GetGuildById(guildId);
        if (guild)
        {
            for (auto const& entry : guild->GetMembers())
            {
                uint32_t const guidLow = entry.first.GetCounter();
                if (guidLow && guidLow != parentBotGuidLow)
                    roster.push_back(guidLow);
            }
            std::sort(roster.begin(), roster.end());
        }
        return rosterByGuild.emplace(guildId, std::move(roster)).first->second;
    };

    size_t plannerEvals = 0;
    uint32_t drainedParent = 0;
    uint32_t drainedItem = 0;
    for (QueuedSubOrder const& request : due)
    {
        auto const parentIt = byBot.find(request.parentBotGuidLow);
        if (parentIt == byBot.end())
            continue;
        OrderRecord const parent = *parentIt->second;
        if (parent.cancelled || IsFinished(parent.state))
            continue;

        // Every terminal path reports through the failure entry: the parent
        // never waits on a request that cannot become a running row.
        if (!SubOrderDepthAllows(depthOf(parent.botGuidLow), maxDepth))
        {
            NoteSubOrderFailed(parent.botGuidLow, request.itemId, request.count);
            continue;
        }
        std::vector<uint32_t> const branch = branchItems(parent.botGuidLow);
        if (!SubOrderLoopFree(request.itemId, branch.data(), branch.size()))
        {
            NoteSubOrderFailed(parent.botGuidLow, request.itemId, request.count);
            continue;
        }

        std::vector<uint32_t> const& roster = rosterFor(parent.guildId, parent.botGuidLow);
        SubOrderScanPlan const plan = PlanSubOrderScan(roster.data(), roster.size(),
            request.scan.lastMember, request.scan.scanStart);
        SubOrderScanBest best;
        if (request.scan.scanStart)
        {
            best.guid = request.scan.bestGuid;
            best.rank = request.scan.bestRank;
            best.canMake = request.scan.bestCanMake;
            best.sawBusyUsable = request.scan.sawBusyUsable;
        }

        size_t const evalsBefore = plannerEvals;
        size_t looked = 0;
        for (; looked < plan.remaining; ++looked)
        {
            if (plannerEvals >= kSubOrderPlannerEvalsPerTick)
                break;
            uint32_t const guidLow = roster[(plan.begin + looked) % roster.size()];
            Player* bot = FindOnlineBot(guidLow);
            if (!bot || bot->GetGuildId() != parent.guildId)
                continue;
            if (!tbhost::guild_order_access::TakesGuildOrders(guidLow))
                continue;

            SubOrderCandidate candidate;
            candidate.botGuidLow = guidLow;
            candidate.online = true;
            auto const existing = byBot.find(guidLow);
            candidate.hasOrder = existing != byBot.end() && SubOrderRowBusy(existing->second);
            candidate.keepHolder = candidate.hasOrder && existing->second->state == OrderState::Stocked &&
                existing->second->keep;
            ++plannerEvals;
            if (!SubOrderCandidateUsable(bot, request.itemId, request.count, candidate.canMake,
                    candidate.canFarm, candidate.gathers, candidate.holdsItem))
                continue;
            candidate.queuedBusy = candidate.hasOrder;
            NoteSubOrderCandidate(best, candidate);
        }
        if (plannerEvals > evalsBefore)
        {
            drainedParent = request.parentBotGuidLow;
            drainedItem = request.itemId;
        }

        SubOrderScanCursor const cursor = AdvanceSubOrderScan(roster.data(), roster.size(), plan,
            request.scan.lastMember, looked);
        SubOrderScanState const scan{ cursor.lastGuid, cursor.startGuid, best.guid, best.rank,
            best.canMake, best.sawBusyUsable, request.scan.busyScans };
        if (!cursor.complete)
        {
            // The planner budget ran out with roster left: carry the best
            // candidate and the busy verdict into the next slice instead of
            // placing a member a later slice would outrank.
            SubOrderScanState next = scan;
            {
                StoreState& s = State();
                std::lock_guard<std::mutex> lock(s.mutex);
                s.subOrders.Retry(parent.botGuidLow, request.itemId, request.count,
                    nowMs + kSubOrderSliceRetryMs, request.queuedAtMs, next);
            }
            continue;
        }

        SubOrderPick const pick = ClassifySubOrderScan(best, request.scan.busyScans + 1);
        if (pick == SubOrderPick::Queued)
        {
            // Only busy members could take it: keep the request and scan again
            // until the busy-only streak runs out and the item joins the need
            // list instead of holding the parent forever.
            SubOrderScanState next;
            next.busyScans = request.scan.busyScans + 1;
            StoreState& s = State();
            std::lock_guard<std::mutex> lock(s.mutex);
            s.subOrders.Retry(parent.botGuidLow, request.itemId, request.count,
                nowMs + kSubOrderRetryMs, request.queuedAtMs, next);
            continue;
        }
        if (pick != SubOrderPick::Take)
        {
            NoteSubOrderFailed(parent.botGuidLow, request.itemId, request.count);
            continue;
        }

        // The scan may have carried this candidate across ticks, and GiveOrder
        // replaces whatever row the bot holds now: re-run the live checks and
        // restart the walk when it went stale in between.
        Player* bestBot = FindOnlineBot(best.guid);
        auto const bestRow = byBot.find(best.guid);
        SubOrderRecheck recheck;
        recheck.found = bestBot != nullptr;
        recheck.inWorld = bestBot && bestBot->IsInWorld();
        recheck.sameGuild = bestBot && bestBot->GetGuildId() == parent.guildId;
        recheck.durable = tbhost::guild_order_access::TakesGuildOrders(best.guid);
        recheck.hasOrder = bestRow != byBot.end() && SubOrderRowBusy(bestRow->second);
        if (!SubOrderRecheckPasses(recheck))
        {
            StoreState& s = State();
            std::lock_guard<std::mutex> lock(s.mutex);
            s.subOrders.Retry(parent.botGuidLow, request.itemId, request.count,
                nowMs + kSubOrderSliceRetryMs, request.queuedAtMs, SubOrderScanState{});
            continue;
        }

        OrderRecord child;
        child.botGuidLow = best.guid;
        child.guildId = parent.guildId;
        child.giverGuidLow = parent.botGuidLow;
        child.parentBotGuidLow = parent.botGuidLow;
        child.rootGiverGuidLow = parent.rootGiverGuidLow ? parent.rootGiverGuidLow : parent.giverGuidLow;
        child.type = best.canMake ? OrderType::Craft : OrderType::Farm;
        child.itemId = request.itemId;
        child.amount = request.count;
        child.hours = kDefaultOrderHours;
        child.state = OrderState::Working;
        child.reason = OrderReason::None;
        child.goldCap = parent.goldCap;
        child.hasGoldCap = parent.hasGoldCap;
        if (!GiveOrder(child))
        {
            StoreState& s = State();
            std::lock_guard<std::mutex> lock(s.mutex);
            s.subOrders.Retry(parent.botGuidLow, request.itemId, request.count,
                nowMs + kSubOrderRetryMs, request.queuedAtMs, SubOrderScanState{});
            continue;
        }
        SetOrderWorking(child.botGuidLow, true);
        rows = AllOrders();
        refreshRows();
        TC_LOG_INFO("tortoisebots", "[W9] sub-order parent={} child={} item={} want={} type={}",
            parent.botGuidLow, child.botGuidLow, child.itemId, child.amount,
            TortoiseBots::GuildOrders::TypeToken(child.type));
    }
    if (drainedParent)
    {
        StoreState& s = State();
        std::lock_guard<std::mutex> lock(s.mutex);
        s.subOrders.NoteDrained(drainedParent, drainedItem);
    }
}

namespace
{
bool OrderRowCrafts(OrderRecord const& record)
{
    return record.type == OrderType::Craft || record.type == OrderType::Enchant;
}

// A live row reserves its stock. A cancelled enchant row still walking its
// reagents to the guild bank is still live until the drain reports back.
bool OrderRowOpen(OrderRecord const& record)
{
    bool const depositing = record.type == OrderType::Enchant && record.state == OrderState::Delivering;
    return (!record.cancelled || depositing) && !IsFinished(record.state);
}

void CollectRowReservedItems(OrderRecord const& record, std::unordered_set<uint32_t>& out)
{
    out.clear();
    if (!OrderRowOpen(record) || !record.itemId)
        return;
    CollectOrderProtectedItems(record.itemId, false, OrderRowCrafts(record), record.supplyItemId,
        [](uint32_t parent) { return tbhost::prof::RecipeReagentsFor(parent); },
        [](uint32_t reagent) { return IsUnlimitedShopItem(reagent); }, out);
    for (NeedItem const& need : record.needItems)
        out.insert(need.itemId);
    for (uint32_t bring : record.bringItems)
        out.insert(bring);
    if (record.type == OrderType::Enchant)
        for (uint32_t reagent : EnchantReagentsFor(record.itemId))
            out.insert(reagent);
}

bool RowReservesItem(OrderRecord const& record, uint32_t itemId)
{
    if (!itemId || !record.itemId || !OrderRowOpen(record))
        return false;
    if (itemId == record.itemId || (record.supplyItemId && itemId == record.supplyItemId))
        return true;
    for (NeedItem const& need : record.needItems)
        if (need.itemId == itemId)
            return true;
    for (uint32_t bring : record.bringItems)
        if (bring == itemId)
            return true;
    if (OrderRowCrafts(record) &&
        OrderTreeContains(record.itemId, record.supplyItemId, itemId,
            [](uint32_t parent) { return tbhost::prof::RecipeReagentsFor(parent); },
            [](uint32_t reagent) { return IsUnlimitedShopItem(reagent); }))
        return true;
    return record.type == OrderType::Enchant && IsEnchantReagent(record.itemId, itemId);
}

uint64_t FingerprintStep(uint64_t hash, uint64_t value)
{
    hash ^= value;
    return hash * 1099511628211ull;
}

uint64_t RowProtectedFingerprint(OrderRecord const& record, std::vector<uint32_t> const& childItems)
{
    uint64_t hash = 1469598103934665603ull;
    hash = FingerprintStep(hash, record.itemId);
    hash = FingerprintStep(hash, record.supplyItemId);
    hash = FingerprintStep(hash, static_cast<uint64_t>(record.type));
    for (NeedItem const& need : record.needItems)
    {
        hash = FingerprintStep(hash, need.itemId);
        hash = FingerprintStep(hash, need.count);
    }
    for (uint32_t bring : record.bringItems)
        hash = FingerprintStep(hash, bring);
    for (uint32_t child : childItems)
        hash = FingerprintStep(hash, child);
    return hash;
}

// Builds the row's keep set under the store lock. The tree comes from the
// global recipe cache, so the same answer is available on any thread without
// a bot's spell map; the fingerprint covers every input, so a new need item
// or sub-order row recomputes the set.
void EnsureProtectedSetLocked(StoreState& s, uint32_t botGuidLow, OrderRecord const& record)
{
    std::vector<uint32_t> childItems;
    for (auto const& [guid, row] : s.orders)
        if (guid != botGuidLow && row.parentBotGuidLow == botGuidLow && !row.cancelled && row.itemId)
            childItems.push_back(row.itemId);
    uint64_t const fingerprint = RowProtectedFingerprint(record, childItems);
    OrderProtectedSet& kept = s.protectedSets[botGuidLow];
    if (kept.valid && kept.fingerprint == fingerprint)
        return;
    CollectRowReservedItems(record, kept.items);
    for (uint32_t childItem : childItems)
        kept.items.insert(childItem);
    kept.orderItemId = record.itemId;
    kept.supplyItemId = record.supplyItemId;
    kept.orderIsCraft = OrderRowCrafts(record);
    kept.fingerprint = fingerprint;
    kept.valid = true;
}
} // namespace

bool IsItemNeededByGuildOrder(uint64_t guildId, uint32_t itemId)
{
    if (!guildId || !itemId)
        return false;
    auto const orders = ListOrdersForGuild(uint32_t(guildId));
    for (auto const& o : orders)
        if (RowReservesItem(o, itemId))
            return true;
    return false;
}

// One row's keep set, built on demand under the store lock from the global
// recipe cache: no bot spell map, so the answer is right on the first call
// and on any thread. A cancelled (parked refund stub) or finished row
// reserves nothing, and a guild mismatch reserves nothing either.
bool ProtectedItemForBot(Player const* bot, uint32_t itemId)
{
    if (!bot || !itemId || !bot->GetGuildId())
        return false;
    uint32_t const botGuidLow = bot->GetGUID().GetCounter();
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end())
    {
        s.protectedSets.erase(botGuidLow);
        return false;
    }
    OrderRecord const& record = it->second;
    if (!OrderRowOpen(record) || record.guildId != bot->GetGuildId())
    {
        s.protectedSets.erase(botGuidLow);
        // A farm row that stopped holding part of its order still owns that
        // stock: the leftover never reaches a vendor, it waits for a hand-over
        // or the giver's cancel.
        if (record.type == OrderType::Farm && record.state == OrderState::Cant &&
            !record.cancelled && record.guildId == bot->GetGuildId() && itemId == record.itemId)
            return BagItemCount(const_cast<Player*>(bot), itemId) > 0;
        return false;
    }
    if (itemId == record.itemId || (record.supplyItemId && itemId == record.supplyItemId))
        return true;
    EnsureProtectedSetLocked(s, botGuidLow, record);
    return s.protectedSets[botGuidLow].items.count(itemId) != 0;
}

bool IsItemReservedForOrder(Player const* bot, uint32_t itemId)
{
    if (!bot || !itemId)
        return false;
    if (ProtectedItemForBot(bot, itemId))
        return true;
    return TortoiseBots::GuildOrders::DisenchantRowsHoldItem(
        DisenchantQueued(bot->GetGUID().GetCounter()), itemId);
}

namespace
{
bool NeedListParked(OrderRecord const& record)
{
    return record.state == OrderState::Waiting && record.reason == OrderReason::NeedItems;
}

// What the bot now holds of every listed item: bags, mail already delivered
// (a package still travelling is not a delivery) and the guild bank when the
// order's bank lane can use it.
void CollectNeedHeld(Player* bot, OrderRecord const& record, std::vector<NeedArrival>& arrivals)
{
    std::unordered_map<uint32_t, uint32_t> mailCounts;
    time_t const now = std::time(nullptr);
    for (town::MailView const& mail : town::GetMails(bot))
    {
        if (mail.state == 2 || mail.cod != 0 || now < mail.deliverTime)
            continue;
        for (auto const& [itemGuid, templateId] : mail.items)
        {
            Item* item = town::GetMailItem(bot, itemGuid);
            mailCounts[templateId] += item ? item->GetCount() : 1;
        }
    }

    uint32_t const nowMs = uint32_t(GameTime::GetGameTimeMS());
    bool const bankUsable = record.guildId && sPlayerbotAIConfig.guildOrderBankWithdraw &&
        guild::GetGuildId(bot) == record.guildId &&
        !BankLaneBlocked(record.needBankDenied, nowMs, record.bankEmptyMs);

    arrivals.reserve(record.needItems.size());
    for (NeedItem const& need : record.needItems)
    {
        uint32_t held = BagItemCount(bot, need.itemId);
        auto const mailIt = mailCounts.find(need.itemId);
        if (mailIt != mailCounts.end())
            held += mailIt->second;
        if (bankUsable)
            held += guild::BankItemCount(record.guildId, need.itemId);
        arrivals.push_back(NeedArrival{ need.itemId, need.count, held });
    }
}

// Shrinks the list as the items arrive and resumes a parked row once it is
// empty. A parked row that still needs items re-runs the ladder on the slow
// clock, so a restocked bank or a new listing resumes it without waiting on
// the player. Returns true when the tick may keep working the row.
bool MaintainNeedItems(Player* bot, OrderRecord& record, uint32_t nowMs)
{
    bool const parked = NeedListParked(record);
    // A farm order was given its own item to gather: the giver's need list can
    // never answer that, so an entry for it (left by the old park path or a
    // child's failed hand-off) is dropped and the row goes back to sourcing.
    if (record.type == OrderType::Farm && !record.needItems.empty())
    {
        size_t const before = record.needItems.size();
        record.needItems.erase(std::remove_if(record.needItems.begin(), record.needItems.end(),
            [&record](NeedItem const& need) { return need.itemId == record.itemId; }),
            record.needItems.end());
        if (record.needItems.size() != before)
        {
            record.needWhispered = !NeedListNeedsWhisper(record.lastNeedWhisper, record.needItems);
            if (!parked || !record.needItems.empty())
                GiveOrder(record);
        }
    }
    if (record.needItems.empty())
    {
        if (!parked)
            return true;
        record.state = OrderState::Working;
        record.reason = OrderReason::None;
        ClearSupplyLeg(record);
        record.needBankDenied = false;
        record.lastBankCheckMs = 0;
        GiveOrder(record);
        return true;
    }

    std::vector<NeedArrival> held;
    CollectNeedHeld(bot, record, held);
    std::vector<NeedItem> const shrunk = ShrinkNeedItems(record.needItems, held);
    if (!NeedItemsEqual(shrunk, record.needItems))
    {
        record.needItems = shrunk;
        record.needWhispered = !NeedListNeedsWhisper(record.lastNeedWhisper, record.needItems);
        if (NeedListResumes(parked, record.needItems))
        {
            record.state = OrderState::Working;
            record.reason = OrderReason::None;
            ClearSupplyLeg(record);
            record.needBankDenied = false;
            record.lastBankCheckMs = 0;
        }
        GiveOrder(record);
        if (record.needItems.empty())
            return true;
    }

    if (!parked)
        return true;
    if (NeedLadderCheckDue(nowMs, record.lastBankCheckMs))
    {
        record.state = OrderState::Working;
        record.reason = OrderReason::None;
        ClearSupplyLeg(record);
        record.lastBankCheckMs = nowMs;
        GiveOrder(record);
        return true;
    }
    return false;
}

// A keep round landed in the bank: watch the stock instead of ending the
// order. The next round starts from a clean row.
void StartKeepWatch(OrderRecord& record, uint32_t nowMs)
{
    record.state = OrderState::Stocked;
    record.reason = OrderReason::None;
    record.amount = record.stockTarget;
    record.delivered = 0;
    record.lastBankCheckMs = nowMs;
    record.supplyStep = SupplyStep::None;
    record.supplyReturnStep = SupplyStep::None;
    record.supplyItemId = 0;
    record.supplyCount = 0;
    record.supplyGoldCount = 0;
    record.reportedHave = 0;
    record.reportedCarry = 0;
    record.needItems.clear();
    record.needWhispered = false;
    record.lastNeedWhisper.clear();
    record.needBankDenied = false;
    record.workedSinceNewItemSec = 0;
    record.workedTotalSec = 0;
    record.workedNoGainSec = 0;
    record.deathLeftZones.fill(0);
    record.deathLeftZoneCount = 0;
}

// The bank dropped below the keep target: re-arm one round for the gap, with
// fresh clocks and a fresh plan.
void RearmKeepRound(OrderRecord& record, uint32_t amount, uint32_t nowMs)
{
    record.state = OrderState::Working;
    record.reason = OrderReason::None;
    record.amount = amount;
    record.delivered = 0;
    record.lastBankCheckMs = nowMs;
    record.farmZoneId = 0;
    record.farmChance = 0;
    record.zoneIndex = 0;
    record.farmItemId = 0;
    record.farmRest = false;
    record.deathsInZone = 0;
    record.farmZoneGathered = false;
    record.searchFailsInZone = 0;
    record.searchZoneMoves = 0;
    record.committedAuctionZoneId = 0;
    record.arrivedAuctionVisits = 0;
    record.supplyStep = SupplyStep::None;
    record.supplyReturnStep = SupplyStep::None;
    record.supplyItemId = 0;
    record.supplyCount = 0;
    record.supplyGoldCount = 0;
    record.needItems.clear();
    record.needWhispered = false;
    record.lastNeedWhisper.clear();
    record.needBankDenied = false;
    record.bankEmptyItemId = 0;
    record.bankEmptyMs = 0;
    record.reportedHave = 0;
    record.reportedCarry = 0;
    record.deliverNow = false;
    record.workedSinceNewItemSec = 0;
    record.workedTotalSec = 0;
    record.workedNoGainSec = 0;
    record.deathLeftZones.fill(0);
    record.deathLeftZoneCount = 0;
}

// Queue a sub-order for the reagent the craft leg just failed to source. The
// ladder already tried the parent's own sources, so the request goes to a
// guild bot that knows the recipe or can reach the item; a component already
// delegated (or delivered and waiting in the bank) is left alone.
bool TryDelegateCraftReagent(uint32_t botGuidLow, OrderRecord& rec)
{
    uint32_t itemId = 0;
    uint32_t count = 0;
    if (!TakeMissingReagentRequest(botGuidLow, itemId, count))
        return false;
    if (NeedListHas(rec.needItems, itemId))
        return false;
    std::vector<uint32_t> const covered = CoveredSubOrderItems(botGuidLow);
    if (std::find(covered.begin(), covered.end(), itemId) != covered.end())
        return false;
    if (!RequestSupply(botGuidLow, itemId, count))
        return false;
    rec.supplyStep = SupplyStep::Sub;
    rec.supplyReturnStep = SupplyStep::None;
    rec.supplyItemId = itemId;
    rec.supplyCount = count;
    rec.supplyGoldCount = 0;
    GiveOrder(rec);
    TC_LOG_INFO("tortoisebots", "[W9] sub-order request parent={} item={} want={}",
        botGuidLow, itemId, count);
    return true;
}

// A child that ended without handing its stock over (refused, stranded or out
// of sources) gives its item to the parent's need list instead of failing the
// parent too.
void NoteSubOrderEnded(OrderRecord const& rec)
{
    if (!rec.parentBotGuidLow || !IsFinished(rec.state) || HandOffSucceeded(rec.state) ||
        rec.state == OrderState::Stocked)
        return;
    uint32_t const missing = rec.amount > rec.delivered ? rec.amount - rec.delivered : rec.amount;
    NoteSubOrderFailed(rec.parentBotGuidLow, rec.itemId, missing ? missing : rec.amount);
}
} // namespace

void TickBotOrder(Player* bot)
{
    if (!bot || !bot->IsInWorld() || !bot->FindMap())
        return;
    {
        StoreState& s = State();
        std::lock_guard<std::mutex> lock(s.mutex);
        uint64_t const nowSec = uint64_t(std::time(nullptr));
        if (s.loaded && s.available && nowSec >= s.nextFinishedPruneSec)
        {
            s.nextFinishedPruneSec = nowSec + kFinishedPruneIntervalSec;
            PruneFinishedOrdersLocked(s, nowSec);
        }
    }
    uint32_t const botGuidLow = bot->GetGUID().GetCounter();
    // An order trip lifts a companion's follow row; a row that ended with the
    // bot still walking to its banker gets it back on this pass.
    tbhost::guild_order_farm::RestoreLiftedFollow(bot);
    if (!IsOrderWorking(botGuidLow))
    {
        // A final delivery (a cancelled sub-order, or the whole cancelled row)
        // keeps running without the work flag, also after a restart or login.
        std::optional<OrderRecord> const row = FindOrder(botGuidLow);
        if (!row || row->state != OrderState::Delivering)
            return;
    }

    uint64_t const nowMs = GameTime::GetGameTimeMS();
    {
        StoreState& s = State();
        std::lock_guard<std::mutex> lock(s.mutex);
        auto const it = s.tickThrottle.find(botGuidLow);
        if (it != s.tickThrottle.end() && !it->second.ShouldRun(nowMs))
            return;
    }

    auto ordOpt = FindOrder(botGuidLow);
    if (!ordOpt || (ordOpt->cancelled && ordOpt->state != OrderState::Delivering) ||
        ordOpt->state == OrderState::Done || ordOpt->state == OrderState::Mailed)
    {
        SetOrderWorking(botGuidLow, false);
        return;
    }

    OrderRecord rec = *ordOpt;
    // A leg the previous tick did not use is over: this tick's entry, if any,
    // is a fresh visit. Runs before the source choice so a craft or farm tick
    // ends the auction leg.
    AuctionBuy().NoteAuctionLegLeft(botGuidLow);
    if (rec.type == OrderType::Enchant)
        return; // TickEnchantOrder owns this row: its itemId is a spell
    // What the bot carries (bags plus mailbox) as the row reports it: a
    // terminal row keeps this figure for the list reply, so an order that
    // ended with stock in the bags no longer reads carried=0.
    uint32_t const bagsNow = BagItemCount(bot, rec.itemId);
    rec.reportedCarry = ReportedCarryThisPass(rec.state, true, true,
        bagsNow, MailItemCount(bot, rec.itemId), rec.reportedCarry);
    // A farm-zone grind loots between ticks and its step reports no gather for
    // a kill: keep the store's counters live so the order window and the next
    // row write show the loot instead of the figure the order was given with.
    if (rec.state == OrderState::Working)
    {
        uint32_t const liveHave = ReportedHaveOnGain(rec.delivered, bagsNow, rec.amount);
        if (liveHave > rec.reportedHave)
            rec.reportedHave = liveHave;
        NoteOrderProgress(botGuidLow, rec.reportedHave, rec.reportedCarry);
    }
    if (rec.type == OrderType::Farm && rec.state != OrderState::Working)
    {
        // A row that came back Delivering (or simply is not working) must not
        // keep a farm trip: its target would fight the banker or mailbox walk.
        tbhost::guild_order_farm::ClearTrip(bot);
    }
    if (rec.state != OrderState::Delivering)
        tbhost::guild_order_deliver::ClearTrip(bot);


    // An offline giver is retried here; a delivered item shrinks the list and
    // an empty one resumes a parked row.
    if (!rec.needWhispered && !rec.needItems.empty())
    {
        FlushNeedWhisper(botGuidLow);
        if (auto const fresh = FindOrder(botGuidLow))
            rec = *fresh;
    }
    if ((!rec.needItems.empty() || NeedListParked(rec)) &&
        !MaintainNeedItems(bot, rec, uint32_t(nowMs)))
        return;


    // A keep round that landed in the bank watches the stock: one bank read
    // per ten minutes, and a drop below the target re-arms one round.
    if (rec.state == OrderState::Stocked)
    {
        if (!rec.keep || !rec.stockTarget)
        {
            rec.keep = false;
            rec.stockTarget = 0;
            rec.state = OrderState::Cant;
            rec.reason = OrderReason::NoSource;
            GiveOrder(rec);
            SetOrderWorking(botGuidLow, false);
            return;
        }
        uint32_t const nowSec = uint32_t(nowMs);
        if (!KeepCheckDue(nowSec, rec.lastBankCheckMs))
            return;
        uint32_t const bankCount = tbhost::guild::BankItemCount(rec.guildId, rec.itemId);
        rec.lastBankCheckMs = nowSec;
        uint32_t const missing = KeepMissing(rec.stockTarget, bankCount);
        if (!missing)
        {
            GiveOrder(rec);
            return;
        }
        RearmKeepRound(rec, missing, nowSec);
        GiveOrder(rec);
        TC_LOG_INFO("tortoisebots", "[W9] keep id={} bot={} item={} target={} bank={} round={}",
            rec.itemId, bot->GetName(), rec.itemId, rec.stockTarget, bankCount, missing);
    }

    if (rec.type == OrderType::Farm)
        tbhost::fishing::EnsureOrderFishing(bot, rec.itemId);
    uint32_t const inBagsBefore = BagItemCount(bot, rec.itemId);

    // Worked time runs out, or a farm leg has nothing left to try: the bot
    // brings what it holds and ends for good. Only a Working row counts; a
    // stopping delivery already under way keeps draining its stacks.
    uint32_t const pendingWorked = PendingWorkedSeconds(botGuidLow);
    uint32_t const workedTotal = SaturatingAdd(rec.workedTotalSec, pendingWorked);
    bool const justTimedOut = rec.state == OrderState::Working && IsOrderTimeout(workedTotal, rec.hours);
    if (justTimedOut)
    {
        TakePendingWorkedSeconds(botGuidLow);
        rec.workedTotalSec = workedTotal;
        g_hostGatherCraft.ClearPending(botGuidLow);
    }
    bool const drainingAfterFarmLeg = rec.state == OrderState::Delivering &&
        (rec.reason == OrderReason::Timeout || rec.reason == OrderReason::NoProgress);
    if (justTimedOut || drainingAfterFarmLeg)
    {
        if (inBagsBefore == 0)
        {
            rec.state = OrderState::Cant;
            if (justTimedOut)
                rec.reason = OrderReason::Timeout;
            rec.supplyStep = SupplyStep::None;
            rec.supplyReturnStep = SupplyStep::None;
            rec.supplyItemId = 0;
            rec.supplyCount = 0;
            rec.supplyGoldCount = 0;
            if (rec.keep)
            {
                rec.keep = false;
                rec.stockTarget = 0;
            }
            GiveOrder(rec);
            SetOrderWorking(botGuidLow, false);
            TC_LOG_INFO("tortoisebots", "[W9] stop id={} bot={} item={} delivered={} want={} held=0 reason={}",
                rec.itemId, bot->GetName(), rec.itemId, rec.delivered, rec.amount, ReasonToken(rec.reason));
            return;
        }
        if (justTimedOut)
        {
            rec.state = OrderState::Delivering;
            rec.reason = OrderReason::Timeout;
            rec.supplyStep = SupplyStep::Deliver;
            rec.supplyReturnStep = SupplyStep::None;
            rec.supplyItemId = rec.itemId;
            rec.supplyCount = 0;
            rec.supplyGoldCount = 0;
            GiveOrder(rec);
            TC_LOG_INFO("tortoisebots", "[W9] timeout id={} bot={} item={} delivered={} want={} held={}",
                rec.itemId, bot->GetName(), rec.itemId, rec.delivered, rec.amount, inBagsBefore);
        }
    }
    bool const stopping = rec.state == OrderState::Delivering &&
        (rec.reason == OrderReason::Timeout || rec.reason == OrderReason::NoProgress);

    // The cap covers the whole order: own gold spent plus guild gold spent
    // (drawn and no longer held). Guild gold still in the purse is not spent.
    uint32_t const capLeft = guild_order_supply::OrderCapRemaining(rec.hasGoldCap, rec.goldCap,
        rec.ahGoldSpent, rec.guildGoldWithdrawn, rec.guildGoldHeld);
    tbhost::guild::OrderGoldBudget const budget{ rec.hasGoldCap, capLeft };

    OrderStepInput in;
    in.type = rec.type;
    in.delivered = rec.delivered;
    in.want = rec.amount;
    in.inBags = inBagsBefore;
    in.canDeliverBank = Delivery().CanDeliverToBank(botGuidLow, rec.guildId);
    in.canDeliverMail = Delivery().CanDeliverByMail(botGuidLow, rec.giverGuidLow);
    in.bagsFull = !HasBagRoomForItem(bot, rec.itemId);
    // An interim reagent for a parent craft order hands off the fastest way:
    // the step must aim at the chosen point, not at whichever one is in reach.
    // The provider makes the same choice again when it runs. Only a child with
    // stock to hand over asks: the point scan is not per gather tick.
    bool const interimHandOff = rec.parentBotGuidLow != 0 &&
        (rec.delivered + inBagsBefore >= rec.amount || in.bagsFull ||
            rec.state == OrderState::Delivering);
    TortoiseBots::GuildOrders::ReagentHandOff interimChoice = TortoiseBots::GuildOrders::ReagentHandOff::Bank;
    if (interimHandOff)
    {
        tbhost::guild_order_deliver::HandOffDistances distances;
        interimChoice = PickReagentHandOff(bot, rec.guildId, rec.parentBotGuidLow, distances);
        if (interimChoice == TortoiseBots::GuildOrders::ReagentHandOff::Trade)
            in.canDeliverBank = true;
        else if (interimChoice == TortoiseBots::GuildOrders::ReagentHandOff::Mail)
        {
            in.canDeliverBank = false;
            in.canDeliverMail = true;
        }
        else
            in.canDeliverMail = false;
    }

    // A farm order only farms: it never crafts, buys or delegates, so the
    // sources it could not use are not even looked up.
    bool const farmOrder = rec.type == OrderType::Farm;

    std::string reason;
    auto recordTick = [&](bool succeeded, bool inProgress, std::string const& failReason) -> bool
    {
        StoreState& s = State();
        std::lock_guard<std::mutex> lock(s.mutex);
        return s.tickThrottle[botGuidLow].RecordResult(nowMs, succeeded, inProgress, failReason);
    };

    OrderStepDecision dec;
    // A cancelled delivery hands the carried stock over where the bot stands:
    // no walk to a mailbox, then the row ends mailed/done on this tick.
    bool const handOverNow = rec.state == OrderState::Delivering && rec.deliverNow;
    if (stopping)
    {
        // Nothing is sourced any more: hand over what is held, then stop.
        dec.have = rec.delivered + inBagsBefore;
        dec.remaining = dec.have >= rec.amount ? 0u : (rec.amount - dec.have);
        if (in.canDeliverBank)
        {
            dec.action = OrderStepAction::DeliverBank;
            dec.reason = "deliver-bank";
        }
        else if (in.canDeliverMail)
        {
            dec.action = OrderStepAction::DeliverMail;
            dec.reason = "deliver-mail";
        }
        else
        {
            dec.action = OrderStepAction::DeliverBags;
            dec.reason = "timeout";
        }
    }
    else if (handOverNow)
    {
        dec.have = rec.delivered + inBagsBefore;
        dec.remaining = dec.have >= rec.amount ? 0u : (rec.amount - dec.have);
        dec.action = OrderStepAction::DeliverMail;
        dec.reason = "deliver-here";
    }
    else
    {
        // A won auction leaves the order item in the mailbox. Take it before
        // the source choice: the counter would otherwise buy stock the order
        // already paid for, and the miss would end on the need list.
        if (!farmOrder && rec.state == OrderState::Working &&
            rec.delivered + inBagsBefore < rec.amount)
        {
            bool collected = false;
            std::string mailReason;
            if (g_hostGatherCraft.CollectOrderAhMail(botGuidLow, rec.itemId, mailReason, collected))
            {
                std::string const res = mailReason.empty() ? "mail" : mailReason;
                uint32_t const haveAfter = rec.delivered + BagItemCount(bot, rec.itemId);
                if (collected)
                {
                    recordTick(true, false, "");
                    TC_LOG_INFO("tortoisebots", "[W9] mail id={} bot={} item={} have={} want={} result={}",
                        rec.itemId, bot->GetName(), rec.itemId, haveAfter, rec.amount, res);
                }
                else
                {
                    bool const inProgress = res == "walking";
                    bool const logInfo = recordTick(false, inProgress, res);
                    if (logInfo)
                    {
                        TC_LOG_INFO("tortoisebots", "[W9] mail id={} bot={} item={} have={} want={} result={}",
                            rec.itemId, bot->GetName(), rec.itemId, haveAfter, rec.amount, res);
                    }
                    else
                    {
                        TC_LOG_DEBUG("tortoisebots", "[W9] mail id={} bot={} item={} have={} want={} result={}",
                            rec.itemId, bot->GetName(), rec.itemId, haveAfter, rec.amount, res);
                    }
                }
                return;
            }
        }
        in.canCraft = !farmOrder && GatherCraft().CanCraft(botGuidLow, rec.itemId);
        in.canGather = farmOrder ? GatherCraft().CanFarm(botGuidLow, rec.itemId)
                                 : GatherCraft().CanGather(botGuidLow, rec.itemId);
        in.canBuyAh = (farmOrder || (budget.capped && budget.remainingCopper == 0))
            ? false
            : AuctionBuy().CanBuyOnAuction(botGuidLow, rec.itemId, budget.capped ? budget.remainingCopper : 0);
        dec = DecideOrderStep(in);
    }

    // The surplus an oversized purchase left is bought stock, not supply: the
    // relist trip goes to the counter before the next source step, whatever
    // that step would have been.
    uint32_t relistItemId = 0, relistCount = 0;
    if (AuctionBuy().RelistReady(botGuidLow, relistItemId, relistCount))
    {
        bool const ok = AuctionBuy().StepRelistOnAuction(botGuidLow, reason);
        std::string const res = ok ? reason : (reason.empty() ? "fail" : reason);
        bool const inProgress = !ok && (res == "walking");
        bool const logInfo = ok || recordTick(false, inProgress, res);
        if (ok)
            recordTick(true, false, "");
        if (logInfo)
            TC_LOG_INFO("tortoisebots", "[W9] relist bot={} item={} count={} order={} have={} want={} result={}",
                bot->GetName(), relistItemId, relistCount, rec.itemId,
                rec.delivered + BagItemCount(bot, rec.itemId), rec.amount, res);
        return;
    }

    // The stock is in the bags and no bank or mailbox is in reach (the amount
    // is filled or the bags are full): walk to the nearest one on this
    // continent. The next tick that arrives in reach chooses
    // DeliverBank/DeliverMail and hands the stock over.
    if (dec.action == OrderStepAction::DeliverBags)
    {
        ReleaseAuctionGold(botGuidLow);
        tbhost::guild_order_farm::ClearTrip(bot);
        // The delivery walk owns the bot now: a local gather or craft errand
        // left over from the sourcing leg would pause the engine the walk
        // needs, and the fight it must answer on the way.
        if (tbhost::prof::HasActiveErrand(bot))
            tbhost::prof::CancelOrderErrand(bot);
        OrderReason const walkingReason = stopping
            ? (rec.reason == OrderReason::NoProgress ? OrderReason::NoProgress : OrderReason::Timeout)
            : (std::string(dec.reason) == "bags-full" ? OrderReason::BagsFull : OrderReason::None);
        bool const changed = rec.state != OrderState::Delivering ||
            rec.reason != walkingReason || rec.supplyStep != SupplyStep::Deliver ||
            rec.supplyItemId != rec.itemId;
        rec.state = OrderState::Delivering;
        rec.reason = walkingReason;
        rec.supplyStep = SupplyStep::Deliver;
        rec.supplyReturnStep = SupplyStep::None;
        rec.supplyItemId = rec.itemId;
        rec.supplyCount = 0;
        rec.supplyGoldCount = 0;
        if (changed)
            GiveOrder(rec);

        std::string travelReason;
        tbhost::guild_order_deliver::TravelMode const walkMode =
            interimHandOff && interimChoice == TortoiseBots::GuildOrders::ReagentHandOff::Bank
                ? tbhost::guild_order_deliver::TravelMode::BankerOnly
                : tbhost::guild_order_deliver::TravelMode::Any;
        bool const walking = tbhost::guild_order_deliver::StepTravel(
            bot, botGuidLow, rec.guildId, rec.itemId, travelReason, walkMode);
        if (walking)
        {
            bool const logInfo = recordTick(false, true, "walking");
            if (changed || logInfo)
                TC_LOG_INFO("tortoisebots", "[W9] deliver-walk id={} bot={} item={} have={} want={} result={} reason={}",
                    rec.itemId, bot->GetName(), rec.itemId, dec.have, rec.amount, travelReason,
                    stopping ? (walkingReason == OrderReason::NoProgress ? "noprogress" : "timeout")
                     : (walkingReason == OrderReason::BagsFull ? "bags-full" : "amount"));
            return;
        }
        // No walk is possible (no travel, no bank or mailbox on this
        // continent). The stock is already in the bags, so hand it over from
        // where the bot stands instead of ending the order no-source: the
        // hand-over below mails it, no travel needed.
        TC_LOG_INFO("tortoisebots", "[W9] deliver-walk id={} bot={} item={} have={} want={} result={} reason={}",
            rec.itemId, bot->GetName(), rec.itemId, dec.have, rec.amount, travelReason,
            stopping ? (walkingReason == OrderReason::NoProgress ? "noprogress" : "timeout")
                     : (walkingReason == OrderReason::BagsFull ? "bags-full" : "amount"));
        dec.action = OrderStepAction::DeliverMail;
        dec.reason = "deliver-away";
    }

    switch (dec.action)
    {
        case OrderStepAction::Complete:
            ReleaseAuctionGold(botGuidLow);
            tbhost::guild_order_farm::ClearTrip(bot);
            tbhost::guild_order_deliver::ClearTrip(bot);
            rec.state = OrderState::Done;
            rec.reason = OrderReason::None;
            GiveOrder(rec);
            SetOrderWorking(botGuidLow, false);
            TC_LOG_INFO("tortoisebots", "[W9] order id={} bot={} item={} have={} want={} state=done",
                rec.itemId, bot->GetName(), rec.itemId, rec.delivered, rec.amount);
            return;

        case OrderStepAction::DeliverBank:
        case OrderStepAction::DeliverMail:
        {
            ReleaseAuctionGold(botGuidLow);
            // The delivery walk owns the bot now.
            tbhost::guild_order_farm::ClearTrip(bot);
            tbhost::guild_order_deliver::ClearTrip(bot);
            rec.state = OrderState::Delivering;
            if (std::string(dec.reason) == "bags-full")
                rec.reason = OrderReason::BagsFull;
            // A stopping or cancelled order hands over every stack it holds,
            // not just the rest of its quota (a cancelled quota is gone).
            uint32_t const missing = (stopping || rec.cancelled)
                ? inBagsBefore
                : ((rec.amount > rec.delivered) ? (rec.amount - rec.delivered) : 0u);
            bool const ok = Delivery().Deliver(botGuidLow, rec.guildId, rec.giverGuidLow, rec.itemId, missing, reason);
            if (!ok)
            {
                if (reason == "cannot: travel" || reason == "real-player-mail-refused")
                {
                    rec.state = OrderState::Cant;
                    rec.reason = stopping ? OrderReason::Timeout
                        : ((reason == "real-player-mail-refused") ? OrderReason::BankDenied : OrderReason::NoBanker);
                    if (rec.keep && stopping)
                    {
                        rec.keep = false;
                        rec.stockTarget = 0;
                    }
                    GiveOrder(rec);
                    SetOrderWorking(botGuidLow, false);
                    NoteSubOrderEnded(rec);
                    TC_LOG_INFO("tortoisebots", "[W9] refuse id={} bot={} item={} have={} want={} reason={}",
                        rec.itemId, bot->GetName(), rec.itemId, dec.have, rec.amount, reason);
                }
                else
                {
                    bool const inProgress = (reason == "walking");
                    if (recordTick(false, inProgress, reason))
                    {
                        TC_LOG_INFO("tortoisebots", "[W9] deliver id={} bot={} item={} have={} want={} mode=none result={}",
                            rec.itemId, bot->GetName(), rec.itemId, dec.have, rec.amount, reason);
                    }
                    else if (!inProgress)
                    {
                        TC_LOG_DEBUG("tortoisebots", "[W9] deliver id={} bot={} item={} have={} want={} mode=none result={}",
                            rec.itemId, bot->GetName(), rec.itemId, dec.have, rec.amount, reason);
                    }
                }
                return;
            }
            recordTick(true, false, "");
            uint32_t const inBagsAfter = BagItemCount(bot, rec.itemId);
            uint32_t const moved = (inBagsBefore > inBagsAfter) ? (inBagsBefore - inBagsAfter) : 0;
            if (rec.cancelled)
            {
                // A cancelled row has no quota left to reach: the hand-over is
                // over when the bags are empty, and the row must not turn back
                // into a working order when one partial stack moved.
                if (moved > 0)
                {
                    rec.delivered += moved;
                    rec.reportedHave = ReportedHaveOnGain(rec.delivered, inBagsAfter, rec.amount);
                }
                if (CancelledDeliveryDone(inBagsAfter))
                {
                    tbhost::guild_orders::DeleteOrderRow(botGuidLow);
                    SetOrderWorking(botGuidLow, false);
                    TC_LOG_INFO("tortoisebots",
                        "[W9] cancel-deliver id={} bot={} item={} have={} want={} result=done",
                        rec.itemId, bot->GetName(), rec.itemId, rec.delivered, rec.amount);
                    return;
                }
                rec.state = OrderState::Delivering;
                rec.reason = OrderReason::None;
                rec.reportedCarry = ReportedCarryThisPass(rec.state, true, true,
                    inBagsAfter, MailItemCount(bot, rec.itemId), rec.reportedCarry);
                GiveOrder(rec);
                TC_LOG_INFO("tortoisebots",
                    "[W9] cancel-deliver id={} bot={} item={} have={} want={} result=partial",
                    rec.itemId, bot->GetName(), rec.itemId, rec.delivered, rec.amount);
                return;
            }
            if (moved > 0)
            {
                rec.delivered += moved;
                // A direct trade put the reagent in the crafting bot's bags:
                // the child's row stops covering the item now, exactly like a
                // bank withdrawal the parent made.
                if (reason == "traded" && rec.parentBotGuidLow)
                    rec.handedOver = true;
                rec.reportedHave = ReportedHaveOnGain(rec.delivered, inBagsAfter, rec.amount);
                bool const mailed = reason == "mailed" || reason == "mailed-bank-denied";
                if (rec.delivered >= rec.amount)
                {
                    // A keep order that landed in the bank starts watching the
                    // stock; a mailed hand-over has no bank to watch.
                    if (!mailed && KeepWatchesBank(rec.keep, rec.stockTarget))
                    {
                        StartKeepWatch(rec, uint32_t(nowMs));
                        TC_LOG_INFO("tortoisebots", "[W9] keep id={} bot={} item={} target={} state=stocked",
                            rec.itemId, bot->GetName(), rec.itemId, rec.stockTarget);
                    }
                    else
                    {
                        rec.state = mailed ? OrderState::Mailed : OrderState::Done;
                        rec.reason = reason == "mailed-bank-denied" ? OrderReason::BankDenied : OrderReason::None;
                        if (mailed && rec.keep)
                        {
                            rec.keep = false;
                            rec.stockTarget = 0;
                        }
                        SetOrderWorking(botGuidLow, false);
                    }
                }
                else if (stopping)
                {
                    // The farm leg is over: keep handing over the held stacks,
                    // then end with the reason that stopped it (timeout or
                    // noprogress), never with the stock still in the bags.
                    if (inBagsAfter > 0)
                    {
                        rec.state = OrderState::Delivering;
                    }
                    else
                    {
                        rec.state = OrderState::Cant;
                        if (rec.keep)
                        {
                            rec.keep = false;
                            rec.stockTarget = 0;
                        }
                        SetOrderWorking(botGuidLow, false);
                    }
                }
                else if (DeliveryLostItsStock(rec.state, rec.reason, rec.delivered, rec.amount, inBagsAfter))
                {
                    // A bags-full delivery handed over what it carried: back to work.
                    rec.state = OrderState::Working;
                    rec.reason = OrderReason::None;
                }
                rec.reportedCarry = ReportedCarryThisPass(rec.state, true, true,
                    inBagsAfter, MailItemCount(bot, rec.itemId), rec.reportedCarry);
                GiveOrder(rec);
            }
            TC_LOG_INFO("tortoisebots", "[W9] deliver id={} bot={} item={} have={} want={} mode={} result={}",
                rec.itemId, bot->GetName(), rec.itemId, rec.delivered, rec.amount, reason,
                (rec.delivered >= rec.amount) ? "done"
                    : (stopping ? (rec.reason == OrderReason::NoProgress ? "noprogress" : "timeout") : "ok"));
            return;
        }

        case OrderStepAction::Craft:
        case OrderStepAction::Gather:
        {
            if (dec.action == OrderStepAction::Gather)
                ReleaseAuctionGold(botGuidLow);
            // A farm order with full bags and none of the item throws out grey
            // or white junk to make room; with nothing to throw out it ends now
            // instead of walking past sources it cannot loot.
            if (in.bagsFull && FullBagsWithoutStock(rec.type, inBagsBefore))
            {
                PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
                if (!ai::MakeRoomForGuildOrderLoot(ai, bot, rec.itemId, 1))
                {
                    rec.state = OrderState::Cant;
                    rec.reason = OrderReason::BagsFull;
                    GiveOrder(rec);
                    SetOrderWorking(botGuidLow, false);
                    NoteSubOrderEnded(rec);
                    TC_LOG_INFO("tortoisebots", "[W9] refuse id={} bot={} item={} have={} want={} reason=bags-full",
                        rec.itemId, bot->GetName(), rec.itemId, inBagsBefore, rec.amount);
                    return;
                }
                TC_LOG_INFO("tortoisebots", "[W9] room id={} bot={} item={} have={} want={}",
                    rec.itemId, bot->GetName(), rec.itemId, inBagsBefore, rec.amount);
                return;
            }
            // The row names the leg that runs: a farm order that is out
            // gathering says `farm` instead of leaving the step blank.
            if (farmOrder && (rec.supplyStep != SupplyStep::Farm || rec.supplyItemId != rec.itemId))
            {
                rec.supplyStep = SupplyStep::Farm;
                rec.supplyReturnStep = SupplyStep::None;
                rec.supplyItemId = rec.itemId;
                rec.supplyCount = 0;
                rec.supplyGoldCount = 0;
                GiveOrder(rec);
            }
            bool const ok = farmOrder
                ? GatherCraft().StepFarm(botGuidLow, rec.itemId, reason)
                : GatherCraft().StepGatherOrCraft(botGuidLow, rec.itemId, dec.remaining, reason,
                    budget.capped, budget.remainingCopper);
            // An auction buy inside the leg records its own spend (guild gold
            // first) in the store; take the row back so this tick's write does
            // not undo it.
            if (auto const fresh = FindOrder(botGuidLow))
                rec = *fresh;
            uint32_t const inBagsAfter = BagItemCount(bot, rec.itemId);
            uint32_t const haveAfter = rec.delivered + inBagsAfter;
            if (ok)
            {
                // The zone proved it has the item: its death and empty-search
                // budgets start over, and neither moves the bot off it.
                if (farmOrder)
                {
                    rec.farmZoneGathered = true;
                    rec.deathsInZone = 0;
                }
                rec.reportedHave = ReportedHaveOnGain(rec.delivered, inBagsAfter, rec.amount);
                rec.reportedCarry = ReportedCarryThisPass(rec.state, true, true,
                    inBagsAfter, MailItemCount(bot, rec.itemId), rec.reportedCarry);
                GiveOrder(rec);
            }
            std::string const res = ok ? reason : (reason.empty() ? "fail" : reason);
            if (!ok && !farmOrder && res == "missing-reagents" && TryDelegateCraftReagent(botGuidLow, rec))
                return;
            bool const inProgress = !ok && (res == "casting" || res == "walking" || res == "gathering" ||
                res == "fishing" || res == "bank-gold");
            bool const logInfo = ok || recordTick(false, inProgress, res);
            if (ok)
                recordTick(true, false, "");
            if (logInfo)
            {
                TC_LOG_INFO("tortoisebots", "[W9] step id={} bot={} item={} have={} want={} action={} result={}",
                    rec.itemId, bot->GetName(), rec.itemId, haveAfter, rec.amount,
                    dec.action == OrderStepAction::Craft ? "craft" : "gather", res);
            }
            else
            {
                TC_LOG_DEBUG("tortoisebots", "[W9] step id={} bot={} item={} have={} want={} action={} result={}",
                    rec.itemId, bot->GetName(), rec.itemId, haveAfter, rec.amount,
                    dec.action == OrderStepAction::Craft ? "craft" : "gather", res);
            }
            return;
        }

        case OrderStepAction::BuyAh:
        {
            bool const ok = AuctionBuy().StepBuyOnAuction(
                botGuidLow, rec.itemId, dec.remaining, budget.capped ? budget.remainingCopper : 0, reason);
            if (ok)
                g_hostGatherCraft.NoteOrderAhMail(botGuidLow, rec.itemId);
            // The provider records the purchase (guild gold first) and any
            // banker top-up itself; re-read the row before writing it back.
            if (auto const fresh = FindOrder(botGuidLow))
                rec = *fresh;
            uint32_t const inBagsAfter = BagItemCount(bot, rec.itemId);
            uint32_t const haveAfter = rec.delivered + inBagsAfter;
            std::string const res = ok ? reason : (reason.empty() ? "fail" : reason);
            bool const inProgress = !ok && (res == "walking" || res == "bank-gold");
            bool const logInfo = ok || recordTick(false, inProgress, res);
            if (ok)
                recordTick(true, false, "");
            if (logInfo)
            {
                TC_LOG_INFO("tortoisebots", "[W9] step id={} bot={} item={} have={} want={} action=buy result={}",
                    rec.itemId, bot->GetName(), rec.itemId, haveAfter, rec.amount, res);
            }
            else
            {
                TC_LOG_DEBUG("tortoisebots", "[W9] step id={} bot={} item={} have={} want={} action=buy result={}",
                    rec.itemId, bot->GetName(), rec.itemId, haveAfter, rec.amount, res);
            }
            return;
        }

        case OrderStepAction::CannotTravel:
        default:
        {
            ReleaseAuctionGold(botGuidLow);
            // A farm order that can neither craft nor gather the item may be a
            // fishing order: the bot brain's fishing path is not built here, so
            // the store reports the verdict the fishing plan itself would give
            // instead of the generic no-source.
            if (rec.type == OrderType::Farm && (in.delivered + inBagsBefore) < rec.amount &&
                !in.canCraft && !in.canGather)
            {
                if (std::optional<OrderReason> const fishReason =
                        tbhost::guild_order_fish::ResolveFarmRefusal(bot, rec.itemId))
                {
                    rec.state = StateForReason(*fishReason);
                    rec.reason = *fishReason;
                    GiveOrder(rec);
                    SetOrderWorking(botGuidLow, false);
                    NoteSubOrderEnded(rec);
                    TC_LOG_INFO("tortoisebots", "[W9] refuse id={} bot={} item={} have={} want={} reason={} fishing=1",
                        rec.itemId, bot->GetName(), rec.itemId, dec.have, rec.amount, ReasonToken(*fishReason));
                    return;
                }
            }
            // Nothing can source the shortfall. A craft or buy order asks the
            // giver to bring it; a farm order's item is its own work and must
            // never park on that list, and a tick that ran before the engine
            // attached (a login) retries instead of judging the bot.
            bool const engineWaiting = !PlayerbotAIStorage::Instance().GetAI(bot) &&
                LoginSourceWaitActive(botGuidLow, uint32_t(nowMs));
            switch (DecideSourceFailure(rec.type, dec.remaining, engineWaiting))
            {
                case SourceFailureAction::Retry:
                    recordTick(false, true, "not-ready");
                    return;
                case SourceFailureAction::NeedList:
                {
                    std::vector<NeedItem> list = rec.needItems;
                    MergeNeedItem(list, rec.itemId, dec.remaining);
                    tbhost::guild_orders::SetNeedItems(botGuidLow, list, rec.needBankDenied);
                    FlushNeedWhisper(botGuidLow);
                    TC_LOG_INFO("tortoisebots", "[W9] need id={} bot={} item={} have={} want={} reason=needitems",
                        rec.itemId, bot->GetName(), rec.itemId, dec.have, rec.amount);
                    return;
                }
                case SourceFailureAction::Refuse:
                default:
                    break;
            }
            rec.state = OrderState::Cant;
            rec.reason = OrderReason::NoSource;
            GiveOrder(rec);
            SetOrderWorking(botGuidLow, false);
            NoteSubOrderEnded(rec);
            TC_LOG_INFO("tortoisebots", "[W9] refuse id={} bot={} item={} have={} want={} reason=cannot:%20travel",
                rec.itemId, bot->GetName(), rec.itemId, dec.have, rec.amount);
            return;
        }
    }
}

GuildBankVisit RunGuildBankVisit(Player* bot)
{
    GuildBankVisit out;
    if (!bot || !bot->IsInWorld() || !bot->FindMap())
    {
        out.reason = "not-in-world";
        return out;
    }
    uint64_t const guildId = bot->GetGuildId();
    if (!guildId)
    {
        out.reason = "no-guild";
        return out;
    }
    GameObject* banker = tbhost::guild::FindGuildBanker(bot, kW2MaxVisitDistYd);
    if (!banker || !bot->GetGameObjectIfCanInteractWith(banker->GetGUID(), GAMEOBJECT_TYPE_GUILD_BANK))
    {
        out.reason = "no-banker";
        return out;
    }

    uint32_t const botGuidLow = bot->GetGUID().GetCounter();
    std::string failReason;
    switch (RunGuildBankRefundAt(bot, banker, out.refundCopper, &failReason))
    {
        case RefundRun::Paid:
            out.refunded = true;
            TC_LOG_INFO("tortoisebots", "[W9] gbank refund bot={} copper={}", botGuidLow, out.refundCopper);
            break;
        case RefundRun::Failed:
            out.reason = failReason.empty() ? "refund-failed" : failReason;
            break;
        case RefundRun::Nothing:
            break;
    }

    std::optional<OrderRecord> order = FindOrder(botGuidLow);
    if (order && order->guildId == guildId && HasBankerLeg(botGuidLow))
    {
        uint32_t const capLeft = guild_order_supply::OrderCapRemaining(order->hasGoldCap, order->goldCap,
            order->ahGoldSpent, order->guildGoldWithdrawn, order->guildGoldHeld);
        BankerLegTick const leg = ResumeBankerLeg(botGuidLow, bot, order->guildGoldHeld, capLeft,
            GameTime::GetGameTimeMS());
        if (leg.result == BankerLegResult::Withdrawn)
        {
            if (NoteGuildGoldWithdrawn(botGuidLow, bot, leg.bankerGuid, leg.copper))
            {
                out.withdrewGuildGold = true;
                out.withdrawnCopper = leg.copper;
                TC_LOG_INFO("tortoisebots", "[W9] gbank withdrew-guild-gold bot={} copper={}",
                    botGuidLow, leg.copper);
            }
            else
                out.reason = "bank-record-failed";
        }
        else if (leg.result == BankerLegResult::GaveUp)
            out.reason = "bank-denied";
    }

    order = FindOrder(botGuidLow);
    if (order && order->guildId == guildId && !order->cancelled && order->type != OrderType::Enchant && order->itemId)
    {
        uint32_t const inBags = BagItemCount(bot, order->itemId);
        bool const bagsFull = !HasBagRoomForItem(bot, order->itemId);
        bool const openOrder = order->state == OrderState::Working || order->state == OrderState::Delivering;
        bool const wantDelivery = openOrder && inBags > 0 &&
            (order->state == OrderState::Delivering || order->delivered + inBags >= order->amount || bagsFull);
        if (wantDelivery)
        {
            ReleaseAuctionGold(botGuidLow);
            OrderRecord rec = *order;
            rec.state = OrderState::Delivering;
            uint32_t const missing = rec.amount > rec.delivered ? rec.amount - rec.delivered : 0u;
            std::string reason;
            // The guild banker above is in reach, so the provider's walk branch stays off: it deposits, or mails
            // when every open tab refuses.
            bool const ok = Delivery().Deliver(botGuidLow, rec.guildId, rec.giverGuidLow, rec.itemId, missing, reason);
            if (ok)
            {
                uint32_t const inBagsAfter = BagItemCount(bot, rec.itemId);
                uint32_t const moved = inBags > inBagsAfter ? inBags - inBagsAfter : 0u;
                if (moved > 0)
                {
                    rec.delivered += moved;
                    rec.reportedHave = ReportedHaveOnGain(rec.delivered, inBagsAfter, rec.amount);
                    if (rec.delivered >= rec.amount)
                    {
                        rec.state = (reason == "mailed") ? OrderState::Mailed : OrderState::Done;
                        rec.reason = OrderReason::None;
                        SetOrderWorking(botGuidLow, false);
                    }
                    else if (DeliveryLostItsStock(rec.state, rec.reason, rec.delivered, rec.amount, inBagsAfter))
                    {
                        rec.state = OrderState::Working;
                        rec.reason = OrderReason::None;
                    }
                    rec.reportedCarry = ReportedCarryThisPass(rec.state, true, true,
                        inBagsAfter, MailItemCount(bot, rec.itemId), rec.reportedCarry);
                    GiveOrder(rec);
                    out.delivered = true;
                    out.deliveredCount = moved;
                    out.itemId = rec.itemId;
                    out.mailed = (reason == "mailed");
                    TC_LOG_INFO("tortoisebots", "[W9] gbank delivered bot={} item={} count={} mode={}",
                        botGuidLow, rec.itemId, moved, reason);
                }
                else
                    out.reason = (reason == "mailed") ? "mailed" : "nothing-moved";
            }
            else
                out.reason = reason.empty() ? "bank-denied" : reason;
        }
    }

    if (!out.AnyWork() && out.reason.empty())
        out.reason = "no-work";
    return out;
}

} // namespace guild_orders
} // namespace tbhost

namespace tbhost
{
namespace guild_orders
{

namespace
{

// The farm leg runs on the world thread inside the order tick, so its row
// updates land with the same synchronous write the tick's own steps use. The
// caller already holds the store lock.
void PersistFarmRowLocked(StoreState& s, TortoiseBots::GuildOrders::OrderRecord& record)
{
    record.updatedAt = uint64_t(std::time(nullptr));
    if (s.available || EnsureSchema(s))
        TbCharStore::Execute(OrderUpsertSql(record));
}

uint64_t FarmFailureKey(uint32_t botGuidLow, uint32_t zoneId)
{
    return (uint64_t(botGuidLow) << 32) | uint64_t(zoneId);
}

} // namespace

void FarmStoreSetZone(uint32_t botGuidLow, uint32_t zoneId, uint8_t chance, uint32_t zoneIndex,
    uint32_t farmItemId, uint32_t fromZone, OrderReason moveReason)
{
    if (!botGuidLow)
        return;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end())
        return;
    OrderRecord& record = it->second;
    if (moveReason == OrderReason::None && record.farmZoneId == zoneId && record.farmChance == chance &&
        record.zoneIndex == zoneIndex && record.farmItemId == farmItemId &&
        record.searchFailsInZone == 0 && record.deathsInZone == 0)
        return;
    if (moveReason != OrderReason::None && record.state == OrderState::Working)
    {
        // The failed-search clear zeroed the row's zone: the remembered one
        // names the move. Either way the row says why the zone changed, so a
        // zone the player did not plan is explained in the order window.
        uint32_t const leftZone = fromZone ? fromZone : (record.farmZoneLeftId ? record.farmZoneLeftId : record.farmZoneId);
        uint32_t const deaths = record.deathsInZone;
        uint32_t const logItem = farmItemId ? farmItemId : record.itemId;
        Player* bot = FindOnlineBot(botGuidLow);
        record.reason = moveReason;
        if (leftZone && leftZone == zoneId)
        {
            // A one-zone plan changes the route inside the zone; reporting it
            // as "from=1 to=1" would read as a move that went nowhere.
            TC_LOG_INFO("tortoisebots", "[W9] route-move bot={} item={} zone={} deaths={} reason={}",
                bot ? bot->GetName() : "?", logItem, zoneId, deaths, ReasonToken(moveReason));
        }
        else
        {
            TC_LOG_INFO("tortoisebots", "[W9] zone-move bot={} item={} from={} to={} deaths={} reason={}",
                bot ? bot->GetName() : "?", logItem, leftZone, zoneId, deaths, ReasonToken(moveReason));
        }
    }
    record.farmZoneLeftId = 0;
    record.farmZoneId = zoneId;
    record.farmChance = chance;
    record.zoneIndex = zoneIndex;
    record.farmItemId = farmItemId;
    record.searchFailsInZone = 0;
    // The clocks belong to the zone that just ended: a fresh zone starts
    // with its own death and no-progress budgets.
    record.deathsInZone = 0;
    record.farmZoneGathered = false;
    record.workedSinceNewItemSec = 0;
    PersistFarmRowLocked(s, record);
}

void FarmStoreNoteSearchFailed(uint32_t botGuidLow, uint32_t zoneId)
{
    if (!botGuidLow || !zoneId)
        return;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end())
        return;
    OrderRecord& record = it->second;
    if (record.state != OrderState::Working || record.farmZoneId != zoneId)
        return;
    uint32_t const farmedItemId = record.farmItemId ? record.farmItemId : record.itemId;
    Player* bot = FindOnlineBot(botGuidLow);
    bool const gathered = FarmZoneHasProgress(record.farmZoneGathered,
        (bot && farmedItemId) ? BagItemCount(bot, farmedItemId) : 0);
    ++record.searchFailsInZone;
    if (SearchFailsMoveZone(record.searchFailsInZone, gathered))
    {
        // The zone id is cleared for the next pick; the leg remembers which
        // zone it left so the [W9] zone-move line can name it and the row can
        // carry the search verdict.
        record.farmZoneLeftId = record.farmZoneId;
        ++record.zoneIndex;
        ++record.searchZoneMoves;
        record.farmZoneId = 0;
        record.farmChance = 0;
        record.searchFailsInZone = 0;
        record.farmZoneGathered = false;
    }
    PersistFarmRowLocked(s, record);
}

void FarmStoreNoteSearchLanded(uint32_t botGuidLow)
{
    if (!botGuidLow)
        return;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end())
        return;
    OrderRecord& record = it->second;
    if (record.searchFailsInZone == 0 && record.searchZoneMoves == 0)
        return;
    record.searchFailsInZone = 0;
    record.searchZoneMoves = 0;
    PersistFarmRowLocked(s, record);
}

void FarmStoreNoteTargetFailed(uint32_t botGuidLow, uint32_t zoneId, uint32_t mapId, float x, float y, float z)
{
    if (!botGuidLow || !zoneId)
        return;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end())
        return;
    OrderRecord const& record = it->second;
    if (record.state != OrderState::Working || record.farmZoneId != zoneId)
        return;
    RecordFarmZoneTargetFailure(s.farmZoneFailures[FarmFailureKey(botGuidLow, zoneId)],
        FarmZoneTargetPointAt(mapId, x, y, z), GameTime::GetGameTimeMS());
}

std::vector<FarmZoneTargetFailure> FarmStoreFailures(uint32_t botGuidLow, uint32_t zoneId)
{
    if (!botGuidLow || !zoneId)
        return {};
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const found = s.farmZoneFailures.find(FarmFailureKey(botGuidLow, zoneId));
    return found == s.farmZoneFailures.end() ? std::vector<FarmZoneTargetFailure>() : found->second;
}

void FarmStoreNoteDeath(uint32_t botGuidLow)
{
    if (!botGuidLow)
        return;
    Player* bot = FindOnlineBot(botGuidLow);
    if (!bot)
        return;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end())
        return;
    OrderRecord& record = it->second;
    bool const delivering = record.state == OrderState::Delivering;
    if (!delivering && (record.state != OrderState::Working || record.type != OrderType::Farm))
        return;
    // One death, one count: the engine hook and the host's [W1] line both
    // report it, and the engine hook is skipped once the corpse is released.
    uint32_t const nowMs = uint32_t(GameTime::GetGameTimeMS());
    uint32_t& lastCountedMs = s.deathCountedMs[botGuidLow];
    if (!DeathCountsOnce(lastCountedMs, nowMs))
        return;
    lastCountedMs = nowMs;
    uint32_t const mapId = bot->GetMapId();
    float const x = bot->GetPositionX();
    float const y = bot->GetPositionY();
    if (delivering)
    {
        // The delivery leg's deaths are all road deaths: three since the walk
        // last changed force a flight, the next three hand the stock over from
        // where the bot stands. The count lives apart from the farm row so a
        // bags-full delivery does not inherit the farm zone's verdict.
        DeliveryDeathPlace& place = s.deliveryDeathPlaces[botGuidLow];
        // Every delivery death is off the planned farm zone, so it feeds one
        // approach verdict (the same rule as the farm road): a new spot does
        // not reset the count. Only a reroute or the end of the walk does.
        place.mapId = mapId;
        place.x = x;
        place.y = y;
        place.atMs = nowMs;
        if (place.count < UINT32_MAX)
            ++place.count;
        return;
    }
    bool const inFarmZone = record.farmZoneId != 0 &&
        guild_order_farm::BotFarmZoneId(bot) == record.farmZoneId;
    // Deaths inside the planned zone are grouped by the place they happened:
    // a new spot is a new gamble. A death outside it is a road death, and the
    // road is one approach at every ambush on it, so the count keeps growing
    // until the bot arrives (ClearFarmRoadDeaths) or the leg is moved.
    OrderDeathPlace& place = s.farmDeathPlaces[botGuidLow];
    bool const samePlace = SameOrderDeathPlace(place.mapId, place.x, place.y, place.atMs, mapId, x, y, nowMs);
    if (!OrderDeathContinuesCount(inFarmZone, samePlace))
        record.deathsInZone = 0;
    place.mapId = mapId;
    place.x = x;
    place.y = y;
    place.atMs = nowMs;
    place.inFarmZone = inFarmZone;
    if (record.deathsInZone < UINT32_MAX)
        ++record.deathsInZone;
    // The ground that killed the bot is refused for the rest of the leg: a
    // death count that resets on a zone or route move would otherwise send the
    // picker back into the same camp (w15: nine deaths in one Azshara camp,
    // two re-armed approaches).
    AddOrderLegDeathSpot(s.farmLegDeathSpots[botGuidLow],
        record.farmItemId ? record.farmItemId : record.itemId, mapId, x, y);
    // Memory only: the death happens on the bot's map thread, and the next
    // order tick writes the row.
}

bool FarmStoreNoteDeathZone(uint32_t botGuidLow, uint32_t farmItemId, uint32_t zoneId)
{
    if (!botGuidLow || !farmItemId || !zoneId)
        return false;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end())
        return false;
    OrderRecord& record = it->second;
    if (record.state != OrderState::Working || record.type != OrderType::Farm)
        return false;
    uint32_t const farmedItemId = record.farmItemId ? record.farmItemId : record.itemId;
    if (farmedItemId != farmItemId)
    {
        // The row farms another item now: the old leg's death verdicts say
        // nothing about this one.
        record.deathLeftZones.fill(0);
        record.deathLeftZoneCount = 0;
    }
    for (uint8_t i = 0; i < record.deathLeftZoneCount; ++i)
        if (record.deathLeftZones[i] == zoneId)
            return true;
    if (record.deathLeftZoneCount >= record.deathLeftZones.size())
        return false;
    record.deathLeftZones[record.deathLeftZoneCount++] = zoneId;
    return true;
}

bool FarmStoreLegDeathSpotNear(uint32_t botGuidLow, uint32_t itemId, uint32_t mapId, float x, float y,
    float radiusYd)
{
    if (!botGuidLow || !itemId)
        return false;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const row = s.orders.find(botGuidLow);
    if (row == s.orders.end() || row->second.state != OrderState::Working || row->second.type != OrderType::Farm)
        return false;
    uint32_t const farmedItemId = row->second.farmItemId ? row->second.farmItemId : row->second.itemId;
    if (farmedItemId != itemId)
        return false;
    auto const it = s.farmLegDeathSpots.find(botGuidLow);
    if (it == s.farmLegDeathSpots.end())
        return false;
    return OrderLegDeathSpotNear(it->second, itemId, mapId, x, y, radiusYd);
}

bool FarmStoreLastDeathPlace(uint32_t botGuidLow, uint32_t& mapId, float& x, float& y, bool& inFarmZone)
{
    if (!botGuidLow)
        return false;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.farmDeathPlaces.find(botGuidLow);
    if (it == s.farmDeathPlaces.end())
        return false;
    mapId = it->second.mapId;
    x = it->second.x;
    y = it->second.y;
    inFarmZone = it->second.inFarmZone;
    return true;
}

bool FarmStoreClearRoadDeaths(uint32_t botGuidLow, uint32_t zoneId)
{
    if (!botGuidLow || !zoneId)
        return false;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end())
        return false;
    OrderRecord& record = it->second;
    if (record.state != OrderState::Working || record.type != OrderType::Farm ||
        record.farmZoneId != zoneId || !record.deathsInZone)
        return false;
    record.deathsInZone = 0;
    PersistFarmRowLocked(s, record);
    return true;
}

DeliveryDeathMove DeliveryStoreTakeMove(uint32_t botGuidLow, uint32_t& mapId, float& x, float& y)
{
    if (!botGuidLow)
        return DeliveryDeathMove::None;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.deliveryDeathPlaces.find(botGuidLow);
    if (it == s.deliveryDeathPlaces.end())
        return DeliveryDeathMove::None;
    DeliveryDeathPlace& place = it->second;
    DeliveryDeathMove const move = DeliveryDeathMoveFor(place.count, place.rerouted);
    if (move == DeliveryDeathMove::None)
        return move;
    mapId = place.mapId;
    x = place.x;
    y = place.y;
    if (move == DeliveryDeathMove::Reroute)
    {
        place.rerouted = true;
        place.count = 0;
    }
    else
        s.deliveryDeathPlaces.erase(it);
    return move;
}

void ForgetDeliveryStoreWatch(uint32_t botGuidLow)
{
    if (!botGuidLow)
        return;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.deliveryDeathPlaces.erase(botGuidLow);
}

void FarmStoreNoteReason(uint32_t botGuidLow, OrderReason reason)
{
    if (!botGuidLow)
        return;
    StoreState& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto const it = s.orders.find(botGuidLow);
    if (it == s.orders.end())
        return;
    OrderRecord& record = it->second;
    if (record.state != OrderState::Working || record.type != OrderType::Farm ||
        record.reason == reason)
        return;
    record.reason = reason;
    PersistFarmRowLocked(s, record);
}

} // namespace guild_orders
} // namespace tbhost

namespace TortoiseBots
{
namespace GuildOrders
{

void SetFarmZone(uint32_t botGuidLow, uint32_t zoneId, uint8_t chance, uint32_t zoneIndex, uint32_t farmItemId,
    uint32_t fromZone, OrderReason moveReason)
{
    tbhost::guild_orders::FarmStoreSetZone(botGuidLow, zoneId, chance, zoneIndex, farmItemId, fromZone, moveReason);
}

void NoteSearchFailed(uint32_t botGuidLow, uint32_t zoneId)
{
    tbhost::guild_orders::FarmStoreNoteSearchFailed(botGuidLow, zoneId);
}

void NoteSearchLanded(uint32_t botGuidLow)
{
    tbhost::guild_orders::FarmStoreNoteSearchLanded(botGuidLow);
}

void NoteFarmZoneTargetFailed(uint32_t botGuidLow, uint32_t zoneId, uint32_t mapId, float x, float y, float z)
{
    tbhost::guild_orders::FarmStoreNoteTargetFailed(botGuidLow, zoneId, mapId, x, y, z);
}

std::vector<FarmZoneTargetFailure> FarmZoneFailures(uint32_t botGuidLow, uint32_t zoneId)
{
    return tbhost::guild_orders::FarmStoreFailures(botGuidLow, zoneId);
}

void NoteDeath(uint32_t botGuidLow)
{
    tbhost::guild_orders::FarmStoreNoteDeath(botGuidLow);
}

bool NoteFarmDeathZone(uint32_t botGuidLow, uint32_t itemId, uint32_t zoneId)
{
    return tbhost::guild_orders::FarmStoreNoteDeathZone(botGuidLow, itemId, zoneId);
}

bool FarmLegDeathSpotNear(uint32_t botGuidLow, uint32_t itemId, uint32_t mapId, float x, float y, float radiusYd)
{
    return tbhost::guild_orders::FarmStoreLegDeathSpotNear(botGuidLow, itemId, mapId, x, y, radiusYd);
}

bool LastFarmDeathPlace(uint32_t botGuidLow, uint32_t& mapId, float& x, float& y, bool& inFarmZone)
{
    return tbhost::guild_orders::FarmStoreLastDeathPlace(botGuidLow, mapId, x, y, inFarmZone);
}

bool ClearFarmRoadDeaths(uint32_t botGuidLow, uint32_t zoneId)
{
    return tbhost::guild_orders::FarmStoreClearRoadDeaths(botGuidLow, zoneId);
}

DeliveryDeathMove TakeDeliveryDeathMove(uint32_t botGuidLow, uint32_t& mapId, float& x, float& y)
{
    return tbhost::guild_orders::DeliveryStoreTakeMove(botGuidLow, mapId, x, y);
}

void ForgetDeliveryDeathWatch(uint32_t botGuidLow)
{
    tbhost::guild_orders::ForgetDeliveryStoreWatch(botGuidLow);
}

void NoteFarmReason(uint32_t botGuidLow, OrderReason reason)
{
    tbhost::guild_orders::FarmStoreNoteReason(botGuidLow, reason);
}

} // namespace GuildOrders
} // namespace TortoiseBots

namespace tbhost
{
namespace guild_order_farm
{

void GiveUpFarmLeg(Player* bot, uint32_t botGuidLow, uint32_t itemId)
{
    using TortoiseBots::GuildOrders::OrderRecord;
    using TortoiseBots::GuildOrders::OrderReason;
    using TortoiseBots::GuildOrders::OrderState;
    using TortoiseBots::GuildOrders::OrderType;
    if (!botGuidLow || !itemId)
        return;
    std::optional<OrderRecord> const row = tbhost::guild_orders::FindOrder(botGuidLow);
    if (!row || row->state != OrderState::Working || row->type != OrderType::Farm ||
        row->itemId != itemId)
        return;
    OrderRecord record = *row;
    record.reason = OrderReason::NoProgress;
    record.farmZoneId = 0;
    record.farmChance = 0;
    // The leg has nothing left to try, but the bot may be carrying part of the
    // order: hand that over like a timed-out order instead of ending cant with
    // the stock in the bags, where the vendor would take it. The order tick
    // runs the delivery leg for a Delivering row even with work switched off.
    uint32_t const held = bot ? tbhost::guild_orders::BagItemCount(bot, itemId) : 0;
    record.state = held > 0 ? OrderState::Delivering : OrderState::Cant;
    tbhost::guild_orders::GiveOrder(record);
    tbhost::guild_orders::SetOrderWorking(botGuidLow, false);
    TC_LOG_INFO("tortoisebots", "[W9] farm-giveup bot={} item={} have={} want={} zones={} held={} state={} reason=noprogress",
        bot ? bot->GetName() : "?", record.itemId, record.delivered, record.amount, record.searchZoneMoves, held,
        held > 0 ? "delivering" : "cant");
}

} // namespace guild_order_farm
} // namespace tbhost

namespace TortoiseBots
{
namespace h3
{

char const* OrderZoneName(uint32_t zoneId)
{
    if (!zoneId)
        return "-";
    AreaTableEntry const* area = sAreaTableStore.LookupEntry(zoneId);
    char const* name = area ? area->AreaName[LOCALE_enUS] : nullptr;
    return name && *name ? name : "-";
}

bool HandleGuildOrder(ChatHandler* handler, Trinity::ChatCommands::Tail args)
{
    Words const words = Split(std::string_view(args));
    if (words.badToken)
        return Fail(handler, words, "guildorder", "bad-token", "invalid #token");
    if (!RequireBuilt(handler, words, "guildorder"))
        return false;
    if (words.w.empty())
        return Fail(handler, words, "guildorder", "usage", "use: create|list|cancel|status|work|meet|search|who|preview|steps|access|rank|reassign");

    std::string const sub = Lower(words.w[0]);
    Player* sender = SenderPlayer(handler);

    if (guild_read::IsReadVerb(sub))
        return guild_read::Handle(handler, words, sender, sub);

    if (sub == "meet")
        return tbhost::guild_orders::HandleEnchantMeet(handler, words, sender);

    if (sub == "create" && words.w.size() >= 3 && Lower(words.w[2]) == "enchant")
        return tbhost::guild_orders::HandleEnchantCreate(handler, words, sender);

    if (sub == "create")
    {
        if (words.w.size() < 4)
            return Fail(handler, words, "guildorder", "usage", "create <bot> <item_id> <amount> [farm|craft|buy]");
        Player* bot = FindOnline(words.w[1]);
        if (!bot || !IsHostBot(bot))
            return Fail(handler, words, "guildorder", "no-bot", words.w[1]);
        uint64_t const guildId = tbhost::guild::GetGuildId(bot);
        if (!guildId)
            return Fail(handler, words, "guildorder", "not-in-guild", bot->GetName());
        if (!tbhost::guild_order_access::TakesGuildOrders(bot->GetGUID().GetCounter()))
            return Fail(handler, words, "guildorder", "hired", "a hired companion does not take guild orders");
        if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
            ai && GuildOrders::OrderTravelBlockedByMaster(ai->HasRealPlayerMaster(),
                tbhost::guild_order_farm::CanDriveFarmTrip(ai)))
            return Fail(handler, words, "guildorder", "grouped",
                "That bot is following a player, so it cannot travel for an order. Release it and give the order again.");
        if (sender)
        {
            std::string code, detail;
            if (!tbhost::guild_order_access::MayGiveOrders(static_cast<uint32_t>(guildId), sender, code, detail))
                return Fail(handler, words, "guildorder", code, detail);
        }
        uint32_t const itemId = static_cast<uint32_t>(std::strtoul(words.w[2].c_str(), nullptr, 10));
        uint32_t const amount = static_cast<uint32_t>(std::strtoul(words.w[3].c_str(), nullptr, 10));
        if (!itemId || !sObjectMgr->GetItemTemplate(itemId))
            return Fail(handler, words, "guildorder", "bad-item", words.w[2]);
        if (!amount)
            return Fail(handler, words, "guildorder", "bad-amount", words.w[3]);

        GuildOrders::OrderType orderType = GuildOrders::OrderType::Farm;
        if (words.w.size() >= 5)
        {
            std::string const t = Lower(words.w[4]);
            if (t == "craft")
                orderType = GuildOrders::OrderType::Craft;
            else if (t == "buy")
                orderType = GuildOrders::OrderType::Buy;
            else if (t != "farm")
                return Fail(handler, words, "guildorder", "bad-type", words.w[4]);
        }

        // A farm order never buys, and an item every shop sells without a
        // stock limit has nothing in the wild to farm.
        if (orderType == GuildOrders::OrderType::Farm && tbhost::guild_orders::IsUnlimitedShopItem(itemId))
        {
            tbhost::guild_orders::ForgetFinishedOrder(bot->GetGUID().GetCounter());
            return Fail(handler, words, "guildorder", "nosource",
                "Every shop sells that item: a farm order only farms.");
        }

        // The same plan the addon preview shows: a farm order starts on a zone
        // the bot can work the item in on its own continent, or it is refused
        // with the verdict the farm leg would otherwise end with.
        GuildOrders::SourcePlan plan;
        if (orderType == GuildOrders::OrderType::Farm && ai::GuildOrderSourcesReady())
        {
            plan = ai::PlanGuildOrderSources(bot, itemId, GuildOrders::OrderType::Farm, false);
            if (plan.zones.empty())
            {
                char const* detail = plan.verdict == GuildOrders::OrderReason::Dangerous
                    ? "Everywhere that item comes from is too dangerous for this bot's level."
                    : "The bot cannot get that item.";
                tbhost::guild_orders::ForgetFinishedOrder(bot->GetGUID().GetCounter());
                return Fail(handler, words, "guildorder", GuildOrders::ReasonToken(plan.verdict), detail);
            }
        }
        GuildOrders::PreviewEta eta;
        if (!plan.zones.empty())
        {
            uint32_t const held = tbhost::guild_orders::BotBagItemCount(bot, itemId) +
                tbhost::guild_orders::MailItemCount(bot, itemId);
            uint32_t const shortfall = held >= amount ? 0 : amount - held;
            GuildOrders::FarmZone const& zone = plan.zones.front();
            eta = GuildOrders::PreviewFarmEta(shortfall, zone.chance, zone.spotScore,
                zone.travelSeconds, zone.sources);
        }

        if (!tbhost::guild_orders::IsOrderStoreAvailable())
            return Fail(handler, words, "guildorder", "store-unavailable", "tortoise_bots_guild_order missing");

        GuildOrders::OrderRecord rec;
        rec.botGuidLow = bot->GetGUID().GetCounter();
        rec.guildId = static_cast<uint32_t>(guildId);
        rec.giverGuidLow = sender ? sender->GetGUID().GetCounter() : rec.botGuidLow;
        rec.rootGiverGuidLow = rec.giverGuidLow;
        rec.giverCanWithdrawGold = tbhost::guild_orders::GiverMayDrawGuildGold(rec.guildId, rec.giverGuidLow);
        rec.type = orderType;
        rec.itemId = itemId;
        rec.amount = amount;
        rec.hours = GuildOrders::kDefaultOrderHours;
        rec.state = GuildOrders::OrderState::Working;
        rec.reason = GuildOrders::OrderReason::None;
        // The plan computed above starts the row on its zone, so the order
        // never sits with a blank plan while the bot is on its way.
        if (!plan.zones.empty())
        {
            rec.farmZoneId = plan.zones.front().zoneId;
            rec.farmChance = plan.zones.front().chance;
            rec.farmItemId = itemId;
            rec.zoneIndex = 0;
        }
        if (!tbhost::guild_orders::GiveOrder(rec))
            return Fail(handler, words, "guildorder", "store-write-failed", bot->GetName());

        TC_LOG_INFO("tortoisebots", "[W9] order id={} bot={} item={} have=0 want={} type={}",
            itemId, bot->GetName(), itemId, amount, GuildOrders::TypeToken(orderType));

        Reply reply(handler, words, "guildorder");
        reply.Begin();
        Rec r("guildorder");
        r.S("op", "create").S("bot", bot->GetName()).N("guild", guildId).N("item", itemId).N("want", amount)
            .S("type", GuildOrders::TypeToken(orderType)).S("state", GuildOrders::StateToken(rec.state));
        if (!plan.zones.empty())
        {
            GuildOrders::FarmZone const& zone = plan.zones.front();
            r.N("minutes", eta.totalMinutes)
                .N("etatravel", eta.travelMinutes)
                .N("etawork", eta.workMinutes)
                .N("etadelivery", eta.deliveryMinutes)
                .S("eta", GuildOrders::PreviewEtaText(eta, OrderZoneName(zone.zoneId)));
        }
        reply.Line(r);
        reply.End(Rec("guildorder-end"));
        return true;
    }

    if (sub == "list")
    {
        uint32_t guildId = 0;
        if (words.w.size() >= 2)
        {
            if (Player* bot = FindOnline(words.w[1]))
                guildId = static_cast<uint32_t>(tbhost::guild::GetGuildId(bot));
            else
                guildId = static_cast<uint32_t>(std::strtoul(words.w[1].c_str(), nullptr, 10));
        }
        else if (sender)
            guildId = static_cast<uint32_t>(tbhost::guild::GetGuildId(sender));

        if (!guildId)
            return Fail(handler, words, "guildorder", "no-guild", "specify <bot|guild_id>");

        auto const orders = tbhost::guild_orders::ListOrdersForGuild(guildId);
        Reply reply(handler, words, "guildorder");
        reply.Begin();
        for (auto const& o : orders)
        {
            Rec r("guildorder");
            r.S("op", "list").N("botguid", o.botGuidLow).N("guild", o.guildId).N("item", o.itemId)
                .N("have", o.delivered).N("want", o.amount)
                .N("parent", o.parentBotGuidLow).N("depth", tbhost::guild_orders::OrderDepth(o.botGuidLow))
                .S("type", GuildOrders::TypeToken(o.type)).S("state", GuildOrders::StateToken(o.state))
                .S("zone", OrderZoneName(o.farmZoneId));
            reply.Line(r);
        }
        Rec end("guildorder-end");
        end.N("guild", guildId);
        reply.End(end);
        return true;
    }

    if (sub == "cancel")
    {
        if (words.w.size() < 2)
            return Fail(handler, words, "guildorder", "usage", "cancel <bot>");
        Player* bot = FindOnline(words.w[1]);
        if (!bot || !IsHostBot(bot))
            return Fail(handler, words, "guildorder", "no-bot", words.w[1]);
        uint64_t const guildId = tbhost::guild::GetGuildId(bot);
        if (sender)
        {
            std::string code, detail;
            if (!tbhost::guild_order_access::MayGiveOrders(static_cast<uint32_t>(guildId), sender, code, detail))
                return Fail(handler, words, "guildorder", code, detail);
        }
        if (!tbhost::guild_orders::CancelOrder(bot->GetGUID().GetCounter()))
            return Fail(handler, words, "guildorder", "not-found", bot->GetName());
        tbhost::guild_orders::SetOrderWorking(bot->GetGUID().GetCounter(), false);

        Reply reply(handler, words, "guildorder");
        reply.Begin();
        Rec r("guildorder");
        r.S("op", "cancel").S("bot", bot->GetName()).S("state", "cancelled");
        reply.Line(r);
        reply.End(Rec("guildorder-end"));
        return true;
    }

    if (sub == "status")
    {
        if (words.w.size() < 2)
            return Fail(handler, words, "guildorder", "usage", "status <bot>");
        Player* bot = FindOnline(words.w[1]);
        if (!bot || !IsHostBot(bot))
            return Fail(handler, words, "guildorder", "no-bot", words.w[1]);
        auto const ord = tbhost::guild_orders::FindOrder(bot->GetGUID().GetCounter());
        Reply reply(handler, words, "guildorder");
        reply.Begin();
        Rec r("guildorder");
        r.S("op", "status").S("bot", bot->GetName());
        if (ord)
        {
            r.N("item", ord->itemId).N("have", ord->delivered).N("want", ord->amount)
                .N("parent", ord->parentBotGuidLow)
                .N("depth", tbhost::guild_orders::OrderDepth(ord->botGuidLow))
                .S("type", GuildOrders::TypeToken(ord->type))
                .S("state", GuildOrders::StateToken(ord->state))
                .S("reason", GuildOrders::ReasonToken(ord->reason))
                .S("zone", OrderZoneName(ord->farmZoneId));
        }
        else
            r.S("state", "none");
        reply.Line(r);
        reply.End(Rec("guildorder-end"));
        return true;
    }

    if (sub == "work")
    {
        if (words.w.size() < 2)
            return Fail(handler, words, "guildorder", "usage", "work <bot> [id]");
        Player* bot = FindOnline(words.w[1]);
        if (!bot || !IsHostBot(bot))
            return Fail(handler, words, "guildorder", "no-bot", words.w[1]);
        uint64_t const guildId = tbhost::guild::GetGuildId(bot);
        if (sender)
        {
            std::string code, detail;
            if (!tbhost::guild_order_access::MayGiveOrders(static_cast<uint32_t>(guildId), sender, code, detail))
                return Fail(handler, words, "guildorder", code, detail);
        }

        auto const ord = tbhost::guild_orders::FindOrder(bot->GetGUID().GetCounter());
        if (!ord)
            return Fail(handler, words, "guildorder", "not-found", bot->GetName());
        if (ord->type == GuildOrders::OrderType::Enchant)
            return Fail(handler, words, "guildorder", "bad-type",
                "an enchant order runs without work: meet the bot when it is ready");
        if (words.w.size() >= 3)
        {
            uint32_t const reqId = static_cast<uint32_t>(std::strtoul(words.w[2].c_str(), nullptr, 10));
            if (reqId && reqId != ord->itemId)
                return Fail(handler, words, "guildorder", "order-mismatch", words.w[2]);
        }

        tbhost::guild_orders::SetOrderWorking(bot->GetGUID().GetCounter(), true);
        uint32_t const have = ord->delivered + tbhost::guild_orders::BagItemCount(bot, ord->itemId);
        TC_LOG_INFO("tortoisebots", "[W9] order id={} bot={} item={} have={} want={} type={}",
            ord->itemId, bot->GetName(), ord->itemId, have, ord->amount, GuildOrders::TypeToken(ord->type));

        Reply reply(handler, words, "guildorder");
        reply.Begin();
        Rec r("guildorder");
        r.S("op", "work").S("bot", bot->GetName()).N("item", ord->itemId)
            .N("have", have).N("want", ord->amount)
            .S("state", GuildOrders::StateToken(ord->state));
        reply.Line(r);
        reply.End(Rec("guildorder-end"));
        return true;
    }

    if (sub == "access")
    {
        uint32_t guildId = 0;
        if (words.w.size() >= 2)
        {
            if (Player* bot = FindOnline(words.w[1]))
                guildId = static_cast<uint32_t>(tbhost::guild::GetGuildId(bot));
            else
                guildId = static_cast<uint32_t>(std::strtoul(words.w[1].c_str(), nullptr, 10));
        }
        else if (sender)
            guildId = static_cast<uint32_t>(tbhost::guild::GetGuildId(sender));
        if (!guildId)
            return Fail(handler, words, "guildorder", "no-guild", "specify <bot|guild_id>");

        tbhost::guild_order_access::AccessReport report;
        if (!tbhost::guild_order_access::BuildAccessReport(guildId, sender, report))
            return Fail(handler, words, "guildorder", "no-guild", "no such guild");

        Reply reply(handler, words, "guildorder");
        reply.Begin();
        Rec r("guildorder");
        r.S("op", "access").N("guild", guildId);
        if (report.enabled)
            r.N("rank", report.botRank).S("rankname", report.rankName)
                .S("tabs", report.tabsOk).S("denied", report.tabsDenied);
        else
            r.S("rank", "-").S("rankname", "-").S("tabs", "-").S("denied", "-");
        r.B("cansetrank", report.canSetRank).B("canorder", report.canGiveOrders);
        reply.Line(r);
        reply.End(Rec("guildorder-end"));
        return true;
    }

    if (sub == "rank")
    {
        if (words.w.size() < 2)
            return Fail(handler, words, "guildorder", "usage", "rank <rankIndex>");
        uint32_t const guildId = sender ? static_cast<uint32_t>(tbhost::guild::GetGuildId(sender)) : 0;
        if (!sender || !guildId)
            return Fail(handler, words, "guildorder", "not-guild", "You are not in a guild.");
        std::string code, detail;
        if (!tbhost::guild_order_access::MayChangeBotRank(guildId, sender, code, detail))
            return Fail(handler, words, "guildorder", code, detail);

        uint32_t const wanted = static_cast<uint32_t>(std::strtoul(words.w[1].c_str(), nullptr, 10));
        uint32_t moved = 0;
        if (!tbhost::guild_order_access::SetBotRank(guildId, wanted, &code, &detail, &moved))
            return Fail(handler, words, "guildorder", code, detail);

        tbhost::guild_order_access::AccessReport report;
        tbhost::guild_order_access::BuildAccessReport(guildId, sender, report);
        Reply reply(handler, words, "guildorder");
        reply.Begin();
        Rec r("guildorder");
        r.S("op", "rank").N("guild", guildId).N("rank", wanted).N("bots", moved)
            .S("rankname", report.rankName).S("tabs", report.tabsOk).S("denied", report.tabsDenied)
            .B("cansetrank", report.canSetRank).B("canorder", report.canGiveOrders);
        reply.Line(r);
        reply.End(Rec("guildorder-end"));
        return true;
    }

    if (sub == "reassign")
    {
        if (words.w.size() < 3)
            return Fail(handler, words, "guildorder", "usage", "reassign <bot> <newBot>");
        Player* bot = FindOnline(words.w[1]);
        if (!bot || !IsHostBot(bot))
            return Fail(handler, words, "guildorder", "no-bot", words.w[1]);
        Player* newBot = FindOnline(words.w[2]);
        if (!newBot || !IsHostBot(newBot))
            return Fail(handler, words, "guildorder", "no-bot", words.w[2]);
        uint64_t const guildId = tbhost::guild::GetGuildId(bot);
        if (sender)
        {
            std::string code, detail;
            if (!tbhost::guild_order_access::MayGiveOrders(static_cast<uint32_t>(guildId), sender, code, detail))
                return Fail(handler, words, "guildorder", code, detail);
        }

        std::string code, detail;
        if (!tbhost::guild_orders::ReassignOrder(bot->GetGUID().GetCounter(),
                newBot->GetGUID().GetCounter(), code, detail))
            return Fail(handler, words, "guildorder", code, detail);

        Reply reply(handler, words, "guildorder");
        reply.Begin();
        Rec r("guildorder");
        r.S("op", "reassign").S("bot", newBot->GetName()).S("from", bot->GetName());
        if (auto const ord = tbhost::guild_orders::FindOrder(newBot->GetGUID().GetCounter()))
            r.N("item", ord->itemId).N("have", ord->delivered).N("want", ord->amount)
                .S("state", GuildOrders::StateToken(ord->state));
        reply.Line(r);
        reply.End(Rec("guildorder-end"));
        return true;
    }

    return Fail(handler, words, "guildorder", "usage", "use: create|list|cancel|status|work|meet|search|who|preview|steps|access|rank|reassign");
}

bool HandleCraftOrder(ChatHandler* handler, Trinity::ChatCommands::Tail args)
{
    Words const words = Split(std::string_view(args));
    if (words.badToken)
        return Fail(handler, words, "craftorder", "bad-token", "invalid #token");
    if (!RequireBuilt(handler, words, "craftorder"))
        return false;
    if (words.w.empty())
        return Fail(handler, words, "craftorder", "usage", "use: create|status|cancel");

    std::string const sub = Lower(words.w[0]);
    Player* sender = SenderPlayer(handler);

    if (sub == "create")
    {
        if (words.w.size() < 4)
            return Fail(handler, words, "craftorder", "usage", "create <bot> <item_id> <amount>");
        Player* bot = FindOnline(words.w[1]);
        if (!bot || !IsHostBot(bot))
            return Fail(handler, words, "craftorder", "no-bot", words.w[1]);
        uint32_t const itemId = static_cast<uint32_t>(std::strtoul(words.w[2].c_str(), nullptr, 10));
        uint32_t const amount = static_cast<uint32_t>(std::strtoul(words.w[3].c_str(), nullptr, 10));
        if (!itemId || !sObjectMgr->GetItemTemplate(itemId))
            return Fail(handler, words, "craftorder", "bad-item", words.w[2]);
        if (!amount)
            return Fail(handler, words, "craftorder", "bad-amount", words.w[3]);
        if (!tbhost::prof::FindCraftRecipeForItem(bot, itemId))
            return Fail(handler, words, "craftorder", "no-recipe", words.w[2]);
        if (!tbhost::guild_orders::IsOrderStoreAvailable())
            return Fail(handler, words, "craftorder", "store-unavailable", "tortoise_bots_guild_order missing");

        GuildOrders::OrderRecord rec;
        rec.botGuidLow = bot->GetGUID().GetCounter();
        rec.guildId = 0; // personal craft order: deliver by mail to giverGuidLow
        rec.giverGuidLow = sender ? sender->GetGUID().GetCounter() : rec.botGuidLow;
        rec.rootGiverGuidLow = rec.giverGuidLow;
        rec.type = GuildOrders::OrderType::Craft;
        rec.itemId = itemId;
        rec.amount = amount;
        rec.hours = GuildOrders::kDefaultOrderHours;
        rec.state = GuildOrders::OrderState::Working;
        rec.reason = GuildOrders::OrderReason::None;
        if (!tbhost::guild_orders::GiveOrder(rec))
            return Fail(handler, words, "craftorder", "store-write-failed", bot->GetName());

        tbhost::guild_orders::SetOrderWorking(rec.botGuidLow, true);
        TC_LOG_INFO("tortoisebots", "[W9] craftorder id={} bot={} item={} done=0 total={} recipient={}",
            itemId, bot->GetName(), itemId, amount, rec.giverGuidLow);

        Reply reply(handler, words, "craftorder");
        reply.Begin();
        Rec r("craftorder");
        r.S("op", "create").S("bot", bot->GetName()).N("item", itemId).N("done", 0).N("total", amount)
            .S("state", GuildOrders::StateToken(rec.state));
        reply.Line(r);
        reply.End(Rec("craftorder-end"));
        return true;
    }

    if (sub == "status")
    {
        if (words.w.size() < 2)
            return Fail(handler, words, "craftorder", "usage", "status <bot>");
        Player* bot = FindOnline(words.w[1]);
        if (!bot || !IsHostBot(bot))
            return Fail(handler, words, "craftorder", "no-bot", words.w[1]);
        auto const ord = tbhost::guild_orders::FindOrder(bot->GetGUID().GetCounter());
        Reply reply(handler, words, "craftorder");
        reply.Begin();
        Rec r("craftorder");
        r.S("op", "status").S("bot", bot->GetName());
        if (ord)
        {
            r.N("item", ord->itemId).N("done", ord->delivered).N("total", ord->amount)
                .S("state", GuildOrders::StateToken(ord->state))
                .S("reason", GuildOrders::ReasonToken(ord->reason));
        }
        else
            r.S("state", "none");
        reply.Line(r);
        reply.End(Rec("craftorder-end"));
        return true;
    }

    if (sub == "cancel")
    {
        if (words.w.size() < 2)
            return Fail(handler, words, "craftorder", "usage", "cancel <bot>");
        Player* bot = FindOnline(words.w[1]);
        if (!bot || !IsHostBot(bot))
            return Fail(handler, words, "craftorder", "no-bot", words.w[1]);
        if (!tbhost::guild_orders::CancelOrder(bot->GetGUID().GetCounter()))
            return Fail(handler, words, "craftorder", "not-found", bot->GetName());
        tbhost::guild_orders::SetOrderWorking(bot->GetGUID().GetCounter(), false);

        Reply reply(handler, words, "craftorder");
        reply.Begin();
        Rec r("craftorder");
        r.S("op", "cancel").S("bot", bot->GetName()).S("state", "cancelled");
        reply.Line(r);
        reply.End(Rec("craftorder-end"));
        return true;
    }

    return Fail(handler, words, "craftorder", "usage", "use: create|status|cancel");
}

} // namespace h3
} // namespace TortoiseBots
