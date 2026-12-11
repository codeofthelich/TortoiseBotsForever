// Standalone regression test for carried action-basket provenance (w26):
// which origin an engine push creates, which carried basket a tick may drop,
// and the millisecond expiry boundary. Self-contained (the header is pure std).
// Build and run:
//   g++ -std=c++17 -Wall -Wextra -I ai/playerbot/strategy tools/test_queue_provenance.cpp -o /tmp/test_queue_provenance
#include <cstdio>
#include <cstdint>

#include "../ai/playerbot/strategy/QueueProvenance.h"

static int checks = 0;
#define CHECK(cond) do { ++checks; if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } } while (0)

using ai::Origin;
using ai::OriginFromPushType;
using ai::OriginObservesWorld;
using ai::BasketSurvivesRevalidation;
using ai::BasketExpired;

int main()
{
    // 1. Every engine push type maps to its origin; an unknown one is explicit.
    {
        CHECK(OriginFromPushType("trigger") == Origin::Trigger);
        CHECK(OriginFromPushType("default") == Origin::Default);
        CHECK(OriginFromPushType("command") == Origin::Command);
        CHECK(OriginFromPushType("prereq") == Origin::Prerequisite);
        CHECK(OriginFromPushType("alt") == Origin::Alternative);
        CHECK(OriginFromPushType("cont") == Origin::Continuer);
        CHECK(OriginFromPushType("again") == Origin::Again);
        CHECK(OriginFromPushType("totem") == Origin::TotemRerun);
        CHECK(OriginFromPushType("explicit") == Origin::Explicit);
        CHECK(OriginFromPushType(nullptr) == Origin::Explicit);
    }

    // 2. Only observations of the world refresh an entry's last-seen tick.
    {
        CHECK(OriginObservesWorld(Origin::Trigger));
        CHECK(OriginObservesWorld(Origin::Default));
        CHECK(OriginObservesWorld(Origin::Command));
        CHECK(OriginObservesWorld(Origin::Explicit));
        CHECK(!OriginObservesWorld(Origin::Prerequisite));
        CHECK(!OriginObservesWorld(Origin::Alternative));
        CHECK(!OriginObservesWorld(Origin::Continuer));
        CHECK(!OriginObservesWorld(Origin::Again));
        CHECK(!OriginObservesWorld(Origin::TotemRerun));
    }

    // 3. Revalidation: a carried trigger basket lives only while its source is
    //    active; a default lives only if this tick re-pushed it; commands and
    //    execution chains always stay until expiry.
    {
        // Trigger basket, not seen this tick.
        CHECK(BasketSurvivesRevalidation(Origin::Trigger, false, true));
        CHECK(!BasketSurvivesRevalidation(Origin::Trigger, false, false));
        // Trigger basket whose condition held again this tick.
        CHECK(BasketSurvivesRevalidation(Origin::Trigger, true, false));
        // Default basket: the fresh push is this tick's, an old one is backlog.
        CHECK(BasketSurvivesRevalidation(Origin::Default, true, false));
        CHECK(!BasketSurvivesRevalidation(Origin::Default, false, false));
        CHECK(!BasketSurvivesRevalidation(Origin::Default, false, true));
        // Orders and chains are not observations of the world.
        const Origin stays[] = {Origin::Command, Origin::Explicit, Origin::Prerequisite,
                                Origin::Alternative, Origin::Continuer, Origin::Again,
                                Origin::TotemRerun};
        for (Origin origin : stays)
        {
            CHECK(BasketSurvivesRevalidation(origin, false, false));
            CHECK(BasketSurvivesRevalidation(origin, false, true));
            CHECK(BasketSurvivesRevalidation(origin, true, false));
        }
    }

    // 4. Expiry is precise to the millisecond and wrap-safe.
    {
        const uint32_t t = 1000;
        const uint32_t expire = 5000;
        CHECK(!BasketExpired(t, t, expire));
        CHECK(!BasketExpired(t, t + expire - 1, expire));
        CHECK(BasketExpired(t, t + expire, expire));
        CHECK(BasketExpired(t, t + expire + 1, expire));
        // Zero disables expiry (the engine gates on the config being nonzero).
        CHECK(!BasketExpired(t, t + 1000000, 0));
        // Approaching the 32-bit wrap, the unsigned difference stays a small age.
        const uint32_t nearWrap = 0xFFFFFFFFu - 1000;
        CHECK(!BasketExpired(nearWrap, nearWrap + 999, expire));
        CHECK(BasketExpired(nearWrap, nearWrap + 5000, expire));
    }

    std::printf("test_queue_provenance: %d checks passed\n", checks);
    return 0;
}
