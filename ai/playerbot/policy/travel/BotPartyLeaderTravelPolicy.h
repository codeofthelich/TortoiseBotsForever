#pragma once

namespace ai
{
    // Pure gating and pacing rules for a free bot leading a bot-only party
    // (no real player master or member, no commanded group, no dungeon crew).
    // Kept core-free so the policy tests compile standalone.
    struct BotPartyFacts
    {
        bool inGroup = false;
        bool isLeader = false;
        bool freeBot = false;
        bool hasRealPlayerMaster = false;
        bool leaderIsBot = false;
        bool groupHasRealPlayer = false;
        bool inBattleground = false;
        bool dungeonCrew = false;
        bool inCommandedGroup = false;
    };

    inline bool IsInBotLedBotParty(BotPartyFacts const& facts)
    {
        return facts.inGroup && facts.leaderIsBot && !facts.hasRealPlayerMaster &&
            !facts.groupHasRealPlayer && !facts.inBattleground &&
            !facts.dungeonCrew && !facts.inCommandedGroup;
    }

    inline bool IsFreeBotLeadingBotParty(BotPartyFacts const& facts)
    {
        return IsInBotLedBotParty(facts) && facts.isLeader && facts.freeBot;
    }

    constexpr float kPartyLeaderWaitDistanceYd = 50.0f;
    constexpr float kPartyLeaderMaxTravelDistanceYd = 2500.0f;

    // Leader pauses between travel legs while any living following member
    // is on another map or beyond the wait distance (resting, fighting, or
    // catching up).
    inline bool LeaderShouldWaitForMember(bool sameMap, bool memberFollows, bool memberAlive,
        float effectiveDistanceYd)
    {
        if (!memberAlive || !memberFollows)
            return false;
        if (!sameMap)
            return true;
        return effectiveDistanceYd >= kPartyLeaderWaitDistanceYd;
    }

    // Keep routine errands local while leading a bot-only party so members
    // are not dragged across zones; outgrown-zone migration still searches wide.
    inline float PartyLeaderCapTravelDistance(bool freeBotLeadingBotParty, bool leavingOutgrownZone,
        float requestedMaxDistanceYd)
    {
        if (freeBotLeadingBotParty && !leavingOutgrownZone &&
            requestedMaxDistanceYd > kPartyLeaderMaxTravelDistanceYd)
            return kPartyLeaderMaxTravelDistanceYd;
        return requestedMaxDistanceYd;
    }
}
