#pragma once

// Pure gate for Prayer of Healing. Forever's spell (25316) has a 40 yd range
// and heals the target's party within 40 yd of the target; cast on an ally in
// another raid party it heals that party, not the priest's. Queue it only
// when enough members of the target's party are hurt inside that reach.
//
// Callers count members of the target's subgroup (Group::SameSubGroup, the
// ImbueAction pattern), alive, on the same map, within 40 yd 2D of the
// target, at or below medium health (AoeHealReachPolicy.h); the rule stays
// testable in tools/test_prayer_of_healing_policy.cpp.

namespace ai
{
    constexpr unsigned kPrayerOfHealingMinHurt = 3;

    inline bool PrayerOfHealingWorth(unsigned hurtInSubgroup) { return hurtInSubgroup >= kPrayerOfHealingMinHurt; }
}
