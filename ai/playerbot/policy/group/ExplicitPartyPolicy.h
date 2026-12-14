#pragma once

namespace ai
{
    // Pure rules for bot-only parties formed explicitly via `.tb party`:
    // these groups stay intact across the orphaned-party sweep until the group
    // disbands or a real player joins or leaves. Kept core-free so the rules
    // compile standalone.

    inline bool ShouldMarkExplicitParty(bool groupFormed, bool anyMemberJoined, bool groupHasRealPlayer)
    {
        return groupFormed && anyMemberJoined && !groupHasRealPlayer;
    }

    inline bool ShouldClearExplicitPartyOnMemberAdd(bool memberIsBot)
    {
        return !memberIsBot;
    }

    inline bool ShouldClearExplicitPartyOnMemberRemove(bool memberIsBot)
    {
        return !memberIsBot;
    }

    inline bool ShouldKeepExplicitParty(bool explicitParty)
    {
        return explicitParty;
    }
}
