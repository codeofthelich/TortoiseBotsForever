#include "../ai/playerbot/policy/class/CatStealthOpenerPolicy.h"
#include "../ai/playerbot/policy/combat/StealthOpenerPolicy.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai;

int main()
{
    std::cout << "Starting TortoiseBots cat stealth opener policy tests...\n";

    // Prowl's own range gates (DruidTriggers::StealthTrigger before the split):
    // 30 yd, minus 10 when the mob already fights, minus another 10 when it runs
    // while fighting; battlegrounds add 20.
    ProwlFacts base;
    base.hasFightTarget = true;
    base.distance = 29.0f;
    CHECK(ProwlRange(base) == 30.0f);
    CHECK(ProwlTargetInRange(base));

    ProwlFacts victim = base;
    victim.targetHasVictim = true;
    CHECK(ProwlRange(victim) == 20.0f);
    CHECK(!ProwlTargetInRange(victim));

    ProwlFacts running = victim;
    running.targetMoving = true;
    CHECK(ProwlRange(running) == 10.0f);
    CHECK(!ProwlTargetInRange(running));

    ProwlFacts battleground = base;
    battleground.inBattleground = true;
    CHECK(ProwlRange(battleground) == 50.0f);

    // No target, or a target out of range, never prowls.
    ProwlFacts none = base;
    none.hasFightTarget = false;
    none.distance = 0.0f;
    CHECK(!ProwlTargetInRange(none));
    ProwlFacts far = base;
    far.distance = 30.0f;
    CHECK(!ProwlTargetInRange(far));

    // ShouldProwl refuses an aura, combat and a cooldown before the range.
    ProwlFacts ready = base;
    ready.spellReady = true;
    CHECK(ShouldProwl(ready));
    ProwlFacts stealthed = ready;
    stealthed.hasAura = true;
    CHECK(!ShouldProwl(stealthed));
    ProwlFacts fighting = ready;
    fighting.inCombat = true;
    CHECK(!ShouldProwl(fighting));
    ProwlFacts cooling = ready;
    cooling.spellReady = false;
    CHECK(!ShouldProwl(cooling));

    // The swing is held exactly while the prowl is still to come: the kit is
    // armed, the spell is known and ready, no aura yet, not in combat, and a
    // fight target exists. Any other state lets the auto-attack arm, so a cat
    // that cannot prowl (no spell, cooldown, already fighting) never stalls.
    StealthOpenerFacts opener;
    opener.hasStealthKit = true;
    opener.knowsOpener = true;
    opener.hasProwlSpell = true;
    opener.spellReady = true;
    opener.hasFightTarget = true;
    CHECK(HoldsSwingForStealth(opener));
    // Knowing no usable opener means no hold at all (a low-level cat/rogue).
    StealthOpenerFacts noOpener = opener;
    noOpener.knowsOpener = false;
    CHECK(!HoldsSwingForStealth(noOpener));
    CHECK(!KeepsStealthHold(noOpener));
    // Opener knowledge is by spell book, not level: druid Ravage/Pounce, rogue Ambush/Garrote/Cheap Shot.
    CHECK(KnowsStealthOpener(StealthOpenerClass::Druid, [](char const* s) { return std::string(s) == "ravage"; }));
    CHECK(KnowsStealthOpener(StealthOpenerClass::Druid, [](char const* s) { return std::string(s) == "pounce"; }));
    CHECK(!KnowsStealthOpener(StealthOpenerClass::Druid, [](char const*) { return false; }));
    CHECK(KnowsStealthOpener(StealthOpenerClass::Rogue, [](char const* s) { return std::string(s) == "ambush"; }));
    CHECK(KnowsStealthOpener(StealthOpenerClass::Rogue, [](char const* s) { return std::string(s) == "garrote"; }));
    CHECK(KnowsStealthOpener(StealthOpenerClass::Rogue, [](char const* s) { return std::string(s) == "cheap shot"; }));
    CHECK(!KnowsStealthOpener(StealthOpenerClass::Rogue, [](char const*) { return false; }));
    // A stealthed hold also expires after the bounded wait.
    StealthOpenerFacts stealthedHold = opener;
    stealthedHold.hasAura = true;
    CHECK(KeepsStealthHold(stealthedHold));
    CHECK(!HoldsSwingForStealth(stealthedHold));
    StealthOpenerFacts expired = stealthedHold;
    expired.holdElapsedMs = kStealthHoldTimeoutMs;
    CHECK(!KeepsStealthHold(expired));
    StealthOpenerFacts pendingExpired = opener;
    pendingExpired.holdElapsedMs = kStealthHoldTimeoutMs - 1;
    CHECK(HoldsSwingForStealth(pendingExpired));
    pendingExpired.holdElapsedMs = kStealthHoldTimeoutMs;
    CHECK(!HoldsSwingForStealth(pendingExpired));

    StealthOpenerFacts noKit = opener;
    noKit.hasStealthKit = false;
    CHECK(!HoldsSwingForStealth(noKit));
    StealthOpenerFacts noSpell = opener;
    noSpell.hasProwlSpell = false;
    CHECK(!HoldsSwingForStealth(noSpell));
    StealthOpenerFacts cooling2 = opener;
    cooling2.spellReady = false;
    CHECK(!HoldsSwingForStealth(cooling2));
    StealthOpenerFacts stealthed2 = opener;
    stealthed2.hasAura = true;
    CHECK(!HoldsSwingForStealth(stealthed2));
    StealthOpenerFacts fighting2 = opener;
    fighting2.inCombat = true;
    CHECK(!HoldsSwingForStealth(fighting2));
    StealthOpenerFacts noTarget = opener;
    noTarget.hasFightTarget = false;
    CHECK(!HoldsSwingForStealth(noTarget));
    // A carried battleground flag refuses the prowl, so the swing must not wait for it.
    StealthOpenerFacts flagged = opener;
    flagged.prowlBlocked = true;
    CHECK(!HoldsSwingForStealth(flagged));

    // The way in: circle to the target's back, never through the mob's front.
    // Target at the origin facing +x, so its back is towards -x.
    ProwlApproachFacts approach;
    approach.targetX = 0.0f;
    approach.targetY = 0.0f;
    approach.targetOrientation = 0.0f;
    approach.meetDistance = 3.5f;
    approach.orbitDistance = 7.5f;
    approach.stepRadians = 0.5f;

    // In front: one step to the same radius, rotated towards the back.
    approach.botX = 10.0f;
    approach.botY = 0.0f;
    approach.behind = false;
    approach.inMelee = false;
    ProwlApproachPoint step = ProwlApproachStep(approach);
    float stepDistance = sqrtf(step.x * step.x + step.y * step.y);
    CHECK(fabsf(stepDistance - approach.orbitDistance) < 0.01f);
    CHECK(step.y > 0.0f);  // turning towards the back, on the short way round
    CHECK(ProwlApproachStep(approach).x < approach.botX);

    // At the back, outside the reach: walk straight to the meet point.
    approach.botX = -10.0f;
    approach.botY = 0.0f;
    approach.behind = true;
    step = ProwlApproachStep(approach);
    CHECK(fabsf(step.x + approach.meetDistance) < 0.01f);
    CHECK(fabsf(step.y) < 0.01f);

    // Done only at the back and in reach.
    approach.inMelee = false;
    CHECK(!ProwlApproachDone(approach));
    approach.inMelee = true;
    CHECK(ProwlApproachDone(approach));
    approach.behind = false;
    CHECK(!ProwlApproachDone(approach));

    // A full walk in: from the front the cat circles at the orbit radius and
    // only then closes in, so no step passes through the mob's reach.
    ProwlApproachFacts walk;
    walk.targetX = 0.0f;
    walk.targetY = 0.0f;
    walk.targetOrientation = 0.0f;
    walk.meetDistance = 3.5f;
    walk.orbitDistance = 7.5f;
    walk.stepRadians = 0.5f;
    walk.botX = 12.0f;
    walk.botY = 0.0f;
    int ticks = 0;
    while (!ProwlApproachDone(walk) && ticks < 40)
    {
        float const dx = walk.botX - walk.targetX;
        float const dy = walk.botY - walk.targetY;
        float const distance = sqrtf(dx * dx + dy * dy);
        float const fromRear = NormalizeRadians(atan2f(dy, dx) - (walk.targetOrientation + kCatStealthPi));
        walk.behind = fabsf(fromRear) < kCatStealthPi / 2.0f;
        walk.inMelee = distance <= walk.meetDistance;
        ProwlApproachPoint const next = ProwlApproachStep(walk);
        float const nextDistance = sqrtf((next.x - walk.targetX) * (next.x - walk.targetX) +
                                        (next.y - walk.targetY) * (next.y - walk.targetY));
        CHECK(nextDistance >= walk.meetDistance - 0.01f);
        walk.botX = next.x;
        walk.botY = next.y;
        ++ticks;
    }
    CHECK(ProwlApproachDone(walk));
    CHECK(ticks > 1);  // it circled, it did not walk straight through

    std::cout << "All cat stealth opener policy tests passed.\n";
    return 0;
}
