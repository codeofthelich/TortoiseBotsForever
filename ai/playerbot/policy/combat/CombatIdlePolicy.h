#pragma once

#include <cstdint>
#include <cstddef>

namespace ai
{
    // How long the engine may sit in combat state with no fight before it
    // leaves: long enough to bridge a real pull's quiet seconds (ranged
    // opener flight, CC landing, target switching, pet still walking in),
    // short enough that a wedged bot is back travelling within a minute.
    constexpr std::uint32_t COMBAT_IDLE_EXIT_SECONDS = 30;

    // Facts about one held order target, read off the world by the glue.
    struct CombatOrderFacts
    {
        // Target resolves, is alive, and is hostile to the bot.
        bool liveHostile = false;
        // Target is really fighting: victim/threat on the bot, its pet, or
        // a groupmate, or it is the bot's explicit attack order still being
        // walked to (in range, bot moving).
        bool engaged = false;
    };

    // An order holds combat only while it is a live hostile AND engaged. A
    // stale order on a far, idle, unreachable or evading mob stops vetoing
    // combat end; the idle clock below then releases the engine.
    inline bool CombatOrderHolds(bool liveHostile, bool engaged)
    {
        return liveHostile && engaged;
    }

    inline bool CombatIdleExitDue(bool coreInCombat, bool hasAttackers,
        bool orderHolds, std::uint32_t idleSeconds)
    {
        if (coreInCombat || hasAttackers || orderHolds)
            return false;
        return idleSeconds >= COMBAT_IDLE_EXIT_SECONDS;
    }

    // A target already fighting someone else is not a fight the bot walked
    // into unless the bot is still closing on it. A standing bot beside a mob
    // that is fighting another player or bot is scenery: holding combat on it
    // leaves the engine in combat with no victim once the bot arrives
    // (issue #1190: a Deathknell zombie killed by another bot within sight).
    inline bool WalkedIntoFight(bool botClosing, bool targetInCombat,
        bool targetHasVictim, bool targetInSight)
    {
        return botClosing && targetInCombat && targetHasVictim && targetInSight;
    }

    // The whole combat-end veto, after the world reads: any attacker that is
    // not one of the bot's own orders, or an engaged order, holds combat. A
    // stale order exits at once when no order is held, and after the idle
    // window when one is - unless the core still calls the bot in combat.
    // The attack/pull/explicit guids are excluded from the attacker check by
    // the glue: "attackers" lists them back while they resolve, so a raw
    // veto would hold combat on the very order the idle exit must clear.
    inline bool CombatEndDue(bool hasForeignAttackers, bool orderHolds,
        bool staleOrder, bool coreInCombat, std::uint32_t idleSeconds)
    {
        if (hasForeignAttackers || orderHolds)
            return false;
        if (!staleOrder)
            return true;
        return CombatIdleExitDue(coreInCombat, false, false, idleSeconds);
    }

    // How long the core combat flag may stand with the engine already out of
    // combat and nothing fighting the bot before DoNextAction ends it: long
    // enough for an opener's flight or a fresh aggro to show as a victim,
    // short enough that travel and host orders stop waiting on a lie.
    constexpr std::uint32_t STALE_COMBAT_FLAG_DROP_SECONDS = 15;

    // The engine leaves combat when nothing holds it, but the core flag comes
    // from combat references and can outlive the fight: a mob that only holds
    // the bot on its threat list, or one fighting the bot's totem. Every
    // IsInCombat waiter (travel, host orders, movement) then parks the bot.
    // Dungeons, battlegrounds and duels keep their own combat rules and are
    // never dropped here.
    inline bool StaleCombatFlagDropDue(bool coreInCombat, bool engineInCombat,
        bool realFight, bool combatHeld, std::uint32_t staleSeconds)
    {
        if (!coreInCombat || engineInCombat || realFight || combatHeld)
            return false;
        return staleSeconds >= STALE_COMBAT_FLAG_DROP_SECONDS;
    }

    // A combat partner nobody in the group can fight: a creature that is hidden from players, or immune to players
    // (UNIT_FLAG_IMMUNE_TO_PC), and attacks nobody. Shadowfang Keep: the intro Arugal (10000) is hidden after his
    // teleport but keeps the whole party - the real player included - on his threat list at 0 threat, so nobody
    // leaves combat, eats or drinks until a wipe (live 2026-11-23 and again 2026-12-14). The fight cannot end the
    // normal way: the holder never attacks and can never be attacked.
    // A visible boss is never one: a boss in a scripted immune phase (an intermission, a flight) still owns the
    // encounter, and ending the last reference to it would make it evade and reset the fight.
    inline bool UnfightableCombatHolder(bool isCreature, bool alive, bool hasVictim, bool hidden, bool immuneToPlayers,
        bool attackableByBot, bool boss)
    {
        if (!isCreature || !alive || hasVictim)
            return false;
        if (hidden)
            return true;
        if (boss)
            return false;
        return immuneToPlayers || !attackableByBot;
    }

    // How long only unfightable holders may keep the bot in combat before their references are ended. Short: no
    // fight is going on (no victim, no self-defence target), so every second here is a party that cannot drink.
    // A hidden holder can take part in nothing: 5 s. A visible one may be a scripted pause: 30 s.
    constexpr std::uint32_t UNFIGHTABLE_COMBAT_DROP_SECONDS = 5;
    constexpr std::uint32_t UNFIGHTABLE_VISIBLE_COMBAT_DROP_SECONDS = 30;

    // Due when the bot has at least one PvE combat reference, every one of them is an unfightable holder, nothing
    // fights the bot, and that has lasted the window. Applies in dungeons too: the dungeon exemption of
    // StaleCombatFlagDropDue protects real encounters, and an unfightable holder is never one.
    inline bool UnfightableCombatDropDue(std::size_t references, bool allUnfightable, bool allHidden, bool realFight,
        std::uint32_t seconds)
    {
        if (!references || !allUnfightable || realFight)
            return false;
        return seconds >= (allHidden ? UNFIGHTABLE_COMBAT_DROP_SECONDS : UNFIGHTABLE_VISIBLE_COMBAT_DROP_SECONDS);
    }
}
