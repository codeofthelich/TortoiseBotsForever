#pragma once

#include <cstdint>

// Pure decision rules for the wand casters (mage, priest, warlock).
//
// ForeverCore wand mechanics (checked in the core source):
//  - Wand Shoot is spell 5019 (`ClassicAutoShot::WandShootSpellId`,
//    Spells/ClassicAutoShot.h:39). It is an auto-repeat ranged spell
//    (`SPELL_ATTR2_AUTO_REPEAT` -> `SpellInfo::IsAutoRepeatRangedSpell`), and
//    `Unit::_UpdateAutoRepeatSpell` fires it on the ranged swing timer.
//  - Every auto-repeat shot is created with `TRIGGERED_IGNORE_GCD`
//    (Entities/Unit/Unit.cpp:3409). `Spell::prepare` skips
//    `TriggerGlobalCooldown` for that flag (Spells/Spell.cpp:3685-3687) and
//    `Spell::CheckCast` skips the GCD refusal (Spells/Spell.cpp:6143), so a
//    wand shot neither waits for nor places the global cooldown. It can fire
//    during the bot's own GCD and never keeps a caster spell "not ready".
//  - Starting any other spell interrupts the running wand in
//    `Unit::SetCurrentCastSpell` (Entities/Unit/Unit.cpp:3461-3464; Auto Shot
//    75 is the only exception). A spell does not need the wand stopped
//    first, and a running wand does not block it.
//
// The old Turtle rule (each wand shot put the GCD on the shooter for the
// whole swing, so the engine had to stop the wand before casting or healing)
// therefore does not apply: ShouldStopWandToCast only stops the wand when a
// grouped healer's HealerMayWand no longer allows it (the auto-repeat would
// otherwise keep running on its own). The spell probes stay for the trigger
// API, but no probe result asks for a wand stop.
//
// No core includes: the class triggers translate game state into these
// plain inputs, so the rules stay testable in tools/test_wand_policy.cpp.

namespace ai
{
    // Wand Shoot spell on ForeverCore (ClassicAutoShot.h:39).
    constexpr std::uint32_t WAND_SHOOT_SPELL_ID = 5019;

    // ForeverCore's Classic 1.60 wand wind-up refuses the first Shoot (5019)
    // probe: Spell::CheckCast answers SPELL_FAILED_DONT_REPORT while the
    // ranged swing timer is not ready (Spells/Spell.cpp:6123-6124) and until
    // the repeat itself is running behind 500 ms of standing still
    // (Spells/Spell.cpp:6128-6129, Entities/Unit/Unit.cpp:3594-3606:
    // IsClassicAutoShotWindupDone is false whenever CURRENT_AUTOREPEAT_SPELL
    // is not 5019). Spell::prepare still installs the repeat before returning
    // that result (Spells/Spell.cpp:3598-3601), starts the wind-up
    // (Entities/Unit/Unit.cpp:3493-3501), and finish() keeps the repeat in
    // SPELL_STATE_IDLE (Spells/Spell.cpp:4488-4490) so
    // Unit::_UpdateAutoRepeatSpell fires it once the wind-up elapses
    // (Entities/Unit/Unit.cpp:3377-3410). DONT_REPORT for a usable wand is
    // therefore the normal "Shoot started" answer, not a refusal; any other
    // result (or a missing/broken wand) still blocks.
    inline bool WandShootStartAccepted(std::uint32_t spellId, bool wandUsable,
        bool autoRepeatRangedSpell, bool resultDontReport)
    {
        return spellId == WAND_SHOOT_SPELL_ID && wandUsable && autoRepeatRangedSpell && resultDontReport;
    }

    // How a spell probe (PlayerbotAI::CanCastSpell with its result) came out.
    enum class WandSpellProbe
    {
        Castable,           // the cast would go out now
        GlobalCooldownOnly, // refused with SPELL_FAILED_NOT_READY: the GCD
        Blocked             // anything else: mana, unknown spell, not wanted...
    };

    // What the trigger can read on the caster and target without CheckCast.
    // The core answers SPELL_FAILED_NOT_READY for the GCD before it looks at
    // any of these (Spell::CheckCast: GCD, then form, line of sight, and
    // CheckCasterAuras for silence), and a player's school lockout is a
    // per-spell cooldown that the bot-side probe also reports as NOT_READY.
    // NOT_READY alone cannot tell the bot's own GCD from a silenced,
    // locked-out, wrong-form or out-of-sight spell.
    struct WandCastBlockers
    {
        bool silenced = false;      // silence (or pacify) flag for the spell's prevention type
        bool lockedOut = false;     // the spell's school is locked out, or the spell has a cooldown of its own
        bool wrongForm = false;     // the caster's shapeshift form forbids the spell
        bool noLineOfSight = false; // the target is out of line of sight
    };

