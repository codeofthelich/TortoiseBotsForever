#pragma once

#include <cstdint>

namespace ai
{
    // Group-hygiene gate (grouphygiene, SOC-G2).
    //
    // Donor mod-playerbots far-away leave for grouped bots: a bot that
    // shares no map with its group master, or stands more than twice the
    // RPG roam distance away, cannot contribute to the group and should
    // leave it.
    //
    // Pure decision rule, no core includes: the caller (LeaveFarAwayAction)
    // passes the already-known map sameness and distance, and the rule only
    // renders the verdict. Map sameness short-circuits first inside the
    // rule; the caller reads the master through the live-resolved group
    // master pointer (never raw group iteration).

    // SOC-G2: leave when the group cannot be contributed to.
    inline bool GroupFarAwayLeave(bool sameMap, float distance2d, float rpgDistance)
    {
        if (!sameMap)
            return true;
        return distance2d >= 2 * rpgDistance;
    }

    // Grace window before a member of a bot-led bot-only party leaves over a
    // map split, giving follow or host catch-up time to reunite them.
    constexpr std::int64_t kBotPartyCrossMapLeaveSeconds = 300;

    // Members of a bot-led bot-only party stay together across same-map travel
    // and leader pauses; they only leave via far-away after a sustained map split.
    inline bool BotPartyFarAwayLeave(bool isLeader, bool sameMap, std::int64_t crossMapElapsedSec)
    {
        if (isLeader || sameMap)
            return false;
        return crossMapElapsedSec >= kBotPartyCrossMapLeaveSeconds;
    }

    // Issue #1014: a hired companion, a bot in a group a commander has
    // bound, or a bot of a dungeon crew (the Dungeon activity lease) never
    // leaves its group on its own (the same guard the "master left the party"
    // roll has). The hire ends through the hire lifecycle, the binding through
    // its release, and the crew through its owner.
    inline bool FarAwayLeaveAllowed(bool hired, bool inCommandedGroup, bool dungeonCrew)
    {
        return !hired && !inCommandedGroup && !dungeonCrew;
    }

    // A crew's open slot belongs to the crew's owner, so a crew bot never
    // invites a stranger or a guildmate on its own.
    inline bool RandomGroupInviteAllowed(bool dungeonCrew)
    {
        return !dungeonCrew;
    }

    // A repop (the graveyard teleport after a long stuck, a fall or too many
    // deaths) takes a bot without a real player master out of its group, unless
    // it belongs to a dungeon crew or a bot-led bot-only party.
    inline bool RepopLeavesGroup(bool realPlayerMaster, bool dungeonCrew, bool botLedBotParty = false)
    {
        return !realPlayerMaster && !dungeonCrew && !botLedBotParty;
    }
}
