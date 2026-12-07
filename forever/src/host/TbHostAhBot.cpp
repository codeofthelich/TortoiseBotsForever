// The offline auction-house seller and buyer (TBF #304, #358). Ported from TB runtime/AhBotService.cpp (itself
// ported from mod-ah-bot-plus AuctionHouseBot.cpp@f6858329); the ForeverCore half is the auction creation
// itself, which TB's 1.12 AuctionHouseMgr calls do not have: an AuctionPosting is built and added to the core's
// house object exactly as the core's own AuctionHouseBot does it, and the TB item pool and prices
// (runtime/policy/ah/AhBotItemPoolPolicy.h, AhBotPricingPolicy.h) choose what it lists and for how much. See
// TbHostAhBot.h for the rules, TbHostAhBotPure.h for the coexistence caps and TbHostAhBotBuyerPure.h for what
// the buyer may take.
#include "host/TbCoreGlue.h"
#include "host/TbHostAhBot.h"


#include "TbBotMgr.h"
#include "host/TbEngineBrain.h"
#include "host/TbHostAhBotBuyerPure.h"
#include "host/TbHostAhBotPool.h"
#include "host/TbHostAhBotPricing.h"
#include "host/TbHostAhBotPure.h"
#include "host/TbHostAhBotSeller.h"
#include "host/TbHostGuild.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "runtime/policy/ah/AhBotServicePolicy.h"

#include "host/TbCharStore.h"

#include "CharacterCache.h"
#include "Config.h"
#include "DatabaseEnv.h"
#include "GameTime.h"
#include "Item.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "StringFormat.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <deque>
#include <future>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// The prelude's sLog is its printf proxy, which TC_LOG_*'s `Log* logInstance = sLog;` cannot take; put the core's
// logger back for this file's own lines.
#undef sLog
#define sLog Log::instance()

namespace tbhost
{
namespace ahbot
{
namespace
{

constexpr std::uint32_t kExpireSweepIntervalMs = 15000;
constexpr std::int64_t kEarlyExpireBufferSec = 60;
constexpr std::uint32_t kMailPurgeBatchSize = 50;
// A settlement waits for its commit answer before the queue grows past this, so a buyout's extracted node stays
// valid and memory cannot pile up while the database worker is slow.
constexpr std::size_t kMaxPendingSettlements = 64;
// New owner classifications per tick: each one can make one synchronous login-database lookup, so a slow login
// database sees a few a tick instead of one per listing.
constexpr std::uint32_t kOwnerLookupsPerTick = 4;
// A common login-database query fails repeatedly while the database is down; the account is not asked again for
// this long, so a scan cannot turn one failure into a query per listing per cycle.
constexpr std::uint64_t kOwnerLookupRetryMs = 60000;
// A settlement whose read-back did not answer is retried this often, for as long as it takes: it is never given
// up, because its listing is out of the live house until the database answers. Its log line repeats this rarely.
constexpr std::uint64_t kSettlementRetryMs = 30000;
constexpr std::uint32_t kSettlementLogEveryFailures = 20;
// Read-backs are synchronous round trips on the world thread: a burst of resolved commits is checked a few a
// tick, and the rest wait for the next one.
constexpr std::uint32_t kSettlementChecksPerTick = 4;
// Journal rows a startup recovery finishes in one update: each is a few synchronous statements, and the rest wait
// for the next tick (the rows stay in the table until they are done).
constexpr std::uint32_t kJournalRecoveryPerTick = 8;
// A payout mail that had to be sent again is checked after this long, not on the next world tick: the read is a
// query, and a payout that cannot be written must not become one per tick.
constexpr std::uint64_t kPayoutRetryMs = 1000;
// A recovery pass that needs another tick (a mail to land, a row to read again) waits this long, so a settlement
// that cannot be finished does not become a query per world tick.
constexpr std::uint64_t kJournalRecoveryRetryMs = 5000;

struct ItemState
{
    std::uint32_t seller = 0;
    std::uint32_t foreign = 0;
    std::uint64_t cheapestForeignUnit = 0;
};

struct HouseState
{
    std::uint32_t count = 0;
    std::unordered_map<std::uint32_t, ItemState> items;
};

struct PendingSell
{
    std::uint32_t houseId = 0;
    std::uint32_t remaining = 0;
};

struct PendingBuy
{
    std::uint32_t houseId = 0;
    std::uint32_t remaining = 0;
    std::vector<std::uint32_t> candidateIds;
};

// One house listing between its settlement transaction and its answer from the database: a buyout removed it, a
// bid left it in place. A buyout keeps the extracted node so a rejected settlement can put the listing (and its
// bid state) back exactly as it was; a bid is put back from the journal row. The future only says every statement
// ran: the core's transaction API does not report the COMMIT itself (MySQLConnection::ExecuteTransaction ignores
// its result), so a committed settlement is confirmed by reading the database back before anything is counted.
struct PendingSettlement
{
    enum class Phase
    {
        Waiting,    // the transaction is with the database worker
        Verifying   // the statements ran; the row is read back to see whether the COMMIT reached the database
    };

    std::future<bool> commit;
    Phase phase = Phase::Waiting;
    std::uint32_t readFailures = 0;
    std::uint32_t payoutAttempts = 0;  // mails sent again; logged on the first attempt and every 20th
    std::uint64_t retryAtMs = 0;
    TbCharStore::BuyoutRecord record;  // the journal row this settlement finishes
    std::map<std::uint32_t, AuctionPosting>::node_type node;
};

// A house's listing ids, read once per sweep and walked a bounded step at a time. The core exposes no ordered
// seek into its house map, so the index is the cheapest way to bound a cycle without walking from the map's
// beginning. The index itself is built a chunk per tick and resumed from the position it stopped at, so neither
// the copy nor the seek walks the house again.
struct BuyScan
{
    std::vector<std::uint32_t> ids;
    tbhost::ahbot::BuyScanCursor cursor;
    std::vector<std::uint32_t> candidates;
    // Where a build that spans ticks resumes. The iterator is only read after the node it points at was found in
    // the house again (an erased node invalidates it, and auction ids are never reused), so a resumed chunk starts
    // at that node instead of walking the house from the beginning.
    std::map<std::uint32_t, AuctionPosting>::iterator indexIt;
    std::uint32_t indexNextKey = 0;  // the key indexIt points at
    bool indexResume = false;        // indexIt holds the resume position
    bool indexAtEnd = false;         // the build reached the end of the house's map
    bool indexing = false;           // ids is being built across ticks
    bool indexed = false;            // ids holds the house's listings, the sweep is unfinished
    bool doneThisCycle = false;      // this house's part of the current cycle is over
};

struct State
{
    bool coreAhBotWarned = false;
    std::map<std::string, std::uint32_t> scanRefusals;  // listings the buy scan passed over, by the first rule they fail

    std::uint32_t sellElapsedMs = 0;
    std::uint32_t sellIntervalMs = 60000;
    std::uint32_t buyElapsedMs = 0;
    std::uint32_t buyIntervalMs = 60000;
    std::uint32_t expireElapsedMs = 0;

    std::deque<std::uint32_t> expireIds;
    std::deque<PendingSell> pendingSell;
    std::deque<PendingBuy> pendingBuy;
    std::deque<PendingSettlement> settlements;
    // Payout mails sent again outside their settlement (a repair, a startup recovery): their commits run on the
    // asynchronous connection, so no evidence read may start until every one has answered.
    std::vector<std::future<bool>> payoutCommits;
    std::unordered_map<std::uint32_t, BuyScan> buyScan;
    std::unordered_map<std::uint32_t, HouseState> houses;

    // The buy cycle in progress: its target, the houses it walks and where it is. A cycle that runs out of tick
    // budget continues on the next tick.
    bool buyCyclePending = false;
    bool buyCycleActive = false;
    std::uint32_t buyTarget = 0;
    std::vector<std::uint32_t> buyHouses;
    std::size_t buyHouseIndex = 0;
    // Owner verdicts of the current cycle by account id, and accounts whose lookup failed, with the time to ask
    // again. No per-listing account lookup and none per cycle.
    std::unordered_map<std::uint32_t, tbhost::ahbot::OwnerKind> scanKind;
    std::unordered_map<std::uint32_t, std::uint64_t> ownerRetryMs;
    std::uint32_t ownerLookups = 0;   // this tick
    // A settlement the database did not answer for: the buyer starts no new buyout until it is resolved.
    bool buyBlocked = false;
    // The buyout journal: a settlement is only started when its row is durable. The table is created like the
    // seller registry; a database that cannot create or read it keeps the buyer off rather than risk a payout no
    // row can finish after a split or a restart.
    bool journalReady = false;
    bool journalCreateTried = false;
    bool journalWarned = false;
    tbhost::ahbot::JournalProbeGate journalGate;  // with the buyer off the table is not looked for at all
    bool buyoutsRecovered = false;  // the rows a previous run left unfinished were finished (or retried)
    std::uint64_t recoveryRetryAtMs = 0;
    std::uint32_t recoveryCursor = 0;  // the journal row the last recovery pass ended on; the next starts after it