    // Turn a probe (castable now / refused with NOT_READY / refused for
    // anything else) plus the blockers above into a WandSpellProbe. Any
    // blocker makes it Blocked: stopping the wand for a spell that still
    // cannot go out would only restart the wand one swing later. A probe
    // that is "castable" is checked too, because the probe ignores range
    // and so passes a line-of-sight failure.
    inline WandSpellProbe ClassifyWandSpellProbe(bool castable, bool notReady, WandCastBlockers const& blockers)
    {
        if (!castable && !notReady)
            return WandSpellProbe::Blocked;
        if (blockers.silenced || blockers.lockedOut || blockers.wrongForm || blockers.noLineOfSight)
            return WandSpellProbe::Blocked;
        return castable ? WandSpellProbe::Castable : WandSpellProbe::GlobalCooldownOnly;
    }

    struct WandState
    {
        bool wandAutoRepeat;      // current auto-repeat spell is a wand shot
        WandSpellProbe bestNuke;  // best probe over the class's nukes (ForeverCore: never stops the wand)
        bool keepWandForThreat;   // raid row "has aggro -> shoot" owns this
        bool noManaRowActive;     // wand low-mana row owns this (ForeverCore: never stops the wand)
        // Best probe over the heals a heal row wants now (priest only;
        // Blocked when nobody needs one). Kept for the trigger API; on
        // ForeverCore a wanted heal never needs the wand stopped first.
        WandSpellProbe bestHeal = WandSpellProbe::Blocked;
        // The "threat" multiplier zeroes the nukes ("high threat" active):
        // the next tick would fall back to the wand anyway, so stopping it
        // only ping-pongs (stop, wait one swing, "shoot" again).
        bool nukeThreatVetoed = false;
        // A grouped healer whose wand HealerMayWand no longer allows (a
        // party member needs a heal, or the wand's mob is not fighting the
        // party): the wand goes, whatever the spell probes say. The same
        // rule keeps "shoot" from starting it again, so this never
        // ping-pongs.
        bool healerMustStop = false;
        // The mana-short row ("<filler> unaffordable" -> shoot, mage) owns
        // this wand: both the filler nuke and the arcane/fire fallback
        // Frostbolt cost more than the mana left. While either is affordable
        // its row casts it, so the wand goes.
        bool manaShortRowActive = false;
    };

    inline bool ShouldStopWandToCast(WandState const& state)
    {
        if (!state.wandAutoRepeat)
            return false;
        // ForeverCore wand shots place no GCD and any cast breaks the wand
        // itself (see the header): a castable or GCD-only spell is never a
        // reason to stop it first. Only the healer gate can veto the wand.
        return state.healerMustStop;
    }

    // When a grouped healer may wand at all (heal spec in a group; a bot
    // outside a group or without a heal spec is never held back here).
    //
    // mod-playerbots puts every healer damage row, the wand included, under
    // HealerShouldAttackTrigger, which is off while any party member is under
    // the almost-full line: a healer never wands while somebody needs a heal.
    // Here the "healer should wand" row asks the same, but a queued "shoot"
    // outlives the trigger by up to ExpireActionTime (5 s), and a running
    // auto-repeat keeps shooting even when no row picks it again (Uldaman
    // 2026-10-14: the priest wanded at 4000+ mana while the tank went from
    // 81 % to 46 %). The shoot action and the "healer wand not allowed" stop
    // both ask this rule, so the wand neither starts nor keeps running then.
    //
    // The wand's mob must also be fighting the party already (a member or
    // the healer itself): a healer that opens on a fresh mob pulls it onto
    // itself (same run: the priest wanded a mob the tank had not touched
    // yet, took it, and spent the next seconds on Fade instead of heals).
    //
    // Below the healer wand-mana reserve the wand is all the healer has
    // left, so it may wand an engaged mob whoever is hurt.
    //
    // Never held back (mod-playerbots HealerShouldAttackTrigger escape,
    // GenericTriggers.cpp:348): no other group member near (within
    // SightDistance) - a player who ran off, a group spread over the map:
    // the healer fights like a solo bot. Nor on the target of an explicit
    // attack order to this bot (player control first).
    struct HealerWandGate
    {
        bool groupedHealer = false;   // heal spec, in a group
        bool memberNeedsHeal = false; // a party member in heal reach is under the almost-full line, or the healer under the low line
        bool noMana = false;          // under the healer wand-mana reserve
        bool targetEngaged = false;   // the wand's mob is attacking the healer or another party member
        bool aloneNear = false;       // no other live group member within SightDistance
        bool explicitOrder = false;   // the wand's mob is this bot's explicit attack target
        bool healOnly = false;        // the run leader keeps this healer to heals (PlayerbotAI::RunHealOnly)
        bool pullHold = false;        // the pull's own join window runs: heal, never wand
    };

