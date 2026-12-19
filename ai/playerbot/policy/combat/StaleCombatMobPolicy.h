#pragma once

#include <cstdint>

// #1296 point 9: a mob that keeps the party in combat without fighting anybody.
//
// Blackfathom Deeps, 2026-12-18: a Deep Pool Threshfin (and later Old Serra'kis) sat in deep water at full health with
// no victim and a threat list of zeros. The core only evades a creature that left combat (CreatureAI::UpdateVictim), and
// a creature whose threat refs are all out of its reach gets no victim and never evades, so every party member stayed
// flagged in combat: no rest, no drink, the healer cast rank-1 heals on every spirit tick.
//
// The rule: a live creature in combat with the bot that has had no victim for kStaleCombatMobMs is sent home (evade),
// like retail drops an unreachable mob. Never a boss (a scripted phase can hold a boss with no victim), never one the
// players cannot attack (IMMUNE_TO_PC: a scripted wall caster), never a crowd-controlled one (no victim on purpose),
// and never one already evading. Pure: the bot's AI feeds it the facts, tools/test_stale_combat_mob_policy.cpp tests it.

namespace ai
{
    inline constexpr std::uint32_t kStaleCombatMobMs = 10000;       // no victim this long: stale
    inline constexpr std::uint32_t kStaleCombatCheckMs = 2000;      // how often a bot in combat looks

    struct StaleCombatMobFacts
    {
        bool alive = false;
        bool inCombat = false;
        bool hasVictim = false;
        bool crowdControlled = false;   // confused, fleeing, stunned, a breakable CC aura
        bool boss = false;              // dungeon boss or world boss
        bool immuneToPc = false;        // UNIT_FLAG_IMMUNE_TO_PC / not selectable
        bool evading = false;
        std::uint32_t msWithoutVictim = 0;
    };

    // True while the mob counts as a candidate: the clock runs only while this holds.
    inline bool StaleCombatMobCandidate(StaleCombatMobFacts const& f)
    {
        return f.alive && f.inCombat && !f.hasVictim && !f.crowdControlled && !f.boss && !f.immuneToPc && !f.evading;
    }

    inline bool StaleCombatMobEvades(StaleCombatMobFacts const& f)
    {
        return StaleCombatMobCandidate(f) && f.msWithoutVictim >= kStaleCombatMobMs;
    }
}
