#pragma once

#include <cstdint>
#include <ctime>

namespace ai
{
    // The join window an ordered pull (`.bot action pull|pullback`) puts on a
    // held DPS bot (PausePartyDpsForPull): the "wait for attack" gate, which
    // keeps the bot out of the fight until the window has run out.
    //
    // The window has its own clock. It starts at the command, restarts when
    // the pull lands or the pullback tank is back (RestampPullParty), and ends
    // when `seconds` ("wait for attack time") have passed since then, in or out
    // of combat. Combat end, death and movement orders only release the
    // anchor ("pull hold" + its stay); they never touch the window. That is
    // what keeps a chain pull's join delay (pull B ordered while A is still
    // dying keeps B's window when A's death ends the fight) and what makes the
    // window always end: it used to be ended only through the anchor marker,
    // so a window whose anchor was released first (the fight over inside the
    // join delay, a death, a follow order) stayed on for good and held the
    // bot for the join delay at the start of every later fight.
    //
    // The pull owns only what it changed:
    // - "wait for attack" in the engines it added it to (one bit per BotState
    //   engine). An engine that already had it keeps the player's own copy,
    //   and any later change to the strategy in an engine (a player's `co +`,
    //   `co -` or `~` toggle, an attack order) makes that engine's copy no
    //   longer the pull's.
    // - "wait for attack time": the value from before the first pull of a
    //   chain is put back when the window ends, so the pull's delay never
    //   replaces the player's own setting.
    //
    // Kept in memory only (PlayerbotAI). A stored snapshot never carries the
    // pull's own copies or its delay (PlayerbotDbStore::Save), and a reload
    // ends any window still running, so a relog never comes back held.
    //
    // Pure state, no core includes; exercised by tools/test_pull_join_window_policy.cpp.
    constexpr unsigned kEngageDefaultDelaySeconds = 4; // default post-combat delay for player-pull engage hold
    constexpr unsigned kEngageTimeoutSeconds = 60;     // max wait for an engage order if nothing is pulled

    struct PullJoinWindow
    {
        std::time_t start = 0;         // 0: no pull window is running
        unsigned addedEngines = 0;     // bit n: the pull added "wait for attack" to engine n
        unsigned savedWaitSeconds = 0; // "wait for attack time" before the pull
        bool leadKeyed = false;        // the run leader's pull: released on the tank's lead (PullLeadReleases), not on the timer alone
        unsigned minSeconds = 0;       // the join delay: the earliest lead release after the landing
        bool landed = false;           // Restamp(now, true) ran: the pull landed (ordinary pull) or the pullback tank is back
        bool fightStart = false;       // a fight-start hold (no pull), not a run-leader pull
        bool engage = false;           // player-pull engage hold: waiting for requester combat + delay or melee
        std::uint64_t pullerGuid = 0;  // the bot whose pull opened the window (a hunter's or rogue's own pull is not a party add)
        std::uint64_t engageRequesterGuid = 0;
        std::time_t engageCombatStart = 0;
        unsigned engageDelaySeconds = kEngageDefaultDelaySeconds;
        unsigned engageTimeoutSeconds = kEngageTimeoutSeconds;

        static unsigned EngineBit(unsigned engine) { return 1u << engine; }

        // A pull holds the bot from `now`. addedMask: the engines this pull
        // just added "wait for attack" to. previousWaitSeconds: the bot's
        // "wait for attack time" before this pull wrote its delay. A pull
        // ordered while an earlier one still runs (a chain pull) keeps that
        // pull's engines and the value from before the first one.
        void Start(std::time_t now, unsigned addedMask, unsigned previousWaitSeconds, bool leadKeyedIn = false, unsigned minSecondsIn = 0,
            bool fightStartIn = false, std::uint64_t pullerGuidIn = 0)
        {
            if (start)
                addedEngines |= addedMask;
            else
            {
                addedEngines = addedMask;
                savedWaitSeconds = previousWaitSeconds;
            }
            start = now;
            leadKeyed = leadKeyedIn;
            minSeconds = minSecondsIn;
            fightStart = fightStartIn;
            pullerGuid = pullerGuidIn;
            landed = false;
            engage = false;
            engageRequesterGuid = 0;
            engageCombatStart = 0;
            engageDelaySeconds = kEngageDefaultDelaySeconds;
            engageTimeoutSeconds = kEngageTimeoutSeconds;
        }