    inline bool HealerMayWand(HealerWandGate const& gate)
    {
        if (!gate.groupedHealer || gate.aloneNear || gate.explicitOrder)
            return true;
        // The run leader's healer heals: no wand at all (Uldaman run 4: the
        // priest drew the camp's aggro with Holy Fire, Mind Blast and the wand).
        // The pull's own join window: heal, never wand.
        if (gate.healOnly || gate.pullHold)
            return false;
        if (!gate.targetEngaged)
            return false;
        if (gate.noMana)
            return true;
        return !gate.memberNeedsHeal;
    }

    // Combine two spell probes: the better outcome wins.
    inline WandSpellProbe BetterWandSpellProbe(WandSpellProbe a, WandSpellProbe b)
    {
        if (a == WandSpellProbe::Castable || b == WandSpellProbe::Castable)
            return WandSpellProbe::Castable;
        if (a == WandSpellProbe::GlobalCooldownOnly || b == WandSpellProbe::GlobalCooldownOnly)
            return WandSpellProbe::GlobalCooldownOnly;
        return WandSpellProbe::Blocked;
    }

    // The mana-short wand row ("<nuke> unaffordable" -> shoot, mage): the
    // filler nuke has no "shoot" fallback any more, so without this row a
    // mage with too little mana for its nuke but above the wand-mana
    // threshold stood still. Wand exactly when the mana is short: never for
    // the GCD, the threat veto or any other refusal. The nuke is the spec's
    // filler (the default action: Frostbolt, Fireball, Arcane Missiles): a
    // cheaper spell no row casts as filler would not keep the mage busy
    // either. When the filler is not known (cost 0) the wand low-mana row is
    // all there is.
    inline bool NukeUnaffordable(bool hasManaPool, std::uint32_t mana, std::uint32_t nukeCost)
    {
        return hasManaPool && nukeCost && mana < nukeCost;
    }

    // #1119: a filler the target reflects (or is immune to) wands too, as
    // SpellReflectPolicy.h promises ("the rotation uses a wand, melee or
    // another target"). The reflect veto answers SPELL_FAILED_IMMUNE, which
    // the rotation reads as a refusal and falls through to the "<filler>
    // unaffordable" row; that row must act for this refusal as well as for
    // too little mana, so its trigger asks this rule.
    inline bool WandForUnusableNuke(bool manaShort, bool fillerImmune)
    {
        return manaShort || fillerImmune;
    }

    // The row that answers an immune filler queues Frostbolt then the wand,
    // so the immune side owns the wand only once Frostbolt is refused the
    // same way: arcane/fire cast Frostbolt instead of wanding, while frost's
    // filler is Frostbolt already (and its rotation has no other nuke to
    // fall back to, so it must not stop the wand every swing).
    inline bool ImmuneRowOwnsWand(bool fillerImmune, bool frostboltImmune, bool fillerIsFrostbolt)
    {
        return fillerImmune && (fillerIsFrostbolt || frostboltImmune);
    }

    // The raid row "has aggro -> shoot" (mage and warlock raid strategies)
    // and the wand stops that leave it alone ask the same question: a real
    // raid group, and the bot holds its target's aggro. The "raid" class
    // strategies are on in every dungeon (PlayerbotAI::IsInRaid counts any
    // instance map), so the row must check the group itself; a 5-man party
    // in Zul'Farrak is not a raid group.
    inline bool RaidAggroWandRow(bool inRaidGroup, bool hasAggro)
    {
        return inRaidGroup && hasAggro;
    }

    // What is left of a cooldown of durationMs that started at startMs, at
    // nowMs (WorldTimer::getMSTime() values; uint32 wrap-safe).
    inline std::uint32_t CooldownRemainingMs(std::uint32_t startMs, std::uint32_t durationMs, std::uint32_t nowMs)
    {
        std::uint32_t const elapsed = nowMs - startMs;
        return elapsed < durationMs ? durationMs - elapsed : 0;
    }

    // Longest sleep "stop wand" ever asks for, whatever the inputs say.
    constexpr std::uint32_t WAND_STOP_MAX_WAIT_MS = 6000;

    // After stopping the wand, sleep out the bot's own spell GCD (if any)
    // plus the react delay. ForeverCore wand shots place no GCD, so the
    // ranged swing timer is not waited out: the next heal or cast can go out
    // immediately after the repeat is interrupted.

