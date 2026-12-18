#pragma once

// When a stealth opener's approach is still to come, the first auto-attack has
// to wait: a swing at contact breaks the stealth before the opener rows get a
// tick. Only a bot that knows an opener may wait, and the wait is bounded so a
// lost approach never leaves the bot standing in stealth doing nothing.
// Pure decision logic; unit-tested in tools/test_cat_stealth_opener_policy.cpp.

#include <cstdint>

namespace ai
{
    inline constexpr uint32_t kStealthHoldTimeoutMs = 3000;

    enum class StealthOpenerClass : uint8_t
    {
        Druid,
        Rogue,
    };

    // A class opens from stealth only with a spell it actually knows. The
    // caller supplies the spell-book lookup; levels are never the test.
    template <class KnowsSpell>
    inline bool KnowsStealthOpener(StealthOpenerClass cls, KnowsSpell const& knows)
    {
        if (cls == StealthOpenerClass::Druid)
            return knows("ravage") || knows("pounce");
        return knows("ambush") || knows("garrote") || knows("cheap shot");
    }

    struct StealthOpenerFacts
    {
        bool hasStealthKit = false;
        bool knowsOpener = false;       // knows a usable opener for its class (Ravage/Pounce, Ambush/Garrote/Cheap Shot)
        bool hasProwlSpell = false;     // knows the stealth spell (Prowl / Stealth)
        bool spellReady = false;
        bool hasAura = false;           // in stealth now
        bool inCombat = false;
        bool hasFightTarget = false;
        bool prowlBlocked = false;      // the action refuses the cast (a carried battleground flag)
        uint32_t holdElapsedMs = 0;     // time spent waiting for this target's opener
    };

    // Whether the bot should still be held in stealth (pending the cast or
    // already stealthed) for this target. A bot without a known opener never
    // holds; the timeout ends any hold.
    inline bool StealthHoldWanted(StealthOpenerFacts const& facts)
    {
        if (!facts.hasStealthKit || !facts.knowsOpener || facts.prowlBlocked)
            return false;
        if (facts.hasAura)
            return true;
        return facts.hasProwlSpell && facts.spellReady && !facts.inCombat && facts.hasFightTarget;
    }

    // Whether the already-stealthed strategy should be kept for this target.
    inline bool KeepsStealthHold(StealthOpenerFacts const& facts)
    {
        return StealthHoldWanted(facts) && facts.holdElapsedMs < kStealthHoldTimeoutMs;
    }

    // The idle "melee" action re-arms the swing once the aura is gone, so a pull
    // that cannot prowl (already in combat, no spell, cooldown, a refused cast)
    // is never held. An aura already up is the stealthed strategy's hold, not
    // this pre-cast swing hold.
    inline bool HoldsSwingForStealth(StealthOpenerFacts const& facts)
    {
        return !facts.hasAura && KeepsStealthHold(facts);
    }
} // namespace ai
