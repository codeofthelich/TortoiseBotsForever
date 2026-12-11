#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>

// Pure policy for the party around a stand-pull row's stand (issue #945).
//
// A stand-pull row (kPlanFlagStandPull with the move row of its stand right before it) holds the party at the stand
// and pulls the pack from there, so the fight comes to the stairs and the room's other packs sleep. Scholomance
// 897h (2026-12-07, stand 216.9 48.0 above the Reliquary): the tank held the stand both times, but run A's mage walked
// 14 yd ahead into the room during the 6 s patrol hold and started the fight itself, and in run B, 4 s after the
// pullback, the priest, mage, rogue and hunter stood 20-25 yd inside the room (their range/sight approach walked them
// there) and woke the south cluster and the lane patroller: 8-9 units, four dead.
//
// Two rules, both bounded to the row and its stand:
// - the hold: while the row holds at its stand, every member stays within kStandPullHoldYd of it (the run walks the
//   one farthest out back), and the pull waits at most kStandPullGatherMs for that before it goes out anyway; the
//   pull's crowd control goes out only from a caster standing there (DungeonRun::StandPullMembersOut and the cc filter);
// - the leash: for the one fight the row's pullback from the stand opened (DungeonRun::StandLeashTick drops it at that
//   fight's end, with the lead bot off the stand, or with the lead bot dead), a member's walk toward a hostile that is
//   not attacking the party is held whenever it would take the member past the stand's leash. Ranged bots and healers
//   keep kStandPullHoldYd: they shoot from the stand, the pack comes to it. Melee keep the same until the fight has run
//   kStandPullComeMs (a unit that did not come by then will not), then they may step toward it, never past
//   kStandPullChaseYd of the stand; the tank's own target they always reach. A unit attacking a party member is always
//   reached, and with the tank dead or out of the fight nothing is held. A walk toward a unit past the edge is a point
//   move to the edge, never a chase; a held reach issues no walk and ends only its own chase of that target (other
//   movement goes on); a member past the leash is walked back to its edge, by its reach and, when its target is in range
//   and it never reaches, by the per-tick walk back (StandPullLeashWalkBack). The tank is not leashed: it has to pick up
//   what hits another member, and its own shot walk (DME 12-08: 11.9 yd off the stand) does not end the leash (kStandPullTankRoamYd);
//   its reach (StandPullTankReach) is held for the whole fight while the unit it would walk to stands past the chase edge (a unit on
//   another member: past kStandPullTankPickupYd), so the pulled pack comes to the stand (DME 12-08/12-09: the tank fought 12-13.5 yd
//   off it; 12-06 dme-10b: it left the stand once a 10 s window ended). The lead bot's own pullback run is no roam: only
//   kStandPullRoamGraceMs of it past kStandPullTankRoamYd ends the leash.
//   A unit attacking the party is reached from outside the leash only when the member cannot reach it from inside it (the
//   leash plus its reach): DME 12-08 seq 25 the casters stood 13-17 yd out for the whole fight on the tank's target.
//
// kStandPullChaseYd from the Scholomance geometry: the stand stands 22-25 yd from the room's four units, about 18 yd from
// the lane patroller's line (y 29-30) and 28-30 yd from the south cluster (240,30). 10 yd from the stand toward the room
// (227,47) still keeps 16-17 yd off the lane and 21 yd off the south cluster, outside the 18-20 yd a level-58-60 unit
// wakes at against the party's level 60; at 15 yd (232,46) the lane is 16 yd and the cluster 17 yd away, inside it.
namespace ai
{
    constexpr float kStandPullHoldYd = 6.0f;              // every member this close to the stand (ranged: the whole fight)
    constexpr float kStandPullChaseYd = 10.0f;            // melee toward a unit that did not come: never farther
    constexpr std::uint32_t kStandPullComeMs = 8000;      // the fight's time the pulled units have to come to the stand
    constexpr std::uint32_t kStandPullGatherMs = 10000;   // the pull waits at most this for the members to be at the stand
    constexpr float kStandPullTankRoamYd = 20.0f;         // the lead bot farther than this from the stand: that fight is not the stand's
    constexpr float kStandPullTankPickupYd = 40.0f;       // the tank picks up a unit that is on another member within this of the stand, never past it
    constexpr std::uint32_t kStandPullTankGiveUpMs = 20000; // the tank's hold is released once no unit came within kStandPullChaseYd and none lost hp for this long
    constexpr std::uint32_t kStandPullRoamGraceMs = 15000; // the lead bot may be past kStandPullTankRoamYd this long (its own pullback run) before the leash goes

