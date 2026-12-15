#pragma once

// Rules for a bot a creature has charmed (Hakkar's Cause Insanity 24327, Will of Hakkar 24178, Baroness Anastari's
// Possess 17244) and for the actions the party must not put on such a member. Tested in
// tools/test_charm_yield_policy.cpp; callers pass plain numbers, so this header stays free of core includes.
//
// Why a creature's charm is different from a player's: the core's charm handler (SpellAuras.cpp HandleModCharm)
// installs a PlayerControlledAI as i_AI for both (SetControlledBy, Player.cpp:23109-23113, for a creature; a direct
// `new` for a player) and never replaces the bot's PlayerbotAI, so without the yield both AIs drive the same player.
// The key stays creature-only: the dungeon rows are creature charms (Hakkar's Cause Insanity 24327), a player's mind
// control is a PvP case outside them. ServerFacade::IsCharmed cannot answer it: its MANGOS branch counts player
// charmers only, and other callers depend on that.

#include <cstdint>

namespace ai
{
    // The area radius a charmed group member keeps clear: Corrupted Blood 24328 splashes 10 yd, and one ally's blast
    // on a 5.8 k hp charmed tank is what the veto exists for.
    constexpr float kCharmedAllyAreaYd = 10.0f;

    // A creature charm that the charmer releases when the member drops below a health percentage. The member is
    // then the party's target: single-target damage only, while its hp is at or above the break line. The list is the
    // whole registry; other possess or damage-break charms are added here as one row each.
    struct CharmBreakRule
    {
        std::uint32_t spellId;
        std::uint32_t breakBelowPct;
    };
    constexpr CharmBreakRule kCharmBreakRules[] = {
        { 17244u, 25u }, // Possess, Baroness Anastari 10436
    };

    // The break line of one spell, 0 for a charm that does not break on damage.
    inline std::uint32_t CharmBreakBelowPct(std::uint32_t spellId)
    {
        for (CharmBreakRule const& rule : kCharmBreakRules)
            if (rule.spellId == spellId)
                return rule.breakBelowPct;
        return 0;
    }

    // The break line of the first damage-break charm on a unit; `hasAura(spellId)` tells which posses it holds.
    template <class HasAura>
    inline std::uint32_t HeldCharmBreakBelowPct(HasAura const& hasAura)
    {
        for (CharmBreakRule const& rule : kCharmBreakRules)
            if (hasAura(rule.spellId))
                return rule.breakBelowPct;
        return 0;
    }

    // Whether the bot's own AI yields this update: the key is on, a creature charmed it, and a player did not.
    inline bool CreatureCharmYields(bool keyOn, bool hasCharmer, bool charmerIsPlayer)
    {
        return keyOn && hasCharmer && !charmerIsPlayer;
    }

    // Whether a group member held by a creature's damage-break charm may be attacked now: the charm is on the table and
    // the member is at or above its break line. The key does not gate this: the boss is untargetable until the member
    // drops, so the party has to break it whether or not DungeonRunCharmYield is on.
    inline bool CharmedAllyBreaksByDamage(bool sameGroup, bool hasCharmer, bool charmerIsPlayer,
        std::uint32_t breakBelowPct, std::uint32_t healthPct)
    {
        return sameGroup && hasCharmer && !charmerIsPlayer && breakBelowPct != 0 && healthPct >= breakBelowPct;
    }

    // Whether one action aimed at that member is allowed: single-target damage only, and only until the member reaches
    // the break line. Area damage, crowd control, an interrupt, a taunt or a heal is never allowed on it.
    inline bool CharmedAllyDamageBreakActionAllowed(bool singleTargetDamage, std::uint32_t breakBelowPct,
        std::uint32_t healthPct)
    {
        return singleTargetDamage && breakBelowPct != 0 && healthPct >= breakBelowPct;
    }

