// One movement owner per bot per tick (BossMovementOwnerPolicy.h): the owner x contender matrix, the kill-pick reach
// read from the seat, the seat's veto on the caster reach, and the keys that switch the rule on.
//   g++ -std=c++17 -Wall -Wextra -I. tools/test_boss_movement_owner.cpp -o /tmp/t && /tmp/t
#include "ai/playerbot/BossMovementOwnerPolicy.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

static int g_checks = 0;
static int g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

using namespace ai;

namespace
{
std::vector<BossMover> const kMovers = {
    BossMover::Survival, BossMover::TankPost, BossMover::DutyHealer, BossMover::Gather,
    BossMover::KillPickReach, BossMover::Stand, BossMover::Spread };

void Claim(BossMoverClaims& c, BossMover m)
{
    switch (m)
    {
        case BossMover::Survival: c.survival = true; break;
        case BossMover::TankPost: c.tankPost = true; break;
        case BossMover::DutyHealer: c.dutyHealer = true; break;
        case BossMover::Gather: c.gather = true; break;
        case BossMover::KillPickReach: c.killPickReach = true; break;
        case BossMover::Stand: c.stand = true; break;
        case BossMover::Spread: c.spread = true; break;
        case BossMover::None: break;
    }
}

// Every pair: the higher one owns the bot, the lower one yields (trigger and action read the same answer), the
// owner itself never yields, and every mover above the owner is free.
void OwnerByContenderMatrix()
{
    for (std::size_t i = 0; i < kMovers.size(); ++i)
    {
        BossMoverClaims alone;
        Claim(alone, kMovers[i]);
        CHECK(BossMovementOwner(alone) == kMovers[i]);
        CHECK(!BossMoverYields(BossMovementOwner(alone), kMovers[i]));
        for (std::size_t j = 0; j < kMovers.size(); ++j)
        {
            if (i == j) continue;
            BossMoverClaims both;
            Claim(both, kMovers[i]);
            Claim(both, kMovers[j]);
            BossMover const owner = BossMovementOwner(both);
            BossMover const high = i < j ? kMovers[i] : kMovers[j];
            BossMover const low = i < j ? kMovers[j] : kMovers[i];
            CHECK(owner == high);
            CHECK(!BossMoverYields(owner, high));
            CHECK(BossMoverYields(owner, low));
        }
    }
    // All seven claiming: Survival owns, everything else yields.
    BossMoverClaims all;
    for (BossMover m : kMovers) Claim(all, m);
    CHECK(BossMovementOwner(all) == BossMover::Survival);
    for (BossMover m : kMovers)
        CHECK(BossMoverYields(BossMover::Survival, m) == (m != BossMover::Survival));
    // Nobody claims: the owner is None and no mover yields (the rule changes nothing).
    CHECK(BossMovementOwner(BossMoverClaims()) == BossMover::None);
    for (BossMover m : kMovers)
        CHECK(!BossMoverYields(BossMover::None, m));
}

// The pairs that ping-ponged in the #537 rounds, by name.
void TheKnownPingPongsResolve()
{
    BossMoverClaims c;
    c.stand = true; c.killPickReach = true;   // round 12: stand <-> reach
    CHECK(BossMovementOwner(c) == BossMover::KillPickReach);
    CHECK(BossMoverYields(BossMovementOwner(c), BossMover::Stand));
    c = BossMoverClaims(); c.stand = true; c.spread = true;   // round 10: stand <-> spread (stand keeps the seat)
    CHECK(BossMovementOwner(c) == BossMover::Stand);
    CHECK(BossMoverYields(BossMovementOwner(c), BossMover::Spread));
    c = BossMoverClaims(); c.stand = true; c.gather = true;   // round 11: stand <-> seek
    CHECK(BossMovementOwner(c) == BossMover::Gather);
    c = BossMoverClaims(); c.stand = true; c.dutyHealer = true;   // round 6: stand <-> post healer
    CHECK(BossMovementOwner(c) == BossMover::DutyHealer);
    c = BossMoverClaims(); c.spread = true; c.dutyHealer = true;  // a duty healer is not a spread mover
    CHECK(BossMovementOwner(c) == BossMover::DutyHealer);
    c = BossMoverClaims(); c.gather = true; c.tankPost = true;    // the post tank never gathers
    CHECK(BossMovementOwner(c) == BossMover::TankPost);
}

// The kill-pick claim is read from the seat: walking to the pick does not end it, so the seat cannot pull the bot
// back mid-kill. It ends when the pick dies or stops being the target, or when the pick comes within reach of the seat.
void KillPickReachIsReadFromTheSeat()
{
    float const reach = 30.0f;
    CHECK(KillPickReachClaims(true, true, 45.0f, reach));     // pick 45 yd from the seat: walk
    CHECK(!KillPickReachClaims(true, true, 25.0f, reach));    // in reach of the seat: cast from the seat
    CHECK(!KillPickReachClaims(true, true, 30.0f, reach));    // the edge counts as in reach
    CHECK(!KillPickReachClaims(false, true, 45.0f, reach));   // no seat: the generic reach was never stopped
    CHECK(!KillPickReachClaims(true, false, 45.0f, reach));   // the target is not the kill pick
    // The bot walks from the seat to the pick: the seat-to-pick distance is unchanged, so the claim holds every step.
    for (int step = 0; step <= 10; ++step)
        CHECK(KillPickReachClaims(true, true, 45.0f, reach));
    // The pick dies (no longer the target): the claim ends and the stand owns the bot again.
    BossMoverClaims c;
    c.stand = true;
    c.killPickReach = KillPickReachClaims(true, false, 45.0f, reach);
    CHECK(BossMovementOwner(c) == BossMover::Stand);
}

void TheSeatVetoesTheReachUnlessTheKillPickOwns()
{
    CHECK(!SeatVetoesReach(false, BossMover::None));
    CHECK(!SeatVetoesReach(false, BossMover::Stand));
    CHECK(SeatVetoesReach(true, BossMover::None));
    CHECK(SeatVetoesReach(true, BossMover::Stand));
    CHECK(SeatVetoesReach(true, BossMover::Gather));
    CHECK(SeatVetoesReach(true, BossMover::Survival));
    CHECK(!SeatVetoesReach(true, BossMover::KillPickReach));
}

void TheKeysSwitchTheRule()
{
    CHECK(!BossMovementOwnershipOn(false, false, false, false, false));   // all off: unchanged
    CHECK(BossMovementOwnershipOn(true, false, false, false, false));
    CHECK(BossMovementOwnershipOn(false, true, false, false, false));
    CHECK(BossMovementOwnershipOn(false, false, true, false, false));
    CHECK(BossMovementOwnershipOn(false, false, false, true, false));
    CHECK(BossMovementOwnershipOn(false, false, false, false, true));
}
// Review 1 of 06f04e8b3: the hold follows the owner. Survival's step behind moves; a gathering bot is held in place
// (reach, follow) whether or not it has a seat; any other owner holds nothing.
void TheHoldFollowsTheOwner()
{
    // owner Survival: nothing is held, the step behind included (was: the seek hold froze it, a deadlock).
    CHECK(!BossMoverHoldsAction(BossMover::Survival, true, false, true, false));
    CHECK(!BossMoverHoldsAction(BossMover::Survival, true, false, false, false));
    // owner Gather: every other movement waits, the seek and the survival movers do not; non-movement acts.
    CHECK(BossMoverHoldsAction(BossMover::Gather, true, false, false, false));   // generic reach / follow
    CHECK(!BossMoverHoldsAction(BossMover::Gather, true, true, false, false));   // the seek itself
    CHECK(!BossMoverHoldsAction(BossMover::Gather, true, false, true, false));   // a survival mover
    CHECK(!BossMoverHoldsAction(BossMover::Gather, false, false, false, false)); // a cast
    // Every other owner: the movers' own triggers decide (the post tank and the kill-pick caster need the reach).
    for (BossMover m : { BossMover::None, BossMover::TankPost, BossMover::DutyHealer, BossMover::KillPickReach,
                         BossMover::Stand, BossMover::Spread })
        CHECK(!BossMoverHoldsAction(m, true, false, false, false));
    // Holding a stand seat stops other movement only: attacks and casts are never held, and the seated bot keeps
    // its attack/cast (the #1288 hunter at its seat still fires Auto Shot).
    CHECK(!BossMoverHoldsAction(BossMover::Stand, false, false, false, false));
    CHECK(!BossMoverHoldsAction(BossMover::Stand, true, false, false, true));   // a target pick is never held
    CHECK(CasterReachHeld(BossMover::Stand, false));   // only the caster's *reach* waits
    CHECK(!MeleeReachHeld(BossMover::Stand, false));   // the melee reach still closes in
    CHECK(HealReachHeld(BossMover::Stand, false));     // the heal reach waits at the seat
    // Gather in place at the source: the claim holds (in-place read) and so does the hold, so the reach cannot walk
    // the bot off the source and the seek walk it back.
    BossMoverClaims c;
    c.gather = true;
    CHECK(BossMoverHoldsAction(BossMovementOwner(c), true, false, false, false));
}

// Review 1 of 06f04e8b3: a to_tank row never moves a tank, so it never claims one.
void FleeClaimsOnlyWhereItCanAct()
{
    CHECK(!FleeClaims(false, false, false, true));   // no row
    CHECK(FleeClaims(true, false, true, false));     // away row: every carrier, a tank too
    CHECK(FleeClaims(true, true, false, true));      // to_tank: a non-tank with a usable main tank
    CHECK(!FleeClaims(true, true, true, true));      // to_tank on a tank: no claim, the post/stand keep it
    CHECK(!FleeClaims(true, true, false, false));    // to_tank without a usable main tank: no claim
}
// Review 2 of 61f636e13: a frontal claim the step behind cannot resolve (both flanks refused) rests, so the seat runs.
void AFailedStepBehindReleasesTheSeat()
{
    CHECK(EscapeClaims(true, false));
    CHECK(!EscapeClaims(true, true));    // both flanks refused just now: rest
    CHECK(!EscapeClaims(false, false));
    CHECK(kEscapeRestSec > 0 && kEscapeRestSec <= 5);
    BossMoverClaims c;
    c.stand = true;
    c.survival = EscapeClaims(true, true);
    CHECK(BossMovementOwner(c) == BossMover::Stand);   // the seat walks the bot out of the cone
    CHECK(!BossMoverYields(BossMovementOwner(c), BossMover::Stand));
}

// Review 2 of 61f636e13: a kill pick the reach refuses (ground ring) does not hold the bot off its seat.
void ARefusedKillPickReleasesTheSeat()
{
    bool const refused = true;
    CHECK(!KillPickReachClaims(true, true && !refused, 45.0f, 30.0f));
    BossMoverClaims c;
    c.stand = true;
    c.killPickReach = KillPickReachClaims(true, true && !refused, 45.0f, 30.0f);
    CHECK(BossMovementOwner(c) == BossMover::Stand);
}
// #727 review (high): the caster reach asks the owner before it moves or stops a spline, with its own target.
void TheCasterReachAsksTheOwnerFirst()
{
    // Owners that keep the bot: the reach never moves it, whatever the target.
    for (BossMover m : { BossMover::Survival, BossMover::TankPost, BossMover::DutyHealer, BossMover::Gather,
                         BossMover::Stand })
    {
        CHECK(CasterReachHeld(m, false));
        CHECK(CasterReachHeld(m, true));
    }
    // The kill-pick owner: only the walk to its own pick (a reach prerequisite for another unit waits).
    CHECK(!CasterReachHeld(BossMover::KillPickReach, true));
    CHECK(CasterReachHeld(BossMover::KillPickReach, false));
    // Nobody owns the bot (rule off, or no claim), or the spread does: the reach is free, as before.
    CHECK(!CasterReachHeld(BossMover::None, false));
    CHECK(!CasterReachHeld(BossMover::None, true));
    CHECK(!CasterReachHeld(BossMover::Spread, false));
    // Survival pre-empts a reach already scheduled: the escape spline is not stopped by it.
    BossMoverClaims c;
    c.survival = true;
    c.killPickReach = true;
    CHECK(CasterReachHeld(BossMovementOwner(c), true));
}

// #727 review (medium): one read per bot per tick; the claim, the trigger and the action share it.
void OneReadPerBotPerTick()
{
    TickMemo<int> memo;
    int reads = 0;
    int const aiA = 0, aiB = 0, botA = 0, botB = 0;
    auto read = [&] { return ++reads; };
    CHECK(memo.Get(&aiA, &botA, 7, read) == 1);   // claim
    CHECK(memo.Get(&aiA, &botA, 7, read) == 1);   // trigger: same tick, no new read
    CHECK(memo.Get(&aiA, &botA, 7, read) == 1);   // action
    CHECK(reads == 1);
    CHECK(memo.Get(&aiA, &botA, 8, read) == 2);   // next tick reads again
    CHECK(memo.Get(&aiB, &botB, 8, read) == 3);   // another bot reads its own
    CHECK(memo.Get(&aiA, &botA, 8, read) == 4);   // and back: one slot, so the first bot reads again
    CHECK(reads == 4);
}
// #727 review round 1: the heal reach asks the owner as early; a post healer walks only toward its holder.
void TheHealReachAsksTheOwnerFirst()
{
    for (BossMover m : { BossMover::Survival, BossMover::TankPost, BossMover::Gather, BossMover::KillPickReach,
                         BossMover::Stand })
    {
        CHECK(HealReachHeld(m, false));
        CHECK(HealReachHeld(m, true));
    }
    CHECK(!HealReachHeld(BossMover::DutyHealer, true));    // toward its holder / the holder's unit
    CHECK(HealReachHeld(BossMover::DutyHealer, false));    // another patient: the walk waits
    CHECK(!HealReachHeld(BossMover::None, false));
    CHECK(!HealReachHeld(BossMover::Spread, false));
}

// #727 review round 1: a memo value from an earlier update (epoch) is never reused, so a Unit* it holds cannot
// outlive the update that read it.
void AMemoNeverOutlivesItsUpdate()
{
    TickMemo<int const*> memo;
    int const aiA = 0, botA = 0, first = 1, second = 2;
    CHECK(memo.Get(&aiA, &botA, 41, [&] { return &first; }) == &first);
    CHECK(memo.Get(&aiA, &botA, 41, [&] { return &second; }) == &first);   // same update: reused
    CHECK(memo.Get(&aiA, &botA, 42, [&] { return &second; }) == &second);  // next update: read again
}
// Review after merging #674: the pick can re-rank (healer victim, distance) while the old kill-first target lives.
// Either the target walked to or the pending pick out of seat reach keeps the claim, so the seat never takes the
// bot back in between; the reach may walk to either, nowhere else.
void AKillPickReRankKeepsTheClaim()
{
    float const reach = 30.0f;
    auto claim = [&](bool targetListed, float seatToTarget, bool pickPending, float seatToPick) {
        return KillPickReachClaims(true, targetListed, seatToTarget, reach) ||
            KillPickReachClaims(true, pickPending, seatToPick, reach);
    };
    CHECK(claim(true, 45.0f, false, 0.0f));    // walking to the pick
    CHECK(claim(true, 45.0f, true, 50.0f));    // re-rank: old target still listed, new pick pending: still claimed
    CHECK(claim(false, 0.0f, true, 50.0f));    // old target died, the new pick out of seat reach: still claimed
    CHECK(claim(true, 20.0f, true, 50.0f));    // old target in seat reach, the pending pick is not: claimed
    CHECK(!claim(true, 20.0f, true, 25.0f));   // both in reach of the seat: the seat owns, cast from there
    CHECK(!claim(false, 0.0f, false, 0.0f));   // nothing listed: the seat owns
    // The reach under the kill-pick owner: toward the pick or the listed target only.
    CHECK(!CasterReachHeld(BossMover::KillPickReach, true));
    CHECK(CasterReachHeld(BossMover::KillPickReach, false));
}

// Review after merging #674: an avoid-cast with no route rests its claim like the step behind does.
void ARefusedAvoidCastReleasesTheSeat()
{
    CHECK(EscapeClaims(true, false));
    CHECK(!EscapeClaims(true, true));
    BossMoverClaims c;
    c.stand = true;
    c.survival = EscapeClaims(true, true);
    CHECK(BossMovementOwner(c) == BossMover::Stand);
}
// Review after the dev merge: an attack/kill-first/assist action inherits MovementAction in this engine but does not
// move the bot; a gatherer may still switch targets in place while every real walk (the reach) stays held.
void AGathererStillPicksTargets()
{
    CHECK(!BossMoverHoldsAction(BossMover::Gather, true, false, false, true));   // AttackAction child: free
    CHECK(BossMoverHoldsAction(BossMover::Gather, true, false, false, false));   // the reach: held
    CHECK(!BossMoverHoldsAction(BossMover::Stand, true, false, false, true));
}
// Extra review of 17a75960e: kill-first's Attack(..., 100) runs "reach melee" directly, past the multipliers. The
// scenario: a melee DPS gathering at the source gets a kill-first add out of melee range. Its target switch goes
// through (the pick is not held), and the nested melee reach asks the owner itself and is held: it never leaves.
void AGatheringMeleeTakesTheAddButStaysAtTheSource()
{
    BossMoverClaims c;
    c.gather = true;            // in place at the source, buff not landed yet
    c.killPickReach = false;    // a gatherer's claim outranks the kill-pick walk
    BossMover const owner = BossMovementOwner(c);
    CHECK(owner == BossMover::Gather);
    // 1. The kill-first action (an AttackAction child) runs: the target switches.
    bool const pickRuns = !BossMoverHoldsAction(owner, true, false, false, true);
    CHECK(pickRuns);
    // 2. Attack() calls "reach melee" directly toward the add: the reach asks the owner and is held.
    bool const reachMoves = !MeleeReachHeld(owner, true);
    CHECK(!reachMoves);
    // 3. The queued path agrees: the reach as a movement action is held by the multiplier too.
    CHECK(BossMoverHoldsAction(owner, true, false, false, false));
    // The same add once the buff lands: no gather claim, the kill-pick walk (from a seat) or nobody owns the bot.
    c.gather = false;
    c.killPickReach = true;
    CHECK(!MeleeReachHeld(BossMovementOwner(c), true));
    CHECK(!MeleeReachHeld(BossMover::None, true));
    // The post tank keeps its melee reach (the post's engage is Attack + reach melee); the caster rule would hold it.
    CHECK(!MeleeReachHeld(BossMover::TankPost, false));
    CHECK(CasterReachHeld(BossMover::TankPost, false));
    // The seated bot keeps it too (ASeatedMeleeStillClosesIn); the caster rule holds it.
    CHECK(!MeleeReachHeld(BossMover::Stand, false));
    CHECK(CasterReachHeld(BossMover::Stand, false));
    // Every other owner holds the melee reach exactly as the caster reach.
    for (BossMover m : { BossMover::Survival, BossMover::DutyHealer, BossMover::Gather, BossMover::KillPickReach,
                         BossMover::Spread, BossMover::None })
    {
        CHECK(MeleeReachHeld(m, true) == CasterReachHeld(m, true));
        CHECK(MeleeReachHeld(m, false) == CasterReachHeld(m, false));
    }
}
// Extra review of 664ed4c74: a melee seat is not a melee spot. Captain Greenskin (Deadmines, entry 647) ships a melee
// seat 11.2 yd from his anchor (2026_11_29_00_tortoisebots_boss_tactics_five_mans.sql) and only an interrupt row, no
// kill_first. A melee DPS seated there, its target the boss at the anchor: no kill pick, so the kill-pick walk never
// claims and the seat owns the bot. The melee reach must still close in (dev behaviour), by the queued path and when
// AttackAction runs it directly; the caster reach stays held by the seat.
void ASeatedMeleeStillClosesIn()
{
    float const seatX = -58.42f, seatY = -811.72f;     // melee seat, row 107
    float const anchorX = -68.98f, anchorY = -808.0f;  // the boss spawn
    float const dx = seatX - anchorX, dy = seatY - anchorY;
    float const seatToBossYd = std::sqrt(dx * dx + dy * dy);
    float const meleeYd = 5.0f;                         // ATTACK_DISTANCE: outside it, "enemy out of melee" fires
    CHECK(seatToBossYd > 11.0f && seatToBossYd < 11.4f);
    CHECK(seatToBossYd > meleeYd);
    BossMoverClaims c;
    c.stand = true;                                          // FindBossStand seats melee DPS too
    c.killPickReach = KillPickReachClaims(true, false, seatToBossYd, meleeYd);   // no kill_first row
    CHECK(!c.killPickReach);
    BossMover const owner = BossMovementOwner(c);
    CHECK(owner == BossMover::Stand);
    // Queued: "reach melee" is not held by the multiplier and asks the owner itself, which lets it walk.
    CHECK(!BossMoverHoldsAction(owner, true, false, false, false));
    CHECK(!MeleeReachHeld(owner, false));
    // Direct: AttackAction::Attack runs "reach melee" toward the boss: the same answer.
    CHECK(!MeleeReachHeld(owner, false));
    // A caster on the same fight keeps its seat (the seat's veto on the caster reach is unchanged).
    CHECK(CasterReachHeld(owner, false));
    // A gather claim still outranks the seat and holds the melee walk.
    c.gather = true;
    CHECK(MeleeReachHeld(BossMovementOwner(c), false));
}
} // namespace

int main()
{
    ASeatedMeleeStillClosesIn();
    AGatheringMeleeTakesTheAddButStaysAtTheSource();
    AGathererStillPicksTargets();
    AKillPickReRankKeepsTheClaim();
    ARefusedAvoidCastReleasesTheSeat();
    TheHealReachAsksTheOwnerFirst();
    AMemoNeverOutlivesItsUpdate();
    TheCasterReachAsksTheOwnerFirst();
    OneReadPerBotPerTick();
    AFailedStepBehindReleasesTheSeat();
    ARefusedKillPickReleasesTheSeat();
    TheHoldFollowsTheOwner();
    FleeClaimsOnlyWhereItCanAct();
    OwnerByContenderMatrix();
    TheKnownPingPongsResolve();
    KillPickReachIsReadFromTheSeat();
    TheSeatVetoesTheReachUnlessTheKillPickOwns();
    TheKeysSwitchTheRule();
    std::printf("test_boss_movement_owner: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? EXIT_FAILURE : EXIT_SUCCESS;
}