    // The leash a run member's own AI reads (TortoiseBots::run::StandLeashOfMember). on: the member's run is in the fight
    // a stand-pull row's pullback from the stand opened; fightMs: how long that fight has run.
    struct StandPullLeash
    {
        bool on = false;
        float x = 0.0f, y = 0.0f, z = 0.0f;   // the stand
        std::uint32_t fightMs = 0;
        bool membersSuspended = false; // the lead bot is past kStandPullTankRoamYd of the anchor (the roam grace): no member is held or walked back
        bool tankReleased = false; // no unit came to the stand for kStandPullTankGiveUpMs (DungeonRun::StandLeashTick): the tank goes to it
    };

    // One walk the member's reach would make toward a hostile.
    struct StandPullReachFacts
    {
        bool melee = false;
        float bx = 0.0f, by = 0.0f, bz = 0.0f;   // the member
        float tx = 0.0f, ty = 0.0f, tz = 0.0f;   // its target
        float reachYd = 0.0f;                    // the spell range, or the melee reach
        bool targetHitsParty = false;            // the target's victim is a party member (or its pet)
        bool tanksTarget = false;                // the target is the tank's own victim
        bool tankFighting = false;               // the tank is alive and in the fight
        bool pointSees = true;                   // the point the member would stand on (its edge point, or where it stands on it) sees the target
        bool fleeing = false;                    // the target runs from the fight (the core's flee state, or the low-hp flee for help): the tank goes after it
    };

    enum class StandPullReach : std::uint8_t { Free, Hold, EdgeMove, WalkBack };

