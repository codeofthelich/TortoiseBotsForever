#include "../ai/playerbot/AvoidAoePolicy.h"
#include "../ai/playerbot/policy/loot/CreatureAuraKeepoutPolicy.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::AoeEscapeStep;
using ai::AoeFallbackHeadings;
using ai::AoeHazardCircle;
using ai::AoeLanding;
using ai::AoePoint;
using ai::DamagingAreaTriggerEffect;
using ai::ChooseClearAoeLanding;
using ai::DynObjIsHostileHazard;
using ai::HazardsHoldMove;
using ai::IsAvoidableAoeRadius;
using ai::kAoeAtSourceTargetA;
using ai::kAoeAtSourceTargetB;
using ai::kAoeFallbackHeadings;
using ai::kAoeFallbackStepYd;
using ai::kAoeFallbackWideStepYd;
using ai::kMaxAoeAvoidRadiusYd;
using ai::kTrapHazardMarginYd;
using ai::kTrapScanRangeYd;
using ai::kMaxTankDragStepYd;
using ai::LandingInsideHazard;
using ai::ReachEndpoint;
using ai::MeleeAoeCandidates;
using ai::MeleeAoeLandingInRange;
using ai::RangedAoeCandidates;
using ai::RangedAoeLandingInRange;
using ai::TrapHazardRadius;
using ai::TriggerSpellMarksSpinHazard;
using ai::TriggerSpellMarksGroundHazard;
using ai::TankDragFitsCap;
using ai::TankDragStep;
using ai::TankLandingDragsTargetOut;

