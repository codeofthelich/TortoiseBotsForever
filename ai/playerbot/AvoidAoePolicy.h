#pragma once

// Pure decision rules for POS-2 (proactive AoE avoidance).
// Ported donor behaviour (mod-playerbots @ 79bd4281):
//   AvoidAoeAction::Execute (3-case sensor: dynobj aura, trap GO,
//     trigger NPC) + BestPositionForMeleeToFlee /
//     BestPositionForRangedToFlee (strafe-first, stay-in-range) +
//     MaxAoeAvoidRadius cap.
// Donor shape kept: radius cap 15yd; melee strafes +-90 degrees off the
// angle to the target first (non-strict), straight away only when tanking
// or as fallback; ranged strafes +-90 degrees off the angle to the target
// first, then straight away from the target, then straight away from the
// hazard. Strict candidates (the straight-line ones) must keep the bot in
// its combat band: melee stays within TooClose reach of the target, ranged
// stays inside the TooClose..Spell band.
// Adapted: callers own game state (positions, LoS, path, aggro checks via
// FindStep); this header owns the candidate ordering and the band tests so
// the rules stay testable in tools/test_avoid_aoe_policy.cpp.
// No core includes.

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ai
{
    // Donor radius cap: hazards bigger than this are not dodged by stepping.
    constexpr float kMaxAoeAvoidRadiusYd = 15.0f;

    // Trap discovery range: wide enough that a held destination can be checked
    // against the fire around it, not only the fire under the bot (max(30 yd,
    // the largest supported hazard + 15 yd)).
    constexpr float kTrapScanRangeYd = 30.0f;

    // A retry step for a fire wider than the escape step (which is capped at
    // the flee distance).
    constexpr float kAoeFallbackStepYd = 12.0f;

    // The widened last-resort search: a full ring of headings at a third, wider
    // step, for the fires the ordered candidate list misses.
    constexpr float kAoeFallbackWideStepYd = 20.0f;
    constexpr int kAoeFallbackHeadings = 16;

    // Trap hazard radius. A trap GO's data2 radius (10 yd on Zul'Gurub's Inferno
    // 177764) is the activation radius, not the reach of its spell: Flames 19628
    // is school damage at the source with SpellRadius index 8 = 5 yd. A step out
    // and a walk back in use the spell's own circle plus this margin, so the
    // no-go zone is where the spell hits, not the whole trap trigger.
    constexpr float kTrapHazardMarginYd = 2.0f;

    inline float TrapHazardRadius(float spellRadiusYd, float trapRadius)
    {
        return spellRadiusYd > 0.0f ? spellRadiusYd + kTrapHazardMarginYd : trapRadius;
    }

    // A damaging ground effect as plain numbers (a trap GO's spell circle, a
    // damaging dynamic object). Centre to centre in 3D, the core's measure.
    struct AoeHazardCircle
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float radius = 0.0f;
    };

    // Implicit target pair of an effect that hits enemies around its source
    // (Flames 19628: CASTER_SRC + ENEMY_AOE_AT_SRC_LOC).
    constexpr int kAoeAtSourceTargetA = 22;
    constexpr int kAoeAtSourceTargetB = 15;

    inline bool InsideAoeHazard(const AoeHazardCircle& hazard, float x, float y, float z)
    {
        float const dx = hazard.x - x;
        float const dy = hazard.y - y;
        float const dz = hazard.z - z;
        return hazard.radius > 0.0f && std::sqrt(dx * dx + dy * dy + dz * dz) < hazard.radius;
    }

    // Where a move towards a unit stops: the unit's centre moved toward the
    // bot by the action's stop range (melee reach, spell/heal range). Judging
    // the centre holds a reach whose target stands in fire although the bot
    // stops at its edge; the clamp keeps the point from passing the bot.
    struct AoePoint
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
    };

    inline AoePoint ReachEndpoint(float targetX, float targetY, float targetZ, float botX, float botY, float botZ,
        float stopRange)
    {
        float const dx = botX - targetX;
        float const dy = botY - targetY;
        float const dz = botZ - targetZ;
        float const distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (stopRange <= 0.0f || distance <= 0.0f)
            return AoePoint{targetX, targetY, targetZ};
        if (stopRange >= distance)
            return AoePoint{botX, botY, botZ};
        float const scale = stopRange / distance;
        return AoePoint{targetX + dx * scale, targetY + dy * scale, targetZ + dz * scale};
    }

    // A step-out landing as plain numbers.
    struct AoeLanding
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
    };

    // A step-out's landing must clear every damaging circle, not only the one it
    // leaves: the next fire is usually beside the one under the bot.
    inline bool LandingInsideHazard(const std::vector<AoeHazardCircle>& hazards, float x, float y, float z)
    {
        for (const AoeHazardCircle& hazard : hazards)
            if (InsideAoeHazard(hazard, x, y, z))
                return true;
        return false;
    }

    // Heading ring for the widened last-resort search: evenly spaced headings
    // all round the bot, so a fire the ordered candidate list steps the bot
    // past cannot wedge the bot in place.
    inline void AoeFallbackHeadings(float* out)
    {
        constexpr float twoPi = 6.2831853072f;
        for (int i = 0; i < kAoeFallbackHeadings; ++i)
            out[i] = twoPi * float(i) / float(kAoeFallbackHeadings);
    }

    // The widened search's pick: the first landing, in search order (nearest step
    // first, then heading), that clears every damaging circle and the circle
    // being stepped out of. -1 when every candidate stands in fire - the caller
    // then stays put; a landing in the next fire is not an escape from this one.
    inline int ChooseClearAoeLanding(const std::vector<AoeHazardCircle>& hazards, const AoeHazardCircle& current,
        const AoeLanding* landings, int count)
    {
        for (int i = 0; i < count; ++i)
            if (!InsideAoeHazard(current, landings[i].x, landings[i].y, landings[i].z) &&
                !LandingInsideHazard(hazards, landings[i].x, landings[i].y, landings[i].z))
                return i;
        return -1;
    }

    // The trap hold (the avoid_cast CastHoldsMove shape): a move whose destination
    // lies in a damaging circle is held, so a bot does not walk back into fire it
    // stepped out of. Not the step-out itself and not a move whose target is the
    // bot.
    inline bool HazardsHoldMove(bool isWalkOut, bool targetIsSelf, bool hasDestination, float x, float y, float z,
                                const std::vector<AoeHazardCircle>& hazards)
    {
        if (isWalkOut || targetIsSelf || !hasDestination)
            return false;
        return LandingInsideHazard(hazards, x, y, z);
    }

    // Radius gate shared by all three sensor cases.
    inline bool IsAvoidableAoeRadius(float radius)
    {
        return radius > 0.0f && radius <= kMaxAoeAvoidRadiusYd;
    }

    // A dynamic object that marks a hazard: a non-positive spell effect within
    // the dodge cap, from a caster that is not a friend of the bot. The
    // friendly exemption applies to a player-controlled caster only (a player,
    // its pet or its charm): a friendly mage's Blizzard marks no hazard, but a
    // trigger NPC's damaging cloud hurts everyone, so a creature's cloud is a
    // hazard whatever its faction.
    inline bool DynObjIsHostileHazard(bool positiveEffect, bool casterPlayerControlled, bool casterFriendly,
        float radius)
    {
        return !positiveEffect && IsAvoidableAoeRadius(radius) && !(casterPlayerControlled && casterFriendly);
    }
    // One effect of a live ground ring's spell (a CREATE_AREATRIGGER effect,
    // e.g. Flamestrike 8422 on this core: school damage, a create-areatrigger
    // effect and a periodic-dummy aura): only a hurting effect marks the ring,
    // school damage or a periodic-damage aura, both non-positive. The
    // create-areatrigger effect itself only places the ring, the periodic
    // dummy only tags its victims, and a persistent-area aura is the dynobj
    // sensor's cloud, not a ring. Effect-only test (no radius gate, no caster
    // test): callers own those, and the unit test feeds bare triples.
    inline bool DamagingAreaTriggerEffect(int effect, int aura, bool positiveEffect)
    {
        if (positiveEffect)
            return false;
        if (effect == 2) // SPELL_EFFECT_SCHOOL_DAMAGE
            return true;
        return effect == 6 && aura == 3; // SPELL_EFFECT_APPLY_AURA + SPELL_AURA_PERIODIC_DAMAGE
    }

    // A periodic-trigger aura whose triggered spell hurts around the caster
    // marks a hazard — but not the same one for every unit (#971 review):
    // school damage keeps the old rule (invisible NOT_SELECTABLE emitters
    // only: selectable mobs with a permanent burning aura such as Fire
    // Shield II 184 on the Scarlet Conjuror 4297 must stay fightable, or
    // melee would step out forever), while self-centred weapon-damage spins
    // (Herod's Whirlwind 8989 -> 15578: EFFECT_WEAPON_DAMAGE_NOSCHOOL at
    // TgtA CASTER_SRC / TgtB ENEMY_AOE_AT_SRC_LOC, 8 yd) are accepted on any
    // unit, selectable bosses included. Effect-only test (no radius check):
    // callers own the radius gate and the range test, and the unit test
    // feeds bare effect/target/selectable triples.
    inline bool TriggerSpellMarksSpinHazard(int effect, int targetA, int targetB, bool selectable)
    {
        if (effect == 2) // SPELL_EFFECT_SCHOOL_DAMAGE
            return !selectable;
        if (targetA != kAoeAtSourceTargetA || targetB != kAoeAtSourceTargetB)
            return false;
        return effect == 17 || // SPELL_EFFECT_WEAPON_DAMAGE_NOSCHOOL (Herod 15578)
            effect == 58 ||    // SPELL_EFFECT_WEAPON_DAMAGE
            effect == 31;      // SPELL_EFFECT_WEAPON_PERCENT_DAMAGE
    }

    // A periodic-trigger aura whose triggered spell lays a ground cloud
    // (SPELL_EFFECT_PERSISTENT_AREA_AURA 27) on every tick: Sapphiron's
    // Blizzard emitter 16474 carries Chill 28534, which drops Chill 28547 (a
    // persistent periodic-damage aura at the emitter's feet) every 3 s. The
    // circle is the effect-27 spell's own radius around the emitter, and the
    // emitter is a hazard between ticks too, not only while a cloud exists.
    // Harmful effects only, and invisible (NOT_SELECTABLE) emitters only, the
    // school-damage rule: a selectable mob that drops a cloud on itself must
    // stay fightable; the cloud it leaves behind is seen by the dynamic-object
    // sensor (it does not follow the mob). No placement-target check: a
    // periodic tick casts on the aura holder, so the cloud lands on the
    // emitter. Effect-only test; callers own the radius gate and the range.
    inline bool TriggerSpellMarksGroundHazard(int effect, bool positiveEffect, bool selectable)
    {
        return effect == 27 && !positiveEffect && !selectable; // SPELL_EFFECT_PERSISTENT_AREA_AURA
    }

    // Strafe-first candidate order. Returns the ordered heading offsets
    // (radians, relative to the angle bot->target) for the melee case:
    // left/right strafe, then straight away from the target.
    // `tanking` appends the straight-through-target and away-from-hazard
    // fallbacks the donor adds when the target is on the bot.
    constexpr int kAoeCandidatesMelee = 3;
    constexpr int kAoeCandidatesMeleeTanking = 5;

    // Donor BestPositionForMeleeToFlee order: left/right strafe (non-strict),
    // toward the target (strict — re-approach guard), then, when the target
    // is on the bot, away from the target and away from the hazard (both
    // non-strict fallbacks so a tank can always leave a wide zone).
    inline int MeleeAoeCandidates(bool tanking, float* out)
    {
        float const half = 1.5707963268f; // PI/2
        out[0] = half;
        out[1] = -half;
        out[2] = 0.0f; // toward target (strict)
        if (!tanking)
            return kAoeCandidatesMelee;
        out[3] = 3.1415926536f; // away from target (fallback, non-strict)
        out[4] = 3.1415926536f; // away from hazard (fallback, non-strict)
        return kAoeCandidatesMeleeTanking;
    }

    // Ranged order: left/right strafe, straight away from the target,
    // toward the target (re-approach guard), away from the hazard.
    constexpr int kAoeCandidatesRanged = 5;

    inline int RangedAoeCandidates(float* out)
    {
        float const half = 1.5707963268f; // PI/2
        out[0] = half;
        out[1] = -half;
        out[2] = 3.1415926536f;
        out[3] = 0.0f;
        out[4] = 3.1415926536f; // away-from-hazard slot (caller anchors it)
        return kAoeCandidatesRanged;
    }

    // Melee band test for strict (straight-line) candidates: the landing
    // must stay within TooClose reach of the target (donor:
    // fleePos - reach > TooCloseDistance is rejected while in melee).
    inline bool MeleeAoeLandingInRange(float landingToTarget, float tooCloseDistance)
    {
        return landingToTarget <= tooCloseDistance;
    }

    // Ranged band test for strict candidates: the landing must stay inside
    // the TooClose..Spell band (donor rejects past SpellDistance and inside
    // TooCloseDistance).
    inline bool RangedAoeLandingInRange(float landingToTarget,
        float tooCloseDistance, float spellDistance)
    {
        return landingToTarget >= tooCloseDistance && landingToTarget <= spellDistance;
    }

    // Escape step length: just past the hazard edge, capped at the flee
    // distance (donor: min(radius + 1, FleeDistance)).
    inline float AoeEscapeStep(float radius, float fleeDistance)
    {
        float step = radius + 1.0f;
        return step < fleeDistance ? step : fleeDistance;
    }

    // The landing test for the drag: the landing point clears the hazard by the
    // circle plus both reaches and a margin, so the boss the tank drags stops
    // outside it.
    inline float TankDragNeedYd(float radius, float targetReach, float botReach)
    {
        return radius + targetReach + botReach + 0.5f;
    }

    inline bool TankLandingDragsTargetOut(float landingToCentre, float radius, float targetReach, float botReach)
    {
        return landingToCentre >= TankDragNeedYd(radius, targetReach, botReach);
    }

    // The drag step's ceiling: a landing this far from the cloud's centre can
    // no longer be checked against the next cloud (the hazard scan reaches this
    // far), so it is the sensor's own reach. The cap must never fall below
    // TankDragNeedYd or the drag pass could never satisfy the landing test and
    // would silently degrade to the bot-only escape; TankDragFitsCap is the
    // caller's gate for the geometries where it does.
    constexpr float kMaxTankDragStepYd = kTrapScanRangeYd;

    // The widest landing any step-out search tries: the widened last-resort
    // pass, or the tank drag cap for a landing away from another hazard.
    constexpr float kWidestAoeStepYd = kAoeFallbackWideStepYd > kMaxTankDragStepYd ? kAoeFallbackWideStepYd : kMaxTankDragStepYd;

    inline bool TankDragFitsCap(float radius, float targetReach, float botReach)
    {
        return TankDragNeedYd(radius, targetReach, botReach) <= kMaxTankDragStepYd;
    }

    // A tank that steps out of a ground effect drops the boss at melee reach:
    // the boss keeps standing in the circle it landed in and the melee follow
    // it back. The drag step clears the circle plus the target's reach plus the
    // bot's reach, so the boss ends up outside it.
    inline float TankDragStep(float radius, float targetReach, float botReach)
    {
        float const step = radius + targetReach + botReach + 1.5f;
        return step < kMaxTankDragStepYd ? step : kMaxTankDragStepYd;
    }

    // ---- Proximity mines (#1080) -------------------------------------------
    //
    // A hostile, attackable creature that a pack summons at its own feet and
    // that blows up on any player who comes near. None of the sensors above
    // sees it: it carries no periodic-trigger aura, is no trap object and lays
    // no cloud, so a party that stood still while the pack fought around it was
    // blown up where it stood. Gnomeregan, Dark Iron Land Mine 8035: the Dark
    // Iron Agent 6212 casts spell 11802 on itself every 20-24 s in combat
    // (smart_scripts entry 6212), which summons the mine for 1 minute; the mine
    // arms for about 11 s (script 803500, aura 11816), then its out-of-combat
    // and in-combat line-of-sight events (ids 1 and 2, range 10 yd) cast
    // Detonation 4043 and it kills itself. The 12-08 live run lost its healer
    // to one at the stand and the whole party after it. There is no spawn row
    // for it, so no plan row can route round it: the bots step out of its ring.
    // A tank in combat holds its pack while a mine still has more than the lead
    // time of arming left, then starts stepping out before the arming aura ends
    // (the mine can fire the moment it is gone), dragging its target along
    // (#1133).
    struct ProximityMine
    {
        std::uint32_t mapId;
        std::uint32_t entry;
        float triggerYd; // the range of its line-of-sight events, before both combat reaches
        std::uint32_t armingAura; // the aura it carries while arming (0: always armed)
    };

    constexpr ProximityMine kProximityMines[] = {
        { 90, 8035, 10.0f, 11816 }, // Gnomeregan, Dark Iron Land Mine (arming aura 'Land Mine Arming')
    };

    // How long before its arming aura ends a tank in combat starts the step-out:
    // the move has to be under way before the core can fire the mine, and the
    // worst case is crossing the whole ring from the mine's centre (the escape
    // path leaves the ring in at most the ring's radius) at the bot's current
    // run speed. This margin covers the bot's next AI tick and the move reaching
    // the core. Not a config key: it is bot scheduling plus travel, not a server
    // setting.
    constexpr std::uint32_t kProximityMineScheduleMarginMs = 400;

    inline std::uint32_t ProximityMineLeadTimeMs(float ringYd, float runSpeedYdPerSec)
    {
        constexpr float baselineRunSpeedYdPerSec = 7.0f; // the pinned core's player run speed
        float const speed = runSpeedYdPerSec > 0.0f ? runSpeedYdPerSec : baselineRunSpeedYdPerSec;
        return std::uint32_t(ringYd / speed * 1000.0f) + kProximityMineScheduleMarginMs;
    }

    // Extra yards past the core's trigger range and both combat reaches, so a
    // step-out that lands on the rim does not stand inside the range after the
    // core's own 3D rounding.
    constexpr float kProximityMineMarginYd = 1.5f;

    inline ProximityMine const* FindProximityMine(std::uint32_t mapId, std::uint32_t entry)
    {
        for (ProximityMine const& mine : kProximityMines)
            if (mine.mapId == mapId && mine.entry == entry)
                return &mine;
        return nullptr;
    }

    // Whether the map lists any proximity mine at all: the chase hold's tank
    // early return must not skip a map on which a mine can hold a tank's
    // target (#1116).
    inline bool ProximityMineMapListed(std::uint32_t mapId)
    {
        for (ProximityMine const& mine : kProximityMines)
            if (mine.mapId == mapId)
                return true;
        return false;
    }

    // The ring without the combat reaches: the trigger range plus the margin,
    // capped at the sensors' own radius. The step-out, the leash walk and the
    // follow/chase hold use the reach-aware ring below; this one is for a
    // caller with no reaches to give.
    inline float ProximityMineRingYd(ProximityMine const& mine)
    {
        float const ring = mine.triggerYd + kProximityMineMarginYd;
        return ring < kMaxAoeAvoidRadiusYd ? ring : kMaxAoeAvoidRadiusYd;
    }

    // The reach-aware ring (#1133): the core tests a mine's line-of-sight
    // events with IsWithinDistInMap(unit, triggerYd), which adds the mine's and
    // the bot's combat reaches to the range, so the ring carries both plus the
    // margin. Centre to centre in 3D, the same measure as InsideAoeHazard.
    inline float ProximityMineRingYd(ProximityMine const& mine, float mineReach, float botReach)
    {
        return mine.triggerYd + mineReach + botReach + kProximityMineMarginYd;
    }

    // Whether a mine counts for this bot: alive, hostile to it, and (for a tank
    // in combat) at the point where the step-out has to start: the mine is
    // armed, or its arming aura has no more than the lead time left (the travel
    // to clear the ring at the bot's speed plus the scheduling margin,
    // ProximityMineLeadTimeMs). Every other role steps out of an arming mine
    // too. `armingLeftMs` is the arming aura's remaining duration (negative:
    // permanent, so it never arms and the tank keeps holding). An ARMED mine
    // counts for the tank too (#1133: live Gnomeregan step 169 lost the tank to
    // one): the step-out drags the target it holds along (StrafeToSafety's tank
    // drag).
    inline bool ProximityMineAvoidedBy(bool toggleOn, bool mineAlive, bool mineHostile, bool isTank, bool inCombat,
        bool armed, std::int32_t armingLeftMs, std::uint32_t leadMs)
    {
        bool const stepsOutNow = armed || (armingLeftMs >= 0 && std::uint32_t(armingLeftMs) <= leadMs);
        return toggleOn && mineAlive && mineHostile && (!(isTank && inCombat) || stepsOutNow);
    }

    // How far from the bot a grid scan for the mine must reach when a check
    // point can lie up to `extraYd` from the bot (a step-out landing, a leash
    // walk's end): the point is inside the ring only when the mine is no farther
    // than this. The scan's own query adds both units' combat reaches to its
    // radius (IsWithinDist), exactly the ring's reach terms, so they are not
    // part of this radius. The cached 15 yd trigger list does not reach the
    // wider landings, so a landing is judged against a scan of this radius
    // (Codex review of #1083).
    inline float ProximityMineScanYd(ProximityMine const& mine, float extraYd)
    {
        return extraYd + mine.triggerYd + kProximityMineMarginYd + 1.0f;
    }

    // The radius a live mine is registered with as a movement hazard (chase, follow and position moves keep their end
    // points and paths out of it): the ring plus a yard, so a bot that just stepped out is not chased back to the rim
    // (the keep-out rows' own margin, kCreatureAuraHazardMargin).
    constexpr float kProximityMineHazardMarginYd = 1.0f;

    inline float ProximityMineHazardYd(ProximityMine const& mine, float mineReach, float botReach)
    {
        return ProximityMineRingYd(mine, mineReach, botReach) + kProximityMineHazardMarginYd;
    }

    // Whether a straight walk from A to B goes into the hazard's ring: it ends inside it, or it starts outside and passes
    // within the radius on the way (the closest point of the segment, centre to centre in 3D). A walk that starts inside
    // and ends outside is a way out and is not refused. A mine armed on the route blows on the first player in range, so
    // an endpoint check alone (Codex review of #1083) would let a leash walk cross it.
    inline bool WalkEntersAoeHazard(const AoeHazardCircle& hazard, float ax, float ay, float az, float bx, float by, float bz)
    {
        if (hazard.radius <= 0.0f)
            return false;
        if (InsideAoeHazard(hazard, bx, by, bz))
            return true;
        if (InsideAoeHazard(hazard, ax, ay, az))
            return false;
        float const dx = bx - ax, dy = by - ay, dz = bz - az;
        float const len2 = dx * dx + dy * dy + dz * dz;
        float t = 0.0f;
        if (len2 > 0.0f)
        {
            t = ((hazard.x - ax) * dx + (hazard.y - ay) * dy + (hazard.z - az) * dz) / len2;
            t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        }
        return InsideAoeHazard(hazard, ax + dx * t, ay + dy * t, az + dz * t);
    }

    // How much ground a route (the bot's position first, then its waypoints)
    // covers before it first leaves the circle it starts inside. The exit on a
    // segment is interpolated, so a sparse navmesh leg is measured by the ground
    // it crosses, not by its waypoints. 0 when the route already starts outside;
    // -1 when it ends inside.
    inline float RouteInsideLengthYd(const AoeHazardCircle& circle, const std::vector<AoePoint>& route)
    {
        if (route.empty() || circle.radius <= 0.0f)
            return 0.0f;
        float const sx = route.front().x - circle.x;
        float const sy = route.front().y - circle.y;
        float const sz = route.front().z - circle.z;
        float const radiusSq = circle.radius * circle.radius;
        if (sx * sx + sy * sy + sz * sz >= radiusSq)
            return 0.0f;
        float total = 0.0f;
        AoePoint prev = route.front();
        for (std::size_t i = 1; i < route.size(); ++i)
        {
            AoePoint const& cur = route[i];
            float const dx = cur.x - prev.x, dy = cur.y - prev.y, dz = cur.z - prev.z;
            float const seg = std::sqrt(dx * dx + dy * dy + dz * dz);
            float const ex = cur.x - circle.x, ey = cur.y - circle.y, ez = cur.z - circle.z;
            if (ex * ex + ey * ey + ez * ez >= radiusSq)
            {
                float const ax = prev.x - circle.x, ay = prev.y - circle.y, az = prev.z - circle.z;
                float const qa = dx * dx + dy * dy + dz * dz;
                float const qb = 2.0f * (ax * dx + ay * dy + az * dz);
                float const qc = ax * ax + ay * ay + az * az - radiusSq;
                float exitT = 1.0f;
                if (qa > 0.0f)
                {
                    float const disc = qb * qb - 4.0f * qa * qc;
                    if (disc >= 0.0f)
                    {
                        float const t = (-qb + std::sqrt(disc)) / (2.0f * qa); // the outward crossing
                        exitT = t >= 0.0f && t <= 1.0f ? t : 1.0f;
                    }
                }
                return total + seg * exitT;
            }
            total += seg;
            prev = cur;
        }
        return -1.0f;
    }

    // Whether a route comes back into a circle after leaving it: a leg whose
    // closest approach to the centre (3D, the same measure as InsideAoeHazard)
    // lies inside the radius. A route that starts outside is judged from its
    // first leg; one that starts inside may walk out, and only the legs after
    // the exit count (a straight leg with both ends outside cannot re-enter).
    inline bool RouteReentersAoe(const AoeHazardCircle& circle, const std::vector<AoePoint>& route)
    {
        if (route.size() < 2 || circle.radius <= 0.0f)
            return false;
        bool outside = !InsideAoeHazard(circle, route.front().x, route.front().y, route.front().z);
        for (std::size_t i = 1; i < route.size(); ++i)
        {
            AoePoint const& a = route[i - 1];
            AoePoint const& b = route[i];
            if (!outside)
            {
                outside = !InsideAoeHazard(circle, b.x, b.y, b.z);
                continue;
            }
            float const dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
            float const len2 = dx * dx + dy * dy + dz * dz;
            float t = 0.0f;
            if (len2 > 0.0f)
            {
                t = ((circle.x - a.x) * dx + (circle.y - a.y) * dy + (circle.z - a.z) * dz) / len2;
                t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            }
            if (InsideAoeHazard(circle, a.x + dx * t, a.y + dy * t, a.z + dz * t))
                return true;
        }
        return false;
    }

    // #1116: the path a pathfinding walk actually takes, not only the straight
    // line from A to B (the navmesh bends a walk around geometry). Consecutive
    // points under 0.1 yd apart collapse first: a stitched path repeats its
    // start, and a repeated start would be a zero-length first leg ending
    // inside the ring, refusing the way out. Every leg that ends at or before
    // the first point outside the ring is that way out and is allowed; a leg
    // after it counts as entering when it starts or ends inside the ring or
    // crosses it, so re-entering is refused. Fewer than two points: no walk.
    inline bool PathEntersAoeHazard(const AoeHazardCircle& hazard, std::vector<std::array<float, 3>> const& pts)
    {
        std::vector<std::array<float, 3>> clean;
        clean.reserve(pts.size());
        for (std::array<float, 3> const& p : pts)
        {
            if (!clean.empty())
            {
                std::array<float, 3> const& prev = clean.back();
                float const dx = p[0] - prev[0], dy = p[1] - prev[1], dz = p[2] - prev[2];
                if (dx * dx + dy * dy + dz * dz < 0.01f)
                    continue;
            }
            clean.push_back(p);
        }
        if (clean.size() < 2)
            return false;
        std::size_t firstOutside = 0;
        while (firstOutside < clean.size() &&
            InsideAoeHazard(hazard, clean[firstOutside][0], clean[firstOutside][1], clean[firstOutside][2]))
            ++firstOutside;
        if (firstOutside == clean.size())
            return true; // the walk never leaves the ring
        for (std::size_t i = firstOutside + 1; i < clean.size(); ++i)
        {
            if (InsideAoeHazard(hazard, clean[i - 1][0], clean[i - 1][1], clean[i - 1][2]) ||
                InsideAoeHazard(hazard, clean[i][0], clean[i][1], clean[i][2]) ||
                WalkEntersAoeHazard(hazard, clean[i - 1][0], clean[i - 1][1], clean[i - 1][2],
                    clean[i][0], clean[i][1], clean[i][2]))
                return true;
        }
        return false;
    }

    // Whether a route walks into a circle it does not start in: a leg that ends
    // inside it, or that starts outside and passes within the radius. A leg
    // that starts inside is no entry (the route is already in it and may leave,
    // or stay inside until its own exit and re-entry rule decides).
    inline bool RouteEntersAoeHazard(const AoeHazardCircle& hazard, const std::vector<AoePoint>& route)
    {
        if (hazard.radius <= 0.0f)
            return false;
        for (std::size_t i = 1; i < route.size(); ++i)
        {
            AoePoint const& a = route[i - 1];
            if (InsideAoeHazard(hazard, a.x, a.y, a.z))
                continue;
            AoePoint const& b = route[i];
            if (WalkEntersAoeHazard(hazard, a.x, a.y, a.z, b.x, b.y, b.z))
                return true;
        }
        return false;
    }

    // The ground a route out of a mine's ring covers before it leaves, or -1
    // when it is no exit: it still stands inside at the end, or it comes back
    // into the ring on the way. The step-out prefers a route under one ring
    // radius (the lead time's travel); a longer one is only the last resort,
    // measured here so the shortest is kept.
    inline float MineEscapeRouteExitYd(const AoeHazardCircle& ring, const std::vector<AoePoint>& route)
    {
        if (route.size() < 2)
            return -1.0f;
        float const exitYd = RouteInsideLengthYd(ring, route);
        if (exitYd < 0.0f || RouteReentersAoe(ring, route))
            return -1.0f;
        return exitYd;
    }

    // Whether a route out of a mine's ring holds to the lead time's travel
    // budget: it leaves the ring within one ring radius of walking (the lead is
    // the time the bot needs to cross the ring at run speed, plus a scheduling
    // margin, so more ground than that inside is slower than the mine's clock),
    // and it never comes back into the ring on the way. Bends toward the mine
    // are the escape itself while the route is inside; outside, only a leg that
    // actually comes within the ring is a return (a corridor corner that stays
    // clear is fine).
    inline bool MineEscapeRouteFits(const AoeHazardCircle& ring, const std::vector<AoePoint>& route)
    {
        float const exitYd = MineEscapeRouteExitYd(ring, route);
        return exitYd >= 0.0f && exitYd <= ring.radius + 0.5f;
    }

    // The mine's ring as a damaging circle for a caller with no reaches to
    // give (the pure policy tests' hand-drawn walks).
    inline AoeHazardCircle ProximityMineCircle(ProximityMine const& mine, float mx, float my, float mz)
    {
        return AoeHazardCircle{ mx, my, mz, ProximityMineRingYd(mine) };
    }

    // The mine's ring as a damaging circle (centre to centre in 3D, InsideAoeHazard's
    // measure and the core's for the mine's events), so a landing of a step-out (from
    // this mine or another hazard) never lands in another mine's ring.
    inline AoeHazardCircle ProximityMineCircle(ProximityMine const& mine, float mx, float my, float mz,
        float mineReach, float botReach)
    {
        return AoeHazardCircle{ mx, my, mz, ProximityMineRingYd(mine, mineReach, botReach) };
    }
} // namespace ai
