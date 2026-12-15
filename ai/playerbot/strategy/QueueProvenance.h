#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>

namespace ai
{
    // Why an ActionBasket is in the engine queue. Only Trigger and Default baskets are observations
    // of the world that a later tick can find stale; the rest are orders or a chain already chosen.
    enum class Origin : uint8_t
    {
        Trigger,
        Default,
        Command,
        Prerequisite,
        Alternative,
        Continuer,
        Again,
        TotemRerun,
        Explicit
    };

    // Engine::MultiplyAndPush's pushType string, as the origin it queues.
    inline Origin OriginFromPushType(const char* pushType)
    {
        if (!pushType)
            return Origin::Explicit;
        if (std::strcmp(pushType, "trigger") == 0)
            return Origin::Trigger;
        if (std::strcmp(pushType, "default") == 0)
            return Origin::Default;
        if (std::strcmp(pushType, "command") == 0)
            return Origin::Command;
        if (std::strcmp(pushType, "prereq") == 0)
            return Origin::Prerequisite;
        if (std::strcmp(pushType, "alt") == 0)
            return Origin::Alternative;
        if (std::strcmp(pushType, "cont") == 0)
            return Origin::Continuer;
        if (std::strcmp(pushType, "again") == 0)
            return Origin::Again;
        if (std::strcmp(pushType, "totem") == 0)
            return Origin::TotemRerun;
        return Origin::Explicit;
    }

    // Whether an incoming request is this tick's observation of the queue entry, as opposed to a
    // continuation of work already chosen. Only an observation refreshes lastSeenTick.
    inline bool OriginObservesWorld(Origin origin)
    {
        return origin == Origin::Trigger || origin == Origin::Default ||
               origin == Origin::Command || origin == Origin::Explicit;
    }

    // A request another action's execution chose: a prerequisite walk-up, an alternative, a continuer or a
    // PushAgain. (TotemRerun is the totem stagger's own re-queue, not a chain a trigger's entry can join.)
    inline bool IsChainOrigin(Origin origin)
    {
        return origin == Origin::Prerequisite || origin == Origin::Alternative ||
               origin == Origin::Continuer || origin == Origin::Again;
    }

    // An owner command or an explicit order. It is not an observation of the world, and a request that reaches the
    // entry only on a borrowed rank must not displace it on that inflated rank (Queue::Push, Queue::MarkLoan).
    inline bool IsOrderOrigin(Origin origin)
    {
        return origin == Origin::Command || origin == Origin::Explicit;
    }

    // A chain request merging into an entry that only a trigger or default observation holds makes the entry the
    // chain's, whatever the relevance: the chain asked for that action, so it stays until expiry even when the
    // trigger that first queued it has gone quiet (the pull trigger clears its own condition when "pull start"
    // runs, and "pull start"'s continuer "pull action" merges into the trigger's queued "pull action").
    inline bool ChainTakesEntry(Origin entryOrigin, Origin incoming)
    {
        return IsChainOrigin(incoming) && (entryOrigin == Origin::Trigger || entryOrigin == Origin::Default);
    }

    // Ownership moves from a trigger/default observation to a chain, never back: a later trigger or default request
    // that merges into a chain-owned entry may lend its relevance but must not hand the entry back to the trigger, or
    // the next tick's revalidation drops what the chain asked for as soon as that trigger goes quiet.
    inline bool EntryKeepsChainOwnership(Origin entryOrigin, Origin incoming)
    {
        return IsChainOrigin(entryOrigin) && (incoming == Origin::Trigger || incoming == Origin::Default);
    }

    // A basket carried from an earlier tick is kept unless the observation that queued it is stale:
    // a trigger basket whose source trigger is no longer active now, or a default basket this tick
    // did not re-push. Chains and orders are not observations of the world and stay until expiry.
    inline bool BasketSurvivesRevalidation(Origin origin, bool seenThisTick, bool sourceActive)
    {
        if (seenThisTick)
            return true;
        if (origin == Origin::Trigger)
            return sourceActive;
        return origin != Origin::Default;
    }

    // A queue entry's identity, for a push record that outlives the push: a fold can free an entry mid-batch (the
    // school switch flipped) and a later basket of the same batch can be handed its address, so the record names the
    // entry by this id, never by its address alone (Queue::Push, Queue::MarkLoan).
    inline uint64_t NextEntryId()
    {
        // Engines on different map threads push at the same time: one shared counter, so every entry id is unique.
        static std::atomic<uint64_t> next{0};
        return next.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    // Wrap-safe millisecond expiry: the unsigned difference is the core's getMSTimeDiff rule.
    inline bool BasketExpired(uint32_t createdMs, uint32_t nowMs, uint32_t expireMs)
    {
        return expireMs != 0 && nowMs - createdMs >= expireMs;
    }
}