    std::uint64_t lastSliceUs = 0;
    std::uint64_t maxSliceUs = 0;
    std::uint64_t listed = 0;
    std::uint64_t expired = 0;
    std::uint64_t retiredRemoved = 0;
    std::uint64_t mailsPurged = 0;
    std::uint64_t bought = 0;
    std::uint64_t bids = 0;
    std::uint64_t skippedBid = 0;
    std::uint64_t skippedPrice = 0;
    std::uint64_t copperSpent = 0;
};

State& Get()
{
    static State state;
    return state;
}

std::uint64_t NowMs()
{
    return std::uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

bool SliceSpent(std::chrono::steady_clock::time_point const& started, std::uint64_t budgetUs)
{
    std::uint64_t const elapsed = std::uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - started).count());
    return elapsed >= budgetUs;
}

// True while a re-sent payout's queued commit has not answered. The evidence read that decides whether a payout
// landed is a synchronous query, while the mail insert is queued on the asynchronous connection: without this gate
// a mail still on its way looks missing and the same payout is sent twice.
bool PayoutsInFlight(State& state)
{
    auto const pending = std::remove_if(state.payoutCommits.begin(), state.payoutCommits.end(),
        [](std::future<bool> const& commit)
        {
            return !commit.valid() || commit.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
        });
    state.payoutCommits.erase(pending, state.payoutCommits.end());
    return !state.payoutCommits.empty();
}

std::vector<std::uint32_t> EnabledHouseIds()
{
    return EnabledHouses(sWorld->getBoolConfig(CONFIG_ALLOW_TWO_SIDE_INTERACTION_AUCTION));
}

void HouseTargets(std::uint32_t houseId, std::uint32_t& outMin, std::uint32_t& outMax)
{
    switch (FactionOfHouse(houseId))
    {
        case HouseFaction::Alliance:
            outMin = sPlayerbotAIConfig.ahBotAllianceMinItems;
            outMax = sPlayerbotAIConfig.ahBotAllianceMaxItems;
            break;
        case HouseFaction::Horde:
            outMin = sPlayerbotAIConfig.ahBotHordeMinItems;
            outMax = sPlayerbotAIConfig.ahBotHordeMaxItems;
            break;
        default:
            outMin = sPlayerbotAIConfig.ahBotNeutralMinItems;
            outMax = sPlayerbotAIConfig.ahBotNeutralMaxItems;
            break;
    }
}

std::uint32_t RollIntervalMs(std::string const& raw)
{
    ai::AhBotCycleRange const range = ai::ParseAhBotRange(raw, 1, 1, 1440);
    std::uint32_t const minutes = (range.min == range.max) ? range.min : urand(range.min, range.max);
    return minutes * 60000;
}

void RebuildHouseState(State& state, std::uint32_t houseId, AuctionHouseObject* house)
{
    HouseState fresh;
    if (house)
    {
        for (auto it = house->GetAuctionsBegin(); it != house->GetAuctionsEnd(); ++it)
        {
            AuctionPosting const& posting = it->second;
            ++fresh.count;
            if (posting.Items.empty())
                continue;
            std::uint32_t const itemId = posting.Items[0]->GetEntry();
            ItemState& item = fresh.items[itemId];
            if (Seller::Instance().IsSeller(posting.Owner))
            {
                ++item.seller;
                continue;
            }
            ++item.foreign;
            if (posting.BuyoutOrUnitPrice != 0 &&
                (item.cheapestForeignUnit == 0 || posting.BuyoutOrUnitPrice < item.cheapestForeignUnit))
                item.cheapestForeignUnit = posting.BuyoutOrUnitPrice;
        }
    }
    state.houses[houseId] = std::move(fresh);
}

void DropFromSnapshot(State& state, std::uint32_t houseId, std::uint32_t itemId, bool sellerOwned)
{
    auto houseIt = state.houses.find(houseId);
    if (houseIt == state.houses.end())
        return;
    HouseState& house = houseIt->second;
    if (house.count > 0)
        --house.count;
    if (!sellerOwned)
        return;
    auto itemIt = house.items.find(itemId);
    if (itemIt == house.items.end())
        return;
    if (itemIt->second.seller > 0)
        --itemIt->second.seller;
}

AuctionHouseObject* HouseById(std::uint32_t houseId)
{
    return sAuctionMgr->GetAuctionsById(houseId);
}

ObjectGuid SellerAccountGuid()
{
    return ObjectGuid::Create<HighGuid::WowAccount>(Seller::Instance().AccountId());
}

tbhost::ahbot::OwnerKind CandidateKind(ObjectGuid const& owner)
{
    switch (tbhost::guild::ClassifyPoolOwnership(owner))
    {
        case tbhost::guild::PoolOwnership::Player:
            return tbhost::ahbot::OwnerKind::Player;
        case tbhost::guild::PoolOwnership::Pool:
            return tbhost::ahbot::OwnerKind::Pool;
        default:
            return tbhost::ahbot::OwnerKind::Unknown;
    }
}

// The owner's kind without a listing-by-listing login lookup: one verdict per account per scan cycle, at most
// kOwnerLookupsPerTick new lookups a tick, and an account whose lookup failed is not asked again for
// kOwnerLookupRetryMs (a failed lookup is not a verdict, but repeating it for every listing of the account while
// the login database is down is how one failure becomes a stall).
tbhost::ahbot::OwnerKind OwnerKindFor(State& state, ObjectGuid const& owner)
{
    if (owner.IsEmpty())
        return tbhost::ahbot::OwnerKind::Unknown;
    std::uint32_t const accountId = sCharacterCache->GetCharacterAccountIdByGuid(owner);
    if (accountId == 0)
        return tbhost::ahbot::OwnerKind::Unknown;

    auto const known = state.scanKind.find(accountId);
    if (known != state.scanKind.end())
        return known->second;

    std::uint64_t const nowMs = NowMs();
    auto const retry = state.ownerRetryMs.find(accountId);
    if (retry != state.ownerRetryMs.end() && nowMs < retry->second)
        return tbhost::ahbot::OwnerKind::Unknown;
    if (state.ownerLookups >= kOwnerLookupsPerTick)
        return tbhost::ahbot::OwnerKind::Unknown;

    ++state.ownerLookups;
    tbhost::ahbot::OwnerKind const kind = CandidateKind(owner);
    if (kind == tbhost::ahbot::OwnerKind::Unknown)
        state.ownerRetryMs[accountId] = nowMs + kOwnerLookupRetryMs;
    else
        state.scanKind[accountId] = kind;
    return kind;
}

BuyCandidateFacts CandidateFactsFor(State& state, AuctionPosting const& posting, SystemTimePoint now,
    bool bidAgainstPlayers)
{
    BuyCandidateFacts facts;
    facts.ownerEmpty = posting.Owner.IsEmpty();
    facts.ownerIsSeller = Seller::Instance().IsSeller(posting.Owner);
    facts.ownerIsSellerAccount = !posting.OwnerAccount.IsEmpty() && posting.OwnerAccount == SellerAccountGuid();
    facts.bidderIsSeller = !posting.Bidder.IsEmpty() && Seller::Instance().IsSeller(posting.Bidder);
    facts.ownerConnected = !posting.Owner.IsEmpty() && ObjectAccessor::FindConnectedPlayer(posting.Owner) != nullptr;
    facts.bidderConnected = !posting.Bidder.IsEmpty() && ObjectAccessor::FindConnectedPlayer(posting.Bidder) != nullptr;
    facts.expired = posting.EndTime <= now;
    facts.ageSeconds = std::chrono::duration_cast<std::chrono::seconds>(now - posting.StartTime).count();
    facts.buyoutOrUnitPrice = posting.BuyoutOrUnitPrice;
    // The account test can make one login-database lookup, so only a listing the cheap rules would admit pays it. A
    // connected poster is classified only when a bid may target him: a buyout never does, so with bidding off an
    // online owner stays Unknown and is rejected without a lookup, exactly as before.
    if (!facts.ownerEmpty && !facts.ownerIsSeller && !facts.ownerIsSellerAccount && !facts.bidderIsSeller &&
        !facts.bidderConnected && !facts.expired && (bidAgainstPlayers || !facts.ownerConnected))
        facts.ownerKind = OwnerKindFor(state, posting.Owner);
    return facts;
}

bool ListOne(std::uint32_t houseId, AuctionHouseObject* house, ItemTemplate const* proto,
    CharacterDatabaseTransaction trans)
{
    std::uint32_t count = Pricing::Instance().StackSizeFor(proto);
    count = std::max<std::uint32_t>(1, count);
    count = std::min<std::uint32_t>(count, std::max<std::uint32_t>(1, proto->GetMaxStackSize()));

    bool const commodity = proto->GetMaxStackSize() > 1;
    ListingPrice const price = Pricing::Instance().PriceFor(proto, count);
    std::uint64_t const tbUnitPrice = commodity ? UnitPriceFromTotal(price.buyout, count) : std::uint64_t(price.buyout);

    std::uint64_t cheapestForeignUnit = 0;
    {
        State& state = Get();
        auto houseIt = state.houses.find(houseId);
        if (houseIt != state.houses.end())
        {
            auto itemIt = houseIt->second.items.find(proto->GetId());
            if (itemIt != houseIt->second.items.end())
                cheapestForeignUnit = itemIt->second.cheapestForeignUnit;
        }
    }
    std::uint64_t const unitPrice = CoexistUnitPrice(tbUnitPrice, cheapestForeignUnit, proto->GetSellPrice());

    ObjectGuid const owner = Seller::Instance().PickGuid(houseId);
    if (owner.IsEmpty())
        return false;

    AuctionHouseEntry const* entry = sAuctionHouseStore.LookupEntry(houseId);
    if (!entry)
        return false;

    Item* item = Item::CreateItem(proto->GetId(), count, ItemContext::NONE);
    if (!item)
        return false;
    item->SetOwnerGUID(owner);
    item->SetItemRandomBonusList(GenerateItemRandomBonusListId(proto->GetId()));

    std::uint32_t etimeMin = sPlayerbotAIConfig.ahBotListingExpireTimeInSecondsMin;
    std::uint32_t etimeMax = sPlayerbotAIConfig.ahBotListingExpireTimeInSecondsMax;
    if (etimeMin >= etimeMax)
        etimeMax = etimeMin;
    std::uint32_t const etime = (etimeMin == etimeMax) ? etimeMin : urand(etimeMin, etimeMax);
    std::uint32_t const minutes = std::max<std::uint32_t>(1, etime / 60);

    AuctionPosting posting;
    posting.Id = sObjectMgr->GenerateAuctionID();
    posting.Items.push_back(item);
    posting.Owner = owner;
    posting.OwnerAccount = ObjectGuid::Create<HighGuid::WowAccount>(Seller::Instance().AccountId());
    if (commodity)
    {
        posting.MinBid = 0;
        posting.BuyoutOrUnitPrice = std::max<std::uint64_t>(1, unitPrice);
    }
    else
    {
        posting.BuyoutOrUnitPrice = std::max<std::uint64_t>(1, unitPrice);
        posting.MinBid = std::min<std::uint64_t>(price.bid, posting.BuyoutOrUnitPrice);
    }
    posting.StartTime = GameTime::GetSystemTime();
    posting.EndTime = posting.StartTime + Seconds(etime);
    posting.Deposit = AuctionHouseMgr::GetCommodityAuctionDeposit(proto, Minutes(minutes), count, entry->DepositRate);

    item->SaveToDB(trans);
    house->AddAuction(trans, std::move(posting));

    State& state = Get();
    HouseState& houseState = state.houses[houseId];
    ++houseState.count;
    ++houseState.items[proto->GetId()].seller;
    ++state.listed;
    return true;
}

bool StepSellOne(State& state, CharacterDatabaseTransaction trans)
{
    while (!state.pendingSell.empty() && state.pendingSell.front().remaining == 0)
        state.pendingSell.pop_front();
    if (state.pendingSell.empty())
        return false;

    PendingSell& job = state.pendingSell.front();
    AuctionHouseObject* house = HouseById(job.houseId);
    if (!house)
    {
        state.pendingSell.pop_front();
        return true;
    }

    for (std::uint32_t attempt = 0; attempt < kPickAttemptsPerListing; ++attempt)
    {
        std::uint32_t const itemId = ItemPool::Instance().PickItem();
        if (itemId == 0)
        {
            state.pendingSell.clear();
            return false;
        }
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
        if (!proto)
            continue;

        ItemState const item = state.houses[job.houseId].items[itemId];
        if (!SellerMayListItem(item.seller, item.foreign))
            continue;

        if (!ListOne(job.houseId, house, proto, trans))
            continue;

        --job.remaining;
        if (job.remaining == 0)
            state.pendingSell.pop_front();
        return true;
    }

    // The pool has nothing this house may take: end the cycle instead of re-picking to the tick budget.
    state.pendingSell.clear();
    return false;
}

// The buyout journal. A settlement is only started when its row is in the characters database: the row is what
// lets a split transaction (the core retries one statement on a new autocommit connection, so the delete can
// commit while the payouts roll back) and a restart finish the payout from evidence. The table is created by the
// module like the seller registry; a database that cannot create or read it keeps the buyer off.
bool EnsureBuyoutJournal(State& state)
{
    if (state.journalReady)
        return true;
    if (!state.journalGate.Due(sPlayerbotAIConfig.ahBotBuyerEnabled, NowMs()))
        return false;  // buyer off, or the database did not answer recently: ask again when the retry window ends

    bool answered = false;
    bool const present = TbCharStore::HasBuyoutJournal(&answered);
    if (present)
    {
        state.journalReady = true;
        state.journalGate.Reset();
        return true;
    }
    if (!answered)
    {
        state.journalGate.Missed(NowMs());
        return false;
    }
    // A table from before bids: its rows are buyouts, and the kind column is added where it is, so an existing
    // journal is kept rather than abandoned.
    if (TbCharStore::HasColumns(TbCharStore::kBuyoutTable, {}) && !TbCharStore::HasBuyoutJournalKind())
    {
        TbCharStore::AddBuyoutJournalKind();
        state.journalReady = TbCharStore::HasBuyoutJournal();
        if (state.journalReady)
        {
            state.journalGate.Reset();
            return true;
        }
    }
    if (!state.journalCreateTried)
    {
        state.journalCreateTried = true;
        TbCharStore::CreateBuyoutJournal();
        state.journalReady = TbCharStore::HasBuyoutJournal();
    }
    if (!state.journalReady && !state.journalWarned)
    {
        state.journalWarned = true;
        TC_LOG_ERROR("tortoisebots",
            "TortoiseBots: the buyout journal table tortoise_bots_ahbot_buyout is missing or not writable; "
            "the offline buyer takes no listing until it exists");
    }
    if (!state.journalReady)
        state.journalGate.Missed(NowMs());
    return state.journalReady;
}

// Recovery reads the journal of an earlier run. With the buyer off the table is not even looked for: nothing writes a
// row while it is off, and a characters database that does not answer would otherwise be asked on every world tick.
// Rows left by a run with the buyer on are finished the next time the buyer is on (or as soon as it is enabled).
bool JournalReady(State& state, std::uint64_t nowMs)
{
    if (state.journalReady)
        return true;
    if (!state.journalGate.Due(sPlayerbotAIConfig.ahBotBuyerEnabled, nowMs))
        return false;
    return EnsureBuyoutJournal(state);
}

// What the journal stores about one buyout: every field a payout mail needs, so a mail a split rolled back can be
// rebuilt exactly from it. A refund is only recorded when one is owed and its receiver exists: a bidder without a
// character cache entry can never be paid, and waiting for that mail would never finish. (The core AHBot's own
// character list cannot apply here: this module refuses to run beside the core AHBot.)
TbCharStore::BuyoutRecord MakeBuyoutRecord(std::uint32_t houseId, std::uint32_t auctionId,
    AuctionPosting const& posting, ObjectGuid const& buyer, std::uint64_t total)
{
    TbCharStore::BuyoutRecord record;
    record.auctionId = auctionId;
    record.houseId = houseId;
    record.kind = TbCharStore::JournalKind::Buyout;
    record.sellerGuid = posting.Owner.GetCounter();
    record.buyerGuid = buyer.GetCounter();
    record.total = total;
    record.buyoutPrice = posting.BuyoutOrUnitPrice;
    record.deposit = posting.Deposit;
    if (!posting.Items.empty())
    {
        Item* item = posting.Items[0];
        record.itemEntry = item->GetEntry();
        record.petSpecies = static_cast<std::uint32_t>(item->GetModifier(ITEM_MODIFIER_BATTLE_PET_SPECIES_ID));
        record.context = static_cast<std::uint8_t>(item->GetContext());
        for (std::int32_t id : item->GetBonusListIDs())
            record.bonusIds.push_back(id);
    }
    record.itemCount = posting.GetTotalItemCount();
    for (Item* item : posting.Items)
        record.itemGuids.push_back(item->GetGUID().GetCounter());
    if (!posting.Bidder.IsEmpty() && !Seller::Instance().IsSeller(posting.Bidder) &&
        sCharacterCache->HasCharacterCacheEntry(posting.Bidder))
    {
        record.bidderGuid = posting.Bidder.GetCounter();
        record.refund = posting.BidAmount;
    }
    return record;
}

// What the journal stores about one bid: the item data the refund mail's subject is built from, the outbid bidder
// and his money, and the new bidder and amount. The item guids stay empty: a bid removes nothing, so the recovery
// never disposes items for it. The outbid bidder is recorded even without a character cache entry; the caller only
// starts a bid whose outbid bidder can be paid.
TbCharStore::BuyoutRecord MakeBidRecord(std::uint32_t houseId, std::uint32_t auctionId,
    AuctionPosting const& posting, ObjectGuid const& buyer, std::uint32_t amount)
{
    TbCharStore::BuyoutRecord record = MakeBuyoutRecord(houseId, auctionId, posting, buyer, amount);
    record.kind = TbCharStore::JournalKind::Bid;
    record.total = amount;
    record.buyoutPrice = 0;
    record.deposit = 0;
    record.bidderGuid = posting.Bidder.GetCounter();
    record.refund = posting.BidAmount;
    record.itemGuids.clear();
    return record;
}

std::string SoldMailSubject(TbCharStore::BuyoutRecord const& record)
{
    return AuctionHouseMgr::BuildAuctionMailSubject(record.itemEntry, AuctionMailType::Sold, record.auctionId,
        record.itemCount, record.petSpecies, static_cast<ItemContext>(record.context), record.bonusIds);
}

std::string RefundMailSubject(TbCharStore::BuyoutRecord const& record)
{
    return AuctionHouseMgr::BuildAuctionMailSubject(record.itemEntry, AuctionMailType::Outbid, record.auctionId,
        record.itemCount, record.petSpecies, static_cast<ItemContext>(record.context), record.bonusIds);
}

// One payout mail, written from its journal row. This is the mail the settlement transaction writes, with the
// core's own subject and body builders; sending it again repairs a split that committed the auction delete alone.
// The mail statements are prepared for the asynchronous connection only, so the commit is queued there; the returned
// future keeps every evidence read off the database until it has answered (PayoutsInFlight), so a read-back cannot
// miss a mail that is still on its way and send the same payout twice. The receiver is offline (the buyout rule), so
// nothing reaches a live mailbox before the commit.
std::future<bool> SendSoldMail(TbCharStore::BuyoutRecord const& record)
{
    AuctionHouseObject* house = HouseById(record.houseId);
    if (!house || record.sellerGuid == 0)
        return {};
    if (!sCharacterCache->HasCharacterCacheEntry(ObjectGuid::Create<HighGuid::Player>(record.sellerGuid)))
        return {};
    std::uint64_t const cut = house->CalculateAuctionHouseCut(record.total);
    std::uint64_t const profit = record.total + record.deposit - cut;
    CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
    MailDraft(SoldMailSubject(record), AuctionHouseMgr::BuildAuctionSoldMailBody(
            ObjectGuid::Create<HighGuid::Player>(record.buyerGuid), record.total, record.buyoutPrice,
            record.deposit, cut))
        .AddMoney(profit)
        .SendMailTo(trans, MailReceiver(nullptr, record.sellerGuid), MailSender(house),
            MAIL_CHECK_MASK_COPIED | MAIL_CHECK_MASK_AUCTION, sWorld->getIntConfig(CONFIG_MAIL_DELIVERY_DELAY));
    TransactionCallback commit = CharacterDatabase.AsyncCommitTransaction(trans);
    return std::move(commit.m_future);
}

// The outbid bidder's refund, written into a transaction with the sold mail's delivery delay: a mail the receiver
// can claim at once could be gone by the time the settlement reads its proof back, and a read that finds no mail
// would send the refund a second time. The core's own outbid mail has no delay, so the settlement writes this one.
void QueueRefundMail(AuctionHouseObject* house, TbCharStore::BuyoutRecord const& record,
    CharacterDatabaseTransaction trans)
{
    MailDraft(RefundMailSubject(record), "")
        .AddMoney(record.refund)
        .SendMailTo(trans, MailReceiver(nullptr, record.bidderGuid), MailSender(house),
            MAIL_CHECK_MASK_COPIED | MAIL_CHECK_MASK_AUCTION, sWorld->getIntConfig(CONFIG_MAIL_DELIVERY_DELAY));
}

std::future<bool> SendRefundMail(TbCharStore::BuyoutRecord const& record)
{
    AuctionHouseObject* house = HouseById(record.houseId);
    if (!house || !record.RefundDue())
        return {};
    if (!sCharacterCache->HasCharacterCacheEntry(ObjectGuid::Create<HighGuid::Player>(record.bidderGuid)))
        return {};
    CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
    QueueRefundMail(house, record, trans);
    TransactionCallback commit = CharacterDatabase.AsyncCommitTransaction(trans);
    return std::move(commit.m_future);
}

// The live posting a refused bid touched, put back as it was. Only a posting that still names the bot is touched:
// a newer bid owns it then, and its own handler has already written the state this settlement must not undo.
void RestoreBid(TbCharStore::BuyoutRecord const& record, char const* reason)
{
    ObjectGuid const buyer = ObjectGuid::Create<HighGuid::Player>(record.buyerGuid);
    AuctionHouseObject* house = HouseById(record.houseId);
    AuctionPosting* posting = house ? house->GetAuction(record.auctionId) : nullptr;
    bool const restored = posting && posting->Bidder == buyer;
    if (restored)
    {
        posting->Bidder = record.bidderGuid
            ? ObjectGuid::Create<HighGuid::Player>(record.bidderGuid)
            : ObjectGuid::Empty;
        posting->BidAmount = record.refund;
        posting->BidderHistory.erase(buyer);
    }
    TbCharStore::DropBuyout(record.auctionId);
    TC_LOG_ERROR("tortoisebots",
        "TortoiseBots: AhBot bid on auction {} in house {} was not committed ({}); {}",
        record.auctionId, record.houseId, reason,
        restored ? "the listing keeps its previous bidder and nothing was paid"
                 : posting ? "another bid owns the listing and it was left as it is"
                           : "the listing is gone from the live house");
}

// The auctionhouse row a bid the refund already paid for still lacks: writing it (and the bidder-history row)
// finishes the split without paying the refund twice. A loaded posting still naming the previous bidder is moved
// to the bot first, so the live house and the row agree.
void PersistBid(State& state, TbCharStore::BuyoutRecord const& record)
{
    ObjectGuid const buyer = ObjectGuid::Create<HighGuid::Player>(record.buyerGuid);
    ObjectGuid const previous = record.bidderGuid
        ? ObjectGuid::Create<HighGuid::Player>(record.bidderGuid)
        : ObjectGuid::Empty;
    AuctionHouseObject* house = HouseById(record.houseId);
    AuctionPosting* posting = house ? house->GetAuction(record.auctionId) : nullptr;
    if (!posting)
        return;
    if (posting->Bidder == previous || posting->Bidder == buyer)
    {
        posting->Bidder = buyer;
        posting->BidAmount = record.total;
        posting->BidderHistory.insert(buyer);
    }
    CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
    TbCharStore::AppendBidRow(trans, record, posting->ServerFlags.AsUnderlyingType());
    state.payoutCommits.push_back(std::move(CharacterDatabase.AsyncCommitTransaction(trans).m_future));
}

// One read answers the whole bid: the auctionhouse row's bidder and amount and the outbid bidder's refund mail.
std::optional<TbCharStore::BidEvidence> EvidenceForBid(TbCharStore::BuyoutRecord const& record)
{
    bool const refundDue = record.RefundDue();
    return TbCharStore::BidEvidenceFor(record.auctionId, refundDue ? record.bidderGuid : 0,
        refundDue ? record.refund : 0, refundDue ? RefundMailSubject(record) : std::string());
}

// The bid evidence read plus whether the outbid bidder still exists. A deleted bidder can never be paid, so the
// bid is finished without its refund instead of waiting forever.
tbhost::ahbot::BidSettlementFacts BidFacts(TbCharStore::BuyoutRecord const& record,
    TbCharStore::BidEvidence const& evidence)
{
    tbhost::ahbot::BidSettlementFacts facts;
    facts.auctionListed = evidence.auctionListed;
    facts.rowBidderIsBuyer = evidence.rowBidder == record.buyerGuid;
    facts.rowAmountIsBid = evidence.rowAmount == record.total;
    facts.rowBidderIsPrevious = evidence.rowBidder == record.bidderGuid;
    facts.refundDue = record.RefundDue();
    facts.refundMail = evidence.refundMail;
    facts.refundPayable = record.bidderGuid != 0 &&
        sCharacterCache->HasCharacterCacheEntry(ObjectGuid::Create<HighGuid::Player>(record.bidderGuid));
    return facts;
}

// The outbid bidder's mail sent again outside the settlement's first transaction. The attempts are counted so a
// database that keeps refusing the write logs rather than floods.
void SendBidRefundAgain(State& state, PendingSettlement& settlement, std::uint64_t nowMs)
{
    ++settlement.payoutAttempts;
    if (settlement.payoutAttempts == 1 || settlement.payoutAttempts % kSettlementLogEveryFailures == 0)
        TC_LOG_INFO("tortoisebots",
            "TortoiseBots: AhBot bid on auction {} in house {}: the outbid bidder's {} copper refund is missing and is sent again (attempt {})",
            settlement.record.auctionId, settlement.record.houseId, settlement.record.refund,
            settlement.payoutAttempts);
    state.payoutCommits.push_back(SendRefundMail(settlement.record));
    settlement.retryAtMs = nowMs + kPayoutRetryMs;
}

// One read answers the whole settlement: the auction row and both payout mails. The mails carry the auction id in
// the subject the core builds, so a match belongs to this sale and to no other.
std::optional<TbCharStore::BuyoutEvidence> EvidenceFor(TbCharStore::BuyoutRecord const& record)
{
    bool const refundDue = record.RefundDue();
    return TbCharStore::BuyoutEvidenceFor(record.auctionId, record.sellerGuid, SoldMailSubject(record),
        refundDue ? record.bidderGuid : 0, refundDue ? RefundMailSubject(record) : std::string());
}

// The evidence read plus whether each receiver still exists. A mail to a deleted character can never be written,
// so the sale is finished without it instead of waiting forever: that under-pays a character that no longer
// exists, never pays a live one twice.
tbhost::ahbot::SettlementFacts PayoutFacts(TbCharStore::BuyoutRecord const& record,
    TbCharStore::BuyoutEvidence const& evidence)
{
    tbhost::ahbot::SettlementFacts facts;
    facts.auctionListed = evidence.auctionListed;
    facts.soldMail = evidence.soldMail;
    facts.refundDue = record.RefundDue();
    facts.refundMail = evidence.refundMail;
    facts.soldPayable = record.sellerGuid != 0 &&
        sCharacterCache->HasCharacterCacheEntry(ObjectGuid::Create<HighGuid::Player>(record.sellerGuid));
    facts.refundPayable = record.bidderGuid != 0 &&
        sCharacterCache->HasCharacterCacheEntry(ObjectGuid::Create<HighGuid::Player>(record.bidderGuid));
    return facts;
}

// The payouts a finished sale leaves unpaid because the receiver no longer exists. Said once, when the sale is
// finished, so the operator can see the gold nobody could receive.
void LogUnpayablePayouts(TbCharStore::BuyoutRecord const& record, tbhost::ahbot::SettlementFacts const& facts)
{
    if (!facts.soldMail && !facts.soldPayable)
        TC_LOG_ERROR("tortoisebots",
            "TortoiseBots: AhBot buyout of auction {} in house {}: the seller character {} no longer exists, so its sold mail cannot be paid; the sale is finished without it",
            record.auctionId, record.houseId, record.sellerGuid);
    if (facts.refundDue && !facts.refundMail && !facts.refundPayable)
        TC_LOG_ERROR("tortoisebots",
            "TortoiseBots: AhBot buyout of auction {} in house {}: the outbid bidder character {} no longer exists, so its {} copper refund cannot be paid; the sale is finished without it",
            record.auctionId, record.houseId, record.bidderGuid, record.refund);
}

// The item rows of a sale whose in-memory settlement a restart lost: the guids come from the journal, and the
// core's own delete removes each item's rows. Safe to repeat (a second delete finds nothing). The item statements
// exist on the asynchronous connection only (CONNECTION_ASYNC), so the commit is queued there; a direct commit
// would run them on the synchronous connection and abort the world. `dropJournal` appends the journal row's own
// delete to the same transaction, so the row leaves the journal together with its items.
void DisposeJournalItems(TbCharStore::BuyoutRecord const& record, bool dropJournal)
{
    if (record.itemGuids.empty() && !dropJournal)
        return;
    CharacterDatabaseTransaction cleanup = CharacterDatabase.BeginTransaction();
    for (std::uint64_t guid : record.itemGuids)
        Item::DeleteFromDB(cleanup, guid);
    if (dropJournal)
    {
        std::string const sql = "DELETE FROM `tortoise_bots_ahbot_buyout` WHERE `auction_id` = " + std::to_string(record.auctionId);
        cleanup->Append(sql.c_str());
    }
    CharacterDatabase.CommitTransaction(cleanup);
}

// One bid the rule asked for: journal it, then write the outbid bidder's refund and the auctionhouse row in one
// transaction. The outbid bidder and the poster are offline (IsMarketListing), so nothing reaches a live mailbox
// before the commit. The refund is written in the settlement (not by the core's own outbid call) so it carries the
// delivery delay and its mail row can be read back as proof. The posting is updated in memory only after the
// transaction is queued; the evidence read decides, on a split, whether it goes back or the row is written.
bool StartBid(State& state, AuctionHouseObject* house, std::uint32_t houseId, std::uint32_t auctionId,
    AuctionPosting* posting, ObjectGuid const& buyer, std::uint32_t amount)
{
    if (!tbhost::ahbot::BidStateBiddable(posting->BidAmount, posting->MinBid, !posting->Bidder.IsEmpty()))
        return true;
    // A bidder without a character cache entry can never be paid: the listing waits instead of losing a refund.
    if (!posting->Bidder.IsEmpty() && !sCharacterCache->HasCharacterCacheEntry(posting->Bidder))
        return true;
    if (posting->Bidder == buyer)
        return true;

    TbCharStore::BuyoutRecord const record = MakeBidRecord(houseId, auctionId, *posting, buyer, amount);
    if (!TbCharStore::RecordBuyout(record))
    {
        TC_LOG_ERROR("tortoisebots",
            "TortoiseBots: AhBot bid on auction {} in house {} was not started: its journal row could not be written",
            auctionId, houseId);
        return false;
    }

    CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
    if (record.RefundDue())
        QueueRefundMail(house, record, trans);
    TbCharStore::AppendBidRow(trans, record, posting->ServerFlags.AsUnderlyingType());

    posting->Bidder = buyer;
    posting->BidAmount = amount;
    posting->BidderHistory.insert(buyer);
    // The core's own place-bid handler tells a connected owner at once; the bid writes him no mail, so this is safe
    // before the commit.
    if (Player* owner = ObjectAccessor::FindConnectedPlayer(posting->Owner))
        owner->GetSession()->SendAuctionOwnerBidNotification(posting);

    PendingSettlement settlement;
    settlement.record = record;
    settlement.commit = CharacterDatabase.AsyncCommitTransaction(trans).m_future;
    state.settlements.push_back(std::move(settlement));
    return true;
}

// One candidate from the current house's queue: re-check it on the live posting, price it with the TB rule and act
// on the verdict - buy out (remove the listing) or, with bidding on, place a bid. The buyout transaction is the
// whole settlement - the outbid bidder's refund, the poster's sold mail and, last, the auction delete - and its
// poster and bidder are offline, so nothing it writes can be claimed before the database has it. A bid writes only
// the outbid bidder's refund, so only he must be offline; an online poster is notified and may stay online.
bool StepBuyOne(State& state)
{
    if (!state.buyoutsRecovered)
        return false;  // a journal row may still describe a buyout of this run: nothing new starts until it is finished
    if (state.buyBlocked)
        return false;  // a settlement the database has not answered for: buy nothing until it is resolved
    while (!state.pendingBuy.empty() &&
           (state.pendingBuy.front().remaining == 0 || state.pendingBuy.front().candidateIds.empty()))
        state.pendingBuy.pop_front();
    if (state.pendingBuy.empty())
        return false;
    if (state.settlements.size() >= kMaxPendingSettlements)
        return false;  // let the database worker answer before queueing more removals

    PendingBuy& job = state.pendingBuy.front();
    std::uint32_t const houseId = job.houseId;
    std::uint32_t const pick = urand(0, static_cast<std::uint32_t>(job.candidateIds.size() - 1));
    std::uint32_t const auctionId = job.candidateIds[pick];
    job.candidateIds[pick] = job.candidateIds.back();
    job.candidateIds.pop_back();
    --job.remaining;
    if (job.remaining == 0 || job.candidateIds.empty())
        state.pendingBuy.pop_front();

    AuctionHouseObject* house = HouseById(houseId);
    if (!house)
        return true;

    AuctionPosting* posting = house->GetAuction(auctionId);
    if (!posting || posting->Items.empty())
        return true;

    bool const bidAgainstPlayers = sPlayerbotAIConfig.ahBotBuyerBidAgainstPlayers;
    SystemTimePoint const now = GameTime::GetSystemTime();
    BuyCandidateFacts const facts = CandidateFactsFor(state, *posting, now, bidAgainstPlayers);
    if (!IsBuyerCandidate(facts, sPlayerbotAIConfig.ahBotBuyerIncludeBotListings,
            sPlayerbotAIConfig.ahBotBuyerMinListingAgeSeconds, bidAgainstPlayers))
        return true;

    ItemTemplate const* proto = posting->Items[0]->GetTemplate();
    if (!proto)
        return true;

    std::uint32_t const count = posting->GetTotalItemCount();
    bool overflow = false;
    std::uint64_t const total = BuyoutTotal(posting->IsCommodity(), posting->BuyoutOrUnitPrice, count, overflow);

    std::uint64_t const fairPerUnit = Pricing::Instance().BuyerFairValuePerUnit(proto);
    std::uint32_t vendorSellPrice = 0;
    if (sPlayerbotAIConfig.ahBotBuyerPreventOverpayingForVendorItems &&
        ItemPool::Instance().IsVendorItem(proto->GetId()) && proto->GetClass() != ITEM_CLASS_TRADE_GOODS)
        vendorSellPrice = VendorStackValue(proto->GetSellPrice(), count);

    ai::AhBotBuyEval const eval = ai::EvaluateAhBotBuyerCandidate(
        ClampBuyerCopper(total), ClampBuyerCopper(posting->BidAmount), ClampBuyerCopper(posting->MinBid),
        ClampBuyerCopper(posting->CalculateMinIncrement()), fairPerUnit, count, vendorSellPrice,
        sPlayerbotAIConfig.ahBotBuyerAlwaysBidMaxCalculatedPrice,
        sPlayerbotAIConfig.ahBotBuyerPreventOverpayingForVendorItems);

    tbhost::ahbot::BuyerAct const act = tbhost::ahbot::BuyerActFor(eval, bidAgainstPlayers);
    if (act == tbhost::ahbot::BuyerAct::None)
    {
        if (tbhost::ahbot::BidRefusedByConfig(eval, bidAgainstPlayers))
            ++state.skippedBid;  // the configuration excludes it, not the price
        else
            ++state.skippedPrice;
        return true;
    }
    if (act == tbhost::ahbot::BuyerAct::Buyout && (overflow || !BuyerAmountFits(total)))
    {
        ++state.skippedPrice;
        return true;
    }
    // A bid may target a poster who is still online (it writes him no mail and notifies him at once); a buyout
    // writes his sold mail inside the transaction, so it waits for him to log off.
    if (act == tbhost::ahbot::BuyerAct::Buyout && facts.ownerConnected)
        return true;

    ObjectGuid const buyer = Seller::Instance().PickGuid(houseId);
    if (buyer.IsEmpty() || buyer == posting->Owner)
        return true;
    // No mailbox to pay the seller: the sale could never be finished, so the listing is left alone.
    if (!sCharacterCache->HasCharacterCacheEntry(posting->Owner))
        return true;
    if (!EnsureBuyoutJournal(state))
        return false;  // no durable settlement possible: nothing is bought or bid on until the journal is usable

    if (act == tbhost::ahbot::BuyerAct::Bid)
        return StartBid(state, house, houseId, auctionId, posting, buyer, eval.amount);

    TbCharStore::BuyoutRecord const record = MakeBuyoutRecord(houseId, auctionId, *posting, buyer, total);
    if (!TbCharStore::RecordBuyout(record))
    {
        TC_LOG_ERROR("tortoisebots",
            "TortoiseBots: AhBot buyout of auction {} in house {} was not started: its journal row could not be written",
            auctionId, houseId);
        return false;
    }

    // The buyout is written the way the core's own is (AuctionBotBuyer::BuyEntry, HandleAuctionPlaceBid): the
    // outbid bidder's refund, the poster's sold mail and the removal in ONE transaction, so the characters database
    // has the whole sale or none of it (the refund mail is the buyer's own, to carry the delivery delay). The
    // removal is appended LAST: the pinned core retries a statement on a new autocommit connection after a lost
    // connection, so one statement can commit alone while the ones around it roll back or fail. A mail can
    // therefore land while the delete does not; the evidence read finishes that sale instead of undoing it (a
    // restore would pay the same sale twice). The journal row plus the payout mails decide the other way round: a
    // gone row with a missing mail is repaired, not counted. The bought items are deleted only after the sale is
    // confirmed: Item::SaveToDB with ITEM_REMOVED destroys the Item (delete this), so it cannot run while the
    // listing might still be put back.
    CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();

    // The refund reads the listing's own bidder and bid; the sold mail names the buyer and the price it paid. The
    // posting itself is not changed, so the extracted node keeps the listing exactly as it was for a restore. The
    // refund mail is written here rather than by the core's own outbid call so it carries the delivery delay: its
    // mail row is the proof the refund landed, and a mail claimable at once could be gone before that proof is read.
    if (record.RefundDue())
        QueueRefundMail(house, record, trans);
    AuctionPosting settled = *posting;
    settled.Bidder = buyer;
    settled.BidAmount = total;
    house->SendAuctionSold(&settled, nullptr, trans);

    // Last statement of the transaction: the auction delete. Nothing may be appended to trans after it.
    std::map<std::uint32_t, AuctionPosting>::node_type removedNode = house->RemoveAuction(trans, posting);

    PendingSettlement settlement;
    settlement.record = record;
    settlement.node = std::move(removedNode);
    settlement.commit = CharacterDatabase.AsyncCommitTransaction(trans).m_future;
    state.settlements.push_back(std::move(settlement));
    return true;
}

// A settlement that will never be restored gives up its Item objects. RemoveAuction already untracked them and
// nothing else owns them, while their rows stay as the database has them (the settlement may or may not have
// landed): deleting the rows could leave a live auction row with no items, so only the objects go.
void DropSettlementObjects(PendingSettlement& settlement)
{
    for (Item* item : settlement.node.mapped().Items)
        delete item;
    settlement.node.mapped().Items.clear();
}

// A settlement the database rejected puts its listing back untouched: its auction row never went, its items were
// never deleted (they are deleted only after a confirmed sale), and the extracted node returns to the house with a
// null transaction. Nobody was paid: both parties were offline, so the mails only existed inside the transaction
// that rolled back.
void RestoreSettlement(PendingSettlement& settlement, char const* reason)
{
    AuctionHouseObject* house = HouseById(settlement.record.houseId);
    if (!house)
    {
        TC_LOG_ERROR("tortoisebots",
            "TortoiseBots: AhBot buyout of auction {} was not committed ({}); its house {} is gone, so it stays out of the world",
            settlement.record.auctionId, reason, settlement.record.houseId);
        DropSettlementObjects(settlement);
        TbCharStore::DropBuyout(settlement.record.auctionId);
        return;
    }
    house->AddAuction(CharacterDatabaseTransaction(), std::move(settlement.node.mapped()));
    TbCharStore::DropBuyout(settlement.record.auctionId);
    TC_LOG_ERROR("tortoisebots",
        "TortoiseBots: AhBot buyout of auction {} in house {} was not committed ({}); the listing was restored and nothing was paid",
        settlement.record.auctionId, settlement.record.houseId, reason);
}

// The bought items leave the world through the core's item lifecycle, and only once the sale is durable: SaveToDB
// with ITEM_REMOVED deletes the Item object itself, so it cannot run while the listing may still come back. The row
// deletes are one transaction of their own; a cleanup that fails leaves item rows no auction names (the auction row
// is already gone), never a second payout.
void DisposeBoughtItems(PendingSettlement& settlement)
{
    std::vector<Item*> const items = settlement.node.mapped().Items;  // the objects die in SaveToDB
    if (items.empty())
        return;
    CharacterDatabaseTransaction cleanup = CharacterDatabase.BeginTransaction();
    for (Item* item : items)
    {
        item->FSetState(ITEM_REMOVED);
        item->SaveToDB(cleanup);  // ITEM_REMOVED: SaveToDB deletes the item itself
    }
    CharacterDatabase.CommitTransaction(cleanup);
}

// A settlement whose read-back failed. One still waiting for its first check does not stop the buyer: the next
// tick checks it.
bool AnyUnconfirmedSettlement(State const& state)
{
    for (PendingSettlement const& settlement : state.settlements)
        if (settlement.phase == PendingSettlement::Phase::Verifying && settlement.readFailures > 0)
            return true;
    return false;
}

// A read that did not answer: the settlement keeps its place and is asked again, and the buyer takes no new
// listing until it is resolved (AnyUnconfirmedSettlement). Logged on the first failure and every 20th.
void HoldUnreadSettlement(PendingSettlement& settlement, std::uint64_t nowMs)
{
    ++settlement.readFailures;
    settlement.retryAtMs = nowMs + kSettlementRetryMs;
    if (settlement.readFailures == 1 || settlement.readFailures % kSettlementLogEveryFailures == 0)
        TC_LOG_ERROR("tortoisebots",
            "TortoiseBots: AhBot {} of auction {} in house {} could not be checked in the characters database ({} attempt(s)); the settlement is held, no further listing starts, and it is checked again until the database answers",
            settlement.record.kind == TbCharStore::JournalKind::Bid ? "bid" : "buyout",
            settlement.record.auctionId, settlement.record.houseId, settlement.readFailures);
}

// One payout the evidence read says is missing, written again in its own committed statement; the next evidence
// read decides whether it landed, and does not start until the queued mail commit has answered (PayoutsInFlight).
// The attempts are counted so a database that keeps refusing the write logs rather than floods.
void SendMissingPayout(State& state, PendingSettlement& settlement, tbhost::ahbot::PayoutAction payout, std::uint64_t nowMs)
{
    ++settlement.payoutAttempts;
    if (settlement.payoutAttempts == 1 || settlement.payoutAttempts % kSettlementLogEveryFailures == 0)
        TC_LOG_INFO("tortoisebots",
            "TortoiseBots: AhBot buyout of auction {} in house {}: the {} is missing and is sent again (attempt {})",
            settlement.record.auctionId, settlement.record.houseId,
            payout == tbhost::ahbot::PayoutAction::SendSold ? "seller's sold mail" : "outbid bidder's refund",
            settlement.payoutAttempts);
    if (payout == tbhost::ahbot::PayoutAction::SendSold)
        state.payoutCommits.push_back(SendSoldMail(settlement.record));
    else
        state.payoutCommits.push_back(SendRefundMail(settlement.record));
    settlement.retryAtMs = nowMs + kPayoutRetryMs;
}

// The held settlements, one budgeted step each: the commit answer, then one evidence read (the auction row and
// both payout mails) and what that read says to do. Restore only when the row is there and no payout mail is:
// the delete is the transaction's last statement, so then nothing was paid. Otherwise the sale is finished - the
// row is deleted, the missing payout sent - and a sale is counted, its items deleted and its journal row dropped
// only when the auction row is gone and every payout it owes is durable.
//
// A true future only says every statement ran - the core's transaction API does not report its COMMIT - and a
// split can commit the delete alone, so neither answer proves a payout; reading the mails does. The reads run in
// the slice under its tick budget, so a slow characters database cannot hold the world thread past it; a
// settlement that cannot be checked this tick keeps its place for the next one.
void ProcessSettlements(State& state, std::chrono::steady_clock::time_point const& started, std::uint64_t budgetUs)
{
    // A payout mail sent again is still queued on the asynchronous connection: an evidence read now could miss it
    // and send it a second time. Everything waits for the commit answer, which arrives on the next tick.
    if (PayoutsInFlight(state))
        return;

    std::uint64_t const nowMs = NowMs();

    std::vector<tbhost::ahbot::SettlementSlot> slots;
    slots.reserve(state.settlements.size());
    for (PendingSettlement const& settlement : state.settlements)
    {
        bool const commitReady = settlement.phase == PendingSettlement::Phase::Verifying ||
            settlement.commit.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
        slots.push_back({ commitReady, nowMs >= settlement.retryAtMs });
    }
    std::vector<bool> const readPlan = tbhost::ahbot::SettlementReadPlan(slots, kSettlementChecksPerTick);

    std::deque<PendingSettlement> held;
    std::uint32_t reads = 0;
    for (std::size_t i = 0; i < state.settlements.size(); ++i)
    {
        PendingSettlement settlement = std::move(state.settlements[i]);
        bool resolved = false;
        if (settlement.phase == PendingSettlement::Phase::Waiting)
        {
            if (!slots[i].commitReady)
            {
                held.push_back(std::move(settlement));
                continue;  // its answer is still with the database worker; the queue behind it does not wait
            }
            // The answer is not trusted in either direction: false normally means the transaction rolled back,
            // but a split followed by a hard error can leave part of its tail committed, so the evidence decides.
            if (!settlement.commit.get())
                TC_LOG_ERROR("tortoisebots",
                    "TortoiseBots: AhBot {} of auction {} in house {} was answered as failed; the characters database decides what landed",
                    settlement.record.kind == TbCharStore::JournalKind::Bid ? "bid" : "buyout",
                    settlement.record.auctionId, settlement.record.houseId);
            settlement.phase = PendingSettlement::Phase::Verifying;
        }

        if (!resolved)
        {
            if (!readPlan[i] || reads >= kSettlementChecksPerTick || SliceSpent(started, budgetUs))
            {
                held.push_back(std::move(settlement));  // keep the place and ask on the next tick
                continue;
            }
            ++reads;

            if (settlement.record.kind == TbCharStore::JournalKind::Bid)
            {
                std::optional<TbCharStore::BidEvidence> const evidence = EvidenceForBid(settlement.record);
                if (!evidence)
                {
                    HoldUnreadSettlement(settlement, nowMs);
                    held.push_back(std::move(settlement));
                    continue;
                }

                tbhost::ahbot::BidSettlementFacts const facts = BidFacts(settlement.record, *evidence);
                tbhost::ahbot::BidSettlementStep const step = tbhost::ahbot::PlanBidSettlement(facts);
                if (step.restore)
                {
                    // The row still names the previous bidder and no refund mail is there: nothing was paid, so
                    // the posting goes back untouched.
                    RestoreBid(settlement.record, "the commit did not reach the database");
                    resolved = true;
                }
                else if (step.applyBid)
                {
                    // The refund committed and the row did not: finish the split by writing the bid, never by
                    // paying the refund a second time.
                    PersistBid(state, settlement.record);
                    settlement.retryAtMs = nowMs + kPayoutRetryMs;
                }
                else if (step.sendRefund)
                {
                    SendBidRefundAgain(state, settlement, nowMs);
                }
                else if (step.finish)
                {
                    if (facts.refundDue && !facts.refundMail && !facts.refundPayable)
                        TC_LOG_ERROR("tortoisebots",
                            "TortoiseBots: AhBot bid on auction {} in house {}: the outbid bidder character {} no longer exists, so its {} copper refund cannot be paid; the bid is finished without it",
                            settlement.record.auctionId, settlement.record.houseId, settlement.record.bidderGuid,
                            settlement.record.refund);
                    TbCharStore::DropBuyout(settlement.record.auctionId);
                    ++state.bids;
                    resolved = true;
                }

                if (!resolved)
                    held.push_back(std::move(settlement));
                continue;
            }

            std::optional<TbCharStore::BuyoutEvidence> const evidence = EvidenceFor(settlement.record);
            if (!evidence)
            {
                HoldUnreadSettlement(settlement, nowMs);
                held.push_back(std::move(settlement));
                continue;
            }

            tbhost::ahbot::SettlementFacts const facts = PayoutFacts(settlement.record, *evidence);
            tbhost::ahbot::SettlementStep const step = tbhost::ahbot::PlanSettlement(facts);
            if (step.restore)
            {
                // The row is there and no payout mail is: the delete is the transaction's last statement, so
                // nothing was paid and the listing goes back untouched.
                RestoreSettlement(settlement, "the commit did not reach the database");
                resolved = true;
            }
            else if (step.deleteRow)
            {
                // A split committed a payout but not the delete. Undoing that sale would pay the same sale twice,
                // so it is finished instead: the row goes and the missing payout is sent; the next read proves it.
                TbCharStore::DeleteAuctionRow(settlement.record.auctionId);
                if (step.payout != tbhost::ahbot::PayoutAction::Done)
                    SendMissingPayout(state, settlement, step.payout, nowMs);
                settlement.retryAtMs = nowMs + kPayoutRetryMs;
            }
            else if (step.payout != tbhost::ahbot::PayoutAction::Done)
            {
                SendMissingPayout(state, settlement, step.payout, nowMs);
            }
            else if (step.finish)
            {
                LogUnpayablePayouts(settlement.record, facts);
                DisposeBoughtItems(settlement);
                TbCharStore::DropBuyout(settlement.record.auctionId);
                ++state.bought;
                state.copperSpent += settlement.record.total;
                resolved = true;
            }
        }

        if (!resolved)
            held.push_back(std::move(settlement));
    }
    state.settlements = std::move(held);
    state.buyBlocked = AnyUnconfirmedSettlement(state);
}

// The loaded listing of a journal row whose sale already paid something: a split committed a payout and left the
// delete behind. Undoing that sale would pay the same sale twice, so it is finished instead - the listing leaves
// the house through the core's own removal and item lifecycle, and the missing payout is sent by the caller.
void FinishListedJournalSale(TbCharStore::BuyoutRecord const& record)
{
    AuctionHouseObject* house = HouseById(record.houseId);
    AuctionPosting* auction = house ? house->GetAuction(record.auctionId) : nullptr;
    if (auction)
    {
        CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
        std::map<std::uint32_t, AuctionPosting>::node_type removed = house->RemoveAuction(trans, auction);
        for (Item* item : removed.mapped().Items)
        {
            item->FSetState(ITEM_REMOVED);
            item->SaveToDB(trans);  // ITEM_REMOVED: SaveToDB deletes the item itself
        }
        CharacterDatabase.CommitTransaction(trans);
        return;
    }
    // The house does not hold the listing: its rows go by id, and a repeated delete finds nothing. The journal row
    // stays until the missing payout is durable.
    TbCharStore::DeleteAuctionRow(record.auctionId);
    DisposeJournalItems(record, false);
}

// The journal rows a previous run left behind, finished from the database - buyouts and bids alike. The pass reads
// one window of the ordered rows starting after the row the previous pass ended on, so a row that must wait for a
// payout or a database answer cannot keep the rows behind it from ever being read. A listed buyout row with no
// payout mail was never bought (the delete is the transaction's last statement), so it is dropped and the loaded
// listing stays for sale; once a mail is there the sale is finished instead (see PlanSettlement). A bid row
// follows PlanBidSettlement the same way, writing the row a paid refund already bought instead of paying it again.
// A payout whose receiver no longer exists is left unpaid and the settlement finished, so the pass can always end.
void RecoverBuyouts(State& state)
{
    // A payout this pass re-sent is still queued: its mail would read as missing and be sent again. The pass
    // resumes on the next tick, after the commit has answered.
    if (PayoutsInFlight(state))
        return;

    std::optional<std::vector<TbCharStore::BuyoutRecord>> const rows = TbCharStore::LoadBuyouts();
    if (!rows)
        return;  // the database did not answer: ask again on the next update
    if (rows->empty())
    {
        // The journal is empty, so every row an earlier run left is finished. Reading it again before the buy
        // cycle starts matters: a delete the database refused silently leaves its row, and the next pass must
        // find it rather than declare the recovery over.
        state.buyoutsRecovered = true;
        return;
    }

    std::vector<std::uint32_t> ids;
    ids.reserve(rows->size());
    for (TbCharStore::BuyoutRecord const& record : *rows)
        ids.push_back(record.auctionId);
    std::vector<std::size_t> const order =
        tbhost::ahbot::RecoveryPass(ids, state.recoveryCursor, kJournalRecoveryPerTick);

    for (std::size_t index : order)
    {
        TbCharStore::BuyoutRecord const& record = (*rows)[index];
        state.recoveryCursor = record.auctionId;
        if (record.kind == TbCharStore::JournalKind::Bid)
        {
            std::optional<TbCharStore::BidEvidence> const evidence = EvidenceForBid(record);
            if (!evidence)
                continue;  // the next pass asks again
            tbhost::ahbot::BidSettlementFacts const facts = BidFacts(record, *evidence);
            tbhost::ahbot::BidSettlementStep const step = tbhost::ahbot::PlanBidSettlement(facts);
            if (step.restore)
            {
                // Nothing was paid: the loaded posting already carries the row's previous bidder.
                TbCharStore::DropBuyout(record.auctionId);
            }
            else if (step.applyBid)
            {
                // The refund committed and the row did not: finish the split by writing the bid to the database and
                // the loaded posting, never by paying the refund again. The queued commit gates the next read.
                PersistBid(state, record);
            }
            else if (step.sendRefund)
            {
                state.payoutCommits.push_back(SendRefundMail(record));
            }
            else if (step.finish)
            {
                if (facts.refundDue && !facts.refundMail && !facts.refundPayable)
                    TC_LOG_ERROR("tortoisebots",
                        "TortoiseBots: AhBot bid on auction {} in house {}: the outbid bidder character {} no longer exists, so its {} copper refund cannot be paid; the bid is finished without it",
                        record.auctionId, record.houseId, record.bidderGuid, record.refund);
                TbCharStore::DropBuyout(record.auctionId);
                ++state.bids;
                TC_LOG_INFO("tortoisebots",
                    "TortoiseBots: AhBot bid on auction {} in house {} was finished at startup: {} copper bid by {}",
                    record.auctionId, record.houseId, record.total, record.buyerGuid);
            }
            continue;
        }

        std::optional<TbCharStore::BuyoutEvidence> const evidence = EvidenceFor(record);
        if (!evidence)
            continue;  // the next pass asks again
        tbhost::ahbot::SettlementFacts const facts = PayoutFacts(record, *evidence);
        tbhost::ahbot::SettlementStep const step = tbhost::ahbot::PlanSettlement(facts);
        if (step.restore)
        {
            TbCharStore::DropBuyout(record.auctionId);  // nothing was paid: the loaded listing stays for sale
            continue;
        }
        if (step.deleteRow)
            FinishListedJournalSale(record);
        if (step.payout != tbhost::ahbot::PayoutAction::Done)
        {
            if (step.payout == tbhost::ahbot::PayoutAction::SendSold)
                state.payoutCommits.push_back(SendSoldMail(record));
            else
                state.payoutCommits.push_back(SendRefundMail(record));
            continue;  // the next pass checks the mail landed, once the commit has answered
        }
        if (step.deleteRow)
            continue;  // the sale was just completed: the next pass proves the row is gone
        LogUnpayablePayouts(record, facts);
        DisposeJournalItems(record, true);
        TC_LOG_INFO("tortoisebots",
            "TortoiseBots: AhBot buyout of auction {} in house {} was finished at startup: {} copper paid, its items removed",
            record.auctionId, record.houseId, record.total);
    }
    state.recoveryRetryAtMs = NowMs() + kJournalRecoveryRetryMs;  // the next pass proves it, or reads the empty table
}

bool StepExpireRemoval(State& state, CharacterDatabaseTransaction trans)
{
    if (state.expireIds.empty())
        return false;

    std::uint32_t const auctionId = state.expireIds.front();
    state.expireIds.pop_front();

    SystemTimePoint const now = GameTime::GetSystemTime();
    for (std::uint32_t houseId : EnabledHouseIds())
    {
        AuctionHouseObject* house = HouseById(houseId);
        if (!house)
            continue;
        AuctionPosting* auction = house->GetAuction(auctionId);
        if (!auction)
            continue;
        if (!Seller::Instance().IsSeller(auction->Owner) || !auction->Bidder.IsEmpty())
            return true;
        if (auction->EndTime > now + Seconds(kEarlyExpireBufferSec))
            return true;

        std::uint32_t const itemId = auction->Items.empty() ? 0 : auction->Items[0]->GetEntry();
        std::map<std::uint32_t, AuctionPosting>::node_type removed = house->RemoveAuction(trans, auction);
        for (Item* item : removed.mapped().Items)
        {
            item->FSetState(ITEM_REMOVED);
            item->SaveToDB(trans);  // ITEM_REMOVED: SaveToDB deletes the item itself
        }
        DropFromSnapshot(state, houseId, itemId, true);
        ++state.expired;
        return true;
    }
    return true;
}

void EnqueueExpiringListings(State& state)
{
    SystemTimePoint const now = GameTime::GetSystemTime();
    for (std::uint32_t houseId : EnabledHouseIds())
    {
        AuctionHouseObject* house = HouseById(houseId);
        if (!house)
            continue;
        for (auto it = house->GetAuctionsBegin(); it != house->GetAuctionsEnd(); ++it)
        {
            AuctionPosting const& posting = it->second;
            if (!Seller::Instance().IsSeller(posting.Owner) || !posting.Bidder.IsEmpty())
                continue;
            if (posting.EndTime <= now + Seconds(kEarlyExpireBufferSec))
                state.expireIds.push_back(posting.Id);
        }
    }
}

void EnqueueSellCycle(State& state)
{
    if (!state.pendingSell.empty())
        return;
    if (!ItemPool::Instance().IsLoaded())
    {
        ItemPool::Instance().Load();
        if (!ItemPool::Instance().IsLoaded())
            return;
    }

    for (std::uint32_t houseId : EnabledHouseIds())
    {
        AuctionHouseObject* house = HouseById(houseId);
        if (!house)
            continue;
        RebuildHouseState(state, houseId, house);

        std::uint32_t minItems = 0;
        std::uint32_t maxItems = 0;
        HouseTargets(houseId, minItems, maxItems);
        std::uint32_t const toAdd = ai::ComputeAhBotSellCount(state.houses[houseId].count, minItems, maxItems,
            sPlayerbotAIConfig.ahBotItemsPerCycle);
        if (toAdd > 0)
            state.pendingSell.push_back(PendingSell{ houseId, toAdd });
    }
}

// Candidate ids only. The scan is a bounded step through the enabled houses' listing indexes: the tick budget is
// checked before every unit of work (a house's index rebuild, one listing) and the step resumes on the next tick
// where it stopped, so a large house or a slow owner lookup cannot hold the world thread for a scan. Each cycle
// examines at most kBuyerScanCap entries per house and stops at the first listing it did not examine once it has
// the candidates it may act on, so a later affordable listing is reached by the next cycle instead of waiting for
// a sweep to wrap. A house's index starts at a rotating position, so the listings after it are reached first; the
// sweep wraps once, so every listing is examined before the index is read again. Owner verdicts are memoised per
// account for the cycle, and a failed lookup is not repeated for a while.
void EnqueueBuyCycle(State& state, std::chrono::steady_clock::time_point const& started)
{
    std::uint64_t const budgetUs = sPlayerbotAIConfig.ahBotTickBudgetUs;

    if (!state.buyCycleActive)
    {
        if (!state.buyCyclePending)
            return;
        if (!sPlayerbotAIConfig.ahBotBuyerEnabled)
        {
            state.buyCyclePending = false;
            return;
        }
        // A journal row of an earlier run may still be unfinished; its listing must be settled before a scan can
        // take another one, or the recovery would read a row of this run's in-flight buyout. The cycle stays
        // pending and starts on the first tick after recovery finished.
        if (!state.buyoutsRecovered)
            return;
        state.buyCyclePending = false;
        if (!EnsureBuyoutJournal(state))
            return;  // no durable settlement possible: nothing is scanned or bought

        ai::AhBotCycleRange const range = ai::ParseAhBotRange(
            sPlayerbotAIConfig.ahBotBuyerBuyCandidatesPerBuyCycle, 1, 1, 1000);
        std::uint32_t const target = PickCount(range, range.max > range.min ? urand(0, range.max - range.min) : 0);
        if (target == 0)
            return;

        // The vendor overpay guard reads the seller's pool; an unloaded pool would silently drop that guard.
        if (!ItemPool::Instance().IsLoaded())
        {
            ItemPool::Instance().Load();
            if (!ItemPool::Instance().IsLoaded())
                return;
        }

        state.buyTarget = target;
        state.buyHouses = EnabledHouseIds();
        state.buyHouseIndex = 0;
        state.scanKind.clear();
        for (std::uint32_t houseId : state.buyHouses)
        {
            BuyScan& scan = state.buyScan[houseId];
            scan.candidates.clear();
            scan.cursor.examined = 0;
            scan.doneThisCycle = false;
            // A house that disappears while its index is being built leaves the partial build behind; it must
            // never be walked as if it were complete, so the next cycle starts that build over.
            if (scan.indexing)
            {
                scan.indexing = false;
                scan.indexed = false;
                scan.indexResume = false;
                scan.indexAtEnd = false;
                scan.ids.clear();
            }
        }
        state.buyCycleActive = true;
    }

    SystemTimePoint const now = GameTime::GetSystemTime();
    bool const includeBotListings = sPlayerbotAIConfig.ahBotBuyerIncludeBotListings;
    bool const bidAgainstPlayers = sPlayerbotAIConfig.ahBotBuyerBidAgainstPlayers;
    std::uint32_t const minAge = sPlayerbotAIConfig.ahBotBuyerMinListingAgeSeconds;
    std::size_t const cap = std::size_t(kBuyerScanCap);

    while (state.buyCycleActive)
    {
        if (SliceSpent(started, budgetUs))
            return;  // the rest of the cycle runs on the next tick
        if (state.buyHouseIndex >= state.buyHouses.size())
        {
            state.buyCycleActive = false;
            return;
        }
        if (!state.pendingBuy.empty())
            return;  // one house's candidates are acted on before the next house is scanned

        std::uint32_t const houseId = state.buyHouses[state.buyHouseIndex];
        AuctionHouseObject* house = HouseById(houseId);
        if (!house)
        {
            ++state.buyHouseIndex;
            continue;
        }

        BuyScan& scan = state.buyScan[houseId];
        BuyScanAction const action = NextBuyScanAction(scan.indexed, scan.doneThisCycle, scan.ids.size());
        if (action == BuyScanAction::Finish)
        {
            // Before any re-index: a sweep that completed this cycle left the index stale and the house done, and
            // this house's pass is over until the next cycle.
            if (!scan.candidates.empty())
                state.pendingBuy.push_back(PendingBuy{ houseId, state.buyTarget, std::move(scan.candidates) });
            scan.candidates.clear();
            scan.doneThisCycle = false;
            ++state.buyHouseIndex;
            continue;
        }

        if (action == BuyScanAction::Index)
        {
            // One budgeted chunk of the house's ids, resumed at the node the last chunk stopped on; the loop's
            // budget check above stops the build at a tick boundary, so a house of any size is indexed over several
            // ticks and no tick walks a prefix it already copied.
            if (!scan.indexing)
            {
                scan.ids.clear();
                scan.indexResume = false;
                scan.indexAtEnd = false;
                scan.indexing = true;
            }

            auto const end = house->GetAuctionsEnd();
            auto it = end;
            bool resumed = false;
            if (scan.indexResume)
            {
                if (scan.indexAtEnd)
                {
                    it = end;
                    resumed = true;
                }
                else if (house->GetAuction(scan.indexNextKey))
                {
                    it = scan.indexIt;  // the node is still in the house, so the stored iterator is still valid
                    resumed = true;
                }
            }
            if (!resumed)
            {
                // A fresh build, or the node to resume at was removed (an invalidated iterator cannot be checked):
                // start over. Each tick still copies one bounded chunk.
                scan.ids.clear();
                it = house->GetAuctionsBegin();
            }

            std::uint32_t copied = 0;
            while (it != end)
            {
                scan.ids.push_back(it->first);
                ++it;
                if (++copied >= kBuyerIndexChunk)
                    break;
            }

            scan.indexResume = true;
            scan.indexAtEnd = it == end;
            if (!scan.indexAtEnd)
            {
                scan.indexNextKey = it->first;
                scan.indexIt = it;
                continue;  // more ids to copy: the next iteration checks the budget and resumes here
            }

            scan.indexing = false;
            scan.indexResume = false;
            scan.cursor.Begin(scan.ids.size(),
                scan.ids.empty() ? 0 : urand(0, static_cast<std::uint32_t>(scan.ids.size() - 1)));
            BuyIndexRead const indexRead = AfterIndexRead(scan.cursor);
            scan.indexed = indexRead.indexed;
            scan.doneThisCycle = indexRead.doneThisCycle;
            continue;
        }

        if (scan.candidates.size() >= state.buyTarget || scan.cursor.examined >= cap)
        {
            scan.doneThisCycle = true;  // the cursor stays on the first listing this cycle did not examine
            continue;
        }

        if (scan.ids.empty())
        {
            // An index with no id has nothing to examine and must never be indexed into.
            scan.indexed = false;
            scan.doneThisCycle = true;
            continue;
        }

        // A listing whose owner this tick could no longer classify would read as Unknown and be passed over for the
        // whole cycle: the scan waits on it for the next tick instead.
        if (state.ownerLookups >= kOwnerLookupsPerTick)
            return;

        std::uint32_t const auctionId = scan.ids[scan.cursor.Index()];
        scan.cursor.Step();
        if (scan.cursor.Complete())
        {
            scan.indexed = false;  // the sweep is over: the next cycle reads the house again, from a new position
            scan.doneThisCycle = true;
        }

        AuctionPosting* posting = house->GetAuction(auctionId);
        if (!posting)
            continue;  // removed since the index was read
        BuyCandidateFacts const facts = CandidateFactsFor(state, *posting, now, bidAgainstPlayers);
        if (IsBuyerCandidate(facts, includeBotListings, minAge, bidAgainstPlayers))
            scan.candidates.push_back(auctionId);
        else if (char const* refusal = MarketListingRefusal(facts, includeBotListings, minAge, bidAgainstPlayers))
            ++state.scanRefusals[refusal];
        else if (IsBidOnlyListing(facts, includeBotListings, minAge))
            ++state.skippedBid;  // the configuration excludes this bid-only listing, not the price
    }
}

bool RemoveRetiredListings(State& state, CharacterDatabaseTransaction trans)
{
    std::vector<std::uint32_t> const retired = Seller::Instance().TakeRetired();
    if (retired.empty())
        return false;

    bool removedAny = false;
    std::unordered_set<std::uint32_t> const wanted(retired.begin(), retired.end());
    for (std::uint32_t houseId : EnabledHouseIds())
    {
        AuctionHouseObject* house = HouseById(houseId);
        if (!house)
            continue;
        std::vector<AuctionPosting*> doomed;
        for (auto it = house->GetAuctionsBegin(); it != house->GetAuctionsEnd(); ++it)
        {
            AuctionPosting* auction = &it->second;
            if (!auction->Owner.IsEmpty() && wanted.count(std::uint32_t(auction->Owner.GetCounter())))
                doomed.push_back(auction);
        }
        for (AuctionPosting* auction : doomed)
        {
            std::uint32_t const itemId = auction->Items.empty() ? 0 : auction->Items[0]->GetEntry();
            std::map<std::uint32_t, AuctionPosting>::node_type removed = house->RemoveAuction(trans, auction);
            for (Item* item : removed.mapped().Items)
            {
                item->FSetState(ITEM_REMOVED);
                item->SaveToDB(trans);  // ITEM_REMOVED: SaveToDB deletes the item itself
            }
            DropFromSnapshot(state, houseId, itemId, true);
            ++state.retiredRemoved;
            removedAny = true;
        }
    }
    TC_LOG_INFO("tortoisebots", "TortoiseBots: AhBot removed the listings of {} deleted seller character(s)", retired.size());
    return removedAny;
}

void RunBudgetedSlice(State& state)
{
    auto const started = std::chrono::steady_clock::now();
    std::uint64_t const budgetUs = sPlayerbotAIConfig.ahBotTickBudgetUs;
    std::uint32_t const maxOps = sPlayerbotAIConfig.ahBotMaxListingsPerTick;
    std::uint32_t ops = 0;

    state.ownerLookups = 0;  // this tick's new owner classifications

    CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
    bool dirty = RemoveRetiredListings(state, trans);

    // Held settlements are world-thread reads and mail writes: they run under the same budget as the slice.
    ProcessSettlements(state, started, budgetUs);

    // The buy scan is a bounded step of this slice, and it checks the budget before every unit of its own work.
    if (state.buyCyclePending || state.buyCycleActive)
        EnqueueBuyCycle(state, started);

    while (ops < maxOps)
    {
        // Checked before the work, never after: the slice cannot end over budget and call that its measurement.
        if (SliceSpent(started, budgetUs))
            break;

        bool didWork = false;
        if (!state.expireIds.empty())
            didWork = StepExpireRemoval(state, trans);
        else if (!state.pendingSell.empty())
            didWork = StepSellOne(state, trans);
        else if (!state.pendingBuy.empty())
            didWork = StepBuyOne(state);

        if (!didWork)
            break;
        ++ops;
        dirty = true;
    }

    // A slice that only bought leaves the shared transaction empty (each buyout has its own).
    if (dirty && trans->GetSize() > 0)
        CharacterDatabase.CommitTransaction(trans);

    auto const total = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - started).count();
    state.lastSliceUs = std::uint64_t(total);
    state.maxSliceUs = std::max(state.maxSliceUs, state.lastSliceUs);
}

std::uint32_t CountHouseListings(std::uint32_t houseId)
{
    AuctionHouseObject* house = HouseById(houseId);
    if (!house)
        return 0;
    std::uint32_t count = 0;
    for (auto it = house->GetAuctionsBegin(); it != house->GetAuctionsEnd(); ++it)
        ++count;
    return count;
}

} // namespace

