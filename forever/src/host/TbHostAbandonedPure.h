// Pure rules of the abandoned-instance sweeps and of the master's map change out of an instance:
// which bot may be evacuated from an instance it was left in, which bot has no business in a bot-only
// group, and which owned bot follows its player out. Core-free, so tools/test_abandoned_instance_policy.cpp
// exercises it standalone; the live sweep and the map-change hook are host/TbHostAbandoned.cpp.
#pragma once

#include "../../../ai/playerbot/policy/group/ExplicitPartyPolicy.h"

#include <cstdint>

namespace tbhost
{
namespace abandoned
{

struct InstanceFacts
{
    bool headless = false;
    bool poolOrAutonomous = false;
    bool inWorld = false;
    bool beingTeleported = false;
    bool inBattleground = false;
    bool onInstanceMap = false;
    bool hired = false;
    bool pinned = false;
    bool dungeonCrew = false;
    bool groupHasRealPlayer = false;
    bool hasMaster = false;
    bool masterInSameInstance = false;
    // Never read: a dead bot is evacuated too, and the sweep revives it. Kept in the facts so a test
    // can say the answer is the same either way.
    bool alive = false;
};

inline bool IsAbandonedInInstance(InstanceFacts const& f)
{
    if (!f.headless || !f.inWorld || f.beingTeleported ||
        f.inBattleground || !f.onInstanceMap)
        return false;
    if (!f.poolOrAutonomous)
        return false;
    if (f.hired || f.pinned || f.dungeonCrew)
        return false;
    if (f.groupHasRealPlayer)
        return false;
    if (f.hasMaster && f.masterInSameInstance)
        return false;
    return true;
}

inline bool GraceElapsed(std::int64_t firstSeenSec, std::int64_t nowSec, std::uint32_t graceSec)
{
    if (graceSec == 0 || nowSec < firstSeenSec)
        return false;
    return static_cast<std::uint64_t>(nowSec - firstSeenSec) >= graceSec;
}

struct GroupFacts
{
    bool headless = false;
    bool poolOrAutonomous = false;
    bool inWorld = false;
    bool beingTeleported = false;
    bool inBattleground = false;
    bool hasMaster = false;
    bool hired = false;
    bool pinned = false;
    bool dungeonCrew = false;
    bool commandedGroup = false;
    bool explicitParty = false;
    bool inGroup = false;
    bool groupHasRealPlayer = false;
    // Never read: a dead bot is judged like a living one.
    bool alive = false;
};

inline bool IsOrphanedInBotGroup(GroupFacts const& f)
{
    if (!f.headless || !f.inWorld || f.beingTeleported || f.inBattleground)
        return false;
    if (!f.poolOrAutonomous || f.hasMaster)
        return false;
    if (f.hired || f.pinned || f.dungeonCrew || f.commandedGroup)
        return false;
    if (!f.inGroup || f.groupHasRealPlayer)
        return false;
    if (ai::ShouldKeepExplicitParty(f.explicitParty))
        return false;
    return true;
}

struct MapChangeFacts
{
    bool playerReal = false;
    bool playerInWorld = false;
    bool playerOnInstanceMap = false;
    bool botInWorld = false;
    bool botBeingTeleported = false;
    bool botOnInstanceMap = false;
    bool commanded = false;
    bool dungeonCrew = false;
};

inline bool ShouldFollowOutOfInstance(MapChangeFacts const& f)
{
    if (!f.playerReal || !f.playerInWorld || f.playerOnInstanceMap)
        return false;
    if (!f.botInWorld || f.botBeingTeleported || !f.botOnInstanceMap)
        return false;
    // A remote commander keeps its bots where they are, and a run's crew is bound to the instance.
    if (f.commanded || f.dungeonCrew)
        return false;
    return true;
}

} // namespace abandoned
} // namespace tbhost
