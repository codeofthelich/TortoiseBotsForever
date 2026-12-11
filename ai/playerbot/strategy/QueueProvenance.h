#pragma once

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

    // Wrap-safe millisecond expiry: the unsigned difference is the core's getMSTimeDiff rule.
    inline bool BasketExpired(uint32_t createdMs, uint32_t nowMs, uint32_t expireMs)
    {
        return expireMs != 0 && nowMs - createdMs >= expireMs;
    }
}
