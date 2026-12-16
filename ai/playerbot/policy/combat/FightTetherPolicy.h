#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "StandPullLeashPolicy.h"

// Pure policy for the fight tether of a dungeon run (issue #1049).
//
// Maraudon orange step 285 (mara-18, 2026-12-08): the party strung out 8-83 yd from the stand, the mage stood 55 yd out for 90 s
// shooting a sludge, the healer stood on the lower floor and never reached the tank, and the stand-pull leash walked members
// back only twice (it goes off when the tank roams 20 yd from the stand, when the tank dies, and it never walks a member
// something is hitting). Marap-first: a hunter kited 70-110 yd off along a patrol lane.
//
// The tether is one rule that holds for the whole fight, bots only, in a running dungeon run:
// - every member that is not the tank stays within kFightTetherYd of the tank (the anchor); ranged members and healers
//   always, melee only while the unit they chase runs from the fight (a runner);
// - a healer also stays within its heal range of the living tank and in line of sight of it;
// - a member past the bound stops chasing and kiting and walks back to a point inside it (a cast under way is left to finish
//   unless the member is far past the bound), and a unit it would have to leave the bound to reach is no pick;
// - during a stand pull (the stand-pull leash armed: the pulled pack comes to the stand, the tank may fetch it from far out) the
//   anchor is the stand; once the leash is gone (the fight moved off the stand, the tank roamed past its grace) it is the tank,
//   or with the tank dead the spot where it fell.
// The stand-pull leash (StandPullLeashPolicy.h) is tighter and keeps its own members: the tether only walks a member the leash
// did not walk in the same tick (one owner per member per tick), and it never loosens the leash.
namespace ai
{
    constexpr float kFightTetherYd = 30.0f;            // the bound from the anchor (AiPlayerbot.DungeonRunFightTetherYd)
    constexpr float kFightTetherEdgeMarginYd = 3.0f;   // a walk back ends this far inside the bound; a kite lands inside it too
    constexpr float kFightTetherStopShortYd = 5.0f;    // a direct or out-of-sight walk ends this far from the reference, not on its feet
    constexpr float kFightTetherHealMarginYd = 2.0f;   // a healer keeps this much inside its heal range of the tank
    constexpr float kFightTetherCastOverYd = 8.0f;     // a cast under way is walked away from only this far past the bound
    constexpr std::uint32_t kFightTetherTargetHoldMs = 8000;  // a unit the member was walked back from needs no walk for this long (no walk out, walk back loop)
    constexpr std::uint32_t kFightTetherBackoffMs = 10000;    // a walk back that makes no headway for kFightTetherNoHeadwayWalks gives the member to its own movement this long
    constexpr unsigned kFightTetherDirectAfterWalks = 3;      // walks with no headway: the next goes to the reference's own spot (a point the navmesh knows)
    constexpr unsigned kFightTetherNoHeadwayWalks = 6;
    constexpr float kFightTetherHeadwayYd = 2.0f;             // a walk back that did not bring the member this much closer made no headway
    constexpr std::uint32_t kFightTetherWalkBackMs = 2000; // one walk back per member this often (the run's tick is 1 s)
    constexpr float kGuardedWalkDestYd = 0.5f;            // the running point move is still the walk the leash or tether sent
    constexpr std::uint32_t kGuardedWalkRecheckMs = 500;  // how often a walk under way is checked again

    enum class FightTetherRole : std::uint8_t { Melee, Ranged, Healer };

    struct FightTether
    {
        bool on = false;
        float limitYd = kFightTetherYd;                 // the key; <= 0: no tether
        float ax = 0.0f, ay = 0.0f, az = 0.0f;          // the anchor: the tank, or the stand
        bool anchorIsStand = false;
        bool healerToAnchor = false;                    // a fight-back stand pull holds the healer to the anchor, not the tank
        bool tankAlive = false;                         // the living tank on this map: a healer's reach is measured to it
        float tx = 0.0f, ty = 0.0f, tz = 0.0f;          // ... its spot
    };

