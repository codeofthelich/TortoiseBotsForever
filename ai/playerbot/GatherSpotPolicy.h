#pragma once

#include <cstdint>

#include "DeathClusterPolicy.h"

// Gather errands (mining/herbalism) that pay. Live pool 2026-10-12: gather
// trips were a fifth of all bot-samples, yet only 24 of 793 trips gathered
// anything, the median trip lasted 48 s and 47 bots ping-ponged between node
// types (Mithril <-> Truesilver 11 times). Two rules close it:
//
// - A trip is judged at its own spawn point. The destination verdict looks at
//   whichever spawn of the entry is nearest the bot, so passing within sight
//   of another, empty spawn of the same node ended the trip half way and the
//   next pick walked the other node type. Until the bot can see its own point
//   only the static rules (skill, level) apply.
// - A spawn point the bot reached and saw empty (no spawned mining or herb
//   node on it) is remembered for about a
//   respawn, so the next pick walks to another spawn instead of back to it.
//
// Pure decision rules, no core includes: PlayerbotAI owns the per-bot list,
// TravelTarget and SetBestTarget only ask. The spot list reuses the
// death-spot slot rules (DeathClusterPolicy.h): wrap-safe WorldTimer ms
// expiry, free/expired slot first, else the oldest live one is replaced.
namespace ai
{
    std::uint32_t const kEmptyGatherSpots = 8; // empty spawn points kept per bot

    std::uint32_t const kEmptyGatherSpotMs = 15u * 60u * 1000u; // roughly one node respawn

    // Pooled ores and herbs share coordinates (Mithril/Truesilver on one
    // spot), so one radius covers every entry that spawns there; spawn points
    // of one node are further apart than this.
    float const kEmptyGatherSpotRadiusYd = 10.0f;

    // Whether the bot can judge its own gather point by sight: same map, and
    // close enough that the node scan (sight range around the bot) covers the
    // whole spot radius around the point, so a node standing there is seen.
    inline bool GatherPointInSight(bool sameMap, float distanceYd, float sightYd)
    {
        return sameMap && distanceYd + kEmptyGatherSpotRadiusYd <= sightYd;
    }

    // Whether an expired gather trip may record its point as empty: the bot
    // judged the point by sight, could still gather there (an expiry on skill
    // or level says nothing about the node) and no mining or herb node of any
    // entry stands on the spot (a pooled alternate counts as a node).
    inline bool ShouldMarkGatherSpotEmpty(bool pointInSight, bool stillPossible, bool nodeAtPoint)
    {
        return pointInSight && stillPossible && !nodeAtPoint;
    }

    // Minimum TRAVEL budget for a mining/herbalism trip: short/medium walks
    // computed from straight-line speed * 2 expire during a single roadside
    // fight or corpse run before the bot ever reaches the node. Five minutes
    // gives a gather trip room to finish after combat without extending
    // unrelated travel purposes.
    constexpr std::int64_t kGatherTravelMinMs = 300000;

    inline std::int64_t GatherTravelStatusMs(std::int64_t defaultTravelMs, bool isGatherNode)
    {
        if (!isGatherNode)
            return defaultTravelMs;
        return defaultTravelMs >= kGatherTravelMinMs ? defaultTravelMs : kGatherTravelMinMs;
    }

    // Free pool bots expire an inactive gather node in both TRAVEL (empty on
    // arrival) and WORK (node despawned after gathering) instead of sitting in
    // the 60 s COOLDOWN before picking their next destination.
    inline bool ShouldExpireGatherNodeOnInactive(bool destinationInactive, bool isTravel, bool isWork,
        bool isFreePoolBot, bool isGatherNode)
    {
        return destinationInactive && (isTravel || isWork) && isFreePoolBot && isGatherNode;
    }

    // While working a gather destination, queued loot or an in-progress gather
    // cast is active work alongside grind prey / attackers, so the 30 s
    // work-idle release does not expire a multi-tap vein mid-loot.
    inline bool GatherWorkHasActiveWork(bool isGatherNode, bool hasGrindPrey, bool hasAttackers,
        bool hasAvailableLoot, bool castingInProgress)
    {
        if (hasGrindPrey || hasAttackers)
            return true;
        return isGatherNode && (hasAvailableLoot || castingInProgress);
    }

    // Passing-by bots keep 30 yd hostile caution around a node, while a
    // solo/leader bot already standing at its arrived gather destination only
    // yields to hostiles right beside the node (12 yd), avoiding false blocks
    // from mobs behind cave walls or across the camp.
    constexpr float kGatherPassByHostileRadiusYd = 30.0f;
    constexpr float kGatherArrivedHostileRadiusYd = 12.0f;

    inline float GatherHostileCheckRadius(bool arrivedGatherTrip, bool isCompanion)
    {
        if (!isCompanion && arrivedGatherTrip)
            return kGatherArrivedHostileRadiusYd;
        return kGatherPassByHostileRadiusYd;
    }
}