    // Whether a group member a creature is charming is off limits to this bot: never a target pick, an attack, a
    // harmful cast (damage, interrupt, stun, silence, CC) or a pet order. The core turns the member hostile for the
    // ten seconds of the charm, so the ordinary friendly and attacker checks let the raid kill it (Hakkar's Cause
    // Insanity 24327: five charmed DPS were killed by their own raid 3-7 s after the charm). Only a creature's charm
    // counts: a player's mind control is a PvP case outside the dungeon rows. Healing such a member stays allowed,
    // and a member of another group is an ordinary enemy.
    inline bool CharmedAllyIsOffLimits(bool keyOn, bool sameGroup, bool hasCharmer, bool charmerIsPlayer)
    {
        return keyOn && sameGroup && hasCharmer && !charmerIsPlayer;
    }

    // The same question for a member carrying one of the table's charms: while it is at or above its break line the
    // damage-break rule overrides the veto (key on or off); below the line it is off limits so damage stops at once,
    // still key on or off. Every other charm keeps CharmedAllyIsOffLimits.
    inline bool CharmedAllyOffLimitsWithBreak(bool keyOn, bool sameGroup, bool hasCharmer, bool charmerIsPlayer,
        std::uint32_t breakBelowPct, std::uint32_t healthPct)
    {
        if (CharmedAllyBreaksByDamage(sameGroup, hasCharmer, charmerIsPlayer, breakBelowPct, healthPct))
            return false;
        if (breakBelowPct != 0 && sameGroup && hasCharmer && !charmerIsPlayer)
            return true;
        return CharmedAllyIsOffLimits(keyOn, sameGroup, hasCharmer, charmerIsPlayer);
    }

    // Whether the member forbids a harmful action that is not the allowed single-target damage (area damage, CC,
    // interrupt, snare, taunt, pet attack): the damage-break charm is one regardless of the key; every other charm
    // keeps the key. A heal is not harm and the heal pick has its own rule.
    inline bool CharmedAllyForbidsHarmful(bool keyOn, bool sameGroup, bool hasCharmer, bool charmerIsPlayer,
        std::uint32_t breakBelowPct)
    {
        if (breakBelowPct != 0 && sameGroup && hasCharmer && !charmerIsPlayer)
            return true;
        return CharmedAllyIsOffLimits(keyOn, sameGroup, hasCharmer, charmerIsPlayer);
    }

    // Whether a pet stands down: while a creature is charming a group member, the pet cannot be trusted to stay off
    // that member. The core's PetAI attacks back on its own when the charmed member hits the pet or its owner, and it
    // keeps an attack it already started; refusing the PlayerbotAI's pet order is not enough, and the swing timer is
    // not reset by AttackStop, so a per-tick stop alone would still let a swing through on every re-acquire. The pet
    // (and the guardians) are therefore parked passive and their combat cleared for as long as such a member is up.
    inline bool CharmedAllyParksPet(bool keyOn, bool charmedAllyUp, bool damageBreakAllyUp = false)
    {
        return charmedAllyUp && (keyOn || damageBreakAllyUp);
    }

    // Whether one group member (the bot itself included) holds the pet hold up: it is alive, in the world, on the
    // bot's map and a creature (not a player) charms it. The bot's own charm counts: its pet and guardians are
    // controlled units of their own that keep an attack under way or assist the charmed owner against the group, so
    // they stand down for the bot's own charm exactly as for a charmed neighbour's.
    inline bool MemberHoldsPetHold(bool alive, bool inWorld, bool sameMap, bool hasCharmer, bool charmerIsPlayer)
    {
        return alive && inWorld && sameMap && hasCharmer && !charmerIsPlayer;
    }

    // Whether an area action stands down for the charmed member: its effect point (or the bot itself, for a
    // self-centred blast) lies within kCharmedAllyAreaYd of the member. `allyToPointYd` is only read for a
    // point-centred action and `allyToBotYd` only for a self-centred one.
    inline bool CharmedAllyInArea(float allyToPointYd, float allyToBotYd, bool selfCentred)
    {
        return (selfCentred ? allyToBotYd : allyToPointYd) <= kCharmedAllyAreaYd;
    }

    // Whether one action stands down for the charmed member it would reach: an area action whose reach includes it,
    // or a harmful single-target action aimed at it. Healing, buffing, curing and protecting the member are not harm
    // and stay allowed (the callers decide those before they ask this rule).
    inline bool CharmedAllyVetoes(bool keyOn, bool areaReachesMember, bool harmfulAimedAtMember)
    {
        return keyOn && (areaReachesMember || harmfulAimedAtMember);
    }
}
