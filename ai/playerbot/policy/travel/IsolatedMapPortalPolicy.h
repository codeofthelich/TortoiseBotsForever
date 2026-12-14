#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// Leaving a map the travel graph cannot take a bot off (TravelNode.cpp: TravelNodeMap::IsMapIsolated and
// GetPortalExits, action: ChooseTravelTargetAction.cpp UseExitPortalAction). A free bot that plays alone and has
// outgrown its zone - or found nothing to do there - on such a map walks to a game-object portal whose spell lands
// on another map and goes through it, the way a player does; the search itself cannot offer such a destination
// because every point outside the map search radius is refused.
//
// The facts come from the core (map flags, the bot's own state, the travel graph, the game-object templates and
// spell target positions); the decisions below are pure so the ranking and the gates can be checked without a server.
namespace ai
{
    namespace isolated_portal
    {
        // The manual value a guild order's mail leg sets when it stands on an isolated map, holds deliverable mail, and
        // has no mailbox within reach: the order's own travel has nowhere to go, so the portal exit is the only route
        // off the map. It is cleared as soon as a mailbox is reachable, the mail is taken, or the order step ends.
        constexpr char const* kOrderMailBlockedValue = "guild order mail blocked";

        // Whether the bot may start the exit trip at all. `leavingZone` is the travel leave rule the bot already runs
        // (outgrown zone, capital idle, two empty searches, targetless latch); the map has no usable travel link off it
        // and holds at least one portal that leaves.
        struct PortalExitFacts
        {
            bool enabled = false;         // TortoiseBots.World.IsolatedMapPortalExit
            bool freeBot = false;         // pool/free bot with no real-player master
            bool inGroup = false;         // in a party or raid: a free bot plays alone
            bool alive = false;
            bool inWorld = false;
            bool beingTeleported = false;
            bool inInstance = false;      // dungeon or raid map
            bool battleground = false;
            bool mapIsolated = false;
            bool leavingZone = false;
            std::size_t portalCount = 0;  // portals on this map whose destination is on another map
        };

        inline bool PortalExitApplies(PortalExitFacts const& facts)
        {
            return facts.enabled && facts.freeBot && !facts.inGroup && facts.alive && facts.inWorld &&
                !facts.beingTeleported && !facts.inInstance && !facts.battleground &&
                facts.mapIsolated && facts.leavingZone && facts.portalCount > 0;
        }

        // A guild order owns the bot's travel, so the ordinary leave rule stands down for it. The order's mail leg is
        // the exception: on an isolated map it has no mailbox and no travel route, and only the portal exit can move
        // the bot to one.
        inline bool PortalExitLeaving(bool leaveRule, bool orderMailBlocked)
        {
            return leaveRule || orderMailBlocked;
        }

        // The mail leg's travel attempt, called only after its mailbox search came back empty: an isolated map with
        // no mailbox on it, a bot the order may drive (not held by a player's stay/guard), and no route started.
        inline bool MailLegStuckOnIsolatedMap(bool mapIsolated, bool mapHasMailbox, bool drivable,
            bool travelStarted)
        {
            return mapIsolated && !mapHasMailbox && drivable && !travelStarted;
        }

        // One exit portal on the bot's map, as the ranker sees it. The destination is the portal spell's own target
        // position; the walk distance is from the bot to the portal on its map.
        struct PortalCandidate
        {
            std::uint32_t entry = 0;
            std::uint32_t destMapId = 0;
            float walkDistanceYd = 0.0f;
            bool destCapital = false;            // the destination area carries the capital chat flag
            std::uint32_t destHostileLevel = 0;  // highest hostile creature level near the landing (0 = none)
            bool destInstance = false;           // dungeon/raid destination, never a levelling exit
        };

        // Index of the portal to walk to, or -1. A destination that does not leave the bot's map and an instance
        // destination are refused. Rank, lexicographic: the least hostile landing (a bot is not dropped among the other
        // side's guards; the level is the highest hostile creature within a capital's core), then a capital (services
        // and the levelling network), then the shorter walk, then the lower entry so the pick is stable across ticks.
        inline int ChooseExitPortal(std::uint32_t botMapId, std::vector<PortalCandidate> const& candidates)
        {
            int best = -1;
            for (std::size_t i = 0; i < candidates.size(); ++i)
            {
                PortalCandidate const& candidate = candidates[i];
                if (candidate.destMapId == botMapId || candidate.destInstance)
                    continue;

                if (best < 0)
                {
                    best = static_cast<int>(i);
                    continue;
                }

                PortalCandidate const& chosen = candidates[best];
                bool better = false;
                if (candidate.destHostileLevel != chosen.destHostileLevel)
                    better = candidate.destHostileLevel < chosen.destHostileLevel;
                else if (candidate.destCapital != chosen.destCapital)
                    better = candidate.destCapital;
                else if (candidate.walkDistanceYd != chosen.walkDistanceYd)
                    better = candidate.walkDistanceYd < chosen.walkDistanceYd;
                else
                    better = candidate.entry < chosen.entry;

                if (better)
                    best = static_cast<int>(i);
            }
            return best;
        }
    }
}