bool Enabled()
{
    if (!TortoiseBots::BotMgr::Instance().Enabled())
        return false;
    if (!TortoiseBots::engine::ConfigReady())
        return false;
    return sPlayerbotAIConfig.enabled && sPlayerbotAIConfig.ahBotEnabled;
}

bool CoreAhBotConfigured()
{
    return sConfigMgr->GetBoolDefault("AuctionHouseBot.Seller.Enabled", false) ||
           sConfigMgr->GetBoolDefault("AuctionHouseBot.Buyer.Enabled", false);
}

void Update(std::uint32_t diff)
{
    State& state = Get();
    // The journal rows of a previous run are finished whether the rest of the service is on or not, but only while
    // the buyer is on: with it off the journal table is not looked for at all (the rows wait for the next time the
    // buyer is enabled, and a database that does not answer costs no per-tick probe).
    std::uint64_t const nowMs = NowMs();
    if (!state.buyoutsRecovered && nowMs >= state.recoveryRetryAtMs && JournalReady(state, nowMs))
        RecoverBuyouts(state);

    if (!Enabled())
        return;

    if (CoreAhBotConfigured())
    {
        if (!state.coreAhBotWarned)
        {
            state.coreAhBotWarned = true;
            TC_LOG_ERROR("tortoisebots",
                "TortoiseBots: the core AuctionHouseBot is enabled (AuctionHouseBot.Seller.Enabled/AuctionHouseBot.Buyer.Enabled); "
                "the TortoiseBots auction-house seller stays off so the two never stock the same houses");
        }
        return;
    }
    state.coreAhBotWarned = false;

    Seller::Instance().Update(diff);
    if (!Seller::Instance().Ready())
        return;

    if (state.sellIntervalMs == 0)
        state.sellIntervalMs = RollIntervalMs(sPlayerbotAIConfig.ahBotMinutesBetweenSellCycle);

    state.expireElapsedMs += diff;
    if (state.expireElapsedMs >= kExpireSweepIntervalMs && state.expireIds.empty())
    {
        state.expireElapsedMs = 0;
        EnqueueExpiringListings(state);
    }

    state.sellElapsedMs += diff;
    if (state.sellElapsedMs >= state.sellIntervalMs)
    {
        state.sellElapsedMs = 0;
        state.sellIntervalMs = RollIntervalMs(sPlayerbotAIConfig.ahBotMinutesBetweenSellCycle);
        EnqueueSellCycle(state);
        state.mailsPurged += Seller::Instance().PurgeMail(kMailPurgeBatchSize);
    }

    if (state.buyIntervalMs == 0)
        state.buyIntervalMs = RollIntervalMs(sPlayerbotAIConfig.ahBotMinutesBetweenBuyCycle);

    state.buyElapsedMs += diff;
    if (state.buyElapsedMs >= state.buyIntervalMs)
    {
        state.buyElapsedMs = 0;
        state.buyIntervalMs = RollIntervalMs(sPlayerbotAIConfig.ahBotMinutesBetweenBuyCycle);
        state.buyCyclePending = true;  // scanned inside the slice, where its cost is measured
    }

    if (!state.expireIds.empty() || !state.pendingSell.empty() || !state.pendingBuy.empty() ||
        !state.settlements.empty() || state.buyCyclePending || state.buyCycleActive ||
        Seller::Instance().HasRetired())
        RunBudgetedSlice(state);
}

