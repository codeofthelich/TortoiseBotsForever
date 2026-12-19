#include "../ai/playerbot/policy/combat/AutoCcPolicy.h"

#include <cstdint>
#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "FAIL line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai;
using namespace ai::autocc;

static PartyCcMember Other(bool alive, bool sameMap, bool kit, bool healer, std::uint32_t known, std::uint32_t denied = 0)
{
    PartyCcMember m;
    m.alive = alive;
    m.sameMap = sameMap;
    m.hasCcKit = kit;
    m.isHealer = healer;
    m.knownSpells = known;
    m.deniedMask = denied;
    return m;
}

static AutoCcCandidateFacts Base()
{
    AutoCcCandidateFacts f;
    f.inWorld = true;
    f.inGroup = true;
    f.liveEnemies = 2;
    f.victimIsGroupMember = true;
    return f;
}

int main()
{
    // Default strategy: real player's party, open world and 5-man dungeon.
    CHECK(AutoCcDefaultEnabled(true, true, false, false, false));
    CHECK(!AutoCcDefaultEnabled(false, true, false, false, false));   // no real player master
    CHECK(!AutoCcDefaultEnabled(true, false, false, false, false));   // not in a party
    CHECK(!AutoCcDefaultEnabled(true, true, true, false, false));     // raid map or raid group
    CHECK(AutoCcDefaultEnabled(true, true, false, true, false));      // #1296: dungeon run, player-led
    CHECK(AutoCcDefaultEnabled(false, true, false, true, false));     // #1296: dungeon run, bot crew
    CHECK(!AutoCcDefaultEnabled(false, true, true, true, false));     // a raid run keeps its free pick
    CHECK(!AutoCcDefaultEnabled(true, true, false, false, true));     // battleground

    // The shared default decision: default on adds, explicit on stays, explicit
    // off wins with the marker, and a default auto cc is removed in a raid or
    // without a real player master.
    CHECK(DecideAutoCcDefault(true, false, false) == AutoCcDefaultDecision::Add);      // default on
    CHECK(DecideAutoCcDefault(true, true, false) == AutoCcDefaultDecision::None);     // explicit on
    CHECK(DecideAutoCcDefault(true, false, true) == AutoCcDefaultDecision::None);     // explicit off
    CHECK(DecideAutoCcDefault(true, true, true) == AutoCcDefaultDecision::Remove);    // off marker wins
    CHECK(DecideAutoCcDefault(false, true, false) == AutoCcDefaultDecision::Remove);  // raid / default disabled
    CHECK(DecideAutoCcDefault(false, false, false) == AutoCcDefaultDecision::None);   // no master
    CHECK(NormalizeAutoCcStrategyEdit("+auto cc", false) == "-auto cc off,+auto cc");
    CHECK(NormalizeAutoCcStrategyEdit("-auto cc", true) == "-auto cc,+auto cc off");
    CHECK(NormalizeAutoCcStrategyEdit("+dps assist,-auto cc", true) == "+dps assist,-auto cc,+auto cc off");
    CHECK(NormalizeAutoCcStrategyEdit("-auto cc off,+auto cc", false) == "-auto cc off,+auto cc");
    CHECK(NormalizeAutoCcStrategyEdit("-auto cc,+auto cc off", true) == "-auto cc,+auto cc off");
    CHECK(NormalizeAutoCcStrategyEdit("~auto cc", true) == "-auto cc,+auto cc off");
    CHECK(NormalizeAutoCcStrategyEdit("~auto cc", false) == "-auto cc off,+auto cc");

    // Spell names and creature-type limits.
    CHECK(SpellFromName("polymorph") == Spell::Polymorph);
    CHECK(SpellFromName("shackle undead") == Spell::ShackleUndead);
    CHECK(SpellFromName("entangling roots") == Spell::EntanglingRoots);
    CHECK(SpellFromName("freezing trap") == Spell::FreezingTrap);
    CHECK(SpellFromName("scare beast") == Spell::ScareBeast);
    CHECK(SpellFromName("unknown") == Spell::None);
    CHECK(SpellFitsCreature(Spell::Polymorph, CreatureBeast));
    CHECK(SpellFitsCreature(Spell::Polymorph, CreatureHumanoid));
    CHECK(SpellFitsCreature(Spell::Polymorph, CreatureCritter));
    CHECK(!SpellFitsCreature(Spell::Polymorph, CreatureUndead));
    CHECK(!SpellFitsCreature(Spell::Polymorph, CreatureDemon));
    CHECK(!SpellFitsCreature(Spell::Polymorph, CreatureMechanical));
    CHECK(SpellFitsCreature(Spell::Hibernate, CreatureBeast));
    CHECK(SpellFitsCreature(Spell::Hibernate, CreatureDragonkin));
    CHECK(!SpellFitsCreature(Spell::Hibernate, CreatureHumanoid));
    CHECK(SpellFitsCreature(Spell::ShackleUndead, CreatureUndead));
    CHECK(!SpellFitsCreature(Spell::ShackleUndead, CreatureHumanoid));
    CHECK(SpellFitsCreature(Spell::Banish, CreatureDemon));
    CHECK(SpellFitsCreature(Spell::Banish, CreatureElemental));
    CHECK(!SpellFitsCreature(Spell::Banish, CreatureHumanoid));
    CHECK(SpellFitsCreature(Spell::EntanglingRoots, CreatureHumanoid));
    CHECK(SpellFitsCreature(Spell::EntanglingRoots, CreatureElemental));
    CHECK(SpellFitsCreature(Spell::FreezingTrap, CreatureBeast));
    CHECK(SpellFitsCreature(Spell::FreezingTrap, CreatureUndead));
    CHECK(SpellFitsCreature(Spell::Sap, CreatureHumanoid));
    CHECK(!SpellFitsCreature(Spell::Sap, CreatureBeast));
    CHECK(SpellFitsCreature(Spell::Repentance, CreatureBeast));

    // Automatic pick permissions: fear-like and pet charm stay on marks; sap needs out of combat.
    CHECK(SpellAllowedForAutoCc(Spell::Polymorph, true));
    CHECK(SpellAllowedForAutoCc(Spell::Hibernate, true));
    CHECK(SpellAllowedForAutoCc(Spell::ShackleUndead, true));
    CHECK(SpellAllowedForAutoCc(Spell::Banish, true));
    CHECK(SpellAllowedForAutoCc(Spell::EntanglingRoots, true));
    CHECK(SpellAllowedForAutoCc(Spell::FreezingTrap, true));
    CHECK(SpellAllowedForAutoCc(Spell::Repentance, true));
    CHECK(!SpellAllowedForAutoCc(Spell::Fear, true));
    CHECK(!SpellAllowedForAutoCc(Spell::ScareBeast, true));
    CHECK(!SpellAllowedForAutoCc(Spell::TurnUndead, true));
    CHECK(!SpellAllowedForAutoCc(Spell::Seduction, true));
    CHECK(SpellAllowedForAutoCc(Spell::Sap, false));
    CHECK(!SpellAllowedForAutoCc(Spell::Sap, true));

    // Class kits mapped by spell book.
    auto knowsAll = [](char const*) { return true; };
    auto knowsNone = [](char const*) { return false; };
    CHECK(KnownAutoCcSpells(ClassMage, knowsAll) == SpellBit(Spell::Polymorph));
    CHECK(KnownAutoCcSpells(ClassPriest, knowsAll) == SpellBit(Spell::ShackleUndead));
    CHECK(KnownAutoCcSpells(ClassDruid, knowsAll) ==
        (SpellBit(Spell::Hibernate) | SpellBit(Spell::EntanglingRoots)));
    CHECK(KnownAutoCcSpells(ClassWarlock, knowsAll) == SpellBit(Spell::Banish));
    CHECK(KnownAutoCcSpells(ClassHunter, knowsAll) == SpellBit(Spell::FreezingTrap));
    CHECK(KnownAutoCcSpells(ClassPaladin, knowsAll) == SpellBit(Spell::Repentance));
    CHECK(KnownAutoCcSpells(ClassRogue, knowsAll) == SpellBit(Spell::Sap));
    CHECK(KnownAutoCcSpells(ClassWarrior, knowsAll) == 0u);
    CHECK(KnownAutoCcSpells(ClassShaman, knowsAll) == 0u);
    CHECK(KnownAutoCcSpells(ClassMage, knowsNone) == 0u);

    std::uint32_t const mage = SpellBit(Spell::Polymorph);
    std::uint32_t const priest = SpellBit(Spell::ShackleUndead);
    std::uint32_t const rogue = SpellBit(Spell::Sap);
    CHECK(CanAutoCcCreature(mage, CreatureHumanoid, true));
    CHECK(!CanAutoCcCreature(mage, CreatureUndead, true));
    CHECK(CanAutoCcCreature(priest, CreatureUndead, true));
    CHECK(!CanAutoCcCreature(priest, CreatureHumanoid, true));
    CHECK(!CanAutoCcCreature(mage, CreatureHumanoid, true, CcPermissions::kSheep));
    CHECK(CanAutoCcCreature(rogue, CreatureHumanoid, false));
    CHECK(!CanAutoCcCreature(rogue, CreatureHumanoid, true));

    // A healer defers to a non-healer that can CC that creature; never to another healer.
    std::vector<PartyCcMember> others = { Other(true, true, true, false, mage) };
    CHECK(HealerDefersToOther(true, others, CreatureHumanoid, true));
    CHECK(HealerDefersToOther(true, others, CreatureBeast, true));
    CHECK(!HealerDefersToOther(true, others, CreatureUndead, true));
    {
        // A tank never takes the add off the healer: it is holding the pack.
        PartyCcMember tank;
        tank.alive = tank.sameMap = tank.hasCcKit = true;
        tank.isTank = true;
        tank.knownSpells = SpellBit(Spell::Repentance);
        CHECK(!HealerDefersToOther(true, { tank }, CreatureHumanoid, true));
    }
    CHECK(!HealerDefersToOther(false, others, CreatureHumanoid, true));
    std::vector<PartyCcMember> healerOnly = { Other(true, true, true, true, priest) };
    CHECK(!HealerDefersToOther(true, healerOnly, CreatureUndead, true));
    std::vector<PartyCcMember> deadMage = { Other(false, true, true, false, mage) };
    CHECK(!HealerDefersToOther(true, deadMage, CreatureHumanoid, true));
    std::vector<PartyCcMember> otherMap = { Other(true, false, true, false, mage) };
    CHECK(!HealerDefersToOther(true, otherMap, CreatureHumanoid, true));
    std::vector<PartyCcMember> noKit = { Other(true, true, false, false, mage) };
    CHECK(!HealerDefersToOther(true, noKit, CreatureHumanoid, true));
    std::vector<PartyCcMember> denied = { Other(true, true, true, false, mage, CcPermissions::kSheep) };
    CHECK(!HealerDefersToOther(true, denied, CreatureHumanoid, true));
    // Mark-only spells (fear, scare beast, turn undead, seduction) are never
    // cast automatically, so a member holding only those does not count.
    std::uint32_t const markOnly = SpellBit(Spell::Fear) | SpellBit(Spell::ScareBeast) |
        SpellBit(Spell::TurnUndead) | SpellBit(Spell::Seduction);
    std::vector<PartyCcMember> markOnlyMember = { Other(true, true, true, false, markOnly) };
    CHECK(!HealerDefersToOther(true, markOnlyMember, CreatureHumanoid, true));
    CHECK(!HealerDefersToOther(true, markOnlyMember, CreatureBeast, true));
    CHECK(!HealerDefersToOther(true, markOnlyMember, CreatureUndead, true));
    CHECK(!CanAutoCcCreature(markOnly, CreatureHumanoid, true));
    CHECK(!CanAutoCcCreature(markOnly, CreatureBeast, true));
    CHECK(!CanAutoCcCreature(markOnly, CreatureUndead, true));

    // Loose-add safety guards.
    // A damage dealer targeting or starting to hit the add does not block it
    // (only the tank's attack/targeting does): Base() has no tank flag and is
    // still a candidate.
    CHECK(IsAutoCcTarget(Base()));
    {
        AutoCcCandidateFacts f = Base();
        f.victimIsGroupMember = false;
        f.victimIsGroupPet = true;
        CHECK(IsAutoCcTarget(f));             // a pet of a non-tank member
    }
    {
        AutoCcCandidateFacts f = Base();
        f.victimIsGroupMember = false;
        CHECK(!IsAutoCcTarget(f));            // nobody in the group is hit
    }
    {
        AutoCcCandidateFacts f = Base();
        f.victimIsTank = true;
        CHECK(!IsAutoCcTarget(f));            // never the tank (or the tank's pet)
        f = Base();
        f.victimIsGroupPet = true;
        f.victimIsTank = true;
        CHECK(!IsAutoCcTarget(f));
    }
    {
        AutoCcCandidateFacts f = Base();
        f.inWorld = false;
        CHECK(!IsAutoCcTarget(f));
        f = Base();
        f.inGroup = false;
        CHECK(!IsAutoCcTarget(f));
    }
    {
        AutoCcCandidateFacts f = Base();
        f.liveEnemies = 1;
        CHECK(!IsAutoCcTarget(f));            // never the last enemy
    }
    {
        AutoCcCandidateFacts f = Base();
        f.tankAttackingOrTargeting = true;
        CHECK(!IsAutoCcTarget(f));            // the tank is attacking or targeting it
    }
    {
        AutoCcCandidateFacts f = Base();
        f.healthPct = AutoCcTargetHealthThresholdPct - 1.0f;
        CHECK(!IsAutoCcTarget(f));            // already hurt: the DPS are killing it
        f = Base();
        f.healthPct = AutoCcTargetHealthThresholdPct;
        CHECK(IsAutoCcTarget(f));             // at the threshold it is still a candidate
    }
    {
        AutoCcCandidateFacts f = Base();
        f.periodicDamage = true;
        CHECK(!IsAutoCcTarget(f));            // no DoT to break the hold
    }
    {
        AutoCcCandidateFacts f = Base();
        f.marked = true;
        CHECK(!IsAutoCcTarget(f));            // skull/raid marks and assigned marks win
    }
    {
        AutoCcCandidateFacts f = Base();
        f.alreadyCrowdControlled = true;
        CHECK(!IsAutoCcTarget(f));            // one CC per mob
    }
    {
        AutoCcCandidateFacts f = Base();
        f.botAlreadyCcing = true;
        CHECK(!IsAutoCcTarget(f));            // one mob per bot
    }
    {
        AutoCcCandidateFacts f = Base();
        f.healerDefers = true;
        CHECK(!IsAutoCcTarget(f));            // healer leaves it to a non-healer
    }

    // A CC spell is usable only on the creature types it can land on, and only
    // when its combat/ownership rules allow it. A mark picked for a spell that
    // rejects the creature must never reserve the mob away from DPS.
    CHECK(SpellUsableForAutoCcOnCreature(Spell::Hibernate, CreatureBeast, true));
    CHECK(SpellUsableForAutoCcOnCreature(Spell::Hibernate, CreatureDragonkin, true));
    CHECK(!SpellUsableForAutoCcOnCreature(Spell::Hibernate, CreatureHumanoid, true));
    CHECK(!SpellUsableForAutoCcOnCreature(Spell::Hibernate, CreatureUndead, false));
    CHECK(SpellUsableForAutoCcOnCreature(Spell::Polymorph, CreatureHumanoid, true));
    CHECK(SpellUsableForAutoCcOnCreature(Spell::Polymorph, CreatureBeast, true));
    CHECK(SpellUsableForAutoCcOnCreature(Spell::Polymorph, CreatureCritter, true));
    CHECK(!SpellUsableForAutoCcOnCreature(Spell::Polymorph, CreatureUndead, true));
    CHECK(SpellUsableForAutoCcOnCreature(Spell::ShackleUndead, CreatureUndead, true));
    CHECK(!SpellUsableForAutoCcOnCreature(Spell::ShackleUndead, CreatureHumanoid, true));
    CHECK(SpellUsableForAutoCcOnCreature(Spell::Banish, CreatureDemon, true));
    CHECK(SpellUsableForAutoCcOnCreature(Spell::Banish, CreatureElemental, true));
    CHECK(!SpellUsableForAutoCcOnCreature(Spell::Banish, CreatureBeast, true));
    CHECK(SpellUsableForAutoCcOnCreature(Spell::Sap, CreatureHumanoid, false));
    CHECK(!SpellUsableForAutoCcOnCreature(Spell::Sap, CreatureHumanoid, true));   // Sap is out of combat only
    CHECK(!SpellUsableForAutoCcOnCreature(Spell::Sap, CreatureBeast, false));
    CHECK(SpellFitsCreature(Spell::Fear, CreatureUndead) == false);
    CHECK(SpellFitsCreature(Spell::Fear, CreatureMechanical) == false);
    CHECK(SpellFitsCreature(Spell::Fear, CreatureHumanoid));
    CHECK(!SpellUsableForAutoCcOnCreature(Spell::Fear, CreatureHumanoid, true)); // fear stays mark-only
    CHECK(!SpellUsableForAutoCcOnCreature(Spell::None, CreatureBeast, true));
    CHECK(!SpellUsableForAutoCcOnCreature(Spell::Hibernate, CreatureBeast, true, SpellPermissionKind(Spell::Hibernate)));

    std::cout << "RESULT: PASS\n";
    return 0;
}
