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
    // A possessed healer yields both reaction and combat engines for damage-break charms even when the key is off.
    CHECK(CreatureCharmYields(false, true, false, true));
    CHECK(!CreatureCharmYields(false, true, true, true));
    CHECK(!CreatureCharmYields(false, false, false, true));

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
    // Already-active Blade Flurry / Sweeping Strikes is cancelled whenever a protected member stands within cleave reach.
    CHECK(CharmedAllyShouldCancelCleaveBuff(false, true, true, 5.0f));
    CHECK(!CharmedAllyShouldCancelCleaveBuff(false, true, true, 10.1f));
    CHECK(!CharmedAllyShouldCancelCleaveBuff(false, true, false, 5.0f));
    CHECK(CharmedAllyShouldCancelCleaveBuff(true, false, true, 8.0f));
    CHECK(!CharmedAllyShouldCancelCleaveBuff(false, false, true, 5.0f));

    // Beneficial healing chains (Chain Heal) are exempt from the enemy-area veto on unrelated allies, while
    // Chain Lightning keeps the enemy-area veto and direct-target heals on the possessed member stay blocked.
    CHECK(!CharmedAllyBlocksAreaShape(true, false, true));   // Chain Heal: positive chain
    CHECK(CharmedAllyBlocksAreaShape(false, true, true));    // Chain Lightning: enemy chain
    CHECK(CharmedAllyAimedActionVeto(false, true, true, false, false, false)); // direct heal on possessed blocked
    CHECK(!CharmedAllyAimedActionVeto(false, true, false, false, false, false)); // unrelated injured ally heal allowed

    // Running ground-targeted area channels (e.g. Blizzard, radius 8 yd + 1.5 yd combat reach): stops when a possessed
    // ally stands within the cylinder, key on or off, and leaves out-of-reach or unflagged cases alone.
    CHECK(CharmedAllyRunningAreaReaches(false, true, 9.0f, 0.0f, 8.0f, 1.5f));
    CHECK(!CharmedAllyRunningAreaReaches(false, true, 9.6f, 0.0f, 8.0f, 1.5f));
    CHECK(!CharmedAllyRunningAreaReaches(false, true, 4.0f, 8.1f, 8.0f, 1.5f));
    CHECK(CharmedAllyRunningAreaReaches(true, false, 7.5f, -3.0f, 8.0f, 0.0f));
    CHECK(!CharmedAllyRunningAreaReaches(false, false, 2.0f, 0.0f, 8.0f, 1.5f));
    CHECK(!CharmedAllyRunningAreaReaches(true, true, 0.0f, 0.0f, 0.0f, 1.5f));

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

    // Sole-attacker pick in the 30-39 % band: a pure function of the group, ranked by role/class (a melee non-rogue
    // first, then a wand user, then a hunter's auto shot, then a rogue's white swings), never a tank, a healer, a
    // dead or off-map bot, a non-bot, a charmed member or a caster with nothing to auto-attack with; a tie goes to
    // the lower guid.
    enum Kind { Melee, Wand, Hunter, Rogue, Caster };
    auto candidate = [](std::uint64_t guid, Kind kind = Melee, bool tank = false, bool healer = false,
        bool alive = true, bool inWorld = true, bool sameMap = true, bool bot = true, bool charmed = false)
    {
        CharmedAllyAttackerCandidate c;
        c.alive = alive;
        c.inWorld = inWorld;
        c.sameMap = sameMap;
        c.bot = bot;
        c.tank = tank;
        c.healer = healer;
        c.charmed = charmed;
        c.melee = kind == Melee || kind == Rogue;
        c.wandUser = kind == Wand;
        c.hunter = kind == Hunter;
        c.rogue = kind == Rogue;
        c.guidLo = guid;
        c.guidHi = 1;
        return c;
    };
    {
        CharmedAllyAttackerCandidate group[] = {
            candidate(10, Melee, true),                              // tank: never
            candidate(11, Melee, false, true),                       // healer: never
            candidate(12, Melee, false, false, false),               // dead
            candidate(13, Melee, false, false, true, false),         // out of world
            candidate(14, Melee, false, false, true, true, false),   // another map
            candidate(15, Melee, false, false, true, true, true, false), // a real player
            candidate(16, Melee, false, false, true, true, true, true, true), // charmed
            candidate(19, Caster),                                   // caster without a wand: nothing to auto-attack
            candidate(18, Melee),                                    // the only eligible one
        };
        CHECK(CharmedAllySoleAttackerIndex(group, std::size(group)) == 8);
        CharmedAllyAttackerCandidate tie[] = { candidate(30), candidate(20) };
        CHECK(CharmedAllySoleAttackerIndex(tie, std::size(tie)) == 1);
        CharmedAllyAttackerCandidate none[] = { candidate(1, Melee, true), candidate(2, Melee, false, true),
            candidate(3, Caster) };
        CHECK(CharmedAllySoleAttackerIndex(none, std::size(none)) == -1);
        CHECK(CharmedAllySoleAttackerIndex(nullptr, 0) == -1);
        // No eligible dealer: the 30-39 % band stays closed (nobody hits the member; the party stays on the boss).
        CHECK(!CharmedAllyMayAttackWithBreak(true, true, false, true, false, 25u, 39u));
        CHECK(offLimits(true, 25u, 39u, true, false));
    }
    {
        // Melee before a wand caster, whatever the guids; then the wand, the hunter, the rogue.
        CharmedAllyAttackerCandidate rank[] = {
            candidate(1, Caster),
            candidate(2, Rogue),
            candidate(3, Hunter),
            candidate(4, Wand),
            candidate(5, Melee),
        };
        CHECK(CharmedAllySoleAttackerIndex(rank, std::size(rank)) == 4); // melee non-rogue first (highest guid)
        CharmedAllyAttackerCandidate noMelee[] = { rank[0], rank[1], rank[2], rank[3] };
        CHECK(CharmedAllySoleAttackerIndex(noMelee, std::size(noMelee)) == 3); // then the wand user
        CharmedAllyAttackerCandidate noWand[] = { rank[0], rank[1], rank[2] };
        CHECK(CharmedAllySoleAttackerIndex(noWand, std::size(noWand)) == 2); // then the hunter's auto shot
        CharmedAllyAttackerCandidate rogueOnly[] = { rank[0], rank[1] };
        CHECK(CharmedAllySoleAttackerIndex(rogueOnly, std::size(rogueOnly)) == 1); // then rogue white swings
    }
    {
        // Deterministic: the same group gives the same member for every caller (the order the callers walk the group
        // in does not matter) and on every tick; buffs, procs and a better-ranked bot appearing that is a worse rank
        // change nothing. The pick moves only when the pick is no longer eligible.
        CharmedAllyAttackerCandidate a[] = { candidate(40, Melee), candidate(41, Wand), candidate(42, Hunter) };
        CharmedAllyAttackerCandidate reversed[] = { a[2], a[1], a[0] };
        CHECK(a[CharmedAllySoleAttackerIndex(a, std::size(a))].guidLo == 40);
        CHECK(reversed[CharmedAllySoleAttackerIndex(reversed, std::size(reversed))].guidLo == 40);
        for (int tick = 0; tick < 5; ++tick)
        {
            CharmedAllyAttackerCandidate t[] = { candidate(41, Wand), candidate(40, Melee), candidate(39, Wand),
                candidate(42, Hunter) };
            CHECK(t[CharmedAllySoleAttackerIndex(t, std::size(t))].guidLo == 40);
        }
        CharmedAllyAttackerCandidate died[] = { candidate(40, Melee, false, false, false), candidate(41, Wand),
            candidate(39, Wand) };
        CHECK(died[CharmedAllySoleAttackerIndex(died, std::size(died))].guidLo == 39); // next by (rank, guid)
    }
    {
        // Below 40 % the sole attacker only auto-attacks: no spell or ability, even a plain direct-damage bolt (a
        // wand user's Fireball would crit 39 % to under 25 %). Above it any direct single-target damage still goes.
        CHECK(CharmedAllyDamageActionShapeAllowed(true, true, true));    // swing / Shoot / Auto Shot below 40 %
        CHECK(!CharmedAllyDamageActionShapeAllowed(false, true, true));  // Fireball / Shadow Bolt / Raptor Strike
        CHECK(!CharmedAllyDamageActionShapeAllowed(false, false, true));
        CHECK(CharmedAllyDamageActionShapeAllowed(false, true, false));  // a bolt at 40 % or above
        CHECK(CharmedAllyDamageActionShapeAllowed(true, true, false));
        CHECK(!CharmedAllyDamageActionShapeAllowed(false, false, false));
        // Through the aimed-action veto: auto-attack allowed for the sole attacker at 35 %, a bolt vetoed, nothing at 29 %.
        auto allowed = [](bool autoAttack, bool direct, std::uint32_t pct, bool sole)
        {
            bool const attack = CharmedAllyMayAttackWithBreak(true, true, false, true, sole, 25u, pct);
            bool const shape = CharmedAllyDamageActionShapeAllowed(autoAttack, direct,
                pct < CharmedAllySoleAttackerBelowPct(25u));
            return !CharmedAllyAimedActionVeto(true, true, false, true, shape, attack);
        };
        CHECK(allowed(true, true, 35u, true));
        CHECK(!allowed(false, true, 35u, true));
        CHECK(!allowed(true, true, 35u, false));  // not the sole attacker
        CHECK(!allowed(true, true, 29u, true));   // nobody below 30 %
        CHECK(!allowed(false, true, 29u, true));
        CHECK(allowed(false, true, 50u, false));  // a bolt from any dealer at 50 %
        // A non-possessed target (Player or not) never starts role resolution or the sole-attacker scan.
        CHECK(CharmedAllyIsPossessedMember(true, true, false, 25u));
        CHECK(!CharmedAllyIsPossessedMember(true, false, false, 25u));
        CHECK(!CharmedAllyIsPossessedMember(true, true, true, 25u));
        CHECK(!CharmedAllyIsPossessedMember(true, true, false, 0u));
        CHECK(!CharmedAllyIsPossessedMember(false, true, false, 25u));
        CHECK(!CharmedAllyNeedsRoleCheck(false, false, false, 25u));  // unrelated enemy player
        CHECK(!CharmedAllyNeedsRoleCheck(true, false, false, 25u));   // uncharmed ally
        CHECK(!CharmedAllyNeedsRoleCheck(true, true, true, 25u));     // player-charmed in PvP
        CHECK(!CharmedAllyNeedsRoleCheck(true, true, false, 0u));     // Hakkar charm (non-damage-break)
        CHECK(CharmedAllyNeedsRoleCheck(true, true, false, 25u));     // Possess 17244
        CHECK(!CharmedAllyNeedsSoleAttacker(true, true, false, 25u, 45u, true));         // >= 40 %: any dealer
        CHECK(!CharmedAllyNeedsSoleAttacker(true, true, false, 25u, 35u, false));        // tank/healer never
        CHECK(CharmedAllyNeedsSoleAttacker(true, true, false, 25u, 35u, true));          // 30-39 % dealer
        CHECK(!CharmedAllyNeedsSoleAttacker(true, true, false, 25u, 28u, true, false));  // 28 % paused
        CHECK(CharmedAllyNeedsSoleAttacker(true, true, false, 25u, 28u, true, true));    // 28 % recovery open
        CHECK(!CharmedAllyNeedsSoleAttacker(true, true, false, 25u, 24u, true, true));   // < 25 % closed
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
    CHECK(CharmedAllyFinisherSpell("Execute"));
    CHECK(CharmedAllyFinisherSpell("eviscerate"));
    CHECK(CharmedAllyFinisherSpell("Eviscerate"));
    CHECK(CharmedAllyFinisherSpell("pyroblast"));
    CHECK(CharmedAllyFinisherSpell("Fire Blast"));
    CHECK(CharmedAllyFinisherSpell("Shadow Word: Death"));
    CHECK(CharmedAllyFinisherSpell("ferocious bite"));
    CHECK(!CharmedAllyFinisherSpell("shadow bolt"));
    CHECK(!CharmedAllyFinisherSpell("Shadow Bolt"));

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

    // Ongoing melee swings, Auto Shot / wand repeats and casts already running when a possessed ally crosses 40 % or
    // 30 %: above 40 % every damage dealer keeps shooting/casting (tanks/healers stop); below 40 % non-sole-attackers
    // stop all attacks (including Auto Shot / Shoot) and even the sole attacker stops casts/abilities while keeping
    // its auto-attack (melee swing, Shoot, Auto Shot); below 30 % everyone stops, sole attacker's repeat included.
    // General creature charms stop harmful attacks when the key is on, while leaving positive heals running.
    auto stopOngoing = [](bool keyOn, std::uint32_t breakPct, std::uint32_t hpPct, bool dealer, bool sole,
        bool autoAttack, bool harmful = true)
    {
        return CharmedAllyStopOngoingAttack(keyOn, true, true, false, breakPct, hpPct, dealer, sole,
            autoAttack, harmful);
    };
    CHECK(!stopOngoing(true, 25u, 40u, true, false, true));        // >= 40 %: non-sole hunter/wand keeps shooting
    CHECK(!stopOngoing(true, 25u, 40u, true, false, false));       // >= 40 %: non-sole caster keeps casting
    CHECK(stopOngoing(true, 25u, 40u, false, false, true));        // tank/healer stops even >= 40 %
    CHECK(stopOngoing(true, 25u, 39u, true, false, true));         // < 40 %: non-sole Auto Shot / wand / melee stops
    CHECK(stopOngoing(false, 25u, 39u, true, false, true));        // ... key off too
    CHECK(stopOngoing(true, 25u, 39u, true, false, false));        // < 40 %: non-sole cast stops
    CHECK(!stopOngoing(true, 25u, 39u, true, true, true));         // < 40 %: sole attacker keeps Auto Shot / Shoot / swing
    CHECK(stopOngoing(true, 25u, 39u, true, true, false));         // < 40 %: sole attacker stops running cast/ability
    CHECK(!stopOngoing(true, 25u, 30u, true, true, true));         // == 30 %: sole attacker still keeps repeat/swing
    CHECK(stopOngoing(true, 25u, 29u, true, true, true));          // < 30 %: sole attacker's Auto Shot / Shoot / swing stops
    CHECK(stopOngoing(false, 25u, 29u, true, true, true));         // ... key off too
    CHECK(stopOngoing(true, 0u, 80u, true, false, true, true));    // Hakkar (key on): ongoing auto/repeat stops
    CHECK(!stopOngoing(true, 0u, 80u, false, false, false, false)); // Hakkar (key on): ongoing heal is not stopped
    CHECK(stopOngoing(false, 25u, 80u, false, false, false, false)); // Possess (key off): ongoing heal/buff stops
    CHECK(!stopOngoing(false, 0u, 80u, true, false, true, true));  // Hakkar (key off): unchanged
    CHECK(!CharmedAllyStopOngoingAttack(true, false, true, false, 25u, 20u, true, false, true, true)); // non-group
    CHECK(!CharmedAllyStopOngoingAttack(true, true, false, false, 25u, 20u, true, false, true, true)); // uncharmed
    CHECK(!CharmedAllyStopOngoingAttack(true, true, true, true, 25u, 20u, true, false, true, true));   // player charmer

    // A sole ranged attacker switching from a previous enemy to the possessed member cancels any mismatched repeat.
    CHECK(CharmedAllyShouldCancelMismatchedRepeat(true, true, false));
    CHECK(!CharmedAllyShouldCancelMismatchedRepeat(true, true, true));
    CHECK(!CharmedAllyShouldCancelMismatchedRepeat(true, false, false));
    CHECK(!CharmedAllyShouldCancelMismatchedRepeat(false, true, false));

    // Possess settling between 25 % and 29 %: pinned Anastari only releases strictly below 25 % on her 1 s check.
    // A hit landing at 28 % or 25 % pauses kCharmBreakSettlePauseMs first, then allows one controlled sole-attacker
    // auto-attack retry, re-pauses as soon as health drops, and stops permanently below 25 %.
    {
        CharmBreakRecoveryState state;
        CHECK(!CharmBreakRecoveryTick(state, true, 25u, 28u, 2800u, 1000u));
        CHECK(!CharmBreakRecoveryTick(state, true, 25u, 28u, 2800u, 1000u + kCharmBreakSettlePauseMs - 1u));
        bool const openAt28 = CharmBreakRecoveryTick(state, true, 25u, 28u, 2800u, 1000u + kCharmBreakSettlePauseMs);
        CHECK(openAt28);
        CHECK(CharmedAllyMayAttackWithBreak(true, true, false, true, true, 25u, 28u, openAt28));
        CHECK(!CharmedAllyMayAttackWithBreak(true, true, false, true, false, 25u, 28u, openAt28));
        CHECK(!CharmedAllyStopOngoingAttack(true, true, true, false, 25u, 28u, true, true, true, true, openAt28));
        CHECK(CharmedAllyStopOngoingAttack(true, true, true, false, 25u, 28u, true, true, false, true, openAt28));

        // Controlled hit lands and drops to 25 %: immediately closes and waits another settle pause.
        CHECK(!CharmBreakRecoveryTick(state, true, 25u, 25u, 2500u, 3200u));
        CHECK(!CharmBreakRecoveryTick(state, true, 25u, 25u, 2500u, 3200u + kCharmBreakSettlePauseMs - 1u));
        bool const openAt25 = CharmBreakRecoveryTick(state, true, 25u, 25u, 2500u, 3200u + kCharmBreakSettlePauseMs);
        CHECK(openAt25);
        CHECK(CharmedAllyMayAttackWithBreak(true, true, false, true, true, 25u, 25u, openAt25));

        // Next hit drops below 25 %: closed even with recoveryAllowed true, and state clears.
        CHECK(!CharmBreakRecoveryTick(state, true, 25u, 24u, 2400u, 5500u));
        CHECK(!state.active);
        CHECK(!CharmedAllyBreaksByDamage(true, true, false, 25u, 24u, true));
        CHECK(!CharmedAllyMayAttackWithBreak(true, true, false, true, true, 25u, 24u, true));
    }

    // Sole-attacker engagement gate and deterministic stall reassignment: an out-of-sight/incapable candidate is skipped
    // in favor of an engageable one, and a candidate that fails to land damage within kCharmBreakSoleStallMs hands off
    // deterministically to the next eligible candidate (without counting pause time against it).
    {
        auto farMelee = candidate(10, Melee);
        farMelee.canEngage = false;
        CharmedAllyAttackerCandidate group[] = {
            farMelee,
            candidate(20, Wand),
            candidate(30, Rogue),
        };
        CHECK(CharmedAllySoleAttackerIndex(group, std::size(group)) == 1);

        CharmBreakSoleTrackerState tracker;
        // Wand user (index 1) is picked first at t = 1000.
        CHECK(CharmedAllySelectSoleAttacker(tracker, true, true, 3500u, 1000u, group, std::size(group)) == 1);
        // Settle pause at t = 1000..6000 with attackAllowed = false does not reassign.
        CHECK(CharmedAllySelectSoleAttacker(tracker, true, false, 3500u, 6000u, group, std::size(group)) == 1);
        // Attack allowed again at t = 6000, still no damage at t = 9999 -> keeps index 1.
        CHECK(CharmedAllySelectSoleAttacker(tracker, true, true, 3500u, 9999u, group, std::size(group)) == 1);
        // Stall interval reached at t = 10000 -> reassigns deterministically to rogue (index 2).
        CHECK(CharmedAllySelectSoleAttacker(tracker, true, true, 3500u, 10000u, group, std::size(group)) == 2);
        // Rogue lands a hit at t = 11000 -> keeps rogue and resets stall clock.
        CHECK(CharmedAllySelectSoleAttacker(tracker, true, true, 3300u, 11000u, group, std::size(group)) == 2);
        CHECK(CharmedAllySelectSoleAttacker(tracker, true, true, 3300u, 14500u, group, std::size(group)) == 2);
        // Leaving sole band clears tracker state.
        CHECK(CharmedAllySelectSoleAttacker(tracker, false, false, 4500u, 15000u, group, std::size(group)) == -1);
        CHECK(!tracker.active);
    }

    // Multi-attacker damage margins and pending projectiles: 3 simultaneous dealers raise the sole-attacker band to
    // 70 % so 3 hits of 14 % cannot kill a member observed at 41 %; pending in-flight projectiles raise the stop margin
    // and hold recovery until they resolve or expire; recovery retries are consumed on commit before health drops.
    {
        CHECK(CharmedAllyStopBelowPct(25u, 0u, 3u) == 60u);
        CHECK(CharmedAllySoleAttackerBelowPct(25u, 3u, 0u) == 70u);
        CHECK(!CharmedAllyBreaksByDamage(true, true, false, 25u, 41u, false, 0u, 3u));
        CHECK(!CharmedAllyMayAttackWithBreak(true, true, false, true, false, 25u, 41u, false, 3u, 0u));
        CHECK(CharmedAllyMayAttackWithBreak(true, true, false, true, true, 25u, 41u, false, 3u, 0u));
        CHECK(CharmedAllyMayAttackWithBreak(true, true, false, true, false, 25u, 70u, false, 3u, 0u));
        CHECK(CharmedAllyNeedsSoleAttacker(true, true, false, 25u, 41u, true, false, 3u, 0u));
        CHECK(!CharmedAllyNeedsSoleAttacker(true, true, false, 25u, 70u, true, false, 3u, 0u));

        CharmBreakPendingHitsState pending;
        CharmBreakNotePendingHit(pending, 101u, 1u, 1000u);
        CHECK(CharmBreakPendingDamagePct(pending, true, 1000u) == 15u);
        CharmBreakNotePendingHit(pending, 102u, 1u, 1100u);
        std::uint32_t const twoPending = CharmBreakPendingDamagePct(pending, true, 1100u);
        CHECK(twoPending == 30u);
        CHECK(CharmedAllyStopBelowPct(25u, 15u, 1u) == 45u);
        CHECK(!CharmedAllyMayAttackWithBreak(true, true, false, true, true, 25u, 35u, false, 1u, 15u));
        CHECK(CharmedAllyStopOngoingAttack(true, true, true, false, 25u, 35u, true, true, true, true, false, 1u, 15u));
        CharmBreakResolvePendingHit(pending, 101u, 1u);
        CHECK(CharmBreakPendingDamagePct(pending, true, 1200u) == 15u);
        CHECK(CharmBreakPendingDamagePct(pending, true, 1100u + kCharmBreakPendingHitTtlMs) == 0u);

        CharmBreakRecoveryState rec;
        CHECK(!CharmBreakRecoveryTick(rec, true, 25u, 28u, 2800u, 1000u, 0u));
        CHECK(CharmBreakRecoveryTick(rec, true, 25u, 28u, 2800u, 1000u + kCharmBreakSettlePauseMs, 0u));
        // Pending damage still in flight prevents recovery even past the settle pause.
        CHECK(!CharmBreakRecoveryTick(rec, true, 25u, 28u, 2800u, 1000u + kCharmBreakSettlePauseMs, 15u));
        CHECK(!CharmBreakRecoveryTick(rec, true, 25u, 28u, 2800u, 1000u + kCharmBreakSettlePauseMs + 100u, 0u));
        CHECK(CharmBreakRecoveryTick(rec, true, 25u, 28u, 2800u, 1000u + 2u * kCharmBreakSettlePauseMs + 100u, 0u));
        // Committing one attack consumes the retry immediately without waiting for observed health to drop.
        CharmBreakRecoveryCommit(rec, 1000u + 2u * kCharmBreakSettlePauseMs + 150u);
        CHECK(!CharmBreakRecoveryTick(rec, true, 25u, 28u, 2800u, 1000u + 2u * kCharmBreakSettlePauseMs + 200u, 0u));
        CHECK(CharmBreakRecoveryTick(rec, true, 25u, 28u, 2800u, 1000u + 3u * kCharmBreakSettlePauseMs + 150u, 0u));
    }

    std::cout << "All charm-yield policy tests passed.\n";
    return 0;
}