std::string Reload()
{
    if (!TortoiseBots::BotMgr::Instance().Enabled())
        return "TortoiseBots.Enable is 0";
    std::string const configError = TortoiseBots::engine::EnsureConfig();
    if (!configError.empty())
        return configError;
    if (!sPlayerbotAIConfig.ReloadAhBotConfig())
        return "the engine configuration could not be read again";

    ItemPool::Instance().MarkStale();
    Pricing::Instance().Reload();
    Seller::Instance().MarkStale();

    State& state = Get();
    state.pendingSell.clear();
    state.pendingBuy.clear();
    state.buyScan.clear();
    state.buyCyclePending = false;
    state.buyCycleActive = false;
    state.buyHouses.clear();
    state.buyHouseIndex = 0;
    state.journalGate.Reset();        // a reload asks the characters database again, now
    state.journalCreateTried = false;
    state.scanKind.clear();
    state.ownerRetryMs.clear();
    state.expireIds.clear();
    state.sellElapsedMs = 0;
    state.buyElapsedMs = 0;
    state.expireElapsedMs = 0;
    state.sellIntervalMs = RollIntervalMs(sPlayerbotAIConfig.ahBotMinutesBetweenSellCycle);
    state.buyIntervalMs = RollIntervalMs(sPlayerbotAIConfig.ahBotMinutesBetweenBuyCycle);
    state.houses.clear();

    if (Enabled())
    {
        ItemPool::Instance().Load();
        return {};
    }
    return {};
}

