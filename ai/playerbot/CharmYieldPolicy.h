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

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ai
{
    // The area radius a charmed group member keeps clear: Corrupted Blood 24328 splashes 10 yd, and one ally's blast
    // on a 5.8 k hp charmed tank is what the veto exists for.
    constexpr float kCharmedAllyAreaYd = 10.0f;

    // A creature charm that the charmer releases when the member drops below a health percentage. The member is
    // then the party's target: direct single-target damage only, above a stopping margin. The list is the whole
    // registry; other possess or damage-break charms are added here as one row each.
    struct CharmBreakRule
    {
        std::uint32_t spellId;
        std::uint32_t breakBelowPct;
    };
    constexpr CharmBreakRule kCharmBreakRules[] = {
        { 17244u, 25u }, // Possess, Baroness Anastari 10436
    };

    // The core checks the escaped member's health only on its next 1 s tick and on its own UpdateAI, so damage
    // heading for the break line needs a margin: below the sole-attacker line one damage dealer attacks, below the
    // stop line nobody does. For the 25 % Possess break that is 40 % and 30 %.
    constexpr std::uint32_t kCharmBreakSoleAttackerMarginPct = 15u;
    constexpr std::uint32_t kCharmBreakStopMarginPct = 5u;
    constexpr std::uint32_t kCharmBreakExpectedHitPct = 15u;
    constexpr std::uint32_t kCharmBreakPendingHitTtlMs = 2000u;
    // How long a possessed member in the 25-29 % band waits for pending hits or the charmer's next release check before
    // one controlled auto-attack retry is allowed.
    constexpr std::uint32_t kCharmBreakSettlePauseMs = 2000u;
    // How long a sole attacker in the < 40 % band may go without dropping the possessed member's health before the next
    // eligible candidate takes over.
    constexpr std::uint32_t kCharmBreakSoleStallMs = 4000u;

    struct CharmBreakRecoveryState
    {
        bool active = false;
        std::uint64_t targetHealth = 0;
        std::uint32_t settledSinceMs = 0;
        bool recoveryHitActive = false;
    };

    struct CharmBreakPendingHit
    {
        std::uint64_t attackerGuidLo = 0;
        std::uint64_t attackerGuidHi = 0;
        std::uint32_t expiresAtMs = 0;
        std::uint32_t damagePct = kCharmBreakExpectedHitPct;
    };

    struct CharmBreakPendingHitsState
    {
        std::vector<CharmBreakPendingHit> hits;
    };

    inline void CharmBreakPrunePendingHits(CharmBreakPendingHitsState& state, std::uint32_t nowMs)
    {
        for (std::size_t i = state.hits.size(); i > 0; --i)
        {
            if (static_cast<std::int32_t>(nowMs - state.hits[i - 1u].expiresAtMs) >= 0)
                state.hits.erase(state.hits.begin() + static_cast<std::ptrdiff_t>(i - 1u));
        }
    }

    inline void CharmBreakNotePendingHit(CharmBreakPendingHitsState& state, std::uint64_t attackerLo,
        std::uint64_t attackerHi, std::uint32_t nowMs, std::uint32_t damagePct = kCharmBreakExpectedHitPct)
    {
        CharmBreakPrunePendingHits(state, nowMs);
        std::uint32_t const expiresAtMs = nowMs + kCharmBreakPendingHitTtlMs;
        for (CharmBreakPendingHit& hit : state.hits)
        {
            if (hit.attackerGuidLo == attackerLo && hit.attackerGuidHi == attackerHi)
            {
                hit.expiresAtMs = expiresAtMs;
                if (damagePct > hit.damagePct)
                    hit.damagePct = damagePct;
                return;
            }
        }
        if (state.hits.size() >= 64u)
            state.hits.erase(state.hits.begin());
        state.hits.push_back(CharmBreakPendingHit{attackerLo, attackerHi, expiresAtMs, damagePct});
    }

    inline void CharmBreakResolvePendingHit(CharmBreakPendingHitsState& state, std::uint64_t attackerLo,
        std::uint64_t attackerHi)
    {
        for (std::size_t i = state.hits.size(); i > 0; --i)
        {
            if (state.hits[i - 1u].attackerGuidLo == attackerLo && state.hits[i - 1u].attackerGuidHi == attackerHi)
                state.hits.erase(state.hits.begin() + static_cast<std::ptrdiff_t>(i - 1u));
        }
    }

    inline std::uint32_t CharmBreakPendingDamagePct(CharmBreakPendingHitsState& state, bool activePossession,
        std::uint32_t nowMs)
    {
        if (!activePossession)
        {
            state.hits.clear();
            return 0u;
        }
        CharmBreakPrunePendingHits(state, nowMs);
        std::uint32_t total = 0u;
        for (CharmBreakPendingHit const& hit : state.hits)
        {
            if (hit.damagePct >= 100u - total)
                return 100u;
            total += hit.damagePct;
        }
        return total;
    }

    // A candidate for the sole-attacker band: the caller fills one entry per same-group member. The pick below 40 %
    // is a pure function of these entries (role and class, never a damage estimate that moves with buffs and procs),
    // so every bot that asks the same group gets the same answer and no shared book is needed.
    struct CharmedAllyAttackerCandidate
    {
        bool alive = false;
        bool inWorld = false;
        bool sameMap = false;
        bool bot = false;
        bool tank = false;
        bool healer = false;
        bool charmed = false;
        bool canEngage = true;
        bool wandUser = false;
        bool melee = false;
        bool hunter = false;
        bool rogue = false;
        std::uint64_t guidLo = 0;
        std::uint64_t guidHi = 0;
    };

    // A spell described by the shape the damage-break rule reads: only a direct, single-target, non-periodic,
    // non-channeled damage spell that is not an execute-type finisher may hit a possessed member.
    struct CharmedAllySpellShape
    {
        bool positive = false;
        bool area = false;
        bool channeled = false;
        bool controlOrInterruptMechanic = false;
        bool interruptCast = false;
        bool directDamage = false;
        bool periodicDamage = false;
        bool finisher = false;
    };

    // Whether a spell is one of the execute-type finishers: big hits held off a possessed member even in the
    // single-target damage window. Spell names are the action names the class rotations use or spell names from SpellInfo.
    inline bool CharmedAllyFinisherSpell(std::string const& spellName)
    {
        auto eqFold = [](std::string const& a, char const* b)
        {
            std::size_t i = 0;
            for (; i < a.size() && b[i] != '\0'; ++i)
            {
                unsigned char const ca = static_cast<unsigned char>(a[i]);
                unsigned char const cb = static_cast<unsigned char>(b[i]);
                unsigned char const la = (ca >= 'A' && ca <= 'Z') ? static_cast<unsigned char>(ca + ('a' - 'A')) : ca;
                if (la != cb)
                    return false;
            }
            return i == a.size() && b[i] == '\0';
        };
        static char const* const names[] = {
            "execute", "eviscerate", "envenom", "pyroblast", "fire blast", "ferocious bite",
            "hammer of wrath", "shadow word: death", "soul fire", "earth shock", "aimed shot",
            "kill shot", "arcane blast", "conflagrate", "mortal strike", "bloodthirst",
        };
        for (char const* name : names)
            if (eqFold(spellName, name))
                return true;
        return false;
    }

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

    // The health percentage below which all damage on the member stops, and below which only the sole attacker
    // continues. Simultaneous attackers and pending in-flight hits raise the margin by their combined expected damage.
    inline std::uint32_t CharmedAllyStopBelowPct(std::uint32_t breakBelowPct,
        std::uint32_t pendingDamagePct = 0u, std::uint32_t simultaneousAttackers = 1u)
    {
        if (!breakBelowPct)
            return 0;
        std::uint32_t const extra = simultaneousAttackers > 1u ? simultaneousAttackers - 1u : 0u;
        std::uint32_t const extraMargin = extra > (100u / kCharmBreakExpectedHitPct)
            ? 100u
            : extra * kCharmBreakExpectedHitPct;
        std::uint32_t pct = breakBelowPct + kCharmBreakStopMarginPct;
        pct = pct > 100u - extraMargin ? 100u : pct + extraMargin;
        pct = pct > 100u - pendingDamagePct ? 100u : pct + pendingDamagePct;
        return pct;
    }

    inline std::uint32_t CharmedAllySoleAttackerBelowPct(std::uint32_t breakBelowPct,
        std::uint32_t expectedAttackers = 1u, std::uint32_t pendingDamagePct = 0u)
    {
        if (!breakBelowPct)
            return 0;
        std::uint32_t const attackers = expectedAttackers > 1u ? expectedAttackers : 1u;
        std::uint32_t const margin = attackers > (100u / kCharmBreakSoleAttackerMarginPct)
            ? 100u
            : attackers * kCharmBreakSoleAttackerMarginPct;
        std::uint32_t pct = breakBelowPct > 100u - margin ? 100u : breakBelowPct + margin;
        pct = pct > 100u - pendingDamagePct ? 100u : pct + pendingDamagePct;
        return pct;
    }

    // Whether the bot's own AI yields this update: a creature charmed it (with the key on, or any registered
    // damage-break charm regardless of the key) and a player did not.
    inline bool CreatureCharmYields(bool keyOn, bool hasCharmer, bool charmerIsPlayer, bool damageBreakCharm = false)
    {
        return (keyOn || damageBreakCharm) && hasCharmer && !charmerIsPlayer;
    }

    // Whether a group member held by a creature's damage-break charm may be attacked now: the charm is on the table
    // and the member is at or above its stopping margin (or settled between the break line and stopping margin with
    // recovery open). The key does not gate this: the boss is untargetable until the member drops, so the party has to
    // break it whether or not DungeonRunCharmYield is on.
    inline bool CharmedAllyBreaksByDamage(bool sameGroup, bool hasCharmer, bool charmerIsPlayer,
        std::uint32_t breakBelowPct, std::uint32_t healthPct, bool recoveryAllowed = false,
        std::uint32_t pendingDamagePct = 0u, std::uint32_t simultaneousAttackers = 1u)
    {
        if (!sameGroup || !hasCharmer || charmerIsPlayer || breakBelowPct == 0)
            return false;
        if (healthPct >= CharmedAllyStopBelowPct(breakBelowPct, pendingDamagePct, simultaneousAttackers))
            return true;
        return recoveryAllowed && pendingDamagePct == 0u && healthPct >= breakBelowPct;
    }

    // Tracks a possessed member that settled in [breakBelowPct, stopBelowPct) without dropping below the break line:
    // pauses kCharmBreakSettlePauseMs for pending damage and the charmer's 1 s check, then permits a single controlled
    // hit until consumed by CharmBreakRecoveryCommit or reset by a health drop.
    inline bool CharmBreakRecoveryTick(CharmBreakRecoveryState& state, bool activePossession,
        std::uint32_t breakBelowPct, std::uint32_t healthPct, std::uint64_t health, std::uint32_t nowMs,
        std::uint32_t pendingDamagePct = 0u)
    {
        if (!activePossession || breakBelowPct == 0 ||
            healthPct >= CharmedAllyStopBelowPct(breakBelowPct, 0u, 1u) ||
            healthPct < breakBelowPct)
        {
            state = CharmBreakRecoveryState{};
            return false;
        }
        if (pendingDamagePct > 0u)
        {
            state.active = true;
            state.targetHealth = health;
            state.settledSinceMs = nowMs;
            state.recoveryHitActive = false;
            return false;
        }
        if (!state.active || health < state.targetHealth)
        {
            state.active = true;
            state.targetHealth = health;
            state.settledSinceMs = nowMs;
            state.recoveryHitActive = false;
            return false;
        }
        if (health > state.targetHealth)
            state.targetHealth = health;
        if (state.recoveryHitActive)
            return true;
        if (static_cast<std::uint32_t>(nowMs - state.settledSinceMs) >= kCharmBreakSettlePauseMs)
        {
            state.recoveryHitActive = true;
            return true;
        }
        return false;
    }

    inline void CharmBreakRecoveryCommit(CharmBreakRecoveryState& state, std::uint32_t nowMs)
    {
        if (!state.active)
            return;
        state.recoveryHitActive = false;
        state.settledSinceMs = nowMs;
    }

    // Whether this bot may attack the damage-break member at this health: a damage dealer (never the tank or a
    // healer), at or above the stopping margin (or during recovery), and inside the sole-attacker margin only when it
    // is the pick.
    inline bool CharmedAllyMayAttackWithBreak(bool sameGroup, bool hasCharmer, bool charmerIsPlayer,
        bool damageDealer, bool soleAttacker, std::uint32_t breakBelowPct, std::uint32_t healthPct,
        bool recoveryAllowed = false, std::uint32_t expectedAttackers = 1u, std::uint32_t pendingDamagePct = 0u)
    {
        if (!sameGroup || !hasCharmer || charmerIsPlayer || breakBelowPct == 0 || !damageDealer)
            return false;
        std::uint32_t const soleBelow = CharmedAllySoleAttackerBelowPct(breakBelowPct, expectedAttackers, pendingDamagePct);
        if (healthPct >= soleBelow)
            return CharmedAllyBreaksByDamage(true, true, false, breakBelowPct, healthPct, false,
                pendingDamagePct, expectedAttackers);
        if (!soleAttacker)
            return false;
        return CharmedAllyBreaksByDamage(true, true, false, breakBelowPct, healthPct, recoveryAllowed,
            pendingDamagePct, 1u);
    }

    // Whether one action aimed at that member is allowed: direct single-target damage only, inside the attack
    // window, by a damage dealer (and the sole attacker inside the sole-attacker band). Area damage, crowd control,
    // an interrupt, a taunt, a healer's spell and a damage-over-time or finisher spell are never allowed on it.
    inline bool CharmedAllyDamageBreakActionAllowed(bool singleTargetDirectDamage, bool damageDealer,
        bool soleAttacker, std::uint32_t breakBelowPct, std::uint32_t healthPct, bool recoveryAllowed = false,
        std::uint32_t expectedAttackers = 1u, std::uint32_t pendingDamagePct = 0u)
    {
        return singleTargetDirectDamage && CharmedAllyMayAttackWithBreak(true, true, false, damageDealer,
            soleAttacker, breakBelowPct, healthPct, recoveryAllowed, expectedAttackers, pendingDamagePct);
    }

    // Whether a spell shape may be cast at a possessed member: direct single-target damage only. A periodic-damage
    // aura ticks below the stop line and after the charm ends, a channel keeps ticking, and an execute-type finisher
    // can overshoot the margin in one hit.
    inline bool CharmedAllyDirectDamageSpellShape(CharmedAllySpellShape const& shape)
    {
        return !shape.positive && !shape.area && !shape.channeled &&
            !shape.controlOrInterruptMechanic && !shape.interruptCast &&
            shape.directDamage && !shape.periodicDamage && !shape.finisher;
    }

    inline bool CharmedAllyAttackerEligible(CharmedAllyAttackerCandidate const& candidate)
    {
        return candidate.canEngage && candidate.alive && candidate.inWorld && candidate.sameMap && candidate.bot &&
            !candidate.tank && !candidate.healer && !candidate.charmed;
    }

    // Lower rank is preferred; -1 cannot auto-attack and is never the pick. Below 40 % the sole attacker only
    // auto-attacks (melee white swings, a wand's Shoot, a hunter's Auto Shot): a melee non-rogue first (warrior,
    // paladin, shaman), then a wand user, then a hunter's ranged shot, then a rogue's white swings.
    inline int CharmedAllyAttackerRank(CharmedAllyAttackerCandidate const& candidate)
    {
        if (candidate.hunter)
            return 2;
        if (candidate.rogue)
            return 3;
        if (candidate.melee)
            return 0;
        if (candidate.wandUser)
            return 1;
        return -1;
    }

    inline bool CharmedAllyAttackerBetter(CharmedAllyAttackerCandidate const& left,
        CharmedAllyAttackerCandidate const& right)
    {
        int const leftRank = CharmedAllyAttackerRank(left);
        int const rightRank = CharmedAllyAttackerRank(right);
        if (leftRank != rightRank)
            return leftRank < rightRank;
        if (left.guidLo != right.guidLo)
            return left.guidLo < right.guidLo;
        return left.guidHi < right.guidHi;
    }

    // The sole attacker in the low-health band: the best eligible member by (rank, guid), never a tank, a healer, a
    // dead or off-map member, a charmed one or one with nothing to auto-attack with. A pure function of the group:
    // every bot gets the same pick on every tick. Returns -1 when no eligible member is left: the band then allows
    // nobody below 40 %.
    inline int CharmedAllySoleAttackerIndex(CharmedAllyAttackerCandidate const* candidates, std::size_t count)
    {
        if (!candidates)
            return -1;
        int best = -1;
        for (std::size_t i = 0; i < count; ++i)
        {
            if (!CharmedAllyAttackerEligible(candidates[i]) || CharmedAllyAttackerRank(candidates[i]) < 0)
                continue;
            if (best < 0 || CharmedAllyAttackerBetter(candidates[i], candidates[best]))
                best = static_cast<int>(i);
        }
        return best;
    }

    struct CharmBreakSoleTrackerState
    {
        bool active = false;
        std::uint64_t soleGuidLo = 0;
        std::uint64_t soleGuidHi = 0;
        std::uint64_t lastHealth = 0;
        std::uint32_t assignedSinceMs = 0;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> skipped;
    };

    // Deterministic sole-attacker selection with stall handoff: holds the current pick while health drops (or during
    // a settle pause when attacks are held), and reassigns to the next eligible candidate after kCharmBreakSoleStallMs
    // without damage.
    inline int CharmedAllySelectSoleAttacker(CharmBreakSoleTrackerState& state, bool activeSoleBand,
        bool attackAllowed, std::uint64_t allyHealth, std::uint32_t nowMs,
        CharmedAllyAttackerCandidate const* candidates, std::size_t count)
    {
        if (!activeSoleBand || !candidates || count == 0)
        {
            state = CharmBreakSoleTrackerState{};
            return -1;
        }
        auto isSkipped = [&](CharmedAllyAttackerCandidate const& c)
        {
            for (auto const& s : state.skipped)
                if (s.first == c.guidLo && s.second == c.guidHi)
                    return true;
            return false;
        };
        auto pickBest = [&](bool respectSkipped) -> int
        {
            int best = -1;
            for (std::size_t i = 0; i < count; ++i)
            {
                if (!CharmedAllyAttackerEligible(candidates[i]) || CharmedAllyAttackerRank(candidates[i]) < 0)
                    continue;
                if (respectSkipped && isSkipped(candidates[i]))
                    continue;
                if (best < 0 || CharmedAllyAttackerBetter(candidates[i], candidates[best]))
                    best = static_cast<int>(i);
            }
            return best;
        };

        if (!state.active)
        {
            state.active = true;
            state.lastHealth = allyHealth;
            state.assignedSinceMs = nowMs;
        }
        else if (allyHealth < state.lastHealth)
        {
            state.lastHealth = allyHealth;
            state.assignedSinceMs = nowMs;
            state.skipped.clear();
        }

        if (!attackAllowed)
        {
            state.assignedSinceMs = nowMs;
            state.lastHealth = allyHealth;
        }

        int current = -1;
        if (state.soleGuidLo != 0 || state.soleGuidHi != 0)
        {
            for (std::size_t i = 0; i < count; ++i)
            {
                if (candidates[i].guidLo == state.soleGuidLo && candidates[i].guidHi == state.soleGuidHi &&
                    CharmedAllyAttackerEligible(candidates[i]) && CharmedAllyAttackerRank(candidates[i]) >= 0 &&
                    !isSkipped(candidates[i]))
                {
                    current = static_cast<int>(i);
                    break;
                }
            }
        }

        if (current >= 0 && attackAllowed &&
            static_cast<std::uint32_t>(nowMs - state.assignedSinceMs) >= kCharmBreakSoleStallMs)
        {
            state.skipped.emplace_back(candidates[current].guidLo, candidates[current].guidHi);
            current = -1;
        }

        if (current < 0)
        {
            current = pickBest(true);
            if (current < 0 && !state.skipped.empty())
            {
                state.skipped.clear();
                current = pickBest(false);
            }
            if (current >= 0)
            {
                state.soleGuidLo = candidates[current].guidLo;
                state.soleGuidHi = candidates[current].guidHi;
                state.lastHealth = allyHealth;
                state.assignedSinceMs = nowMs;
            }
            else
            {
                state.soleGuidLo = 0;
                state.soleGuidHi = 0;
            }
        }
        return current;
    }

    // Whether a ranged sole attacker's active auto-repeat spell targets another unit and must be cancelled so
    // Shoot / Auto Shot can restart on the possessed member.
    inline bool CharmedAllyShouldCancelMismatchedRepeat(bool isSoleAttackerForPossessed, bool hasActiveRepeat,
        bool repeatTargetsPossessed)
    {
        return isSoleAttackerForPossessed && hasActiveRepeat && !repeatTargetsPossessed;
    }

    // Whether one single-target damage action may land on the possessed member now: inside the sole-attacker band
    // (below the sole-attacker line) only an auto-attack, above it any direct single-target damage.
    inline bool CharmedAllyDamageActionShapeAllowed(bool autoAttackAction, bool directDamageAction, bool soleBand)
    {
        return soleBand ? autoAttackAction : (autoAttackAction || directDamageAction);
    }

    // Whether a possessed-group-member check is worth any scan at all: a possessed member of the table's charms.
    inline bool CharmedAllyIsPossessedMember(bool sameGroup, bool hasCharmer, bool charmerIsPlayer,
        std::uint32_t breakBelowPct)
    {
        return sameGroup && hasCharmer && !charmerIsPlayer && breakBelowPct != 0;
    }

    // Whether role resolution (`IsTank` / `IsHeal`) is needed for a player target: only for a same-group member
    // holding a registered damage-break charm from a creature; unrelated, uncharmed, player-charmed or non-break
    // targets return before resolving group roles.
    inline bool CharmedAllyNeedsRoleCheck(bool sameGroup, bool hasCharmer, bool charmerIsPlayer,
        std::uint32_t breakBelowPct)
    {
        return CharmedAllyIsPossessedMember(sameGroup, hasCharmer, charmerIsPlayer, breakBelowPct);
    }

    // Whether the 64-member sole-attacker pick needs to run for this bot and possessed member: only for a damage
    // dealer inside the active sole-attacker band (< soleBelow and >= stopBelow, or [breakBelow, stopBelow) with
    // recovery open).
    inline bool CharmedAllyNeedsSoleAttacker(bool sameGroup, bool hasCharmer, bool charmerIsPlayer,
        std::uint32_t breakBelowPct, std::uint32_t healthPct, bool damageDealer, bool recoveryAllowed = false,
        std::uint32_t expectedAttackers = 1u, std::uint32_t pendingDamagePct = 0u)
    {
        if (!CharmedAllyIsPossessedMember(sameGroup, hasCharmer, charmerIsPlayer, breakBelowPct) || !damageDealer)
            return false;
        if (healthPct >= CharmedAllySoleAttackerBelowPct(breakBelowPct, expectedAttackers, pendingDamagePct))
            return false;
        return healthPct >= CharmedAllyStopBelowPct(breakBelowPct, pendingDamagePct, 1u) ||
            (recoveryAllowed && pendingDamagePct == 0u && healthPct >= breakBelowPct);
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

    // The same question for a member carrying one of the table's charms: while this bot may attack it under the
    // damage-break rule the veto is overridden (key on or off); outside the stop margin, inside the sole-attacker
    // band for a bot that is not the pick, or for a tank or healer, it is off limits. Every other charm keeps
    // CharmedAllyIsOffLimits.
    inline bool CharmedAllyOffLimitsWithBreak(bool keyOn, bool sameGroup, bool hasCharmer, bool charmerIsPlayer,
        std::uint32_t breakBelowPct, std::uint32_t healthPct, bool damageDealer, bool soleAttacker,
        bool recoveryAllowed = false, std::uint32_t expectedAttackers = 1u, std::uint32_t pendingDamagePct = 0u)
    {
        if (CharmedAllyMayAttackWithBreak(sameGroup, hasCharmer, charmerIsPlayer, damageDealer, soleAttacker,
                breakBelowPct, healthPct, recoveryAllowed, expectedAttackers, pendingDamagePct))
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

    // Whether an already-running attack or cast aimed at a group member must stop now. An auto-attack (melee swing,
    // wand Shoot, hunter Auto Shot) stops whenever the member becomes off limits (below the stop line for all, below
    // the sole-attacker line for everyone else, or any creature charm when the yield key is on). A non-auto-attack
    // harmful spell or ability (generic cast, channel, queued melee strike) also stops below the sole-attacker line,
    // because only auto-attacks may land in that band.
    inline bool CharmedAllyStopOngoingAttack(bool keyOn, bool sameGroup, bool hasCharmer, bool charmerIsPlayer,
        std::uint32_t breakBelowPct, std::uint32_t healthPct, bool damageDealer, bool soleAttacker,
        bool autoAttack, bool harmful = true, bool recoveryAllowed = false,
        std::uint32_t expectedAttackers = 1u, std::uint32_t pendingDamagePct = 0u)
    {
        if (!harmful)
            return CharmedAllyIsPossessedMember(sameGroup, hasCharmer, charmerIsPlayer, breakBelowPct);
        if (CharmedAllyOffLimitsWithBreak(keyOn, sameGroup, hasCharmer, charmerIsPlayer, breakBelowPct,
                healthPct, damageDealer, soleAttacker, recoveryAllowed, expectedAttackers, pendingDamagePct))
            return true;
        return !autoAttack && CharmedAllyIsPossessedMember(sameGroup, hasCharmer, charmerIsPlayer, breakBelowPct) &&
            healthPct < CharmedAllySoleAttackerBelowPct(breakBelowPct, expectedAttackers, pendingDamagePct);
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

    // Whether a spell's area shape can hit a protected group member: enemy area effects count; beneficial healing
    // chains (Chain Heal) jump only to friendly targets and are exempt from the enemy-area veto while keeping the
    // direct-target restriction on possessed members.
    inline bool CharmedAllyBlocksAreaShape(bool positive, bool hasEnemyAreaEffect, bool hasAnyChainOrArea)
    {
        return hasEnemyAreaEffect || (!positive && hasAnyChainOrArea);
    }

    // Whether an area action (a class blast, a thrown explosive, a tank area, the Sweeping Strikes / Blade Flurry
    // cleave toggles) stands down for one charmed member. The general charm is gated by the key; a damage-break
    // charm vetoes its member's area reach whether the key is on or off. A cleave toggle copies the bot's melee hits
    // within kCharmedAllyAreaYd of the bot, so it is judged from the bot.
    inline bool CharmedAllyAreaActionVeto(bool keyOn, bool damageBreakCharm, bool cleave, float allyToPointYd,
        float allyToBotYd, bool selfCentred)
    {
        if (!keyOn && !damageBreakCharm)
            return false;
        if (cleave)
            return allyToBotYd <= kCharmedAllyAreaYd;
        return CharmedAllyInArea(allyToPointYd, allyToBotYd, selfCentred);
    }

    // An already-active swing-copy buff (Sweeping Strikes, Blade Flurry) must be cancelled when a protected member
    // stands within proc reach so melee swings on another enemy cannot copy onto it.
    inline bool CharmedAllyShouldCancelCleaveBuff(bool keyOn, bool damageBreakCharm, bool hasCleaveBuff,
        float allyToBotYd)
    {
        return hasCleaveBuff && CharmedAllyAreaActionVeto(keyOn, damageBreakCharm, true, 0.0f, allyToBotYd, true);
    }

    // Whether a running enemy-area cast or channel centred at (x, y, z) with `spellRadius` reaches a creature-charmed
    // group member: uses the same horizontal reach and vertical cylinder bounds as the core's area target check.
    inline bool CharmedAllyRunningAreaReaches(bool keyOn, bool damageBreakCharm, float horizontalDist,
        float heightDiff, float spellRadius, float combatReach = 0.0f)
    {
        if ((!keyOn && !damageBreakCharm) || spellRadius <= 0.0f)
            return false;
        return horizontalDist <= spellRadius + combatReach && heightDiff >= -spellRadius && heightDiff <= spellRadius;
    }

    // Whether a single-target action aimed at one charmed member stands down. On a damage-break charm healing,
    // buffing and protecting the member are kept off it, as are all harmful actions except the allowed direct
    // single-target damage; on every other charm the key gates a harmful targeted action (healing stays allowed).
    inline bool CharmedAllyAimedActionVeto(bool keyOn, bool damageBreakCharm, bool healingBuffOrProtect,
        bool harmfulTargeted, bool singleTargetDirectDamage, bool damageBreakAttackAllowed)
    {
        if (damageBreakCharm)
        {
            if (healingBuffOrProtect)
                return true;
            if (!harmfulTargeted)
                return false;
            return !(damageBreakAttackAllowed && singleTargetDirectDamage);
        }
        return keyOn && harmfulTargeted;
    }
}