int main()
{
    std::cout << "Starting TortoiseBots avoid-aoe policy tests...\n";

    // Radius gate: positive and within the 15yd cap.
    CHECK(IsAvoidableAoeRadius(5.0f));
    CHECK(IsAvoidableAoeRadius(15.0f));
    CHECK(!IsAvoidableAoeRadius(0.0f));
    CHECK(!IsAvoidableAoeRadius(-1.0f));
    CHECK(!IsAvoidableAoeRadius(15.1f));
    CHECK(kMaxAoeAvoidRadiusYd == 15.0f);
    std::cout << "  [PASS] radius cap gates all three sensor cases\n";

    // Melee order (donor): strafes first, toward-target third (strict);
    // tanking appends away-from-target and away-from-hazard fallbacks.
    {
        float out[5] = {};
        CHECK(MeleeAoeCandidates(false, out) == 3);
        CHECK(out[0] > 1.57f && out[0] < 1.58f);
        CHECK(out[1] < -1.57f && out[1] > -1.58f);
        CHECK(out[2] == 0.0f);
        CHECK(MeleeAoeCandidates(true, out) == 5);
        CHECK(out[3] > 3.14f && out[4] > 3.14f);
    }
    std::cout << "  [PASS] melee strafe-first order\n";

    // Ranged order: strafes, away, toward, away-from-hazard.
    {
        float out[5] = {};
        CHECK(RangedAoeCandidates(out) == 5);
        CHECK(out[0] > 0.0f && out[1] < 0.0f);
        CHECK(out[2] > 3.14f);
        CHECK(out[3] == 0.0f);
    }
    std::cout << "  [PASS] ranged strafe-first order\n";

    // Band tests: melee stays close, ranged stays in the cast band.
    CHECK(MeleeAoeLandingInRange(5.0f, 8.0f));
    CHECK(!MeleeAoeLandingInRange(8.1f, 8.0f));
    CHECK(RangedAoeLandingInRange(20.0f, 8.0f, 30.0f));
    CHECK(!RangedAoeLandingInRange(7.9f, 8.0f, 30.0f));
    CHECK(!RangedAoeLandingInRange(30.1f, 8.0f, 30.0f));
    std::cout << "  [PASS] stay-in-range band tests\n";

    // Spinning self-centred hazard (#971: Herod's Whirlwind 8989 -> 15578
    // is WEAPON_DAMAGE_NOSCHOOL around the caster, 8 yd — the old
    // school-damage-only gate never saw it). School damage keeps the old
    // rule (invisible emitters only: a selectable mob with a permanent
    // burning aura such as Fire Shield II 184 stays fightable); weapon
    // spins list anyone.
    CHECK(TriggerSpellMarksSpinHazard(2, 0, 0, false));    // school damage, emitter: old shape
    CHECK(TriggerSpellMarksSpinHazard(2, 22, 15, false));
    CHECK(!TriggerSpellMarksSpinHazard(2, 0, 0, true));    // school damage, selectable: stay and fight
    CHECK(!TriggerSpellMarksSpinHazard(2, 22, 15, true));  // Fire Shield II 184 shape: no step-out
    CHECK(TriggerSpellMarksSpinHazard(17, 22, 15, true));  // Herod 15578, selectable boss
    CHECK(TriggerSpellMarksSpinHazard(17, 22, 15, false)); // same spin on an emitter
    CHECK(TriggerSpellMarksSpinHazard(58, 22, 15, true));  // plain weapon damage spin
    CHECK(TriggerSpellMarksSpinHazard(31, 22, 15, true));  // weapon percent spin
    CHECK(!TriggerSpellMarksSpinHazard(17, 6, 0, true));   // single-target weapon hit (Cleave 15496): no spin
    CHECK(!TriggerSpellMarksSpinHazard(17, 6, 0, false));
    CHECK(!TriggerSpellMarksSpinHazard(17, 22, 0, true));  // weapon damage, wrong B target
    CHECK(!TriggerSpellMarksSpinHazard(17, 15, 22, true)); // weapon damage, swapped targets
    CHECK(!TriggerSpellMarksSpinHazard(10, 22, 15, true)); // heal around caster: not a hazard
    CHECK(!TriggerSpellMarksSpinHazard(0, 0, 0, false));   // empty effect
    std::cout << "  [PASS] whirlwind-type trigger marks a spin hazard\n";

    // Periodic trigger -> ground cloud (effect 27, persistent area aura).
    // Failing case before the fix: Sapphiron's Blizzard emitter 16474
    // (NOT_SELECTABLE, Chill 28534 -> Chill 28547 = effect 27, periodic
    // damage) was skipped by TriggerSpellMarksSpinHazard, which knows only
    // effects 2/17/58/31, so no bot ever stepped off the emitter.
    CHECK(!TriggerSpellMarksSpinHazard(27, 18, 28, false));  // the old gate: blind to effect 27
    CHECK(TriggerSpellMarksGroundHazard(27, false, false));  // Chill 28547 on emitter 16474: hazard
    CHECK(!TriggerSpellMarksGroundHazard(27, false, true));  // selectable mob's own cloud: stay and fight
    CHECK(!TriggerSpellMarksGroundHazard(27, true, false));  // positive cloud (a heal/buff field): no hazard
    CHECK(!TriggerSpellMarksGroundHazard(2, false, false));  // school damage is the spin gate's job
    CHECK(!TriggerSpellMarksGroundHazard(6, false, false));  // plain apply-aura (Locust Swarm 28786): no cloud
    CHECK(!TriggerSpellMarksGroundHazard(0, false, false));  // empty effect
    std::cout << "  [PASS] periodic trigger to a persistent area aura marks a ground hazard\n";

    // Inside a hostile dynamic object -> step out (the AvoidAuraWithDynamicObj
    // decision: DynObjIsHostileHazard gate, then the centre test). Failing
    // case before the sensor was real: the value was a stub, so this decision
    // never ran for Toxic Vapors 25786 (Kri, 8 yd) or Rain of Fire 28794
    // (Faerlina, 10 yd).
    {
        auto stepsOut = [](bool positive, bool playerCaster, bool friendly, AoeHazardCircle const& c,
                           float x, float y)
        {
            return DynObjIsHostileHazard(positive, playerCaster, friendly, c.radius) &&
                InsideAoeHazard(c, x, y, 0.0f);
        };
        AoeHazardCircle const vapors{0.0f, 0.0f, 0.0f, 8.0f};
        AoeHazardCircle const rain{0.0f, 0.0f, 0.0f, 10.0f};
        CHECK(stepsOut(false, false, false, vapors, 3.0f, 0.0f));   // bot in Kri's cloud: leave
        CHECK(stepsOut(false, false, true, rain, 9.0f, 0.0f));      // creature cloud whatever its faction
        CHECK(!stepsOut(false, false, false, vapors, 8.5f, 0.0f));  // outside the circle: stay
        CHECK(!stepsOut(false, true, true, rain, 1.0f, 0.0f));      // group mage's Blizzard: stay
        CHECK(!stepsOut(true, false, false, rain, 1.0f, 0.0f));     // positive effect: stay
        CHECK(!stepsOut(false, false, false, AoeHazardCircle{0.0f, 0.0f, 0.0f, 30.0f}, 1.0f, 0.0f)); // past the dodge cap
    }
    std::cout << "  [PASS] inside a hostile dynamic object steps out\n";

    // Escape step: just past the edge, capped at flee distance.
    CHECK(AoeEscapeStep(5.0f, 15.0f) == 6.0f);
    CHECK(AoeEscapeStep(20.0f, 15.0f) == 15.0f);
    std::cout << "  [PASS] escape step caps at flee distance\n";

    // Trap hazard radius: the spell's own circle (Flames 19628 is SpellRadius
    // index 8 = 5 yd) plus the margin, not the GO's 10 yd activation radius;
    // the activation radius is the fallback when the spell has none.
    CHECK(TrapHazardRadius(5.0f, 10.0f) == 5.0f + kTrapHazardMarginYd);
    CHECK(TrapHazardRadius(5.0f, 10.0f) < 10.0f);
    CHECK(TrapHazardRadius(0.0f, 10.0f) == 10.0f);
    CHECK(TrapHazardRadius(-1.0f, 10.0f) == 10.0f);
    CHECK(kAoeAtSourceTargetA == 22); // CASTER_SRC
    CHECK(kAoeAtSourceTargetB == 15); // ENEMY_AOE_AT_SRC_LOC
    std::cout << "  [PASS] trap hazard radius is the spell's circle\n";

    // A landing inside any damaging circle is rejected; at its edge and
    // outside all of them it is accepted (the core measures centre to centre
    // in 3D, so a ledge above a fire is out).
    {
        std::vector<AoeHazardCircle> hazards;
        hazards.push_back(AoeHazardCircle{0.0f, 0.0f, 0.0f, 7.0f});
        hazards.push_back(AoeHazardCircle{20.0f, 0.0f, 0.0f, 7.0f});
        CHECK(LandingInsideHazard(hazards, 0.0f, 0.0f, 0.0f));
        CHECK(LandingInsideHazard(hazards, 6.9f, 0.0f, 0.0f));
        CHECK(!LandingInsideHazard(hazards, 7.0f, 0.0f, 0.0f));
        CHECK(LandingInsideHazard(hazards, 20.0f, 6.0f, 0.0f));
        CHECK(!LandingInsideHazard(hazards, 10.0f, 0.0f, 0.0f));
        CHECK(!LandingInsideHazard(hazards, 0.0f, 0.0f, 7.0f));
        std::vector<AoeHazardCircle> none;
        CHECK(!LandingInsideHazard(none, 0.0f, 0.0f, 0.0f));

        // The hold, the CastHoldsMove shape: never the step-out, never a move
        // whose target is the bot, never without a destination.
        CHECK(HazardsHoldMove(false, false, true, 0.0f, 0.0f, 0.0f, hazards));
        CHECK(!HazardsHoldMove(false, false, true, 10.0f, 0.0f, 0.0f, hazards));
        CHECK(!HazardsHoldMove(true, false, true, 0.0f, 0.0f, 0.0f, hazards));
        CHECK(!HazardsHoldMove(false, true, true, 0.0f, 0.0f, 0.0f, hazards));
        CHECK(!HazardsHoldMove(false, false, false, 0.0f, 0.0f, 0.0f, hazards));
    }
    std::cout << "  [PASS] landing and hold on every damaging circle\n";

    // One centre-to-centre metric for the step-out trigger and the hold: the
    // circle a trap is stepped out of is the same circle a landing is refused
    // inside, so the trigger cannot fire at the radius the landing accepts.
    {
        AoeHazardCircle const fire{0.0f, 0.0f, 0.0f, TrapHazardRadius(5.0f, 10.0f)};
        CHECK(InsideAoeHazard(fire, 6.9f, 0.0f, 0.0f));
        CHECK(!InsideAoeHazard(fire, 7.0f, 0.0f, 0.0f));
    }
    std::cout << "  [PASS] one centre-to-centre metric for trigger and landing\n";

    // A reach is judged where it stops, not at the target's centre: the
    // target centre moved toward the bot by the action's stop range.
    {
        AoePoint p = ReachEndpoint(0.0f, 0.0f, 0.0f, 20.0f, 0.0f, 0.0f, 5.0f);
        CHECK(std::fabs(p.x - 5.0f) < 0.001f);
        CHECK(std::fabs(p.y) < 0.001f);
        CHECK(std::fabs(p.z) < 0.001f);
        // No stop range (a point move): the target's own centre.
        p = ReachEndpoint(0.0f, 0.0f, 0.0f, 20.0f, 0.0f, 0.0f, 0.0f);
        CHECK(p.x == 0.0f && p.y == 0.0f);
        // A stop range longer than the gap clamps at the bot, never past it.
        p = ReachEndpoint(0.0f, 0.0f, 0.0f, 3.0f, 0.0f, 0.0f, 10.0f);
        CHECK(std::fabs(p.x - 3.0f) < 0.001f);
        // The same in 3D.
        p = ReachEndpoint(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 10.0f, 2.0f);
        CHECK(std::fabs(p.z - 2.0f) < 0.001f);
    }
    std::cout << "  [PASS] reach endpoint is the target moved toward the bot\n";

    // Widened last-resort search: sixteen headings all round the bot, nearest
    // step first, and only a landing clear of every damaging circle is taken.
    {
        float headings[kAoeFallbackHeadings] = {};
        AoeFallbackHeadings(headings);
        CHECK(kAoeFallbackHeadings == 16);
        CHECK(headings[0] == 0.0f);
        CHECK(headings[1] > 0.39f && headings[1] < 0.40f); // 22.5 degrees
        CHECK(headings[4] > 1.57f && headings[4] < 1.58f); // 90
        CHECK(headings[15] > 5.89f && headings[15] < 5.90f); // 2pi*15/16 (-22.5 degrees)

        // The fire being stepped out of: the bot starts inside it and a landing
        // in it is never an escape.
        AoeHazardCircle const leaving{ 0.0f, 0.0f, 0.0f, 7.0f };

        // One fire centred on the 12 yd ring at 202.5 degrees, wide enough to
        // cover every other heading on it: the fixed candidate directions
        // (0, +-90, 180) all land in fire, and only the 22.5 degree heading -
        // no fixed list has it - clears the circle.
        std::vector<AoeHazardCircle> fires;
        fires.push_back(AoeHazardCircle{
            12.0f * std::cos(3.5342917f), 12.0f * std::sin(3.5342917f), 0.0f, 23.8f});
        AoeLanding landings[kAoeFallbackHeadings] = {};
        for (int i = 0; i < kAoeFallbackHeadings; ++i)
            landings[i] = AoeLanding{ 12.0f * std::cos(headings[i]), 12.0f * std::sin(headings[i]), 0.0f };
        float const fixed[4] = { 0.0f, 1.5707963f, -1.5707963f, 3.1415927f };
        for (int i = 0; i < 4; ++i)
            CHECK(LandingInsideHazard(fires, 12.0f * std::cos(fixed[i]), 12.0f * std::sin(fixed[i]), 0.0f));
        CHECK(ChooseClearAoeLanding(fires, leaving, landings, kAoeFallbackHeadings) == 1);

        // Every candidate stands in fire: no move at all, not the least bad one.
        std::vector<AoeHazardCircle> everywhere;
        everywhere.push_back(AoeHazardCircle{ 0.0f, 0.0f, 0.0f, 20.0f });
        AoeLanding inFire[2] = { { 1.0f, 0.0f, 0.0f }, { 19.9f, 0.0f, 0.0f } };
        CHECK(ChooseClearAoeLanding(everywhere, leaving, inFire, 2) == -1);
        CHECK(ChooseClearAoeLanding(everywhere, leaving, inFire, 0) == -1);

        // The fire being left is a no-go on its own, without any listed hazard.
        std::vector<AoeHazardCircle> none;
        CHECK(ChooseClearAoeLanding(none, leaving, inFire, 2) == 1);
        AoeLanding inLeaving[2] = { { 1.0f, 0.0f, 0.0f }, { 3.0f, 0.0f, 0.0f } };
        CHECK(ChooseClearAoeLanding(none, leaving, inLeaving, 2) == -1);
        std::cout << "  [PASS] widened clear-landing search, no move when all stand in fire\n";
    }

    CHECK(kAoeFallbackStepYd == 12.0f);
    CHECK(kAoeFallbackWideStepYd == 20.0f);
    CHECK(kTrapScanRangeYd == 30.0f);

    // Tank drag (Venoxis P2: Poison Cloud 23861 is an 8 yd persistent-area
    // circle dropped under the boss): the step must take the boss, and the
    // melee around it, out of the cloud - the tank alone stepping to melee
    // reach only saves itself while the boss keeps standing in it. The step
    // is radius + both reaches + a margin, bounded by the hazard scan; the
    // landing must clear the same sum by the margin, and the cap is never
    // below that need (TankDragFitsCap).
    CHECK(TankDragStep(8.0f, 3.0f, 1.5f) == 14.0f);
    CHECK(TankDragStep(8.0f, 3.0f, 1.5f) <= kMaxTankDragStepYd);
    CHECK(!TankLandingDragsTargetOut(9.0f, 8.0f, 3.0f, 1.5f));
    CHECK(!TankLandingDragsTargetOut(12.0f, 8.0f, 3.0f, 1.5f));
    CHECK(TankLandingDragsTargetOut(13.0f, 8.0f, 3.0f, 1.5f));
    CHECK(TankLandingDragsTargetOut(14.0f, 8.0f, 3.0f, 1.5f));
    // The cap and the landing test must agree: a step the caller can take must
    // be a landing the drag test accepts, or the drag pass can never satisfy
    // it and the tank silently falls back to the bot-only escape. A tank at
    // the cloud centre finds a landing for a 15 yd cloud with a 10 yd target
    // reach and a 3 yd bot reach, and for the largest supported radius.
    CHECK(TankDragFitsCap(15.0f, 10.0f, 3.0f));
    CHECK(TankDragStep(15.0f, 10.0f, 3.0f) <= kMaxTankDragStepYd);
    CHECK(TankLandingDragsTargetOut(TankDragStep(15.0f, 10.0f, 3.0f), 15.0f, 10.0f, 3.0f));
    CHECK(TankDragFitsCap(kMaxAoeAvoidRadiusYd, 10.0f, 3.0f));
    CHECK(TankLandingDragsTargetOut(TankDragStep(kMaxAoeAvoidRadiusYd, 10.0f, 3.0f),
        kMaxAoeAvoidRadiusYd, 10.0f, 3.0f));
    // A need past the cap (a 15 yd cloud with a 30 yd reach) is refused, so the
    // caller drops the drag instead of the cap step that could never pass it.
    CHECK(!TankDragFitsCap(15.0f, 30.0f, 3.0f));
    CHECK(!TankDragFitsCap(15.0f, 10.0f, 15.0f));
    std::cout << "  [PASS] tank drag step takes the boss out of the cloud\n";

    // Only a hostile, non-positive circle is a hazard. The caster-friendly
    // exemption applies to a player-controlled caster only (a mage's Blizzard,
    // a pet's or a charmed unit's cloud): a trigger NPC's damaging cloud hurts
    // everyone, so a friendly-to-all creature still marks a hazard. A positive
    // ground effect is no danger, and the dodge cap still gates the circle (a
    // 30 yd pool is not stepped out of).
    CHECK(!DynObjIsHostileHazard(false, true, true, 8.0f));   // friendly player's cloud
    CHECK(DynObjIsHostileHazard(false, true, false, 8.0f));   // enemy player's cloud
    CHECK(DynObjIsHostileHazard(false, false, true, 8.0f));   // friendly creature's (trigger NPC) cloud
    CHECK(DynObjIsHostileHazard(false, false, false, 8.0f));  // hostile cloud
    CHECK(!DynObjIsHostileHazard(true, false, false, 8.0f));  // positive effect
    CHECK(!DynObjIsHostileHazard(true, true, false, 8.0f));   // positive player effect
    CHECK(!DynObjIsHostileHazard(false, false, false, 30.0f)); // past the dodge cap
    CHECK(!DynObjIsHostileHazard(false, false, false, 0.0f));  // no radius
    std::cout << "  [PASS] friendly or positive ground effects are no hazard\n";
    // A live ground ring (CREATE_AREATRIGGER, e.g. Flamestrike 8422: school
    // damage, a create-areatrigger effect and a periodic-dummy aura) marks a
    // hazard through its hurting effects only: the school-damage effect and a
    // periodic-damage aura, both non-positive. The create-areatrigger effect
    // itself, the periodic dummy, a persistent-area aura (the dynobj sensor
    // owns that cloud) and any positive effect mark nothing.
    CHECK(DamagingAreaTriggerEffect(2, 0, false));    // school damage, e.g. Flamestrike eff0
    CHECK(!DamagingAreaTriggerEffect(2, 0, true));    // positive school damage
    CHECK(DamagingAreaTriggerEffect(6, 3, false));    // periodic-damage aura
    CHECK(!DamagingAreaTriggerEffect(6, 3, true));    // positive periodic aura
    CHECK(!DamagingAreaTriggerEffect(6, 226, false)); // periodic dummy, e.g. Flamestrike eff2
    CHECK(!DamagingAreaTriggerEffect(179, 0, false)); // the create-areatrigger effect itself
    CHECK(!DamagingAreaTriggerEffect(27, 3, false));  // persistent aura: the dynobj sensor's cloud
    CHECK(!DamagingAreaTriggerEffect(0, 0, false));   // no effect
    std::cout << "  [PASS] only hurting areatrigger effects mark a hazard\n";

    // #1080: a listed proximity mine (Gnomeregan's Dark Iron Land Mine 8035: Detonation on any player within 10 yd once armed).
    // The ring is the core's trigger range plus both combat reaches plus the margin (SmartAI tests IsWithinDistInMap, which
    // adds them); only the listed map and entry count; every role but a tank with more than the lead time of arming left keeps
    // out of it; a landing of a step-out must clear the ring of another mine.
    ai::ProximityMine const* const mine = ai::FindProximityMine(90, 8035);
    CHECK(mine && mine->triggerYd == 10.0f);
    CHECK(!ai::FindProximityMine(90, 6212));   // the Agent that summons it is no mine
    CHECK(!ai::FindProximityMine(349, 8035));  // the entry on another map
    float const botReach = 1.5f, mineReach = 1.5f;
    CHECK(ai::ProximityMineRingYd(*mine, mineReach, botReach) == 10.0f + mineReach + botReach + ai::kProximityMineMarginYd);
    CHECK(ai::ProximityMineRingYd(*mine, mineReach, botReach) == 14.5f);
    // No fixed cap: a wider mine reach widens the real detonation range, and a ring capped under it would call a spot safe
    // that the core fires on.
    CHECK(ai::ProximityMineRingYd(*mine, 5.0f, botReach) == 10.0f + 5.0f + botReach + ai::kProximityMineMarginYd);
    // The lead time is the ring crossed at the bot's run speed plus the scheduling margin: 14.5 yd at 7 yd/s is 2071 ms,
    // and 400 ms of scheduling makes it 2471 ms. A slowed bot gets a longer lead, and a non-positive speed falls back to
    // the core's baseline run speed.
    std::uint32_t const leadMs = ai::ProximityMineLeadTimeMs(14.5f, 7.0f);
    CHECK(leadMs == 2471);
    CHECK(ai::ProximityMineLeadTimeMs(14.5f, 3.5f) == 4542); // a 50 % slow: twice the travel time
    CHECK(ai::ProximityMineLeadTimeMs(14.5f, 0.0f) == leadMs); // no speed read: the baseline
    CHECK(ai::ProximityMineAvoidedBy(true, true, true, false, true, false, 4000, 0)); // a healer steps out of an arming mine
    CHECK(ai::ProximityMineAvoidedBy(true, true, true, false, true, true, 0, 0));     // ... armed
    CHECK(ai::ProximityMineAvoidedBy(true, true, true, true, false, false, 4000, leadMs));  // a tank out of combat
    CHECK(!ai::ProximityMineAvoidedBy(true, true, true, true, true, false, 4000, leadMs));  // the tank holds the pack with 4 s of arming left
    CHECK(ai::ProximityMineAvoidedBy(true, true, true, true, true, false, 1000, leadMs));   // ... and starts leaving with 1.0 s left
    CHECK(ai::ProximityMineAvoidedBy(true, true, true, true, true, false, leadMs, leadMs));
    CHECK(!ai::ProximityMineAvoidedBy(true, true, true, true, true, false, leadMs + 1, leadMs));
    CHECK(!ai::ProximityMineAvoidedBy(true, true, true, true, true, false, -1, leadMs)); // a permanent arming aura never arms: hold
    CHECK(!ai::ProximityMineAvoidedBy(false, true, true, false, true, false, 4000, leadMs)); // AvoidCreatureAuras off: a no-op
    CHECK(!ai::ProximityMineAvoidedBy(false, true, true, false, true, true, 0, leadMs));  // ... armed or arming
    CHECK(!ai::ProximityMineAvoidedBy(true, false, true, false, true, false, 4000, leadMs)); // a dead mine
    CHECK(!ai::ProximityMineAvoidedBy(true, true, false, false, true, false, 4000, leadMs)); // a friendly one (never the party's own)
    CHECK(ai::ProximityMineAvoidedBy(true, true, true, true, true, true, 0, leadMs)); // #1133: the tank steps out of an armed mine
    CHECK(!ai::ProximityMineAvoidedBy(false, true, true, true, true, true, 0, leadMs)); // AvoidCreatureAuras off: still a no-op for the tank
    CHECK(mine->armingAura == 11816);
    // The tank's step-out drags its target out of an armed ring, never falls back to the bot-only escape: a normal and a
    // large target reach both fit the drag cap against the mine's ring.
    CHECK(ai::TankDragFitsCap(ai::ProximityMineRingYd(*mine, mineReach, botReach), 1.5f, 1.5f));
    CHECK(ai::TankDragFitsCap(ai::ProximityMineRingYd(*mine, mineReach, botReach), 5.0f, 1.5f));
    AoeHazardCircle const ring = ai::ProximityMineCircle(*mine, -775.0f, 575.0f, -290.0f, mineReach, botReach);
    CHECK(ai::InsideAoeHazard(ring, -775.0f, 575.0f + 14.4f, -290.0f));   // inside the ring
    CHECK(!ai::InsideAoeHazard(ring, -775.0f, 575.0f + 14.6f, -290.0f));  // just outside it
    CHECK(!ai::InsideAoeHazard(ring, -775.0f, 575.0f, -290.0f + 14.6f));  // the floor above it (3D)
    // The core's real range is 10 yd plus both reaches (12.5 yd here), so a landing at 11.5 yd is inside it and is rejected
    // even though it lies past the trigger range alone; the margin carries the ring to 14 yd.
    AoeHazardCircle const coreRing = ai::ProximityMineCircle(*mine, 0.0f, 0.0f, 0.0f, 1.5f, 1.0f);
    CHECK(ai::ProximityMineRingYd(*mine, 1.5f, 1.0f) == 14.0f);
    CHECK(ai::InsideAoeHazard(coreRing, 0.0f, 11.5f, 0.0f));
    CHECK(ai::InsideAoeHazard(coreRing, 0.0f, 13.5f, 0.0f));
    CHECK(!ai::InsideAoeHazard(coreRing, 0.0f, 14.1f, 0.0f));
    // The healer of the 12-08 run stood 4.7 yd from the stand with a mine at an Agent's feet 3 yd off it: inside; a landing well
    // past both mines is not, and it is judged against the other mines too.
    std::vector<AoeHazardCircle> mines = { ring, ai::ProximityMineCircle(*mine, -775.0f, 590.0f, -290.0f, mineReach, botReach) };
    CHECK(LandingInsideHazard(mines, -775.0f, 580.0f, -290.0f));
    CHECK(LandingInsideHazard(mines, -775.0f, 600.0f, -290.0f));   // clear of the first, inside the second
    CHECK(!LandingInsideHazard(mines, -775.0f, 555.0f, -290.0f));
    // A landing is judged against mines out to the widest landing plus a ring, not the 15 yd trigger list: a mine 18 yd off
    // with a candidate 14 yd that way (4 yd from it) is inside the scan and its ring (Codex review of #1083). The scan query
    // adds both reaches itself, the ring's reach terms.
    CHECK(ai::ProximityMineScanYd(*mine, ai::kWidestAoeStepYd) == ai::kWidestAoeStepYd + 10.0f + ai::kProximityMineMarginYd + 1.0f);
    CHECK(ai::ProximityMineScanYd(*mine, ai::kWidestAoeStepYd) > 18.0f && 18.0f > kMaxAoeAvoidRadiusYd);
    CHECK(ai::ProximityMineScanYd(*mine, kMaxTankDragStepYd) == kMaxTankDragStepYd + 10.0f + ai::kProximityMineMarginYd + 1.0f);
    CHECK(LandingInsideHazard(std::vector<AoeHazardCircle>{ai::ProximityMineCircle(*mine, 38.0f, 0.0f, 0.0f, mineReach, botReach)},
        30.0f, 0.0f, 0.0f));
    // The movement hazard a live mine is registered with reaches a yard past the ring, so a chase is not drawn back to its rim.
    CHECK(ai::ProximityMineHazardYd(*mine, mineReach, botReach) ==
        ai::ProximityMineRingYd(*mine, mineReach, botReach) + ai::kProximityMineHazardMarginYd);
    AoeHazardCircle const farMine = ai::ProximityMineCircle(*mine, 18.0f, 0.0f, 0.0f, mineReach, botReach);
    CHECK(LandingInsideHazard(std::vector<AoeHazardCircle>{farMine}, 14.0f, 0.0f, 0.0f));
    // A leash walk that starts and ends clear of a ring but crosses it is a walk into the mine (Codex review of #1083).
    AoeHazardCircle const m = ai::ProximityMineCircle(*mine, 0.0f, 0.0f, 0.0f, mineReach, botReach); // ring 14.5
    CHECK(ai::WalkEntersAoeHazard(m, -20.0f, 0.0f, 0.0f, 20.0f, 0.0f, 0.0f));   // across the middle
    CHECK(ai::WalkEntersAoeHazard(m, -20.0f, 8.0f, 0.0f, 20.0f, 8.0f, 0.0f));   // a chord, 8 yd off the centre
    CHECK(!ai::WalkEntersAoeHazard(m, -20.0f, 15.0f, 0.0f, 20.0f, 15.0f, 0.0f)); // passes 15 yd off: clear
    CHECK(ai::WalkEntersAoeHazard(m, -20.0f, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f));    // ends inside
    CHECK(!ai::WalkEntersAoeHazard(m, 5.0f, 0.0f, 0.0f, 20.0f, 0.0f, 0.0f));    // starts inside, walks out: no refusal
    CHECK(!ai::WalkEntersAoeHazard(m, -20.0f, 0.0f, 0.0f, -15.0f, 0.0f, 0.0f));  // stops short of the ring
    CHECK(!ai::WalkEntersAoeHazard(m, -20.0f, 0.0f, 0.0f, -20.0f, 0.0f, 0.0f)); // no walk at all
    CHECK(!ai::WalkEntersAoeHazard(AoeHazardCircle{}, -20.0f, 0.0f, 0.0f, 20.0f, 0.0f, 0.0f)); // no radius
    // A mine's step-out is scored on the route it walks: it must leave the ring within one ring radius of ground
    // (the lead time's travel at run speed) and never come back in. Bends toward the mine are the escape itself
    // while inside; outside, only a leg that comes within the ring is a return.
    ai::AoeHazardCircle const escapeRing{ 0.0f, 0.0f, 0.0f, 14.5f };
    CHECK(ai::MineEscapeRouteFits(escapeRing, { { 0.0f, 13.0f, 0.0f }, { 0.0f, 16.0f, 0.0f } })); // radial out: 1.5 yd inside
    // A corridor jog inward, then out: 3.5 yd inside, under the 15 yd budget.
    CHECK(ai::MineEscapeRouteFits(escapeRing, { { 0.0f, 13.0f, 0.0f }, { 0.0f, 12.0f, 0.0f }, { 0.0f, 15.0f, 0.0f } }));
    // A leg that bends back toward the mine but stays outside the ring is a corner, not a return.
    CHECK(ai::MineEscapeRouteFits(escapeRing, { { 0.0f, 13.0f, 0.0f }, { 0.0f, 16.0f, 0.0f }, { 0.0f, 15.0f, 0.0f } }));
    // The far-side landing: out of the ring, but 19.5 yd of ground stays inside, over the lead time's travel.
    CHECK(!ai::MineEscapeRouteFits(escapeRing, { { 0.0f, 5.0f, 0.0f }, { 0.0f, -15.0f, 0.0f } }));
    // A route that leaves and then comes back in, and one that ends inside.
    CHECK(ai::RouteReentersAoe(escapeRing, { { 0.0f, 16.0f, 0.0f }, { 0.0f, 12.0f, 0.0f } }));
    CHECK(!ai::MineEscapeRouteFits(escapeRing, { { 0.0f, 16.0f, 0.0f }, { 0.0f, 12.0f, 0.0f } }));
    CHECK(!ai::MineEscapeRouteFits(escapeRing, { { 0.0f, 13.0f, 0.0f }, { 0.0f, 10.0f, 0.0f } }));
    // A leg that stays clear of the ring is no re-entry; a leg across the ring is; two points inside are the
    // escape continuing.
    CHECK(!ai::RouteReentersAoe(escapeRing, { { 0.0f, 20.0f, 0.0f }, { 0.0f, 16.0f, 0.0f }, { 0.0f, 20.0f, 0.0f } }));
    CHECK(ai::RouteReentersAoe(escapeRing, { { 0.0f, 20.0f, 0.0f }, { 0.0f, 10.0f, 0.0f }, { 0.0f, 20.0f, 0.0f } }));
    CHECK(!ai::RouteReentersAoe(escapeRing, { { 0.0f, 13.0f, 0.0f }, { 3.0f, 13.0f, 0.0f } }));
    CHECK(ai::MineEscapeRouteFits(escapeRing, { { 0.0f, 16.0f, 0.0f }, { 0.0f, 20.0f, 0.0f } })); // outside to outside
    // The exit distance itself: the lead budget rejects 19.5 yd, but the route is still a clean exit (it never
    // comes back in), so a wall-forced detour can be the last resort instead of standing in the ring.
    CHECK(ai::MineEscapeRouteExitYd(escapeRing, { { 0.0f, 5.0f, 0.0f }, { 0.0f, -15.0f, 0.0f } }) > 19.49f);
    CHECK(ai::MineEscapeRouteExitYd(escapeRing, { { 0.0f, 5.0f, 0.0f }, { 0.0f, -15.0f, 0.0f } }) < 19.51f);
    CHECK(ai::MineEscapeRouteExitYd(escapeRing, { { 0.0f, 13.0f, 0.0f }, { 0.0f, 10.0f, 0.0f } }) < 0.0f); // ends inside
    CHECK(ai::MineEscapeRouteExitYd(escapeRing, { { 0.0f, 16.0f, 0.0f }, { 0.0f, 12.0f, 0.0f } }) < 0.0f); // comes back in
    CHECK(ai::MineEscapeRouteExitYd(escapeRing, { { 0.0f, 13.0f, 0.0f }, { 0.0f, 16.0f, 0.0f } }) < 1.51f);
    // The active mine's own ring is in the hazard list too: the route's waypoints are inside it while the bot
    // leaves, and staying inside until the first exit is not an entry (checking the segment end alone vetoed
    // every such route).
    std::vector<ai::AoePoint> const insideWaypoints =
        { { 0.0f, 13.0f, 0.0f }, { 0.0f, 8.0f, 0.0f }, { 0.0f, 16.0f, 0.0f } };
    CHECK(ai::MineEscapeRouteExitYd(escapeRing, insideWaypoints) > 11.49f);  // 5 + 6.5 yd inside
    CHECK(!ai::RouteEntersAoeHazard(escapeRing, insideWaypoints));
    // A second mine along the way: the exit from the first may not walk into its ring (the exact dispatch skips
    // the hazard rewrite). The landing just past the first mine's rim is clear; one beyond the second is not.
    ai::AoeHazardCircle const secondMine{ 0.0f, 40.0f, 0.0f, 14.5f };
    CHECK(ai::RouteEntersAoeHazard(secondMine, { { 0.0f, 13.0f, 0.0f }, { 0.0f, 60.0f, 0.0f } }));
    CHECK(!ai::RouteEntersAoeHazard(secondMine, { { 0.0f, 13.0f, 0.0f }, { 0.0f, 20.0f, 0.0f } }));
    // A leg that passes within the radius on the way is an entry even though both ends are clear.
    CHECK(ai::RouteEntersAoeHazard(secondMine, { { -20.0f, 40.0f, 0.0f }, { 20.0f, 40.0f, 0.0f } }));
    CHECK(!ai::RouteEntersAoeHazard(secondMine, { { -20.0f, 25.0f, 0.0f }, { -20.0f, 55.0f, 0.0f } }));
    // A route that starts inside a circle and leaves is a way out; coming back in is an entry.
    CHECK(!ai::RouteEntersAoeHazard(secondMine, { { 0.0f, 40.0f, 0.0f }, { 0.0f, 60.0f, 0.0f } }));
    CHECK(ai::RouteEntersAoeHazard(secondMine, { { 0.0f, 40.0f, 0.0f }, { 0.0f, 60.0f, 0.0f }, { 0.0f, 20.0f, 0.0f } }));
    CHECK(!ai::RouteEntersAoeHazard(AoeHazardCircle{}, { { 0.0f, 0.0f, 0.0f }, { 0.0f, 40.0f, 0.0f } })); // no radius
    // The route's ground to the ring edge, not the landing's distance: a straight 20 yd walk from the centre of a
    // 14.5 yd ring leaves after 14.5 yd, a walk that ends inside reports -1 and a start outside reports 0.
    ai::AoeHazardCircle const routeRing{ 0.0f, 0.0f, 0.0f, 14.5f };
    std::vector<ai::AoePoint> const longRoute = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 20.0f, 0.0f } };
    CHECK(ai::RouteInsideLengthYd(routeRing, longRoute) > 14.49f && ai::RouteInsideLengthYd(routeRing, longRoute) < 14.51f);
    std::vector<ai::AoePoint> const shortRoute = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 10.0f, 0.0f } };
    CHECK(ai::RouteInsideLengthYd(routeRing, shortRoute) < 0.0f);
    std::vector<ai::AoePoint> const outsideRoute = { { 0.0f, 20.0f, 0.0f }, { 0.0f, 30.0f, 0.0f } };
    CHECK(ai::RouteInsideLengthYd(routeRing, outsideRoute) == 0.0f);
    std::vector<ai::AoePoint> const bentRoute = { { 0.0f, 5.0f, 0.0f }, { 0.0f, 10.0f, 0.0f }, { 0.0f, 12.0f, 0.0f }, { 0.0f, 17.0f, 0.0f } };
    CHECK(ai::RouteInsideLengthYd(routeRing, bentRoute) > 9.49f && ai::RouteInsideLengthYd(routeRing, bentRoute) < 9.51f); // 5 + 2 + 2.5 yd
    std::cout << "  [PASS] proximity mines: derived ring, listed entries, roles (lead time for the tank), landings and walks\n";

    // #1116: a live mine's ring as a keep-out row holds follow and chase like a listed creature aura. The row's pulse and keep-out
    // are the mine's ring, never tank-exempt (the tank pass is ProximityMineAvoidedBy's), and a follow goal inside the ring is not a
    // follow: a bot 15 yd out whose goal stands 3 yd from the mine plans an approach to the hold ring (or a hold), while a goal 30 yd
    // away leaves the native follow alone.
    ai::CreatureAuraKeepout const mineKeepout = ai::ProximityMineKeepoutRow(*mine, mineReach, botReach);
    CHECK(mineKeepout.mapId == 90u && mineKeepout.creatureEntry == 8035u);
    CHECK(mineKeepout.keepoutRadius == ai::ProximityMineRingYd(*mine, mineReach, botReach)); // trigger range plus both reaches plus the margin
    CHECK(mineKeepout.pulseRadius == mineKeepout.keepoutRadius);
    CHECK(mineKeepout.keepoutRadius > ai::ProximityMineRingYd(*mine)); // never the reach-free ring: the core fires at 14.5 yd
    CHECK(!mineKeepout.tankExempt);
    float hx = 0.0f, hy = 0.0f;
    CHECK(ai::PlanCreatureAuraFollow(mineKeepout, false, 15.0f, 0.0f, 3.0f, 0.0f, 0.0f, 0.0f, hx, hy) !=
        ai::CreatureAuraFollowStep::Follow); // the goal is inside the ring: no follow
    CHECK(ai::PlanCreatureAuraFollow(mineKeepout, false, 15.0f, 0.0f, 30.0f, 0.0f, 0.0f, 0.0f, hx, hy) ==
        ai::CreatureAuraFollowStep::Follow); // the goal is well past the ring: follow
    // A goal between the reach-free ring (11.5 yd) and the core's detonation range (14.5 yd): the follow and the chase
    // still stop outside it.
    CHECK(ai::PlanCreatureAuraFollow(mineKeepout, false, 20.0f, 0.0f, 14.0f, 0.0f, 0.0f, 0.0f, hx, hy) !=
        ai::CreatureAuraFollowStep::Follow);
    CHECK(ai::PlanCreatureAuraFollow(mineKeepout, false, 20.0f, 0.0f, 13.0f, 0.0f, 0.0f, 0.0f, hx, hy) !=
        ai::CreatureAuraFollowStep::Follow);
    std::cout << "  [PASS] a live mine's ring is a keep-out row for follow and chase\n";

    // #1116: the stand-pull walk is judged by the path the navmesh takes, not only its straight line A->B. A two-leg path around the
    // ring is clear; a path whose second leg crosses the ring is refused although the straight line A->B misses it (the old
    // WalkEntersAoeHazard result); a walk that starts inside and leaves on leg 1 is the allowed ring exit; leaving and coming back on
    // a later leg is refused.
    // These walks were drawn for the reach-free ring (the trigger range plus the margin), so they use
    // the reach-free circle; the reach-aware one is a few yards wider and is the step-out's.
    ai::AoeHazardCircle const pathRing = ai::ProximityMineCircle(*mine, 0.0f, 0.0f, 0.0f);
    using WalkPath = std::vector<std::array<float, 3>>;
    WalkPath const around = { { -20.0f, -20.0f, 0.0f }, { -20.0f, 20.0f, 0.0f }, { 20.0f, 20.0f, 0.0f } };
    CHECK(!ai::PathEntersAoeHazard(pathRing, around)); // both legs 20 yd off the centre
    WalkPath const detour = { { -20.0f, 13.0f, 0.0f }, { -20.0f, -13.0f, 0.0f }, { 20.0f, 13.0f, 0.0f } };
    CHECK(!ai::WalkEntersAoeHazard(pathRing, -20.0f, 13.0f, 0.0f, 20.0f, 13.0f, 0.0f)); // the straight line misses (13 yd off)
    CHECK(ai::PathEntersAoeHazard(pathRing, detour)); // but the second leg crosses the ring
    WalkPath const out = { { 3.0f, 0.0f, 0.0f }, { 20.0f, 0.0f, 0.0f }, { 25.0f, 5.0f, 0.0f } };
    CHECK(!ai::PathEntersAoeHazard(pathRing, out)); // starts inside, leaves on leg 1: the way out
    WalkPath const back = { { 3.0f, 0.0f, 0.0f }, { 20.0f, 0.0f, 0.0f }, { 25.0f, 5.0f, 0.0f }, { 5.0f, 0.0f, 0.0f } };
    CHECK(ai::PathEntersAoeHazard(pathRing, back)); // leaves on leg 1, back in on leg 3
    CHECK(!ai::PathEntersAoeHazard(pathRing, WalkPath{ { 20.0f, 0.0f, 0.0f } })); // fewer than two points: no walk

    // #1116 r2: a repeated start (a stitched path puts its start first) collapses, so a bot inside a ring is not refused the
    // walk out; every leg up to the first point outside the ring is that way out; a walk that never leaves is a walk into it.
    WalkPath const repeated = { { 3.0f, 0.0f, 0.0f }, { 3.0f, 0.0f, 0.0f }, { 20.0f, 0.0f, 0.0f } };
    CHECK(!ai::PathEntersAoeHazard(pathRing, repeated)); // the repeat is no leg: the way out
    WalkPath const stillInside = { { 3.0f, 0.0f, 0.0f }, { 6.0f, 0.0f, 0.0f }, { 9.0f, 0.0f, 0.0f }, { 20.0f, 0.0f, 0.0f } };
    CHECK(!ai::PathEntersAoeHazard(pathRing, stillInside)); // legs 1-3 stay inside, leg 4 is the way out
    WalkPath const inside = { { 3.0f, 0.0f, 0.0f }, { 5.0f, 0.0f, 0.0f } };
    CHECK(ai::PathEntersAoeHazard(pathRing, inside)); // starts and stays inside
    WalkPath const noLeg = { { 20.0f, 0.0f, 0.0f }, { 20.0f, 0.0f, 0.0f } };
    CHECK(!ai::PathEntersAoeHazard(pathRing, noLeg)); // the repeat leaves one point: no walk
    WalkPath const stoodStill = { { 3.0f, 0.0f, 0.0f }, { 3.0f, 0.0f, 0.0f } };
    CHECK(!ai::PathEntersAoeHazard(pathRing, stoodStill)); // {start, start} inside is no walk, not a refusal of the way out
    std::cout << "  [PASS] the stand-pull walk is judged by its path\n";

    // #1116 r2: follow and chase hold at a mine's ring only on the bot's own floor; the row's radii are the ring's slice at that
    // height (the bands are 2D, the ring is 3D).
    ai::CreatureAuraKeepout onFloor{};
    ai::CreatureAuraKeepout offFloor{};
    CHECK(ai::ProximityMineKeepoutRowAt(*mine, mineReach, botReach, 0.0f, onFloor));
    CHECK(onFloor.keepoutRadius == ai::ProximityMineRingYd(*mine, mineReach, botReach) && onFloor.pulseRadius == onFloor.keepoutRadius);
    CHECK(ai::ProximityMineKeepoutRowAt(*mine, mineReach, botReach, 5.0f, offFloor));
    float const ringOnFloor = ai::ProximityMineRingYd(*mine, mineReach, botReach);
    CHECK(std::fabs(offFloor.keepoutRadius - std::sqrt(ringOnFloor * ringOnFloor - 25.0f)) < 0.001f); // the ring's slice at 5 yd up
    CHECK(ai::ProximityMineKeepoutRowAt(*mine, mineReach, botReach, 13.0f, offFloor)); // 13 yd up is still inside the 14.5 yd ring
    CHECK(!ai::ProximityMineKeepoutRowAt(*mine, mineReach, botReach, 15.0f, offFloor)); // 15 yd up is outside it
    std::cout << "  [PASS] a mine holds a bot only on its own floor\n";

    // #1116 r3: the hold's height is the closer of the bot's spot and the goal: a bot 15 yd above a mine whose goal stands at the
    // mine's level is held (dz 0), a goal 15 yd up over a bot on the mine's floor too; both above (15 yd) is no row at the ring
    CHECK(ai::ProximityMineHoldDz(0.0f, 15.0f, 0.0f) == 0.0f);  // the goal is at the mine's level
    CHECK(ai::ProximityMineHoldDz(0.0f, 0.0f, 15.0f) == 0.0f);  // the bot stands at the mine's level
    CHECK(ai::ProximityMineHoldDz(0.0f, 15.0f, 16.0f) == 15.0f); // both above: the closer one
    CHECK(!ai::ProximityMineKeepoutRowAt(*mine, mineReach, botReach, ai::ProximityMineHoldDz(0.0f, 15.0f, 16.0f), offFloor));
    std::cout << "  [PASS] the hold reads the bot's and the goal's height\n";

    std::cout << "All avoid-aoe policy tests passed.\n";
    return 0;
}