        void StartEngage(std::time_t now, unsigned addedMask, unsigned previousWaitSeconds,
            std::uint64_t requesterGuid, unsigned delaySeconds, unsigned timeoutSeconds)
        {
            if (start)
                addedEngines |= addedMask;
            else
            {
                addedEngines = addedMask;
                savedWaitSeconds = previousWaitSeconds;
            }
            start = now;
            leadKeyed = false;
            minSeconds = 0;
            fightStart = false;
            pullerGuid = 0;
            landed = false;
            engage = true;
            engageRequesterGuid = requesterGuid;
            engageCombatStart = 0;
            engageDelaySeconds = delaySeconds;
            engageTimeoutSeconds = timeoutSeconds;
        }

        void MarkEngageCombatStarted(std::time_t now)
        {
            if (engage && !engageCombatStart)
                engageCombatStart = now;
        }

        // The pull landed, or the pullback tank is back at the anchor: the
        // join delay runs from now.
        void Restamp(std::time_t now, bool landedNow)
        {
            if (start)
            {
                start = now;
                if (landedNow)
                    landed = true;
            }
        }

        bool Running() const { return start != 0; }

        bool Expired(std::time_t now, unsigned seconds) const
        {
            return start != 0 && now - start >= static_cast<std::time_t>(seconds);
        }

        // Whether the copy of "wait for attack" in this engine is the pull's
        // (removed when the window ends, never stored with the bot).
        bool Added(unsigned engine) const { return start != 0 && (addedEngines & EngineBit(engine)) != 0; }

        // Someone else changed "wait for attack" in these engines (added,
        // removed or toggled it): whatever is there now is not the pull's.
        void Forget(unsigned engineMask) { addedEngines &= ~engineMask; }

        // The player sets "wait for attack time" while the window runs: the
        // pull keeps its delay, and the player's value is the one that comes
        // back when the window ends. False when no window runs (set it now).
        bool DeferPlayerWaitSeconds(unsigned seconds)
        {
            if (!start)
                return false;
            savedWaitSeconds = seconds;
            return true;
        }

        void Clear()
        {
            start = 0;
            addedEngines = 0;
            savedWaitSeconds = 0;
            leadKeyed = false;
            minSeconds = 0;
            landed = false;
            fightStart = false;
            pullerGuid = 0;
            engage = false;
            engageRequesterGuid = 0;
            engageCombatStart = 0;
            engageDelaySeconds = kEngageDefaultDelaySeconds;
            engageTimeoutSeconds = kEngageTimeoutSeconds;
        }
    };

    constexpr unsigned kFightStartHoldSeconds = 4; // a fight-start hold ends this long after the fight starts at the latest
    constexpr unsigned kFightStartMinSeconds = 3;  // a fight-start hold keeps the DPS this long before "tank-first" (ta265 r4: the victim flips to the tank on its first swing, its threat lead is one hit; the elapsed clock counts whole seconds, so this releases 2.0-3.0 s after the start)
    static_assert(kFightStartMinSeconds < kFightStartHoldSeconds, "the minimum must fit in the hold");
    constexpr float kPullLeadPackYd = 30.0f;       // hostiles this close to the tank are "the pack"
    constexpr unsigned kPullLeadPanicHpPct = 60;   // tank below this: release (the kill matters more than the threat)
    constexpr unsigned kPullLeadCapSeconds = 10;   // a lead-keyed window ends this long after the landing at the latest, or the join delay when that is longer