std::uint32_t Empty()
{
    State& state = Get();
    CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
    std::uint32_t removed = 0;

    for (std::uint32_t houseId : EnabledHouseIds())
    {
        AuctionHouseObject* house = HouseById(houseId);
        if (!house)
            continue;
        std::vector<AuctionPosting*> doomed;
        for (auto it = house->GetAuctionsBegin(); it != house->GetAuctionsEnd(); ++it)
        {
            AuctionPosting* auction = &it->second;
            if (!Seller::Instance().IsSeller(auction->Owner))
                continue;
            if (!auction->Bidder.IsEmpty())
                house->SendAuctionCancelledToBidder(auction, trans);
            doomed.push_back(auction);
        }
        for (AuctionPosting* auction : doomed)
        {
            std::map<std::uint32_t, AuctionPosting>::node_type removedNode = house->RemoveAuction(trans, auction);
            for (Item* item : removedNode.mapped().Items)
            {
                item->FSetState(ITEM_REMOVED);
                item->SaveToDB(trans);  // ITEM_REMOVED: SaveToDB deletes the item itself
            }
            ++removed;
        }
    }
    if (removed > 0)
        CharacterDatabase.CommitTransaction(trans);

    state.pendingSell.clear();
    state.pendingBuy.clear();
    state.buyScan.clear();
    state.buyCyclePending = false;
    state.buyCycleActive = false;
    state.expireIds.clear();
    state.houses.clear();
    TC_LOG_INFO("tortoisebots", "TortoiseBots: AhBot removed {} seller listing(s) across the houses", removed);
    return removed;
}