    // How long the AI sleeps after the "shoot" action ran (CastShootAction::Execute).
    // The donor slept the weapon delay plus a GCD (3 s for a 1.5 s wand) so the
    // bot would not re-cast Shoot and cut its own shot. Re-casting is already
    // prevented (a running wand is never re-cast), and a grouped healer must see
    // a hit within one react delay. Every other shooter (mage, warlock, shadow
    // priest, a solo healer, a bow, gun, crossbow or thrown weapon) keeps the
    // donor sleep.
    inline std::uint32_t ShootSleepMs(bool wand, bool groupedHealer, std::uint32_t weaponDelayMs, std::uint32_t reactDelayMs)
    {
        return (wand && groupedHealer) ? reactDelayMs : weaponDelayMs;
    }

    inline std::uint32_t WandStopWaitMs(std::uint32_t spellGcdRemainingMs, std::uint32_t reactDelayMs)
    {
        std::uint32_t wait = spellGcdRemainingMs > WAND_STOP_MAX_WAIT_MS ? WAND_STOP_MAX_WAIT_MS : spellGcdRemainingMs;
        return wait + reactDelayMs;
    }

    // A wand can take the damage turn only when it can actually shoot: a
    // usable (equipped, not broken) wand, a live target in line of sight and
    // in the wand's reach. Deliberately excludes the transient cast/GCD probe
    // (PlayerbotAI::CanCastSpell -> Spell::CheckCast answers NOT_READY during
    // the bot's own global cooldown, Spells/Spell.cpp:6142-6143): reading
    // that probe switched wand mode off for a GCD after every cast and let a
    // mana nuke through at low mana.
    inline bool WandCanShoot(bool wandUsable, bool targetUsable, bool inLineOfSight, bool inReach)
    {
        return wandUsable && targetUsable && inLineOfSight && inReach;
    }

    // A wand shot is started (or restarted after a cast/movement interrupted
    // the auto-repeat) only while no wand auto-repeat is running: the core
    // repeats every shot on the ranged swing timer once started
    // (Unit::_UpdateAutoRepeatSpell, Entities/Unit/Unit.cpp:3320-3411), and a
    // cast breaks the repeat itself (Unit::SetCurrentCastSpell,
    // Entities/Unit/Unit.cpp:3461-3464), so the next tick starts it again.
    inline bool WandShouldStartShoot(bool wandMode, bool wandUsable, bool autoRepeatRunning)
    {
        return wandMode && wandUsable && !autoRepeatRunning;
    }

    // Wand-mana threshold: below it a wand caster wands as its main damage
    // and keeps its mana for emergencies. DPS casters use AiPlayerbot.LowMana
    // (the existing caster "stop spending" line); healers use their own
    // reserve (AiPlayerbot.HealerWandManaPct) so healer tuning does not move
    // every other class's low-mana behaviour.
    inline bool WandLowMana(bool hasManaPool, std::uint32_t manaPct, bool healer,
        std::uint32_t lowManaPct, std::uint32_t healerWandManaPct)
    {
        if (!hasManaPool)
            return false;
        std::uint32_t const threshold = healer ? healerWandManaPct : lowManaPct;
        return manaPct < threshold;
    }

    // Solo finish with the wand: the target dies within a few wand swings,
    // so another nuke would only spend mana on a mob the free wand already
    // finishes.
    constexpr std::uint32_t WAND_FINISH_MAX_SWINGS = 3;
    inline bool FinishWithWand(bool solo, std::uint32_t targetHealth, std::uint32_t wandAverageDamage,
        std::uint32_t maxSwings = WAND_FINISH_MAX_SWINGS)
    {
        if (!solo || !targetHealth || !wandAverageDamage || !maxSwings)
            return false;
        return targetHealth <= wandAverageDamage * maxSwings;
    }

    // A mana-costing damage spell yields to the wand while either wand rule
    // owns the fight and the wand can actually shoot (the stable availability
    // test above, never the GCD-sensitive cast probe); heals, shields, buffs
    // and crowd control do not.
    inline bool WandSuppressesNuke(bool lowMana, bool finishWithWand, bool manaCostingDamageSpell, bool wandCanShoot)
    {
        return manaCostingDamageSpell && wandCanShoot && (lowMana || finishWithWand);
    }

    // AiPlayerbot.AirborneWandYieldsToNukes: a boss's "airborne -> shoot" row (Onyxia P2) sits at ACTION_HIGH; a
    // damage-dealing wand caster leaves the wand to its own class rows (wand low mana, finish with wand,
    // unaffordable). Hunters, melee classes and healer priests keep the airborne wand.
    inline bool IsWandCasterClass(std::uint8_t classId) { return classId == 5 || classId == 8 || classId == 9; } // priest, mage, warlock
    inline bool AirborneWandYields(bool keyOn, bool wandCaster, bool isHealer)
    {
        return keyOn && wandCaster && !isHealer;
    }
}
