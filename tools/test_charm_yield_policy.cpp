// Standalone check for ai/playerbot/CharmYieldPolicy.h:
//   g++ -std=c++17 -Wall -Wextra tools/test_charm_yield_policy.cpp -o /tmp/test_charm_yield_policy
//   /tmp/test_charm_yield_policy
#include "../ai/playerbot/CharmYieldPolicy.h"

#include <cstdlib>
#include <iostream>
#include <iterator>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai;

int main()
{
    std::cout << "Starting TortoiseBots charm-yield policy tests...\n";

    // A creature's charm hands the bot to the core (Hakkar's Cause Insanity 24327: SetControlledBy of a creature, the
    // bot's own AI still installed), so its AI yields; a player charmer keeps the old behaviour. Key off: unchanged.
    CHECK(CreatureCharmYields(true, true, false));
    CHECK(!CreatureCharmYields(true, true, true));
    CHECK(!CreatureCharmYields(false, true, false));
    CHECK(!CreatureCharmYields(true, false, false));
    CHECK(!CreatureCharmYields(true, false, true));

    // An area action within 10 yd of a charmed group member stands down; a self-centred blast (Thunder Clap,
    // Consecration, Swipe, the cleave toggles) is judged from the bot, never from a point it has no target for.
    CHECK(CharmedAllyInArea(9.9f, 50.0f, false));
    CHECK(!CharmedAllyInArea(10.1f, 50.0f, false));
    CHECK(CharmedAllyInArea(10.0f, 50.0f, false));   // the edge is inclusive
    CHECK(CharmedAllyInArea(50.0f, 7.0f, true));
    CHECK(!CharmedAllyInArea(9.0f, 50.0f, true));
    CHECK(CharmedAllyInArea(9.0f, 10.0f, true));

    // Slice path, area damage within 10 yd: Flamestrike at a point 9.9 yd from the member vetoes, 10.1 yd does not;
    // Thunder Clap (self-centred) reads the bot's distance; a cleave toggle (Sweeping Strikes / Blade Flurry) copies
    // melee hits within 10 yd of the bot. A damage-break charm vetoes area damage key off too.
    CHECK(CharmedAllyAreaActionVeto(true, false, false, 9.9f, 50.0f, false));
    CHECK(!CharmedAllyAreaActionVeto(true, false, false, 10.1f, 50.0f, false));
    CHECK(CharmedAllyAreaActionVeto(true, false, false, 50.0f, 7.0f, true));
    CHECK(!CharmedAllyAreaActionVeto(true, false, false, 50.0f, 10.1f, true));
    CHECK(CharmedAllyAreaActionVeto(true, false, true, 0.0f, 5.0f, true));
    CHECK(!CharmedAllyAreaActionVeto(true, false, true, 0.0f, 10.1f, true));
    CHECK(CharmedAllyAreaActionVeto(false, true, false, 2.0f, 50.0f, false));
    CHECK(!CharmedAllyAreaActionVeto(false, false, false, 2.0f, 50.0f, false));

    // A charmed raid member is never a dps or tank pick: the attackers list, the possible attack targets and the
    // tank's victim all ask this rule before a tournament sees the member. Today (key on, a creature charm) the mage
    // is picked and killed by its own raid 3-7 s later, so the first case fails before the fix.
    auto picked = [](bool keyOn, bool sameGroup, bool hasCharmer, bool charmerIsPlayer)
    {
        return !CharmedAllyIsOffLimits(keyOn, sameGroup, hasCharmer, charmerIsPlayer);
    };
    CHECK(!picked(true, true, true, false));   // Hakkar's Cause Insanity 24327 on a raid mage
    CHECK(picked(false, true, true, false));   // key off: today's pick
    CHECK(picked(true, false, true, false));   // an enemy player outside the group is an ordinary target
    CHECK(picked(true, true, true, true));     // a player's mind control is the core's business
    CHECK(picked(true, true, false, false));   // not charmed at all
    // Healing is not a pick: the rule never gates a heal action, and a charmed member cannot be targeted by one
    // through the hostile cast paths anyway.

    // A damage-break charm (Baroness Anastari's Possess 17244) breaks when the member drops below 25 %: the core
    // checks only on its next 1 s tick and own UpdateAI, so the party stops all damage at 30 % and below 40 % only
    // one attacker (picked by role/class, never the tank or a healer, fixed for the charm) hits it. The rule
    // overrides the charm-yield veto whether the key is on or off; Hakkar's charms keep the old off-limits rule.
    CHECK(CharmBreakBelowPct(17244u) == 25u);
    CHECK(CharmBreakBelowPct(24327u) == 0u);
    CHECK(HeldCharmBreakBelowPct([](std::uint32_t spellId) { return spellId == 17244u; }) == 25u);
    CHECK(HeldCharmBreakBelowPct([](std::uint32_t) { return false; }) == 0u);
    CHECK(CharmedAllyStopBelowPct(25u) == 30u);
    CHECK(CharmedAllySoleAttackerBelowPct(25u) == 40u);
    CHECK(CharmedAllyStopBelowPct(0u) == 0u);
    CHECK(CharmedAllySoleAttackerBelowPct(100u) == 100u);
    CHECK(CharmedAllyBreaksByDamage(true, true, false, 25u, 100u));
    CHECK(CharmedAllyBreaksByDamage(true, true, false, 25u, 30u));     // inclusive stop edge
    CHECK(!CharmedAllyBreaksByDamage(true, true, false, 25u, 29u));
    CHECK(!CharmedAllyBreaksByDamage(true, true, false, 25u, 25u));    // below the stop margin, no attack
    CHECK(CharmedAllyMayAttackWithBreak(true, true, false, true, false, 25u, 40u));  // at 40 % any dealer
    CHECK(CharmedAllyMayAttackWithBreak(true, true, false, true, true, 25u, 39u));   // sole attacker below 40 %
    CHECK(!CharmedAllyMayAttackWithBreak(true, true, false, true, false, 25u, 39u));
    CHECK(!CharmedAllyMayAttackWithBreak(true, true, false, false, true, 25u, 39u)); // tank/healer never
    CHECK(CharmedAllyMayAttackWithBreak(true, true, false, true, true, 25u, 30u));   // sole attacker at 30 %
    CHECK(!CharmedAllyMayAttackWithBreak(true, true, false, true, true, 25u, 29u));  // stop all below 30 %
    CHECK(CharmedAllyDamageBreakActionAllowed(true, true, true, 25u, 30u));
    CHECK(!CharmedAllyDamageBreakActionAllowed(true, true, true, 25u, 29u));
    CHECK(!CharmedAllyDamageBreakActionAllowed(true, false, true, 25u, 39u));
    CHECK(!CharmedAllyDamageBreakActionAllowed(false, true, true, 25u, 100u)); // CC, interrupt, taunt, DoT or finisher
    auto offLimits = [](bool keyOn, std::uint32_t breakBelowPct, std::uint32_t healthPct,
        bool damageDealer = true, bool soleAttacker = false)
    {
        return CharmedAllyOffLimitsWithBreak(keyOn, true, true, false, breakBelowPct, healthPct, damageDealer,
            soleAttacker);
    };
    CHECK(!offLimits(true, 25u, 100u));          // key on: the exception overrides the off-limits rule
    CHECK(!offLimits(false, 25u, 100u));         // key off: still the party's damage target
    CHECK(offLimits(true, 25u, 29u));            // at 29 % all attack stops, key on
    CHECK(offLimits(false, 25u, 29u));           // at 29 % all attack stops, key off
    CHECK(!offLimits(true, 25u, 30u, true, true)); // sole attacker at 30 %
    CHECK(offLimits(true, 25u, 30u, true, false)); // another dealer at 30 % is off limits
    CHECK(!offLimits(false, 25u, 30u, true, true));
    CHECK(!offLimits(true, 25u, 40u, true, false)); // at 40 % any damage dealer attacks
    CHECK(offLimits(true, 25u, 39u, true, false)); // below 40 % only the sole attacker
    CHECK(offLimits(true, 25u, 100u, false, true)); // tank/healer never
    CHECK(offLimits(true, 0u, 100u));            // Hakkar's Cause Insanity 24327 on: off limits as today
    CHECK(!offLimits(false, 0u, 100u));          // key off: unchanged
    CHECK(CharmedAllyForbidsHarmful(false, true, true, false, 25u));  // no CC/area/interrupt on a break ally, key off
    CHECK(CharmedAllyForbidsHarmful(true, true, true, false, 25u));   // ... key on too
    CHECK(CharmedAllyForbidsHarmful(true, true, true, false, 0u));    // Hakkar key on unchanged
    CHECK(!CharmedAllyForbidsHarmful(false, true, true, false, 0u));  // ... key off unchanged

    // Sole-attacker pick in the 30-39 % band: the eligible damage-dealing bot ranked by role/class (a wand user, then
    // melee auto-attacks with a warrior before other non-rogue melee and rogue/hunter melee last, then the rest),
    // never a tank, a healer, a dead or off-map bot, a non-bot or a charmed member; a tie goes to the lower guid.
    auto candidate = [](std::uint64_t guid, bool tank = false, bool healer = false,
        bool alive = true, bool inWorld = true, bool sameMap = true, bool bot = true, bool charmed = false,
        bool wandUser = false, bool melee = false, bool warrior = false, bool rogueOrHunterMelee = false)
    {
        CharmedAllyAttackerCandidate c;
        c.alive = alive;
        c.inWorld = inWorld;
        c.sameMap = sameMap;
        c.bot = bot;
        c.tank = tank;
        c.healer = healer;
        c.charmed = charmed;
        c.wandUser = wandUser;
        c.melee = melee;
        c.warrior = warrior;
        c.rogueOrHunterMelee = rogueOrHunterMelee;
        c.guidLo = guid;
        c.guidHi = 1;
        return c;
    };
    {
        CharmedAllyAttackerCandidate group[] = {
            candidate(10, true),                 // tank: never
            candidate(11, false, true),          // healer: never
            candidate(12, false, false, false),  // dead
            candidate(13, false, false, true, false), // out of world
            candidate(14, false, false, true, true, false), // another map
            candidate(15, false, false, true, true, true, false), // a real player
            candidate(16, false, false, true, true, true, true, true), // charmed
            candidate(18, false, false, true, true, true, true, false, false, true, true), // warrior melee
            candidate(19, false, false, true, true, true, true, false, false, false, false), // caster
        };
        CHECK(CharmedAllySoleAttackerIndex(group, std::size(group)) == 7); // warrior before caster
        CharmedAllyAttackerCandidate tie[] = {
            candidate(30, false, false, true, true, true, true, false, false, true, true),
            candidate(20, false, false, true, true, true, true, false, false, true, true),
        };
        CHECK(CharmedAllySoleAttackerIndex(tie, std::size(tie)) == 1);
        CharmedAllyAttackerCandidate none[] = { candidate(1, true), candidate(2, false, true) };
        CHECK(CharmedAllySoleAttackerIndex(none, std::size(none)) == -1);
        // No eligible dealer: the 30-39 % band stays closed (nobody hits the member; the party stays on the boss).
        CHECK(!CharmedAllyMayAttackWithBreak(true, true, false, true, false, 25u, 39u));
        CHECK(offLimits(true, 25u, 39u, true, false));
    }
    {
        CharmedAllyAttackerCandidate rank[] = {
            candidate(1, false, false, true, true, true, true, false, false, false, false), // caster
            candidate(2, false, false, true, true, true, true, false, false, true, false, true), // rogue/hunter melee
            candidate(3, false, false, true, true, true, true, false, false, true, false), // other non-rogue melee
            candidate(4, false, false, true, true, true, true, false, false, true, true), // warrior
            candidate(5, false, false, true, true, true, true, false, true, false, false), // wand user
        };
        CHECK(CharmedAllySoleAttackerIndex(rank, std::size(rank)) == 4); // wand user first, despite the highest guid
        CharmedAllyAttackerCandidate meleeRank[] = { rank[0], rank[1], rank[2], rank[3] };
        CHECK(CharmedAllySoleAttackerIndex(meleeRank, std::size(meleeRank)) == 3); // warrior before the rest
        CharmedAllyAttackerCandidate nonRogueMelee[] = { rank[0], rank[1], rank[2] };
        CHECK(CharmedAllySoleAttackerIndex(nonRogueMelee, std::size(nonRogueMelee)) == 2);
        CharmedAllyAttackerCandidate rogueVsCaster[] = { rank[0], rank[1] };
        CHECK(CharmedAllySoleAttackerIndex(rogueVsCaster, std::size(rogueVsCaster)) == 1);
    }
    {
        // The pick stays fixed for the whole charm while it is eligible: a later tick with a better-ranked bot
        // (or changed buffs) keeps the same one. A dead pick falls to the next eligible bot; the charm ending clears
        // it, and a new charm start never reuses the old key.
        CharmedAllyAttackerCandidate tick1[] = {
            candidate(40, false, false, true, true, true, true, false, false, true, true), // warrior
            candidate(41, false, false, true, true, true, true, false, false, false, false), // caster
        };
        CHECK(CharmedAllySoleAttackerIndex(tick1, std::size(tick1)) == 0);
        CharmedAllyPickKey key;
        key.memberLo = 100;
        key.memberHi = 1;
        key.charmStartLo = 200;
        key.charmStartHi = 1;
        CharmedAllyPickBook book;
        book.Remember(key, tick1[0].guidLo, tick1[0].guidHi);
        CharmedAllyAttackerCandidate tick2[] = {
            candidate(39, false, false, true, true, true, true, false, true, false, false), // wand user appears
            tick1[0],
        };
        std::uint64_t keptLo = 0;
        std::uint64_t keptHi = 0;
        book.KeptPick(key, keptLo, keptHi);
        CHECK(keptLo == 40 && keptHi == 1);
        CHECK(CharmedAllySoleAttackerIndex(tick2, std::size(tick2), keptLo, keptHi) == 1);
        CharmedAllyAttackerCandidate tick3[] = {
            candidate(39, false, false, true, true, true, true, false, true, false, false),
            candidate(40, false, false, false, true, true, true, false, false, true, true), // kept bot died
        };
        CHECK(CharmedAllySoleAttackerIndex(tick3, std::size(tick3), keptLo, keptHi) == 0);
        book.Remember(key, tick3[0].guidLo, tick3[0].guidHi);
        book.KeptPick(key, keptLo, keptHi);
        CHECK(keptLo == 39);
        CharmedAllyPickKey next = key;
        next.charmStartLo = 201;
        book.KeptPick(next, keptLo, keptHi);
        CHECK(keptLo == 0 && keptHi == 0);
        book.Clear();
        book.KeptPick(key, keptLo, keptHi);
        CHECK(keptLo == 0 && keptHi == 0);
    }

    // Spell shapes from real class spells: only direct, single-target, non-periodic, non-channeled, non-finisher
    // damage may hit a possessed member. Corruption/SWP/Rend/Serpent Sting tick; Immolate/Fireball have direct plus
    // periodic; Mind Flay/Drain Life channel; Execute/Eviscerate/Pyroblast are big finishers; Shadow Bolt/Frostbolt
    // are the direct hits that remain.
    auto spellShape = [](bool positive, bool area, bool channeled, bool mechanic, bool interrupt, bool direct,
        bool periodic, bool finisher)
    {
        CharmedAllySpellShape s;
        s.positive = positive;
        s.area = area;
        s.channeled = channeled;
        s.controlOrInterruptMechanic = mechanic;
        s.interruptCast = interrupt;
        s.directDamage = direct;
        s.periodicDamage = periodic;
        s.finisher = finisher;
        return s;
    };
    CHECK(CharmedAllyDirectDamageSpellShape(spellShape(false, false, false, false, false, true, false, false))); // Shadow Bolt / Frostbolt
    CHECK(!CharmedAllyDirectDamageSpellShape(spellShape(false, false, false, false, false, false, true, false))); // Corruption / SW:P
    CHECK(!CharmedAllyDirectDamageSpellShape(spellShape(false, false, false, false, false, true, true, false)));  // Immolate / Fireball
    CHECK(!CharmedAllyDirectDamageSpellShape(spellShape(false, false, true, false, false, false, true, false)));  // Mind Flay / Drain Life
    CHECK(!CharmedAllyDirectDamageSpellShape(spellShape(false, false, false, false, false, true, false, true)));  // Execute / Eviscerate / Pyroblast
    CHECK(!CharmedAllyDirectDamageSpellShape(spellShape(false, true, false, false, false, true, false, false)));  // Flamestrike
    CHECK(!CharmedAllyDirectDamageSpellShape(spellShape(false, false, false, true, false, false, false, false))); // Polymorph
    CHECK(!CharmedAllyDirectDamageSpellShape(spellShape(false, false, false, false, true, false, false, false))); // Counterspell
    CHECK(!CharmedAllyDirectDamageSpellShape(spellShape(true, false, false, false, false, false, false, false))); // a heal
    CHECK(CharmedAllyFinisherSpell("execute"));
    CHECK(CharmedAllyFinisherSpell("eviscerate"));
    CHECK(CharmedAllyFinisherSpell("pyroblast"));
    CHECK(CharmedAllyFinisherSpell("ferocious bite"));
    CHECK(!CharmedAllyFinisherSpell("shadow bolt"));

    // Slice path, aimed actions on real action shapes: crowd control (Polymorph), taunt (Taunt/Growl) and a healer's
    // spell stay off a possessed member; a direct damage cast is allowed only inside the attack window and for the
    // chosen attacker; movement/approach aimed at the member stays allowed.
    auto aimedVeto = [](bool keyOn, bool damageBreak, bool healing, bool harmful, bool directDamage, bool attackAllowed)
    {
        return CharmedAllyAimedActionVeto(keyOn, damageBreak, healing, harmful, directDamage, attackAllowed);
    };
    CHECK(aimedVeto(true, false, false, true, false, false));   // Polymorph on a charmed ally (key on)
    CHECK(!aimedVeto(false, false, false, true, false, false)); // ... key off: old behaviour
    CHECK(aimedVeto(true, true, false, true, false, true));     // Polymorph/taunt refused on a possessed ally
    CHECK(aimedVeto(true, true, false, true, false, false));    // Taunt (Growl) refused on a possessed ally
    CHECK(aimedVeto(true, true, true, false, false, true));     // a heal is not cast on a possessed ally
    CHECK(!aimedVeto(true, false, true, false, false, false));  // healing a generally charmed ally is allowed
    CHECK(!aimedVeto(true, true, false, true, true, true));     // Shadow Bolt, window open and chosen attacker
    CHECK(aimedVeto(true, true, false, true, true, false));     // ... not the sole attacker below 40 % or below 30 %
    CHECK(aimedVeto(true, true, false, true, false, true));     // Execute finisher (not direct shape) refused
    CHECK(!aimedVeto(true, true, false, false, false, true));   // movement aimed at the member stays allowed

    // A pet stands down for the whole charm, not only for the order that CanPetAttack already refuses: the core
    // PetAI attacks back after the charmed member hits the owner or pet, and an attack already under way survives a
    // refused order. Before this rule the pet kept swinging on the member (a swing is not lost to AttackStop).
    CHECK(CharmedAllyParksPet(true, true));
    CHECK(!CharmedAllyParksPet(false, true));
    CHECK(!CharmedAllyParksPet(true, false));
    CHECK(!CharmedAllyParksPet(false, false));
    CHECK(CharmedAllyParksPet(false, true, true));   // a damage-break possession parks the pet with the key off too
    CHECK(!CharmedAllyParksPet(false, true, false));

    // The hold is raised by any live same-map member a creature charms, the bot itself included (its own pet and
    // guardians would otherwise keep fighting for the charmed owner). A dead, absent, off-map, uncharmed or
    // player-charmed member does not raise it.
    CHECK(MemberHoldsPetHold(true, true, true, true, false));
    CHECK(!MemberHoldsPetHold(false, true, true, true, false));
    CHECK(!MemberHoldsPetHold(true, false, true, true, false));
    CHECK(!MemberHoldsPetHold(true, true, false, true, false));
    CHECK(!MemberHoldsPetHold(true, true, true, false, false));
    CHECK(!MemberHoldsPetHold(true, true, true, true, true));

    std::cout << "All charm-yield policy tests passed.\n";
    return 0;
}