void ForceUpdate()
{
    if (!Enabled())
        return;
    Seller::Instance().Update(0);
    if (!Seller::Instance().Ready())
        return;

    State& state = Get();
    state.sellElapsedMs = 0;
    state.buyElapsedMs = 0;
    state.expireElapsedMs = 0;
    EnqueueExpiringListings(state);
    EnqueueSellCycle(state);
    state.buyCyclePending = true;
    state.mailsPurged += Seller::Instance().PurgeMail(kMailPurgeBatchSize);
    RunBudgetedSlice(state);
}

std::string Status()
{
    State& state = Get();
    std::ostringstream out;
    out << "seller=" << (Enabled() ? "on" : "off")
        << " core-ahbot=" << (CoreAhBotConfigured() ? "on (TortoiseBots seller refused)" : "off")
        << " account=[" << Seller::Instance().Status() << "]"
        << " item-pool=[" << ItemPool::Instance().Status() << "]";
    for (std::uint32_t houseId : EnabledHouseIds())
    {
        std::uint32_t minItems = 0;
        std::uint32_t maxItems = 0;
        HouseTargets(houseId, minItems, maxItems);
        out << " house" << houseId << "=" << CountHouseListings(houseId) << "/" << minItems << ".." << maxItems;
    }
    std::uint32_t pendingSell = 0;
    for (PendingSell const& job : state.pendingSell)
        pendingSell += job.remaining;
    std::uint32_t pendingBuy = 0;
    for (PendingBuy const& job : state.pendingBuy)
        pendingBuy += job.remaining;
    out << " pending-sell=" << pendingSell
        << " pending-buy=" << pendingBuy
        << " pending-expire=" << state.expireIds.size()
        << " listed=" << state.listed
        << " expired=" << state.expired
        << " retired-removed=" << state.retiredRemoved
        << " mails-purged=" << state.mailsPurged
        << " Buyer=" << (sPlayerbotAIConfig.ahBotBuyerEnabled ? "on" : "off")
        << " Bought=" << state.bought
        << " Bids=" << state.bids
        << " SkippedBid=" << state.skippedBid
        << " SkippedPrice=" << state.skippedPrice
        << " Spent=" << state.copperSpent
        << " last-slice-us=" << state.lastSliceUs
        << " max-slice-us=" << state.maxSliceUs
        << " buy-cycle=[recovered=" << state.buyoutsRecovered << " journal=" << state.journalReady
        << " pending=" << state.buyCyclePending << " active=" << state.buyCycleActive;
    for (auto const& [houseId, scan] : state.buyScan)
        out << " house" << houseId << ":ids=" << scan.ids.size() << ",examined=" << scan.cursor.examined
            << ",candidates=" << scan.candidates.size();
    out << " passed-over:";
    for (auto const& [reason, count] : state.scanRefusals)
        out << " " << reason << "=" << count;
    out << "]";
    return out.str();
}

