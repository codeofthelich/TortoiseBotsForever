#pragma once

// Pure rules of the offline auction-house buyer (TBF #358), ported from TB runtime/AhBotService.cpp
// (EnqueueBuyCycle, StepBuyOne): which of a house's listings may be bought or outbid, what a whole posting
// costs, and what one bid settlement's evidence read says to do. No core includes:
// forever/tools/test_ahbot_buyer_policy.cpp builds this header on its own.
//
// A bid is settled like a buyout: the refund mail and the auctionhouse row are written in one transaction, read
// back, and finished from the database when the core's retried statement splits them.

#include "runtime/policy/ah/AhBotServicePolicy.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace tbhost
{
namespace ahbot
{

// One house's scan reads at most this many listings per buy cycle; the next cycle resumes where it stopped, so a
// house with more listings is covered over several cycles instead of in one burst.
inline constexpr std::uint32_t kBuyerScanCap = 2000;

// How many listing ids one tick copies into a house's index before it yields. A house of several thousand
// listings is indexed over several ticks under the same tick budget as the rest of the scan.
inline constexpr std::uint32_t kBuyerIndexChunk = 256;

// The buyout journal's table is looked up in information_schema. With the buyer off nothing reads or writes the
// journal, so it is not looked up at all; with the buyer on and the characters database not answering, the probe is
// repeated at most once per interval instead of on every world tick.
struct JournalProbeGate
{
    static constexpr std::uint64_t kRetryMs = 30000;

    std::uint64_t retryAtMs = 0;

    bool Due(bool buyerEnabled, std::uint64_t nowMs) const { return buyerEnabled && nowMs >= retryAtMs; }
    void Missed(std::uint64_t nowMs) { retryAtMs = nowMs + kRetryMs; }
    void Reset() { retryAtMs = 0; }
};

// The journal rows one recovery pass reads, in the order it reads them. `auctionIds` is the store's ordered list
// (ORDER BY auction_id), so the pass starts after the row the last pass ended on and wraps once; a row that has to
// wait for its mail or its database answer cannot keep the rows behind it from ever being read, and no row is
// read twice before every row was read once.
inline std::vector<std::size_t> RecoveryPass(std::vector<std::uint32_t> const& auctionIds, std::uint32_t afterId,
    std::size_t limit)
{
    std::vector<std::size_t> pass;
    if (auctionIds.empty() || limit == 0)
        return pass;
    std::size_t start = 0;
    while (start < auctionIds.size() && auctionIds[start] <= afterId)
        ++start;
    if (start == auctionIds.size())
        start = 0;
    for (std::size_t n = 0; n < auctionIds.size() && pass.size() < limit; ++n)
        pass.push_back((start + n) % auctionIds.size());
    return pass;
}

// The scan's cursor over one house's id index. A sweep starts at a rotated position and wraps once, so every
// listing is examined before the index is read again, and a sweep cut short by the tick budget or by the cap
// resumes at the first listing it did not examine instead of skipping the rest of the window. The caller stops
// at a candidate it did not act on: the cursor only moves over a listing once that listing was examined.
struct BuyScanCursor
{
    std::size_t size = 0;       // ids in the index
    std::size_t start = 0;      // the rotation point of this sweep
    std::size_t next = 0;       // the id to examine now
    std::size_t examined = 0;   // ids examined this cycle
    bool wrapped = false;

    void Begin(std::size_t houseSize, std::size_t rotation)
    {
        size = houseSize;
        start = houseSize != 0 ? rotation % houseSize : 0;
        next = start;
        examined = 0;
        wrapped = false;
    }

    // The sweep examined every id (or the house was empty): the index is read again next cycle.
    bool Complete() const { return size == 0 || (wrapped && next >= start); }

    std::size_t Index() const { return next; }

    void Step()
    {
        if (size == 0)
            return;
        ++examined;
        ++next;
        if (next >= size)
        {
            wrapped = true;
            next = 0;
        }
    }
};

// A house's scan state right after its index was read. An empty house holds no id to examine: it is done for this
// cycle and its index is not marked usable, so the next step can never index an empty vector. A cursor that is
// already complete is done the same way.
struct BuyIndexRead
{
    bool indexed;
    bool doneThisCycle;
};

inline BuyIndexRead AfterIndexRead(BuyScanCursor const& cursor)
{
    bool const usable = cursor.size != 0;
    return BuyIndexRead{ usable, !usable || cursor.Complete() };
}

// What the buy scan does next with one house. A house whose part of the cycle is over is finished (its candidates
// queued, the scan moved to the next house) before anything else: a sweep that completed this cycle marks the
// index stale and the house done together, and reading the index again first would start a second pass over the
// same house in the same cycle - with no candidate in it, a pass that never ends and never reaches the next house.
// So one house gets at most one pass per buy cycle (per configured interval), and the next cycle re-reads it.
enum class BuyScanAction
{
    Finish,   // queue the house's candidates and move to the next house
    Index,    // read the house's listing ids (a new sweep)
    Examine   // examine the listing under the cursor
};

inline BuyScanAction NextBuyScanAction(bool indexed, bool doneThisCycle, std::size_t idCount)
{
    if (doneThisCycle)
        return BuyScanAction::Finish;
    if (!indexed || idCount == 0)
        return BuyScanAction::Index;  // an empty (or stale-empty) index holds no id to examine
    return BuyScanAction::Examine;
}

// What a sold buyout still owes. The buyout is one transaction whose last statement is the auction delete, so a
// committed tail always contains it; the core, though, retries a statement on a new autocommit connection after a
// lost connection, so the delete can land while the refund and the sold mail roll back. The sale is therefore
// finished only when both mails are in the characters database; a missing one is sent again in its own statement
// and checked on the next pass. The order matters only for the log: the seller's payout is repaired first.
enum class PayoutAction
{
    SendSold,    // the seller's sold mail is not in the characters database
    SendRefund,  // an outbid bidder's refund is due and its mail is not there
    Done         // every payout is durable: the sale counts and the bought items go
};

// A payout whose receiver character no longer exists can never be written; the sale is finished without it
// instead of waiting forever, which under-pays (the character is gone) and never pays twice.
inline PayoutAction NextPayoutAction(bool soldMail, bool refundDue, bool refundMail, bool soldPayable = true,
    bool refundPayable = true)
{
    if (!soldMail && soldPayable)
        return PayoutAction::SendSold;
    if (refundDue && !refundMail && refundPayable)
        return PayoutAction::SendRefund;
    return PayoutAction::Done;
}

// What one settlement's evidence read says (the auction row and both payout mails), plus whether each payout's
// receiver still exists so its mail can ever be written.
struct SettlementFacts
{
    bool auctionListed = false;
    bool soldMail = false;
    bool refundDue = false;
    bool refundMail = false;
    bool soldPayable = true;
    bool refundPayable = true;
};

// What one evidence read asks a pass to do. The auction delete is the transaction's last statement, but the core
// retries a statement on a new autocommit connection after a lost connection: a split can commit a payout and
// leave the delete behind. A listed row is therefore only undone when NO payout mail exists; once any mail is
// there the sale is finished (the row is deleted, the missing mail sent) because restoring it would pay the same
// sale twice. `finish` is set only when the row is gone and every payout the sale owes is durable (or can never
// be written), which is the only state that counts the sale and disposes of the bought items.
struct SettlementStep
{
    bool restore = false;
    bool deleteRow = false;
    PayoutAction payout = PayoutAction::Done;
    bool finish = false;
};

inline SettlementStep PlanSettlement(SettlementFacts const& facts)
{
    SettlementStep step;
    step.payout = NextPayoutAction(facts.soldMail, facts.refundDue, facts.refundMail, facts.soldPayable,
        facts.refundPayable);
    if (!facts.auctionListed)
    {
        step.finish = step.payout == PayoutAction::Done;
        return step;
    }
    if (!facts.soldMail && !facts.refundMail)
    {
        // The delete is last, so a split that committed a mail before it always leaves the mail behind: with no
        // mail at all nothing was paid, and the listing goes back exactly as it was.
        step.restore = true;
        step.payout = PayoutAction::Done;
        return step;
    }
    step.deleteRow = true;
    return step;
}

// What one bid settlement's evidence read says: whether the auction row is still listed, which bidder/bid it
// names, and whether the outbid bidder's refund mail is there. `rowBidderIsPrevious` covers a row whose bidder is
// still the one this bid outbid, including no bidder at all.
struct BidSettlementFacts
{
    bool auctionListed = false;
    bool rowBidderIsBuyer = false;
    bool rowAmountIsBid = false;
    bool rowBidderIsPrevious = false;
    bool refundDue = false;
    bool refundMail = false;
    bool refundPayable = true;
};

// What one bid settlement offers a pass: put the posting back, write the bid the refund already paid for, send
// the missing refund, finish the bid, or (when another bidder holds the listing) drop the row without touching it.
struct BidSettlementStep
{
    bool restore = false;
    bool applyBid = false;
    bool sendRefund = false;
    bool finish = false;
};

// A bid writes the refund mail and the auctionhouse row in one transaction. The core retries a statement on a new
// autocommit connection after a lost connection, so the mail can commit while the row update rolls back; the row is
// never restored once a refund has gone out (that would pay it twice), and the refund is sent again only while the
// bid is the one that took effect.
inline BidSettlementStep PlanBidSettlement(BidSettlementFacts const& facts)
{
    auto const oweRefund = [&facts] { return facts.refundDue && !facts.refundMail && facts.refundPayable; };

    BidSettlementStep step;
    if (!facts.auctionListed)
    {
        // The listing left the house: the core's expiry or buyout already used the live posting, so the bid is part
        // of that sale. Only a refund that is still owed and payable is sent; an unpayable one cannot block the end.
        step.sendRefund = oweRefund();
        step.finish = !step.sendRefund;
        return step;
    }

    if (facts.rowBidderIsBuyer && facts.rowAmountIsBid)
    {
        step.sendRefund = oweRefund();
        step.finish = !step.sendRefund;
        return step;
    }

    if (facts.rowBidderIsPrevious)
    {
        if (facts.refundMail)
        {
            // The refund committed and the bid update did not: finishing means writing the bid, never paying the
            // refund a second time.
            step.applyBid = true;
            return step;
        }
        step.restore = true;  // nothing landed: the posting goes back untouched
        return step;
    }

    if (facts.rowBidderIsBuyer)
    {
        // The row names the bot at another amount: something changed it after this bid took effect. The outbid
        // bidder is still owed, but this settlement's amount is never written over the newer one.
        step.sendRefund = oweRefund();
        step.finish = !step.sendRefund;
        return step;
    }

    step.finish = true;  // another bidder holds the listing: this bid is moot
    return step;
}

// What one held settlement offers a pass: whether its transaction has answered, and whether its next read is due.
struct SettlementSlot
{
    bool commitReady = false;  // the transaction has answered (a settlement already past it counts as ready)
    bool retryDue = true;      // its next read is due (a read that did not answer waits before the next)
};

// Which held settlements one pass reads back, in queue order. The entries are independent: one the database has
// not answered for, or one still inside its retry delay, is skipped and keeps its place, so an auction behind it
// whose transaction did answer is restored (or counted) in the same pass instead of being stranded outside the
// live house. Only the pass's read budget stops entries behind a due one; they keep their place for the next tick.
inline std::vector<bool> SettlementReadPlan(std::vector<SettlementSlot> const& slots, std::uint32_t readsLeft)
{
    std::vector<bool> plan(slots.size(), false);
    for (std::size_t i = 0; i < slots.size() && readsLeft > 0; ++i)
    {
        if (!slots[i].commitReady || !slots[i].retryDue)
            continue;
        plan[i] = true;
        --readsLeft;
    }
    return plan;
}

// The TB buyer rule is uint32 copper; a posting worth more is not bought.
inline constexpr std::uint64_t kBuyerMaxCopper = 0x7fffffffULL;

// Who owns a listing's character, as far as the account lookup can tell. Unknown is a real state (the character
// cache has no account or the login lookup failed): the buyer must not pay it, because a pool account that the
// lookup missed would otherwise turn conjured buyer gold back into pool gold.
enum class OwnerKind : std::uint8_t
{
    Unknown = 0,
    Player,
    Pool
};

// What the scan and the re-check in StepBuyOne know about one listing.
struct BuyCandidateFacts
{
    bool ownerEmpty = false;
    bool ownerIsSeller = false;
    bool ownerIsSellerAccount = false;
    bool bidderIsSeller = false;
    bool ownerConnected = false;
    bool bidderConnected = false;
    OwnerKind ownerKind = OwnerKind::Unknown;
    bool expired = false;
    std::int64_t ageSeconds = 0;
    std::uint64_t buyoutOrUnitPrice = 0;
};

// TB's ownership, age and lifetime rules, shared by a buyable listing and one that only takes a bid: the seller
// must not own or have bid on it, ownership must be verified (a player, or a pool account it may include), and a
// pool character's listing is a conjured-gold loop unless the owner asks for it.
//
// The current bidder must be offline: the settlement writes his refund inside its transaction, and the core hands
// mail to a connected player's mailbox the moment it is written (MailDraft::SendMailTo), before the commit, so he
// could claim gold from a bid the database rolled back. A buyout writes the poster's sold mail the same way and so
// also waits for the poster offline (`ownerOnlineOk` false); a bid writes the poster nothing and may notify an
// online poster at once, so a bid candidate passes `ownerOnlineOk` true.
// The first market rule a listing fails, or nullptr when it passes; the names are what `.tb ahbot status` counts.
inline char const* MarketListingRefusal(BuyCandidateFacts const& facts, bool includeBotListings,
    std::uint32_t minListingAgeSeconds, bool ownerOnlineOk = false)
{
    if (facts.ownerEmpty)
        return "no-owner";
    if (facts.ownerIsSeller || facts.ownerIsSellerAccount || facts.bidderIsSeller)
        return "seller";
    if (facts.ownerConnected && !ownerOnlineOk)
        return "owner-online";
    if (facts.bidderConnected)
        return "bidder-online";
    if (facts.expired)
        return "expired";
    if (facts.ageSeconds < static_cast<std::int64_t>(minListingAgeSeconds))
        return "too-young";
    if (facts.ownerKind == OwnerKind::Unknown)
        return "owner-unknown";
    if (facts.ownerKind == OwnerKind::Pool && !includeBotListings)
        return "pool-owner";
    return nullptr;
}

inline bool IsMarketListing(BuyCandidateFacts const& facts, bool includeBotListings,
    std::uint32_t minListingAgeSeconds, bool ownerOnlineOk = false)
{
    return MarketListingRefusal(facts, includeBotListings, minListingAgeSeconds, ownerOnlineOk) == nullptr;
}

// A buyout candidate needs a price; a listing without one can only be bid on.
inline bool IsBuyCandidate(BuyCandidateFacts const& facts, bool includeBotListings,
    std::uint32_t minListingAgeSeconds)
{
    return IsMarketListing(facts, includeBotListings, minListingAgeSeconds) && facts.buyoutOrUnitPrice > 0;
}

// A player's listing the seller can only bid on: nothing to buy out. With bidding off it is counted in
// SkippedBid= and left alone; with it on it is a candidate like any other.
inline bool IsBidOnlyListing(BuyCandidateFacts const& facts, bool includeBotListings,
    std::uint32_t minListingAgeSeconds)
{
    return IsMarketListing(facts, includeBotListings, minListingAgeSeconds) && facts.buyoutOrUnitPrice == 0;
}

// A listing the buyer may bid on: the market rules with a connected poster allowed, because a bid writes the
// poster nothing (the core's own bid handler notifies an online owner at once). A buyout verdict from such a
// candidate still waits for the poster to log off, because its sold mail must not reach a live mailbox first.
inline bool IsBidCandidate(BuyCandidateFacts const& facts, bool includeBotListings,
    std::uint32_t minListingAgeSeconds)
{
    return IsMarketListing(facts, includeBotListings, minListingAgeSeconds, /*ownerOnlineOk*/ true);
}

// A listing the cycle may re-check and act on: a buyout listing always, and with bidding on any listing a bid may
// take (a bid-only one, or one whose poster is still online). The bid-only listing the configuration excludes is
// the one SkippedBid= counts.
inline bool IsBuyerCandidate(BuyCandidateFacts const& facts, bool includeBotListings,
    std::uint32_t minListingAgeSeconds, bool bidAgainstPlayers)
{
    if (IsBuyCandidate(facts, includeBotListings, minListingAgeSeconds))
        return true;
    return bidAgainstPlayers && IsBidCandidate(facts, includeBotListings, minListingAgeSeconds);
}

// What the whole posting costs. A commodity stores a unit price (the core's IsCommodity) and every item in it
// is bought; anything else stores one price for the posting. `overflow` says the product does not fit uint64.
inline std::uint64_t BuyoutTotal(bool commodity, std::uint64_t unitOrBuyout, std::uint32_t count, bool& overflow)
{
    overflow = false;
    if (!commodity)
        return unitOrBuyout;
    if (count != 0 && unitOrBuyout > std::numeric_limits<std::uint64_t>::max() / count)
    {
        overflow = true;
        return 0;
    }
    return unitOrBuyout * count;
}

// A whole-posting price the uint32 buyer rule can answer for.
inline bool BuyerAmountFits(std::uint64_t total)
{
    return total > 0 && total <= kBuyerMaxCopper;
}

// The rule's copper parameters are uint32; a core value above that is clamped to the cap, never wrapped into a
// different (possibly cheaper) price.
inline std::uint32_t ClampBuyerCopper(std::uint64_t value)
{
    return value > kBuyerMaxCopper ? static_cast<std::uint32_t>(kBuyerMaxCopper) : static_cast<std::uint32_t>(value);
}

// What a vendor would pay for the whole posting. A template's sell price is per item, and the vendor overpay guard
// compares it with the posting's whole price, so a stack of 20 items worth 100 copper each is worth 2000, not 100.
inline std::uint32_t VendorStackValue(std::uint32_t perItemSellPrice, std::uint32_t count)
{
    if (perItemSellPrice == 0 || count == 0)
        return 0;
    return ClampBuyerCopper(std::uint64_t(perItemSellPrice) * count);
}

// What the buyer acts on. A buyout always; a Bid verdict only when the configuration bids against players, which
// is the single place that switch turns a verdict into an action.
enum class BuyerAct : std::uint8_t
{
    None = 0,
    Bid,
    Buyout
};

inline BuyerAct BuyerActFor(ai::AhBotBuyEval const& eval, bool bidAgainstPlayers)
{
    if (eval.action == ai::AhBotBuyDecision::Buyout)
        return BuyerAct::Buyout;
    if (eval.action == ai::AhBotBuyDecision::Bid && bidAgainstPlayers)
        return BuyerAct::Bid;
    return BuyerAct::None;
}

// A Bid the configuration turned off: counted as a configuration skip, never as a price skip.
inline bool BidRefusedByConfig(ai::AhBotBuyEval const& eval, bool bidAgainstPlayers)
{
    return eval.action == ai::AhBotBuyDecision::Bid && !bidAgainstPlayers;
}

// Whether a bid may target the listing's current bid state. The core posts a player listing with its amount already
// set to the minimum bid and no bidder; that is a fresh listing, and the first bid goes on top of it. An amount
// without a bidder that differs from the minimum has nobody to refund, so it is left alone.
inline bool BidStateBiddable(std::uint64_t bidAmount, std::uint64_t minBid, bool hasBidder)
{
    return hasBidder || bidAmount == 0 || bidAmount == minBid;
}

// The `BuyCandidatesPerBuyCycle` "a-b" range as one count, from one roll in [0, max-min].
inline std::uint32_t PickCount(ai::AhBotCycleRange const& range, std::uint32_t roll)
{
    if (range.max <= range.min)
        return range.min;
    return range.min + roll % (range.max - range.min + 1);
}

} // namespace ahbot
} // namespace tbhost