    struct PullLeadFacts
    {
        bool landed = false;          // PullJoinWindow::landed
        unsigned elapsedSeconds = 0;  // now - window start (start is the landing once landed)
        unsigned minSeconds = 0;      // PullJoinWindow::minSeconds
        bool tankAlive = false;       // a live main tank in the group, on the bot's map
        bool tankLow = false;         // its health < kPullLeadPanicHpPct
        bool botIsVictim = false;     // a live hostile's victim is this bot
        // A live, in-combat, not crowd-controlled hostile's victim is a live
        // party member other than the tank and this bot: an add landed on the
        // party, and the careful pull is over however far it had got.
        bool partyMemberHit = false;
        unsigned packUnits = 0;       // live, in-combat, not crowd-controlled group attackers within kPullLeadPackYd of the tank
        unsigned packOnTank = 0;      // ... of them, the ones whose victim is the tank
    };

    // Why a lead-keyed window may end now, or nullptr to keep holding.
    // The cap never releases before the configured join delay: a server that
    // raises the setting past the cap still waits it out.
    inline const char* PullLeadReleaseReason(PullLeadFacts const& f)
    {
        // An add on a party member ends the careful pull at once, landed or
        // not: the tank has to take it and every held bot has to assist. A
        // pull that never landed still has nothing to wait for once somebody
        // else is being hit.
        if (f.partyMemberHit)
            return "party-add";
        // #1296: a held bot that is hit fights back, landed or not.
        if (f.botIsVictim)
            return "hit";
        // #1296: the landing was missed (the fight started another way), but the whole pack is on the tank: the
        // join delay is all there is to wait for. Before, such a pull held its DPS to the window's end.
        if (!f.landed)
            return (f.elapsedSeconds >= f.minSeconds && f.packUnits && f.packOnTank == f.packUnits) ? "tank-first" : nullptr;
        unsigned const cap = f.minSeconds > kPullLeadCapSeconds ? f.minSeconds : kPullLeadCapSeconds;
        if (f.elapsedSeconds >= cap)
            return "cap";
        if (!f.tankAlive)
            return "tank-dead";
        if (f.botIsVictim)
            return "hit";
        if (f.tankLow)
            return "tank-low";
        if (f.elapsedSeconds < f.minSeconds)
            return nullptr;
        return f.packOnTank == f.packUnits ? "tank-first" : nullptr;
    }
    inline bool PullLeadReleases(PullLeadFacts const& f) { return PullLeadReleaseReason(f) != nullptr; }

    // The tank's pull end finds the mob it pulled on it. An instant opener (a
    // paladin's Judgement) lands at the cast, and the tank's own fight takes
    // the next tick before the pull's shot poll runs again, so the pull end
    // can be the first to see the landing.
    struct PullEndLandingFacts
    {
        bool mobOnTank = false;      // the pulled mob's victim is the tank, or the tank has threat on it
        bool pullback = false;       // a pullback: the pull end narrows its window itself (RestampPullParty)
        std::uint64_t tankGuid = 0;  // the tank whose pull ended
        std::time_t landedAt = 0;    // the opener's cast, 0 when unknown (then now)
        std::time_t now = 0;
    };

    // Count that landing on a held bot's window: only the window this tank's
    // pull opened, and only if nothing saw the landing yet. It counts from
    // the landing, not from the pull end, and the window's ceiling stays where
    // it was: waitSeconds ("wait for attack time") shrinks by the time the
    // landing came after the window's start. False: nothing changed.
    inline bool PullEndLandsWindow(PullJoinWindow& w, unsigned& waitSeconds, PullEndLandingFacts const& f)
    {
        if (!f.mobOnTank || f.pullback || !f.tankGuid)
            return false;
        if (!w.Running() || w.engage || w.fightStart || w.landed || w.pullerGuid != f.tankGuid)
            return false;
        std::time_t const end = w.start + static_cast<std::time_t>(waitSeconds);
        std::time_t landedAt = f.landedAt ? f.landedAt : f.now;
        if (landedAt > f.now)
            landedAt = f.now;
        if (landedAt < w.start)
            landedAt = w.start;
        if (landedAt >= end)
            return false;
        waitSeconds = static_cast<unsigned>(end - landedAt);
        w.Restamp(landedAt, true);
        return true;
    }