bool HandleCommand(ChatHandler* handler, Trinity::ChatCommands::Tail args)
{
    if (!handler)
        return false;

    std::istringstream words{ std::string(args) };
    std::string action;
    words >> action;
    for (char& c : action)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (action.empty() || action == "help")
    {
        handler->PSendSysMessage("TortoiseBots: .tb ahbot status | reload | empty | update");
        handler->PSendSysMessage("TortoiseBots: the seller stocks the auction houses on its own; AiPlayerbot.AhBot.Enabled turns it off.");
        handler->PSendSysMessage("TortoiseBots: AiPlayerbot.AhBot.Buyer.Enabled (default 0) lets it buy players' listings out at a fair price.");
        return true;
    }

    if (action == "status")
    {
        handler->PSendSysMessage("TortoiseBots: %s", Status().c_str());
        return true;
    }

    if (action == "reload")
    {
        std::string const error = Reload();
        if (!error.empty())
        {
            handler->PSendSysMessage("TortoiseBots: AH bot reload failed: %s", error.c_str());
            handler->SetSentErrorMessage(true);
            return false;
        }
        handler->PSendSysMessage("TortoiseBots: AH bot configuration, item pool and prices reloaded.");
        return true;
    }

    if (action == "empty")
    {
        std::uint32_t const removed = Empty();
        handler->PSendSysMessage("TortoiseBots: AH bot removed %u seller listing(s).", removed);
        return true;
    }

    if (action == "update")
    {
        if (!Enabled())
        {
            handler->PSendSysMessage("TortoiseBots: AH bot is off (AiPlayerbot.AhBot.Enabled = 0 or the engine is not configured).");
            return true;
        }
        ForceUpdate();
        handler->PSendSysMessage("TortoiseBots: AH bot cycle triggered.");
        return true;
    }

    handler->PSendSysMessage("TortoiseBots: unknown AH bot command '%s'. Try .tb ahbot help.", action.c_str());
    return true;
}

} // namespace ahbot
} // namespace tbhost