    struct FightTetherMember
    {
        FightTetherRole role = FightTetherRole::Ranged;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        float healRangeYd = 40.0f;                      // a healer's spell range
        bool seesTank = true;                           // line of sight member -> tank (a healer's)
        bool casting = false;                           // a cast is under way (a walk would cancel it)
        bool targetFleeing = false;                     // the unit it fights runs from the fight (a melee member's only reason to be tethered)
    };

    inline float FightTetherDist(float ax, float ay, float az, float bx, float by, float bz)
    {
        float const dx = ax - bx, dy = ay - by, dz = az - bz;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    // The distance from (px, py, pz) to the segment (ax..)-(bx..): a hazard whose centre is nearer than its radius to the line the
    // walk takes is one the walk would cross, whether or not its end point lies in it.
    inline float FightTetherSegmentDistance(float ax, float ay, float az, float bx, float by, float bz, float px, float py, float pz)
    {
        float const dx = bx - ax, dy = by - ay, dz = bz - az;
        float const len2 = dx * dx + dy * dy + dz * dz;
        float k = 0.0f;
        if (len2 > 0.000001f)
            k = std::clamp(((px - ax) * dx + (py - ay) * dy + (pz - az) * dz) / len2, 0.0f, 1.0f);
        return FightTetherDist(ax + dx * k, ay + dy * k, az + dz * k, px, py, pz);
    }

    // The anchor of the fight: the stand while the stand-pull leash is armed, else the living tank, else (the tank dead) the spot
    // where it fell (`lx..`).
    inline void FightTetherAnchor(FightTether& t, bool leashOn, float sx, float sy, float sz, bool tankAlive, float lx, float ly, float lz)
    {
        t.tankAlive = tankAlive;
        t.tx = lx; t.ty = ly; t.tz = lz;
        bool const stand = leashOn;
        t.anchorIsStand = stand;
        t.ax = stand ? sx : lx;
        t.ay = stand ? sy : ly;
        t.az = stand ? sz : lz;
    }

    // A fight-back stand pull holds the healer to the fight point (the anchor), not the tank: the tank waits for the party on
    // the firing stand while the healer would otherwise be walked back to it. It holds only while the leash is on and not
    // suspended, the tank's hold on the leash's step is live (not released) and the tank still stands on the firing stand's
    // side of the fight point: a tank freed by the hold's release or thrown off the stand gets its healer back on heal reach
    // and sight.
    inline bool FightTetherHealerToAnchor(bool leashOn, bool leashSuspended, bool tankReleased, bool fightBack,
        bool holdReleased, bool holdOnLeashStep, bool tankOnStandSide)
    {
        return leashOn && !leashSuspended && !tankReleased && fightBack && !holdReleased && holdOnLeashStep && tankOnStandSide;
    }

    // How far from the anchor the member may stand: the bound.
    inline float FightTetherBoundYd(FightTether const& t, FightTetherMember const&)
    {
        return t.limitYd;
    }

    // How far from the living tank a healer may stand: its heal range less the margin, never past the bound.
    inline float FightTetherHealYd(FightTether const& t, FightTetherMember const& m)
    {
        return std::min(t.limitYd, m.healRangeYd - kFightTetherHealMarginYd);
    }

    // A healer that is out of its heal range of the living tank, or out of its sight.
    inline bool FightTetherOutOfHealReach(FightTether const& t, FightTetherMember const& m)
    {
        return m.role == FightTetherRole::Healer && t.tankAlive &&
            (FightTetherDist(m.x, m.y, m.z, t.tx, t.ty, t.tz) > FightTetherHealYd(t, m) || !m.seesTank);
    }

    // Whether the tether holds this member at all: ranged and healers always, melee only on a runner.
    inline bool FightTetherApplies(FightTether const& t, FightTetherMember const& m)
    {
        if (!t.on || t.limitYd <= 0.0f)
            return false;
        return m.role != FightTetherRole::Melee || m.targetFleeing;
    }

    // The member is past the bound: from the anchor; a healer with a living tank is held to the tank instead (its heal range of it and
    // its sight), whatever the anchor — unless healerToAnchor (a fight-back stand pull holds it to the fight point, the anchor):
    // with a stand pull's tank fetching the pack far out no spot would satisfy both, and the live tank's healing comes first.
    inline bool FightTetherOutside(FightTether const& t, FightTetherMember const& m)
    {
        if (!FightTetherApplies(t, m))
            return false;
        if (m.role == FightTetherRole::Healer && t.tankAlive && !t.healerToAnchor)
            return FightTetherOutOfHealReach(t, m);
        return FightTetherDist(m.x, m.y, m.z, t.ax, t.ay, t.az) > FightTetherBoundYd(t, m);
    }

    // The spot a walk back heads for: the living tank for a healer, else the anchor (the supervision measures its headway to it too).
    inline void FightTetherReference(FightTether const& t, FightTetherMember const& m, float& rx, float& ry, float& rz)
    {
        if (m.role == FightTetherRole::Healer && t.tankAlive && !t.healerToAnchor)
        {
            rx = t.tx; ry = t.ty; rz = t.tz;
            return;
        }
        rx = t.ax; ry = t.ay; rz = t.az;
    }

    // The walk back: true with the point (wx, wy, wz) on the way from the member to its reference (FightTetherReference),
    // kFightTetherEdgeMarginYd inside the bound; its height is the reference's (a point between two floors is no ground).
    // `direct`: the point is on the way to the reference itself (a walk back that made no headway: a wall or another floor between),
    // and so is one for a healer out of sight only: it ends kFightTetherStopShortYd short of the reference, not on the tank's feet (a
    // member already that close gets no walk). A cast under way is left to finish unless the member is more than
    // kFightTetherCastOverYd past the bound.
    inline bool FightTetherWalkBack(FightTether const& t, FightTetherMember const& m, float& wx, float& wy, float& wz, bool direct = false)
    {
        if (!FightTetherOutside(t, m))
            return false;
        float bound = FightTetherBoundYd(t, m);
        float rx, ry, rz;
        FightTetherReference(t, m, rx, ry, rz);
        if (m.role == FightTetherRole::Healer && t.tankAlive && !t.healerToAnchor)
            bound = FightTetherHealYd(t, m);
        float const d = FightTetherDist(m.x, m.y, m.z, rx, ry, rz);
        if (m.casting && d <= bound + kFightTetherCastOverYd)
            return false;
        float const inside = std::max(1.0f, bound - kFightTetherEdgeMarginYd);
        float stop = inside;
        if (direct || d <= inside)
        {
            if (d <= kFightTetherStopShortYd)
            {
                // Already that close and still out of sight (a thin wall, a corner): the tank's own spot is the point.
                if (m.role == FightTetherRole::Healer && !t.healerToAnchor && !m.seesTank)
                {
                    wx = rx; wy = ry; wz = rz;
                    return true;
                }
                return false;
            }
            stop = kFightTetherStopShortYd;
        }
        float const k = stop / d;
        wx = rx + (m.x - rx) * k;
        wy = ry + (m.y - ry) * k;
        wz = rz;
        return true;
    }

    // Whether a spot is inside the bound (a kite or flee landing): from the anchor; a healer with a living tank, within its heal range of it.
    inline bool FightTetherPointAllowed(FightTether const& t, FightTetherMember const& m, float px, float py, float pz)
    {
        if (!FightTetherApplies(t, m))
            return true;
        if (m.role == FightTetherRole::Healer && t.tankAlive && !t.healerToAnchor)
            return FightTetherDist(px, py, pz, t.tx, t.ty, t.tz) <= FightTetherHealYd(t, m);
        return FightTetherDist(px, py, pz, t.ax, t.ay, t.az) <= FightTetherBoundYd(t, m);
    }

    // The walk back (wx, wy, wz) shortened out of a hazard that covers only its end: the point on the member -> (wx, wy, wz) line at
    // hr + 1 yd from the hazard's centre on the member's side, when the walk may use it (FightTetherPointAllowed, and a healer also
    // inside its heal range less kFightTetherHealMarginYd of its reference). The hazard is a column of `hr` about (hx, hy, hz), so the
    // point keeps the walk's own height (wz). False when no such point lies on the way: the member already stands within a yard of the
    // hazard or inside it, the hazard covers the whole walk, or the point is outside the bound (no walk, as without the shortening).
    inline bool FightTetherHazardShortPoint(FightTether const& t, FightTetherMember const& m, float wx, float wy, float wz,
        float hx, float hy, float hz, float hr, float& ox, float& oy, float& oz)
    {
        if (hr < 0.0f)
            return false;
        float const dz = wz - hz;
        float const radius = hr + 1.0f;
        float const radiusYd2 = radius * radius - dz * dz;
        if (radiusYd2 <= 0.0f)
            return false;
        float const dx = wx - m.x, dy = wy - m.y;
        float const a = dx * dx + dy * dy;
        if (a <= 0.0004f)
            return false;
        float const mx = m.x - hx, my = m.y - hy;
        float const b = 2.0f * (dx * mx + dy * my);
        float const c = mx * mx + my * my - radiusYd2;
        float const disc = b * b - 4.0f * a * c;
        if (disc < 0.0f)
            return false;
        // The first crossing from the member's side; a root outside the walk means the hazard does not start before its end.
        float const k = (-b - std::sqrt(disc)) / (2.0f * a);
        if (k <= 0.0f || k >= 1.0f)
            return false;
        float const px = m.x + dx * k;
        float const py = m.y + dy * k;
        if (!FightTetherPointAllowed(t, m, px, py, wz))
            return false;
        if (m.role == FightTetherRole::Healer && !t.healerToAnchor)
        {
            float rx, ry, rz;
            FightTetherReference(t, m, rx, ry, rz);
            if (FightTetherDist(px, py, wz, rx, ry, rz) > m.healRangeYd - kFightTetherHealMarginYd)
                return false;
        }
        ox = px;
        oy = py;
        oz = wz;
        return true;
    }

    // Whether the member may go for a unit at (ux, uy, uz) with a reach of reachYd (a spell's range, the melee reach): not when it
    // would have to stand past the bound to reach it. A ranged or healer member's approach stops RangedApproachStopDistance(reach)
    // less the contact distance short of the unit (reach - 3.5 yd for a spell's range), so its walk reaches a unit at most the
    // bound plus that stop distance out. The pick stops at the bound less kFightTetherEdgeMarginYd plus the reach: 0.5 yd looser
    // than the walk, so it never refuses a unit the walk could reach, while a pick at the bound plus the reach was taken, its walk
    // refused, and the unit then held kFightTetherTargetHoldMs for nothing. A melee member's walk is the chase's, which ends at the
    // bound itself, and it is only asked about a runner (FightTetherApplies).
    inline bool FightTetherMayReach(FightTether const& t, FightTetherMember const& m, float ux, float uy, float uz, float reachYd)
    {
        if (!FightTetherApplies(t, m))
            return true;
        float const bound = FightTetherBoundYd(t, m);
        // The edge FightTetherWalkBack stops at (its `inside`), so the pick reaches no farther than the walk that serves it.
        float const standingYd = m.role == FightTetherRole::Melee ? bound : std::max(1.0f, bound - kFightTetherEdgeMarginYd);
        return FightTetherDist(ux, uy, uz, t.ax, t.ay, t.az) <= standingYd + std::max(0.0f, reachYd);
    }

    // The walk back's bookkeeping per member (one table per map thread): the unit it was walked back from (no pick and no reach
    // toward it for kFightTetherTargetHoldMs: a unit it could only shoot from outside the bound would send it out again, and back),
    // and the headway of its walks (a walk that brings it no closer heads straight for the reference's spot, then gives the member
    // to its own movement a while).
    struct FightTetherWalkState
    {
        std::uint64_t targetKey = 0;
        bool holdOn = false;           // explicit flags with a start time, so an unset deadline never reads as active on a high clock
        std::uint32_t holdStartMs = 0;
        bool backoffOn = false;
        std::uint32_t backoffStartMs = 0;
        bool walkedOn = false;
        std::uint32_t lastWalkMs = 0;
        float lastDist = 0.0f;
        unsigned noHeadway = 0;
    };

    enum class FightTetherGate : std::uint8_t { Inside, BackedOff, Throttled, Go };

    // Whether a walk back may be made this tick: not while the member is inside the bound (the headway count starts over), not
    // during a backoff, and not within kFightTetherWalkBackMs of its last walk (one walk per member per that time, no count: it
    // fires every time the member is past the bound).
    inline FightTetherGate FightTetherSuperviseGate(FightTetherWalkState& s, bool outside, std::uint32_t now)
    {
        if (!outside)
        {
            s.noHeadway = 0;
            s.lastDist = 0.0f;
            return FightTetherGate::Inside;
        }
        if (s.backoffOn)
        {
            if (now - s.backoffStartMs < kFightTetherBackoffMs)
                return FightTetherGate::BackedOff;
            s.backoffOn = false;
        }
        if (s.walkedOn && now - s.lastWalkMs < kFightTetherWalkBackMs)
            return FightTetherGate::Throttled;
        return FightTetherGate::Go;
    }

    // Walks with no headway (a wall or another floor between) go straight to the reference's own spot, a point the navmesh knows.
    inline bool FightTetherWalkDirect(FightTetherWalkState const& s)
    {
        return s.noHeadway >= kFightTetherDirectAfterWalks;
    }

    // The distance a walk back's headway is measured on: from the member to the spot the walk heads for (FightTetherReference).
    inline float FightTetherHeadwayDist(FightTether const& t, FightTetherMember const& m)
    {
        float rx = 0.0f, ry = 0.0f, rz = 0.0f;
        FightTetherReference(t, m, rx, ry, rz);
        return FightTetherDist(m.x, m.y, m.z, rx, ry, rz);
    }

    // The headway of one walk: true with the walk made (the throttle stamped for it), false when the member made no headway for
    // kFightTetherNoHeadwayWalks walks and is given to its own movement for a while (the count cleared, the backoff armed).
    inline bool FightTetherNoteWalkHeadway(FightTetherWalkState& s, float dist, std::uint32_t now)
    {
        if (s.lastDist > 0.0f && dist > s.lastDist - kFightTetherHeadwayYd)
            ++s.noHeadway;
        else
            s.noHeadway = 0;
        s.lastDist = dist;
        if (s.noHeadway >= kFightTetherNoHeadwayWalks)
        {
            s.noHeadway = 0;
            s.lastDist = 0.0f;
            s.backoffOn = true;
            s.backoffStartMs = now;
            return false;
        }
        s.walkedOn = true;
        s.lastWalkMs = now;
        return true;
    }

    // The unit the member fights or was just walked back from: no pick and no reach toward it for kFightTetherTargetHoldMs.
    inline void FightTetherHoldTarget(FightTetherWalkState& s, std::uint64_t key, std::uint32_t now)
    {
        s.targetKey = key;
        s.holdOn = true;
        s.holdStartMs = now;
    }

    // Whether the member is still held off the unit `key`: not for another unit, not once the hold ran its kFightTetherTargetHoldMs
    // (cleared here), and not when it can shoot (or hit) the unit where it stands: then it is no reason to move, and the unit it
    // shares with the tank is its pick again. `shootableHere` is asked only once the hold is live for the unit: a hold that is over
    // costs no sight ray.
    template <class ShootableHere>
    inline bool FightTetherTargetHeld(FightTetherWalkState& s, std::uint64_t key, std::uint32_t now, ShootableHere const& shootableHere)
    {
        if (!s.holdOn || s.targetKey != key)
            return false;
        if (now - s.holdStartMs >= kFightTetherTargetHoldMs)
        {
            s.holdOn = false;
            return false;
        }
        return !shootableHere();
    }

    // The same for a value computed up front.
    inline bool FightTetherTargetHeld(FightTetherWalkState& s, std::uint64_t key, std::uint32_t now, bool shootableHere)
    {
        return FightTetherTargetHeld(s, key, now, [shootableHere] { return shootableHere; });
    }

    // The facts of the run read (TbRun.cpp FightTetherOfMember), each read by the glue where its lookup lives.
    struct FightTetherRunFacts
    {
        bool isLead = false;        // the tank (the lead bot) is the anchor, never tethered
        bool playerLed = false;     // a player-led run is not the bot-only run the tether is for
        bool reviveBring = false;   // the run is bringing the member back: it is on the run's own walk
        bool runningBack = false;
        bool losKeepsHold = false;
        bool tacticsOwnMove = false; // a boss tactic's movement owns the member's moves
        bool surfacing = false;      // a breath surfacing owns them too
        bool hasGroup = false;
        bool allBots = false;        // a party with a real player in it is no bot-only run
        bool leadOnMap = false;      // the lead, in the world on the member's map
        bool memberInCombat = false;
        bool leadAlive = false;
        bool leadInCombat = false;
    };

    // Whether the tether holds this member at all: a running bot-only dungeon party with its lead on the member's map, and a fight
    // under way (the lead bot or the member in combat; the run's own tick is a second old). A member whose moves the run or a
    // tactic already owns is left alone.
    inline bool FightTetherRunApplies(FightTetherRunFacts const& f)
    {
        if (f.isLead || f.playerLed || f.reviveBring || f.runningBack || f.losKeepsHold)
            return false;
        if (f.tacticsOwnMove || f.surfacing)
            return false;
        if (!f.hasGroup || !f.allBots || !f.leadOnMap)
            return false;
        return f.memberInCombat || (f.leadAlive && f.leadInCombat);
    }

    // The anchor of a stand pull: the stand while the leash holds the stand's fight, not once the tank's hold on it was released (no
    // unit came to the stand: the tank goes to the pack and the ranged members follow it) or a fight-back emergency split lets the
    // members follow the tank past the roam edge. The tank's own pullback run keeps it.
    inline bool FightTetherAnchorIsStand(bool leashOn, bool tankReleased, bool fightBackSplit = false)
    {
        return leashOn && !tankReleased && !fightBackSplit;
    }

    // The flat distance from a point move's destination to the point the leash or the tether sent. Only x and y are compared: the
    // core snaps the final destination's height to the ground while a leash point's height is a blend of the member's and the edge's
    // (StandPullLeashWalkBack), so on a ramp the two heights differ by more than the tolerance and say nothing about the walk.
    inline float GuardedWalkFlatOffYd(float dx, float dy, float x, float y)
    {
        float const offX = dx - x, offY = dy - y;
        return std::sqrt(offX * offX + offY * offY);
    }

    // The follow-up of the leash's and the tether's send-time walk check (#1116): a walk under way is checked again while it runs, so a
    // mine an agent drops on the remaining route, or a re-path the core makes after a root or a speed change, does not walk the member
    // into a ring. Forget: the walk ended or another move replaced it; Hold: the point move is still there but has no destination to
    // compare (a root or a cast makes the core StopMoving during it, and the core re-paths on its own when that ends); Wait: not the
    // recheck interval yet; Check: ask the walk gate now.
    enum class GuardedWalkRecheck { Forget, Hold, Wait, Check };

    inline GuardedWalkRecheck PlanGuardedWalkRecheck(bool pointMove, bool hasDest, float destOffYd, std::uint32_t sinceCheckMs)
    {
        if (!pointMove)
            return GuardedWalkRecheck::Forget;   // the walk ended or another move replaced it
        if (!hasDest)
            return GuardedWalkRecheck::Hold;     // still the walk, but it stands still for now
        if (destOffYd > kGuardedWalkDestYd)
            return GuardedWalkRecheck::Forget;   // a re-pathed point is another walk
        return sinceCheckMs < kGuardedWalkRecheckMs ? GuardedWalkRecheck::Wait : GuardedWalkRecheck::Check;
    }
}
