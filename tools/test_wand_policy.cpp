// Standalone regression test for the wand rules (mage, priest, warlock):
// ForeverCore wand shots (Shoot 5019) are auto-repeat casts created with
// TRIGGERED_IGNORE_GCD: they place no GCD and any other cast interrupts the
// wand, so a castable or GCD-only spell never asks for a wand stop. Only
// the healer gate can stop a running wand. Also covers the wand-mana
// threshold and the solo finish-with-wand rule.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_wand_policy.cpp -o /tmp/test_wand_policy
//   /tmp/test_wand_policy

#include "../ai/playerbot/WandPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace ai;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

int main()
{
    using P = WandSpellProbe;

    // Wand Shoot spell id on ForeverCore (ClassicAutoShot::WandShootSpellId).
    CHECK(WAND_SHOOT_SPELL_ID == 5019);

    // ClassicAutoShot wind-up gate: the core refuses a Shoot (5019) probe with
    // DONT_REPORT until the repeat runs behind 500 ms of standing still, and
    // prepare queues the repeat anyway. Accept only DONT_REPORT for Shoot with
    // a usable wand and the auto-repeat attribute; every other answer blocks.
    CHECK(WandShootStartAccepted(5019, true, true, true));
    CHECK(!WandShootStartAccepted(5019, false, true, true));   // no/broken wand
    CHECK(!WandShootStartAccepted(5019, true, false, true));   // not auto-repeat
    CHECK(!WandShootStartAccepted(5019, true, true, false));   // NOT_READY, IMMUNE...
    CHECK(!WandShootStartAccepted(75, true, true, true));      // not wand Shoot
    CHECK(!WandShootStartAccepted(5018, true, true, true));
    CHECK(!WandShootStartAccepted(0, true, true, true));

    // ForeverCore: a castable or GCD-only spell does NOT require stopping
    // the wand first (the spell interrupts the wand itself, and wand shots
    // place no GCD). A blocked spell does not stop it either; no wand, no stop.
    CHECK(!ShouldStopWandToCast(WandState{true, P::GlobalCooldownOnly, false, false}));
    CHECK(!ShouldStopWandToCast(WandState{true, P::Castable, false, false}));
    CHECK(!ShouldStopWandToCast(WandState{true, P::Blocked, false, false}));
    CHECK(!ShouldStopWandToCast(WandState{false, P::Castable, false, false}));
    CHECK(!ShouldStopWandToCast(WandState{false, P::GlobalCooldownOnly, false, false}));
    // Raid "has aggro -> shoot" wands on purpose: leave it alone.
    CHECK(!ShouldStopWandToCast(WandState{true, P::Castable, true, false}));
    CHECK(!ShouldStopWandToCast(WandState{true, P::GlobalCooldownOnly, true, false}));
    // Below the wand-mana threshold the wand row owns the fight.
    CHECK(!ShouldStopWandToCast(WandState{true, P::Castable, false, true}));
    CHECK(!ShouldStopWandToCast(WandState{true, P::GlobalCooldownOnly, false, true}));
    // Threat veto, wanted heal or not: still no probe-driven stop.
    CHECK(!ShouldStopWandToCast(WandState{true, P::Castable, false, false, P::Blocked, true}));
    CHECK(!ShouldStopWandToCast(WandState{true, P::Blocked, false, false, P::GlobalCooldownOnly, true}));
    CHECK(!ShouldStopWandToCast(WandState{true, P::Blocked, false, false, P::Castable}));
    CHECK(!ShouldStopWandToCast(WandState{true, P::GlobalCooldownOnly, false, false, P::Blocked}));

    // Probe combination: the better outcome wins (Frostbolt not known at
    // level 1-3, Fireball is; Mind Flay is a talent, Smite is not).
    CHECK(BetterWandSpellProbe(P::Blocked, P::GlobalCooldownOnly) == P::GlobalCooldownOnly);
    CHECK(BetterWandSpellProbe(P::GlobalCooldownOnly, P::Blocked) == P::GlobalCooldownOnly);
    CHECK(BetterWandSpellProbe(P::Castable, P::Blocked) == P::Castable);
    CHECK(BetterWandSpellProbe(P::GlobalCooldownOnly, P::Castable) == P::Castable);
    CHECK(BetterWandSpellProbe(P::Blocked, P::Blocked) == P::Blocked);

    // Probe classification. The core answers NOT_READY for the wand's GCD
    // before it checks silence, school lockout, form or line of sight, so a
    // NOT_READY only counts as "GCD only" when none of those blocks the spell.
    using B = WandCastBlockers;
    CHECK(ClassifyWandSpellProbe(false, true, B{}) == P::GlobalCooldownOnly);
    CHECK(ClassifyWandSpellProbe(true, false, B{}) == P::Castable);
    // Refused for something else (mana, not known): blocked, whatever else.
    CHECK(ClassifyWandSpellProbe(false, false, B{}) == P::Blocked);
    // Silenced mage: Frostbolt is impossible, keep the wand (review finding:
    // before, this read "GCD only" and the wand stopped and restarted every swing).
    CHECK(ClassifyWandSpellProbe(false, true, B{true, false, false, false}) == P::Blocked);
    // Counterspelled: school locked out (prohibited school or per-spell cooldown).
    CHECK(ClassifyWandSpellProbe(false, true, B{false, true, false, false}) == P::Blocked);
    // Smite in Shadowform: the form forbids it.
    CHECK(ClassifyWandSpellProbe(false, true, B{false, false, true, false}) == P::Blocked);
    // Target out of line of sight; the probe ignores range, so even a
    // "castable" answer is blocked then.
    CHECK(ClassifyWandSpellProbe(false, true, B{false, false, false, true}) == P::Blocked);
    CHECK(ClassifyWandSpellProbe(true, false, B{false, false, false, true}) == P::Blocked);
    // End to end: a silenced mage at full mana keeps wanding.
    CHECK(!ShouldStopWandToCast(WandState{true, ClassifyWandSpellProbe(false, true, B{true, false, false, false}), false, false}));
    // A heal out of line of sight does not stop the wand either.
    CHECK(!ShouldStopWandToCast(WandState{true, P::Blocked, false, false,
        ClassifyWandSpellProbe(false, true, B{false, false, false, true})}));
    // A probe that is castable outright still never stops the wand.
    CHECK(!ShouldStopWandToCast(WandState{true, P::Castable, false, false, P::Castable}));

    // Healer wand gate (HealerMayWand). Not a grouped healer: never held back.
    {
        HealerWandGate g;
        CHECK(HealerMayWand(g));
        g.memberNeedsHeal = true;
        CHECK(HealerMayWand(g));
    }
    // Grouped healer, healthy party, mob fighting the tank: wand.
    {
        HealerWandGate g;
        g.groupedHealer = true;
        g.targetEngaged = true;
        CHECK(HealerMayWand(g));
        // Uldaman 2026-10-14: the tank drops under 90 % -> no wand, even at
        // full mana with a "shoot" still queued from the healthy tick.
        g.memberNeedsHeal = true;
        CHECK(!HealerMayWand(g));
        // Out of mana the wand is all that is left.
        g.noMana = true;
        CHECK(HealerMayWand(g));
    }
    // A fresh mob (nobody of the party fights it yet): never, not even
    // out of mana - the healer would pull it onto itself.
    {
        HealerWandGate g;
        g.groupedHealer = true;
        CHECK(!HealerMayWand(g));
        g.noMana = true;
        CHECK(!HealerMayWand(g));
    }
    // Review #956: the mob on the healer itself counts as engaged; out of
    // mana the healer may then wand it (it would otherwise heal until OOM
    // and die without a shot). With mana and nobody hurt, it wands too.
    {
        HealerWandGate g;
        g.groupedHealer = true;
        g.targetEngaged = true; // victim == the healer
        g.memberNeedsHeal = true; // the healer itself under the low line
        CHECK(!HealerMayWand(g));
        g.noMana = true;
        CHECK(HealerMayWand(g));
    }
    // Donor escape: no other group member near -> like solo, even on a
    // fresh mob with somebody hurt far away.
    {
        HealerWandGate g;
        g.groupedHealer = true;
        g.memberNeedsHeal = true;
        g.aloneNear = true;
        CHECK(HealerMayWand(g));
    }
    // Explicit attack order on the mob (cmd attack <guid> <Healer>).
    {
        HealerWandGate g;
        g.groupedHealer = true;
        g.memberNeedsHeal = true;
        g.explicitOrder = true;
        CHECK(HealerMayWand(g));
    }
    // A running wand the gate no longer allows stops, whatever the probes
    // say and even under the raid "has aggro" row; no wand, nothing to stop.
    {
        WandState s{true, P::Blocked, false, false};
        s.healerMustStop = true;
        CHECK(ShouldStopWandToCast(s));
        s.keepWandForThreat = true;
        CHECK(ShouldStopWandToCast(s));
        s.noManaRowActive = true;
        CHECK(ShouldStopWandToCast(s));
        s.wandAutoRepeat = false;
        CHECK(!ShouldStopWandToCast(s));
        // Default: unchanged behaviour.
        WandState d{true, P::Blocked, false, false};
        CHECK(!d.healerMustStop);
        CHECK(!ShouldStopWandToCast(d));
    }

    // Wait after the stop: the bot's own spell GCD (if any) plus the react
    // delay; the wand's ranged swing timer never holds a cast on ForeverCore.
    CHECK(WandStopWaitMs(0, 100) == 100);
    CHECK(WandStopWaitMs(1500, 100) == 1600);
    CHECK(WandStopWaitMs(700, 250) == 950);
    // Garbage input never sleeps the bot for long.
    CHECK(WandStopWaitMs(0xFFFFFFF0u, 100) == WAND_STOP_MAX_WAIT_MS + 100);
    CHECK(WandStopWaitMs(90000, 0) == WAND_STOP_MAX_WAIT_MS);

    // What is left of a GCD, wrap-safe.
    CHECK(CooldownRemainingMs(1000, 1500, 1000) == 1500);
    CHECK(CooldownRemainingMs(1000, 1500, 1600) == 900);
    CHECK(CooldownRemainingMs(1000, 1500, 2500) == 0);
    CHECK(CooldownRemainingMs(1000, 1500, 9000) == 0);
    CHECK(CooldownRemainingMs(0xFFFFFF00u, 1500, 0x100u) == 1500 - 0x200u);
    CHECK(CooldownRemainingMs(1000, 0, 1000) == 0);

    // The raid "has aggro -> shoot" row and the wand stop's exception: a
    // real raid group with aggro only. A 5-man dungeon party is not one,
    // even though the "raid" class strategies are on there.
    CHECK(RaidAggroWandRow(true, true));
    CHECK(!RaidAggroWandRow(false, true));
    CHECK(!RaidAggroWandRow(true, false));
    CHECK(!RaidAggroWandRow(false, false));

    // Mana-short row: wand only while the filler nuke costs more than the
    // mana left; never for a GCD or threat refusal (those leave the mana
    // there), never without a mana pool or a known filler.
    CHECK(NukeUnaffordable(true, 200, 290));   // 6% of 3500, Frostbolt 290
    CHECK(NukeUnaffordable(true, 0, 290));
    CHECK(!NukeUnaffordable(true, 290, 290));  // exactly affordable: cast it
    CHECK(!NukeUnaffordable(true, 2900, 290)); // high mana: GCD/threat refusals stay unwanded
    CHECK(!NukeUnaffordable(false, 0, 290));
    CHECK(!NukeUnaffordable(true, 100, 0));
    // #1119: a filler the target reflects (or is immune to) wands too, as
    // SpellReflectPolicy.h promises: the row acts for too little mana or an
    // immune filler.
    CHECK(WandForUnusableNuke(true, false));   // mana short
    CHECK(WandForUnusableNuke(false, true));   // filler immune
    CHECK(!WandForUnusableNuke(false, false)); // usable, affordable filler
    // The immune row queues Frostbolt first, so it owns the wand only once
    // Frostbolt is refused too (frost's filler is Frostbolt; arcane/fire
    // cast Frostbolt, which must stop the wand instead of feeding an
    // endless stop/restart loop on a frost-immune target).
    CHECK(ImmuneRowOwnsWand(true, false, true));   // frost filler immune
    CHECK(!ImmuneRowOwnsWand(true, false, false)); // fire filler immune, Frostbolt castable
    CHECK(ImmuneRowOwnsWand(true, true, false));   // filler and Frostbolt immune
    CHECK(!ImmuneRowOwnsWand(false, true, true));  // nothing immune
    // On ForeverCore the mana-short/immune/probe flags never stop a wand;
    // only the healer gate does, even with those flags set.
    {
        WandState s{true, P::GlobalCooldownOnly, false, false};
        CHECK(!ShouldStopWandToCast(s));
        s.manaShortRowActive = true;
        CHECK(!ShouldStopWandToCast(s));
        s.bestHeal = P::GlobalCooldownOnly;
        CHECK(!ShouldStopWandToCast(s));
        WandState c{true, P::Castable, false, false};
        c.manaShortRowActive = true;
        CHECK(!ShouldStopWandToCast(c));
        WandState h{true, P::Castable, false, false};
        h.manaShortRowActive = true;
        h.healerMustStop = true;
        CHECK(ShouldStopWandToCast(h));
        CHECK(!WandState{}.manaShortRowActive);
    }

    // Wand-mana threshold: DPS uses AiPlayerbot.LowMana, healers their own
    // reserve; a bot without a mana pool, at the threshold, or with a zero
    // threshold never enters wand-only damage.
    CHECK(WandLowMana(true, 14, false, 15, 25));
    CHECK(WandLowMana(true, 0, false, 15, 25));
    CHECK(!WandLowMana(true, 15, false, 15, 25));
    CHECK(!WandLowMana(true, 40, false, 15, 25));
    CHECK(!WandLowMana(false, 0, false, 15, 25));
    CHECK(!WandLowMana(true, 14, false, 0, 25));
    CHECK(WandLowMana(true, 19, true, 15, 25));
    CHECK(WandLowMana(true, 24, true, 15, 25));
    CHECK(!WandLowMana(true, 25, true, 15, 25));
    CHECK(!WandLowMana(true, 20, true, 15, 15));
    CHECK(!WandLowMana(false, 0, true, 15, 25));
    // Solo finish with the wand: target dies within the swing budget
    // (default 3 wand hits); group play, dead target and no wand do not.
    CHECK(FinishWithWand(true, 100, 40));
    CHECK(FinishWithWand(true, 120, 40));
    CHECK(!FinishWithWand(true, 121, 40));
    CHECK(!FinishWithWand(false, 50, 40));
    CHECK(!FinishWithWand(true, 0, 40));
    CHECK(!FinishWithWand(true, 50, 0));
    CHECK(!FinishWithWand(true, 50, 40, 0));
    CHECK(FinishWithWand(true, 40, 40, 1));
    CHECK(!FinishWithWand(true, 41, 40, 1));
    // Wand availability for the damage rule is stable state (usable wand,
    // live target, LOS, reach); the transient GCD/cast probe is not an input.
    CHECK(WandCanShoot(true, true, true, true));
    CHECK(!WandCanShoot(false, true, true, true));
    CHECK(!WandCanShoot(true, false, true, true));
    CHECK(!WandCanShoot(true, true, false, true));
    CHECK(!WandCanShoot(true, true, true, false));
    // Wand auto-repeat is started only while it is not already running, so a
    // cast that interrupted it makes the next tick re-issue Shoot.
    CHECK(WandShouldStartShoot(true, true, false));
    CHECK(!WandShouldStartShoot(true, true, true));
    CHECK(!WandShouldStartShoot(false, true, false));
    CHECK(!WandShouldStartShoot(true, false, false));
    // Only mana-costing damage spells yield to the wand: heals, shields,
    // buffs and crowd control stay at their priority, and either wand rule
    // is enough - but only while the wand can actually shoot.
    CHECK(WandSuppressesNuke(true, false, true, true));
    CHECK(WandSuppressesNuke(false, true, true, true));
    CHECK(WandSuppressesNuke(true, true, true, true));
    CHECK(!WandSuppressesNuke(true, true, false, true));
    CHECK(!WandSuppressesNuke(false, false, true, true));
    // Wand cannot shoot (no usable wand, live target, LOS or reach): fall back to the nuke.
    CHECK(!WandSuppressesNuke(true, false, true, false));
    CHECK(!WandSuppressesNuke(false, true, true, false));
    CHECK(!WandSuppressesNuke(true, true, true, false));
    CHECK(!WandSuppressesNuke(false, false, false, false));
    // A grouped healer's wand sleeps one react delay, not swing + GCD.
    CHECK(ShootSleepMs(true, true, 3000, 100) == 100);
    CHECK(ShootSleepMs(true, false, 3000, 100) == 3000);
    CHECK(ShootSleepMs(false, true, 3500, 100) == 3500);
    CHECK(ShootSleepMs(false, false, 3500, 100) == 3500);
    CHECK(ShootSleepMs(true, true, 3000, 250) == 250);


    // AirborneWandYields_CasterDps (the failing case): with the key on the airborne row is not useful for a
    // damage-dealing wand caster (mage 8, warlock 9, non-healer priest 5), so its nukes run; a priest healer,
    // a hunter (3), a warrior (1) and a druid (11) keep the wand. Key off: nobody yields.
    {
        CHECK(AirborneWandYields(true, IsWandCasterClass(8), false));
        CHECK(AirborneWandYields(true, IsWandCasterClass(9), false));
        CHECK(AirborneWandYields(true, IsWandCasterClass(5), false));
        CHECK(!AirborneWandYields(true, IsWandCasterClass(5), true));
        CHECK(!AirborneWandYields(true, IsWandCasterClass(3), false));
        CHECK(!AirborneWandYields(true, IsWandCasterClass(1), false));
        CHECK(!AirborneWandYields(true, IsWandCasterClass(11), false));
        CHECK(!AirborneWandYields(false, IsWandCasterClass(8), false));
        CHECK(!AirborneWandYields(false, IsWandCasterClass(9), false));
        CHECK(!IsWandCasterClass(3));
        CHECK(!IsWandCasterClass(1));
        CHECK(!IsWandCasterClass(11));
        CHECK(IsWandCasterClass(5));
    }

    std::printf("wand policy: %d checks passed\n", checks);
    return 0;
}
