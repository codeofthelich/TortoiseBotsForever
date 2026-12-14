#pragma once

#include <cmath>
#include <vector>

#include "../../VictimEscapePolicy.h"

// Blessing of Protection target choice (#1082). The paladin never blesses a protected tank (ai::IsProtectedTank: the tank
// role, the raid's marked Main Tank or Main Assist, the run's lead tank: the blessing stops the tank attacking and drops
// its threat), never a target under Forbearance, never a victim an encounter veto holds (ai::VictimEscapeEncounterVeto:
// a boss-duty victim or the only living non-tank on a boss's threat list), never one that already carries the blessing
// (the cast would be refused and keep winning), and only a target at or below the protect
// threshold (the same 30% the protect selector uses for a non-tank). Among the allies the paladin can cast on right now
// (in spell range, in line of sight, on the same floor) the lowest health wins; the caster itself is a candidate only when
// it is not a protected tank. A lower-health victim behind a corner or on another floor never blocks a castable ally, and
// nothing is picked when no ally is castable now (no movement fallback).
namespace ai
{
struct BopCandidate
{
    bool isTank = false;        // a protected tank: IsProtectedTank (role, marked Main Tank / Main Assist, run lead tank)
    bool forbearance = false;   // has Forbearance: a blessing would not land
    bool encounterVeto = false; // an in-scope boss's victim held by a boss-duty or only-target veto
    bool alreadyProtected = false; // already carries the blessing: the action would refuse it (CastProtectSpellAction::isUseful)
    bool lineOfSight = true;    // the caster sees the candidate
    float healthPct = 100.0f;
    float distance = 0.0f;      // yards from the caster
    float zDelta = 0.0f;        // height difference to the caster in yards (sign ignored)
};

const float kBopProtectHealthPct = 30.0f;
const float kBopRangeYd = 30.0f;
// A candidate further above or below the caster than this is on another floor: the cast would fail its sight check.
const float kBopSameFloorYd = 8.0f;

// Whether the caster can cast on the candidate now: in spell range, in line of sight, on the same floor.
inline bool BopCastableNow(BopCandidate const& c)
{
    return c.lineOfSight && c.distance <= kBopRangeYd && std::fabs(c.zDelta) <= kBopSameFloorYd;
}

// The eligibility rules shared by the target selector and the cast-time recheck: never a protected tank, a
// Forbearance target, an encounter veto or one that already carries the blessing, and only at or below the protect
// threshold. Whether the caster can reach the target is the selector's separate question (BopCastableNow).
inline bool BopTargetAllowed(BopCandidate const& c)
{
    return !c.isTank && !c.forbearance && !c.encounterVeto && !c.alreadyProtected &&
        c.healthPct <= kBopProtectHealthPct;
}

// Index of the chosen candidate, or -1 when no ally is eligible and castable (then the action does not cast).
inline int PickBopTarget(std::vector<BopCandidate> const& candidates)
{
    int best = -1;
    for (int i = 0; i < static_cast<int>(candidates.size()); ++i)
    {
        BopCandidate const& c = candidates[i];
        if (!BopTargetAllowed(c) || !BopCastableNow(c))
            continue;
        if (best < 0 || c.healthPct < candidates[best].healthPct)
            best = i;   // strict "<": on a tie the earlier candidate stays
    }
    return best;
}
}