    inline float StandPullLeashDistance(float ax, float ay, float az, float bx, float by, float bz)
    {
        float const dx = ax - bx, dy = ay - by, dz = az - bz;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    // Whether the tank still holds the fight the leash was armed for (StandPullFacts::tankFighting): alive and in combat,
    // or alive with the pull just gone out and no fight yet (fightMs 0: the tank's shot has not put it in combat). Before
    // r5 the window between the pull order and the tank's combat was free: the party walked out to the pulled unit.
    inline bool StandPullTankHolds(bool tankAlive, bool tankInCombat, std::uint32_t fightMs)
    {
        return tankAlive && (tankInCombat || fightMs == 0);
    }

    // How far from the stand the member may stand: kStandPullHoldYd, or kStandPullChaseYd for melee once the fight has
    // run kStandPullComeMs.
    inline float StandPullLeashLimitYd(StandPullLeash const& l, bool melee)
    {
        return melee && l.fightMs >= kStandPullComeMs ? kStandPullChaseYd : kStandPullHoldYd;
    }

    constexpr float kStandPullEdgeMarginYd = 1.0f; // a walk back ends this far inside the edge; past it by this, walk back

    // #1088 r3 (Maraudon orange step 285): the leash gives way to a creature keep-out ring (AiPlayerbot.AvoidCreatureAuras). The
    // leash holds the party at the stand and walks a member back onto it; when the pulled pack sits on the stand, that point is
    // inside the ring the member's own keep-out step must leave. The ring wins: a walk whose END point is ringed is refused (the
    // host's PartyWalkAllowed, one check point for the stand leash and the fight tether), and a ringed hold or walk-to point
    // releases the member (Free) instead of holding it where the ring pushes it out again. `endPointRinged` is the caller's world
    // read (PossibleTriggersValue::EndPointRinged); this header only decides. A refused walk is asked again on the caller's own
    // throttle, so a member is never frozen: with every walk refused it stays Free.
    inline bool StandPullWalkRefusedByRing(bool avoidAuras, bool endPointRinged)
    {
        return avoidAuras && endPointRinged;
    }

    // The reach verdict with the ring: a ringed Hold/EdgeMove/WalkBack gives way to Free; Free stays Free.
    inline StandPullReach StandPullRingVerdict(StandPullReach verdict, bool avoidAuras, bool endPointRinged)
    {
        return StandPullWalkRefusedByRing(avoidAuras, endPointRinged) ? StandPullReach::Free : verdict;
    }

    // Whether a unit at `target` yd from the stand can be reached from the member's edge point (kStandPullEdgeMarginYd inside
    // the edge, where every leash walk ends): the unit within the reach of that point, not of the edge itself (r5 review: a
    // unit between the two left melee holding 1 yd short of it).
    inline bool StandPullReachableFromEdge(float limit, float reachYd, float target)
    {
        return target <= limit - kStandPullEdgeMarginYd + reachYd;
    }

    // The member's reach toward a hostile under the leash.
    // Free: the reach moves as before (the core's chase, unbounded). Only for: no leash, the tank dead or out of the
    // fight, a target attacking the party, melee on the tank's own target, and a target standing inside the leash.
    // EdgeMove: a member inside the leash whose target stands past its edge, and that it may go for (a ranged member or
    // early melee: the target within the limit plus its reach of the stand; melee past kStandPullComeMs: any), gets a
    // point move to (wx, wy, wz), kStandPullEdgeMarginYd inside the edge on the stand's line to the target, never a
    // chase (a chase follows a fleeing or evading unit out past the edge).
    // Hold: the reach issues no walk, and the caller ends a chase of THIS target under way (nothing else is stopped:
    // other movement goes on). A member inside whose target it may not go for, or one standing on its edge point
    // (within kStandPullEdgeMarginYd of it); a member on the far side of the ring is moved across, not held.
    // WalkBack: a member more than kStandPullEdgeMarginYd past the edge (its chase of this target ended first) is walked
    // back to (wx, wy, wz), kStandPullEdgeMarginYd inside the edge on its line to the stand.
    inline StandPullReach StandPullLeashReach(StandPullLeash const& l, StandPullReachFacts const& r, float& wx, float& wy,
        float& wz)
    {
        if (!l.on || l.membersSuspended || !r.tankFighting)
            return StandPullReach::Free;
        // A unit attacking the party (and a melee member's own target the tank holds) is the defence: reached wherever it
        // is, unless the member can reach it from inside the leash (r5): then the leash holds and the member stands at its
        // edge, melee up to the chase edge at once (the pack is on the tank, there is nothing to wait for).
        bool const defence = r.targetHitsParty || (r.melee && r.tanksTarget);
        float const limit = defence && r.melee ? kStandPullChaseYd : StandPullLeashLimitYd(l, r.melee);
        float const bot = StandPullLeashDistance(r.bx, r.by, r.bz, l.x, l.y, l.z);
        float const target = StandPullLeashDistance(r.tx, r.ty, r.tz, l.x, l.y, l.z);
        // ... and it is no defence the leash holds when the member would stand where it cannot see the unit (round-6 review: a
        // caster at its edge point round a corner from the tank's target never cast): then it goes for it as before.
        if (defence && (!StandPullReachableFromEdge(limit, r.reachYd, target) || !r.pointSees))
            return StandPullReach::Free;
        if (target <= limit)
            return StandPullReach::Free;
        if (bot > limit + kStandPullEdgeMarginYd)
        {
            float const k = (limit - kStandPullEdgeMarginYd) / bot;
            wx = l.x + (r.bx - l.x) * k;
            wy = l.y + (r.by - l.y) * k;
            wz = l.z + (r.bz - l.z) * k;
            return StandPullReach::WalkBack;
        }
        bool const goes = (r.melee && l.fightMs >= kStandPullComeMs) || StandPullReachableFromEdge(limit, r.reachYd, target);
        if (!goes)
            return StandPullReach::Hold;
        float const k = (limit - kStandPullEdgeMarginYd) / target;
        wx = l.x + (r.tx - l.x) * k;
        wy = l.y + (r.ty - l.y) * k;
        wz = l.z + (r.tz - l.z) * k;
        if (StandPullLeashDistance(r.bx, r.by, r.bz, wx, wy, wz) <= kStandPullEdgeMarginYd)
            return StandPullReach::Hold; // already on its edge point
        return StandPullReach::EdgeMove;
    }

    // The tank's reach toward a hostile in the leash's fight (#949 dme-9: the tank walked 13.5 yd off the stand toward the pulled
    // treant at both stands and fought there, 12 yd off at the second; dme-10b: the 10 s hold ended and the tank walked 22.6 yd
    // out, 17.5 yd at seq 25). The tank is no member to walk back, and it must pick up what hits another member, but a unit
    // that is not on anyone else comes to it: for the WHOLE fight Free for a unit within the chase edge (kStandPullChaseYd) of
    // the stand and for one attacking another member of the party within kStandPullTankPickupYd; else Hold: no walk, and the
    // caller ends a chase of THIS target under way. `targetHitsParty` here is a victim other than the tank itself. A ranged unit
    // that attacks the tank from more than kStandPullChaseYd off the stand is held too, by design (the tank's ranged shot, its
    // taunt and its target switch still run; only its walk toward the unit waits: the party's ranged members reach it from the
    // stand's edge); a unit that stays away for kStandPullTankGiveUpMs with nothing hurt releases the hold (l.tankReleased, DungeonRun::StandLeashAwayTick).
    inline StandPullReach StandPullTankReach(StandPullLeash const& l, StandPullReachFacts const& r)
    {
        if (!l.on || l.tankReleased || r.fleeing)
            return StandPullReach::Free;
        float const target = StandPullLeashDistance(r.tx, r.ty, r.tz, l.x, l.y, l.z);
        if (target <= kStandPullChaseYd)
            return StandPullReach::Free;
        // A unit on another member is picked up, but only from the part of the room the pack came to (dme-10b seq 25 pull #2:
        // the tank followed a unit on a member out of the stand and the party after it).
        if (r.targetHitsParty && target <= kStandPullTankPickupYd)
            return StandPullReach::Free;
        return StandPullReach::Hold;
    }

    // gnome-full-1517: the stand-pull chase veto, a step-long outer bound on the tank's reach. Gnomeregan step 170 (12-09,
    // level 34): the hold was lifted 10 s into the fight and the tank chased Dark Iron Agents 30-105 yd off its group-12 stand;
    // 110 s later it died 104.9 yd from the stand, 12.8 yd from group 14's point and 30 yd from group 13's, the whole party after
    // it (wipe). Nothing bounds that chase once the leash is gone: the tank's reach is Free for a fleeing unit, for a unit on
    // another member within kStandPullTankPickupYd and after the give-up release, and the leash itself drops at that fight's end or
    // once the lead bot has been past kStandPullTankRoamYd for kStandPullRoamGraceMs.
    // This veto holds whatever the target is (fleeing, on a member, after the give-up release, after the hold lift and after the
    // leash dropped: that is the point). kStandChaseVetoPackYd 50 covers every spot on the group-12 ramp more than kStandChaseVetoYd
    // from the stand: a point 40.5 yd from the stand toward group 13 is 45.9 yd from group 13's pull point.
    constexpr float kStandChaseVetoYd = kStandPullTankPickupYd;   // 40: past this from the stand ...
    constexpr float kStandChaseVetoPackYd = 50.0f;                // ... and within this of a later pull/boss row's point: no reach
    constexpr float kStandChaseVetoSamePackYd = 15.0f;            // a later row this close to the current row's point is the same pack
    constexpr std::size_t kStandChaseVetoPoints = 4;              // the next four pull/boss rows of the leg
    struct StandChaseVeto
    {
        bool on = false;
        float x = 0.0f, y = 0.0f, z = 0.0f;                       // the row's stand (the plan's move row)
        std::size_t n = 0;
        float px[kStandChaseVetoPoints] = {}, py[kStandChaseVetoPoints] = {}, pz[kStandChaseVetoPoints] = {};
    };

    // True: the target stands MORE than kStandChaseVetoYd (3D) from the stand and within kStandChaseVetoPackYd of one of the n
    // points. Nothing past the stand's own chase edge is reached then: the tank stands where it is, its other actions go on.
    inline bool StandChaseVetoed(StandChaseVeto const& v, float tx, float ty, float tz)
    {
        if (!v.on || v.n == 0)
            return false;
        if (StandPullLeashDistance(tx, ty, tz, v.x, v.y, v.z) <= kStandChaseVetoYd)
            return false;
        for (std::size_t i = 0; i < v.n && i < kStandChaseVetoPoints; ++i)
            if (StandPullLeashDistance(tx, ty, tz, v.px[i], v.py[i], v.pz[i]) <= kStandChaseVetoPackYd)
                return true;
        return false;
    }

    // What the per-tick supervision reads about a member in the leash's fight (the glue fills it).
    struct StandPullSuperviseFacts
    {
        StandPullReachFacts reach;   // melee, the member, its target (when hasTarget), reachYd, targetHitsParty, tanksTarget, tankFighting
        bool hasTarget = false;
        bool underAttack = false;    // a hostile is on the member itself: it answers it where it stands
        bool pointSees = true;       // the walk-back point sees the member's current target (the glue reads it from the point this returns)
    };

    // A member past its edge whose target is in range never calls its reach (nothing out of range to walk to): nobody
    // walks it back (DME 12-08 seq 25: the priest, mage, rogue and hunter 13-17 yd out for 35 s). True: the member is
    // walked to (wx, wy, wz), kStandPullEdgeMarginYd inside its edge on the line to the stand. False: it stays: no leash,
    // the tank dead or out of the fight, a hostile on the member, inside the leash, a walk-back point that cannot see its target
    // (pointSees), a unit the member can reach only from outside the leash (it must move there; its reach does, and the leash does not pull it back),
    // or a unit attacking the party that the walk-back point is out of range of (the member keeps casting where it stands).
    inline bool StandPullLeashWalkBack(StandPullLeash const& l, StandPullSuperviseFacts const& s, float& wx, float& wy,
        float& wz)
    {
        StandPullReachFacts const& r = s.reach;
        if (!l.on || l.membersSuspended || !r.tankFighting || s.underAttack)
            return false;
        // A walk to a point that cannot see the member's target would stop its casts: it stays (round-6 review).
        if (s.hasTarget && !s.pointSees)
            return false;
        bool const defence = s.hasTarget && (r.targetHitsParty || (r.melee && r.tanksTarget));
        float const limit = defence && r.melee ? kStandPullChaseYd : StandPullLeashLimitYd(l, r.melee);
        float const bot = StandPullLeashDistance(r.bx, r.by, r.bz, l.x, l.y, l.z);
        if (bot <= limit + kStandPullEdgeMarginYd)
            return false;
        if (defence && !StandPullReachableFromEdge(limit, r.reachYd, StandPullLeashDistance(r.tx, r.ty, r.tz, l.x, l.y, l.z)))
            return false;
        float const k = (limit - kStandPullEdgeMarginYd) / bot;
        wx = l.x + (r.bx - l.x) * k;
        wy = l.y + (r.by - l.y) * k;
        wz = l.z + (r.bz - l.z) * k;
        // A unit attacking the party is no reason to walk the member where it could not reach that unit: a walk-back point
        // out of range of it would start the member out again by its reach (#949 r6 L2: walk back, reach, walk out, walk back).
        if (defence && StandPullLeashDistance(wx, wy, wz, r.tx, r.ty, r.tz) > r.reachYd)
            return false;
        return true;
    }

    // fu-holdleash: the sweeping hold's leash on the tank's reach (DungeonRun::HoldTankLeashFor fills it while the run is in a
    // HoldSweeps hold's event fight, r.holdSweepFightMs 0, a step that is no escort). zf-stairs-2010: the tank's chase followed a
    // Sandfury down the ramp to the stairs' base, 50 yd off the spot, between the run's own 4 s move orders (HoldLeashTick);
    // zf-full2-1733: 29.7 yd off on wave 2, then the wipe. A unit that runs down the ramp is the wave's, not the tank's.
    struct HoldTankLeash
    {
        bool on = false;
        float x = 0.0f, y = 0.0f, z = 0.0f; // the hold spot
        float edgeYd = 0.0f;                // the fight edge: the hold's radius + kHoldLeashOverYd
        float crewYd = 0.0f;                // radius + kCrewSweepOverYd for a kPlanFlagCrewGuard hold, else 0
    };

    // The tank's reach toward a hostile under a sweeping hold's leash: Free within the edge (the unit comes to the spot) and
    // inside a crew-guard hold's crew bound (the sweep picks idle units out to radius + 10 yd there, and a taunted unit past the
    // edge is the crew's, not a chase); else Hold: no walk, and the caller ends a chase of THIS target under way. A fleeing
    // unit is NOT freed here (unlike StandPullTankReach): a runner down the ramp is the wave's, the party kills it when it
    // comes back.
    inline StandPullReach HoldTankReach(HoldTankLeash const& l, float tx, float ty, float tz)
    {
        if (!l.on)
            return StandPullReach::Free;
        float const d = StandPullLeashDistance(tx, ty, tz, l.x, l.y, l.z);
        if (d <= l.edgeYd)
            return StandPullReach::Free;
        if (l.crewYd > 0.0f && d <= l.crewYd)
            return StandPullReach::Free;
        return StandPullReach::Hold;
    }
}