    struct FightStartHoldFacts
    {
        bool runningRun = false;       // TortoiseBots::BotCommands::IsInRunningDungeonRun(bot)
        bool playerInGroup = false;    // a real player (network session) other than the bot is a live member of its group
        bool pullWindow = false;       // ai->HasPullWindow(): a run-leader pull already holds it
        bool isTank = false;           // PlayerbotAI::IsTank(bot, true) or forced role tank
        bool isHealer = false;         // PlayerbotAI::IsHeal(bot, true)
        bool tankInGroup = false;      // a live tank group member (not the bot) on the bot's map
        bool botIsVictim = false;      // a live unit in bot->GetAttackers() has the bot as victim
        bool ccMark = false;           // AI_VALUE(Unit*, "rti cc target") is set: its CC must not be held
    };
    // Why a fight start holds no DPS, or nullptr when the hold opens.
    inline const char* FightStartHoldSkipReason(FightStartHoldFacts const& f)
    {
        if (!f.runningRun)    return "no-run";
        if (f.playerInGroup)  return "player-in-group";
        if (f.pullWindow)     return "pull-window";
        if (f.isTank)         return "tank";
        if (f.isHealer)       return "healer";
        if (!f.tankInGroup)   return "no-tank";
        if (f.botIsVictim)    return "hit";
        if (f.ccMark)         return "cc-mark";
        return nullptr;
    }
    inline bool FightStartHoldOpens(FightStartHoldFacts const& f) { return FightStartHoldSkipReason(f) == nullptr; }
    struct FightStartMember
    {
        bool self = false;        // the bot itself
        bool alive = false;
        bool inWorld = false;
        bool sameMap = false;     // member->GetMapId() == bot->GetMapId()
        bool tank = false;        // PlayerbotAI::IsTank(member, true)
        bool realPlayer = false;  // member->GetSession() && member->GetSession()->HasNetworkTransport()
    };
    template <class Members>
    inline void FillFightStartGroupFacts(FightStartHoldFacts& f, Members const& members)
    {
        for (FightStartMember const& m : members)
        {
            if (m.self || !m.inWorld)
                continue;
            if (m.realPlayer)
                f.playerInGroup = true;           // alive or dead, any map: still that player's party
            if (m.alive && m.sameMap && m.tank)
                f.tankInGroup = true;
        }
    }

    struct EngageReleaseFacts
    {
        bool requesterAlive = false;      // requester is alive, in world, and on the bot's map
        bool requesterInCombat = false;   // requester is currently in combat
        bool mobInMelee = false;          // a live in-combat hostile unit is within melee range of requester or group tank
        bool botIsVictim = false;         // a live hostile's victim is this bot (self-defence)
        // A live, in-combat hostile's victim is a live party member other than
        // the requester, the tank and this bot: an add landed on the party.
        bool partyMemberHit = false;
        unsigned elapsedSinceOrder = 0;   // seconds since the engage order was issued
        unsigned timeoutSeconds = kEngageTimeoutSeconds;
        bool combatStarted = false;       // requester entered combat since the engage order
        unsigned elapsedSinceCombat = 0;  // seconds since requester entered combat
        unsigned delaySeconds = kEngageDefaultDelaySeconds;
    };

    // Why an engage hold may end now, or nullptr to keep holding.
    inline const char* EngageReleaseReason(EngageReleaseFacts const& f)
    {
        if (!f.requesterAlive)
            return "requester-gone";
        if (f.botIsVictim)
            return "hit";
        // An add on a party member ends the careful pull at once, before the
        // join delay: the tank has to take it and the held bots have to assist.
        if (f.partyMemberHit)
            return "party-add";
        if (f.mobInMelee)
            return "melee";
        if (f.combatStarted && f.elapsedSinceCombat >= f.delaySeconds)
            return "delay";
        if (!f.combatStarted && f.elapsedSinceOrder >= f.timeoutSeconds)
            return "timeout";
        if (f.elapsedSinceOrder >= f.timeoutSeconds + f.delaySeconds)
            return "timeout";
        return nullptr;
    }

    inline bool EngageReleases(EngageReleaseFacts const& f) { return EngageReleaseReason(f) != nullptr; }
}
