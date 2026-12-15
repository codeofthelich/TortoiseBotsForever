#pragma once

// The core-free half of `.tb gearup`: the role, the role stat weights and the slot choice. The handler (host/TbGearup.cpp) reads the
// item facts from the core's templates and calls in here; tested standalone by forever/tools/test_gearup_pure.cpp.
//
// The item pool is the module's existing bot gear index (host/gear/TbGearGen.cpp, `gear::SlotCandidates`), and the class/level rules are
// the same `ai::CandidateFitsSlotPolicy` the gear passes use. This file adds only what a test kit needs: the role weights (stats, tank
// armour, weapon damage, a caster weapon's implicit power), the blue-before-green quality order and the item-level/item-id tie-breaks, so
// the same character, level and role always get the same piece.

#include "ai/playerbot/policy/gear/RogueWeaponPolicy.h"
#include "ai/playerbot/policy/item/GearSetPolicy.h"
#include "runtime/GearEffectiveLevelPolicy.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace TortoiseBots
{
namespace gearup
{

enum class Role : uint8_t
{
    None = 0,
    Tank,
    Healer,
    Melee,
    Caster,
    Ranged,   // a hunter's bow/gun kit: agility, ranged attack power, a ranged weapon
    Dps,      // only what the word `dps` parses to; ResolveRole turns it into the class's own damage role before any scoring
};

// The ItemModType ids the weights read (ItemTemplate.h). Numeric so this header needs no core include.
enum StatType : uint8_t
{
    StatAgility = 3,
    StatStrength = 4,
    StatIntellect = 5,
    StatSpirit = 6,
    StatStamina = 7,
    StatDefense = 12,
    StatDodge = 13,
    StatParry = 14,
    StatBlock = 15,
    StatHit = 31,    // Forever stores spell hit and spell crit as these generic ratings too (no item row holds 18/21), so the
    StatCrit = 32,   // caster and healer weights read 31/32 as their spell hit and crit
    StatExpertise = 37,
    StatAttackPower = 38,
    StatRangedAttackPower = 39,
    StatSpellHealing = 41,
    StatSpellDamage = 42,
    StatManaRegen = 43,
    StatArmorPenetration = 44,
    StatSpellPower = 45,
    StatBlockValue = 48,
    StatFireDamage = 85,    // the Classic school damage stats (ClassicItemStatPolicy.h 85-89)
    StatNatureDamage = 86,
    StatFrostDamage = 87,
    StatShadowDamage = 88,
    StatArcaneDamage = 89,
};

inline constexpr uint32_t kMaxItemStats = 10;   // MAX_ITEM_PROTO_STATS
inline constexpr uint8_t kQualityUncommon = 2;  // ITEM_QUALITY_UNCOMMON
inline constexpr uint8_t kQualityRare = 3;      // ITEM_QUALITY_RARE

inline char const* RoleName(Role role)
{
    switch (role)
    {
    case Role::Tank: return "tank";
    case Role::Healer: return "healer";
    case Role::Melee: return "melee";
    case Role::Caster: return "caster";
    case Role::Ranged: return "ranged";
    case Role::Dps: return "dps";
    default: return "none";
    }
}

inline std::string LowerWord(std::string_view text)
{
    std::string out(text);
    for (char& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// tank | healer | melee | caster | ranged | dps, with the words a test driver is likely to type as aliases. `dps` is the class's own damage
// role (a mage's is caster, a rogue's melee, a hunter's ranged): the word is class-blind, ResolveRole turns it into that role per character.
inline bool ParseRole(std::string_view word, Role& role)
{
    std::string const w = LowerWord(word);
    if (w == "tank" || w == "prot" || w == "protection")
        role = Role::Tank;
    else if (w == "healer" || w == "heal" || w == "healing" || w == "resto")
        role = Role::Healer;
    else if (w == "melee" || w == "physical")
        role = Role::Melee;
    else if (w == "caster" || w == "spell")
        role = Role::Caster;
    else if (w == "ranged")
        role = Role::Ranged;
    else if (w == "dps")
        role = Role::Dps;
    else
        return false;
    return true;
}

// The class's usual kit when the command names no role and the character has no talents to read.
inline Role DefaultRole(uint8_t playerClass)
{
    switch (playerClass)
    {
    case 5:  // Priest
    case 8:  // Mage
    case 9:  // Warlock
    case 11: // Druid
        return Role::Caster;
    case 3:  // Hunter
        return Role::Ranged;
    case 1:  // Warrior
    case 2:  // Paladin
    case 4:  // Rogue
    case 7:  // Shaman
        return Role::Melee;
    default:
        return Role::Melee;
    }
}

// The role of a talent tab (0..2) of the class: the tab the combat kit reads for the bot (AiFactory::GetKitSpecTab: the ordered spec, else the
// tab with the most points, with a forced tank/healer role folded in), or Role::None for -1 (no talents and no ordered spec). Tank builds that
// share a tab with a damage build (bear, shaman tank) are told apart by the forced role the caller reads first, not here.
inline Role RoleForTab(uint8_t playerClass, int tab)
{
    if (tab < 0 || tab > 2)
        return Role::None;
    switch (playerClass)
    {
    case 1: // Warrior: arms, fury, protection
        return tab == 2 ? Role::Tank : Role::Melee;
    case 2: // Paladin: holy, protection, retribution
        return tab == 0 ? Role::Healer : tab == 1 ? Role::Tank : Role::Melee;
    case 3: // Hunter
        return Role::Ranged;
    case 4: // Rogue
        return Role::Melee;
    case 5: // Priest: discipline, holy, shadow
        return tab == 2 ? Role::Caster : Role::Healer;
    case 7: // Shaman: elemental, enhancement, restoration
        return tab == 0 ? Role::Caster : tab == 1 ? Role::Melee : Role::Healer;
    case 8: // Mage
    case 9: // Warlock
        return Role::Caster;
    case 11: // Druid: balance, feral, restoration
        return tab == 0 ? Role::Caster : tab == 1 ? Role::Melee : Role::Healer;
    default:
        return Role::None;
    }
}

// The role order a gearup reads before the spec: an ordered tank, healer or dps role (`.bot role`, 1/2/4 as ChatHelper.h BOT_ROLE_*), or the
// druid bear kit (a feral druid the combat factory plays as a bear: no Cat Form yet, or an ordered tank). Nothing else makes a tank: a shield in
// the bags or the group's substitute-tank signal is not an order, and gearing on it would feed itself (the shield it keeps makes it a tank).
inline Role OrderedRoleFor(uint8_t wantedOrder, bool bearKit)
{
    switch (wantedOrder)
    {
    case 1: return Role::Tank;
    case 2: return Role::Healer;
    case 4: return Role::Dps;
    default: return bearKit ? Role::Tank : Role::None;
    }
}

// The role order gearup reads: the stored forced role first (a hired companion's role, and what the combat AI reads for IsTank/IsHeal), a
// single BOT_ROLE_* code (1, 2 or 4), else the `.tb` role order. `storedRole` is 0 for none and may hold more than one bit; only a single
// tank, healer or dps code is an order. A stored dps code does not outrank the bear kit: a level 10-19 feral played as a bear has no Cat
// Form, so the kit's tank role wins unless the player gave its own `.tb role dps` (an explicit order stays an order).
inline uint8_t GearupRoleCode(uint8_t storedRole, uint8_t orderedRole, bool bearKit)
{
    if (storedRole == 4 && bearKit)
        return orderedRole;
    return storedRole == 1 || storedRole == 2 || storedRole == 4 ? storedRole : orderedRole;
}

// The role a character is geared for. `asked` is what the command named (None for nothing): a tank or healer word stands as typed, `melee`
// and `caster` are explicit, `ranged` is a hunter's kit (and the old caster reading for every other class), and `dps` is the class's own
// damage role: the spec tab's when that is a damage role, else the class default. With no word the forced role (`forced`, tank or healer
// or Dps, or None) comes first, then the combat kit's spec tab (`specTab`, -1 for none), then the class default, so a priest with a holy tree is geared as a healer.
inline Role ResolveRole(uint8_t playerClass, Role asked, Role forced, int specTab)
{
    Role const fromTalents = RoleForTab(playerClass, specTab);
    auto const damageRole = [&]() {
        if (fromTalents == Role::Melee || fromTalents == Role::Caster || fromTalents == Role::Ranged)
            return fromTalents;
        return DefaultRole(playerClass);
    };
    switch (asked)
    {
    case Role::Dps:
        return damageRole();
    case Role::Ranged:
        return playerClass == 3 ? Role::Ranged : Role::Caster;
    case Role::None:
        if (forced == Role::Tank || forced == Role::Healer)
            return forced;
        if (forced == Role::Dps)   // a stored `.bot role dps` order reads like the word
            return damageRole();
        return fromTalents != Role::None ? fromTalents : DefaultRole(playerClass);
    default:
        return asked;
    }
}

// The canonical spec the PROFICIENCY rules are read under for this class and role (ai::CanonicalSpecName words). The spec decides which
// armour subclass the character may wear at its level and which weapons and off-hand (shield, frill, second one-hander) fit the role.
// `specTab` is the combat kit's talent tab (-1 for none); a rogue's tree picks its weapon set (Assassination and Subtlety need daggers,
// Combat does not).
inline std::string_view SpecForRole(uint8_t playerClass, Role role, int specTab = -1)
{
    switch (playerClass)
    {
    case 1: // Warrior
        return role == Role::Tank ? "prot" : "arms";
    case 2: // Paladin
        if (role == Role::Tank) return "prot";
        if (role == Role::Healer || role == Role::Caster) return "holy";
        return "retrib";
    case 3: // Hunter
        return "marks";
    case 4: // Rogue: Assassination, Combat, Subtlety
        return specTab == 0 ? "assas" : specTab == 2 ? "subtle" : "combat";
    case 5: // Priest
        if (role == Role::Healer) return "holy";
        if (role == Role::Caster) return "shadow";
        return "disc";
    case 7: // Shaman
        if (role == Role::Tank) return "shamantank";
        if (role == Role::Healer) return "resto";
        if (role == Role::Caster) return "elem";
        return "enhance";
    case 8: // Mage
        return "frost";
    case 9: // Warlock
        return "afflic";
    case 11: // Druid
        if (role == Role::Tank) return "feraltank";
        if (role == Role::Healer) return "resto";
        if (role == Role::Caster) return "balance";
        return "feraldps";
    default:
        return "";
    }
}

// The item facts the scorer reads: armour, weapon DPS, the core's implicit caster power and at most ten (ItemModType, value) pairs.
struct ItemFacts
{
    struct Stat
    {
        uint8_t type = 0;
        int32_t value = 0;
    };

    uint32_t armour = 0;
    uint32_t blockValue = 0;      // a shield's own block value (the core's classic block), not the ITEM_MOD_BLOCK_VALUE stat
    uint32_t weaponDps = 0;
    bool rangedWeapon = false;    // a bow, gun, crossbow, wand or thrown weapon
    // ItemTemplate::GetClassicCasterPower, the tooltip's implicit spell power or healing (and its third as spell damage).
    int32_t spellPower = 0;
    int32_t spellHealing = 0;
    int32_t spellDamage = 0;
    uint8_t statCount = 0;
    std::array<Stat, kMaxItemStats> stats{};

    void Add(uint8_t type, int32_t value)
    {
        if (statCount < kMaxItemStats)
            stats[statCount++] = { type, value };
    }
};

// Classes whose melee kit is agility-first: a rogue's and a feral druid's attack power and crit come from agility. Strength is the
// warrior's, paladin's and shaman's.
inline bool MeleePrefersAgility(uint8_t playerClass)
{
    return playerClass == 4 || playerClass == 11;
}

// Whether the spells a class (and spec tab, -1 = unknown) casts are of the school a +damage stat names (the ItemModType 85-89 ids). The
// spec's own school counts full; a school the class casts but the spec only as a side spell counts half (a mage's rotations keep a side
// school: ArcaneMageStrategy frostbolt and blizzard, FireMageStrategy frostbolt, FrostMageStrategy flamestrike); a school the class never
// casts is worth 0. Mage: arcane, fire, frost by tab; warlock: shadow and fire (every tree keeps Immolate up); priest: shadow; shaman:
// fire and nature; druid: nature and arcane. With no tab the class's schools all count; an unknown class (0) has none.
inline bool ClassCastsSchool(uint8_t playerClass, uint8_t type, int specTab = -1)
{
    switch (playerClass)
    {
    case 8: // Mage
        if (specTab == 0) return type == StatArcaneDamage;
        if (specTab == 1) return type == StatFireDamage;
        if (specTab == 2) return type == StatFrostDamage;
        return type == StatFireDamage || type == StatFrostDamage || type == StatArcaneDamage;
    case 9: // Warlock: every tree casts shadow bolts and Immolate
        return type == StatShadowDamage || type == StatFireDamage;
    case 5:  return type == StatShadowDamage;
    case 7:  return type == StatFireDamage || type == StatNatureDamage;
    case 11: return type == StatNatureDamage || type == StatArcaneDamage;
    default: return false;
    }
}

// One point of a stat is worth this under the role. A stat the role does not value scores 0. `playerClass` (0 = unknown) only tells a
// rogue's or feral druid's melee kit from a warrior's, and `specTab` which school a caster's damage stat counts for.
inline int32_t StatWeight(Role role, uint8_t type, uint8_t playerClass = 0, int specTab = -1)
{
    switch (role)
    {
    case Role::Tank:
        switch (type)
        {
        case StatStamina: return 10;
        case StatDefense: return 8;
        case StatDodge: return 6;
        case StatParry: return 6;
        case StatBlock: return 5;
        case StatBlockValue: return 3;
        case StatAgility: return 2;
        case StatStrength: return 2;
        case StatHit: return 2;
        case StatExpertise: return 1;
        default: return 0;
        }
    case Role::Healer:
        switch (type)
        {
        case StatIntellect: return 8;
        case StatSpirit: return 6;
        case StatSpellPower: return 6;
        case StatSpellHealing: return 6;
        case StatManaRegen: return 2;
        case StatCrit: return 2;   // the generic crit rating is the spell crit on a healer
        case StatStamina: return 1;
        default: return 0;
        }
    case Role::Melee:
    {
        bool const agile = MeleePrefersAgility(playerClass);
        switch (type)
        {
        case StatStrength: return agile ? 4 : 8;
        case StatAgility: return agile ? 8 : 6;
        case StatAttackPower: return 2;
        case StatHit: return 5;
        case StatCrit: return 5;
        case StatExpertise: return 3;
        case StatArmorPenetration: return 2;
        case StatStamina: return 1;
        default: return 0;
        }
    }
    case Role::Ranged:
        switch (type)
        {
        case StatAgility: return 8;
        case StatRangedAttackPower: return 3;
        case StatAttackPower: return 2;
        case StatHit: return 5;
        case StatCrit: return 5;
        case StatIntellect: return 1;
        case StatStamina: return 1;
        default: return 0;
        }
    case Role::Caster:
        switch (type)
        {
        case StatIntellect: return 8;
        case StatSpellPower: return 6;
        case StatSpellDamage: return 6;
        case StatFireDamage:
        case StatNatureDamage:
        case StatFrostDamage:
        case StatShadowDamage:
        case StatArcaneDamage:
            // The spec's own school is full weight, a school the class casts as a side spell half, a school it never casts 0.
            return ClassCastsSchool(playerClass, type, specTab) ? 4 : (ClassCastsSchool(playerClass, type, -1) ? 2 : 0);
        case StatHit: return 6;            // the generic hit and crit ratings are the spell ones on a caster
        case StatCrit: return 6;
        case StatSpirit: return 3;
        case StatManaRegen: return 2;
        case StatStamina: return 1;
        default: return 0;
        }
    default:
        return 0;
    }
}

// One point of weapon DPS is worth this under the role. Without the term a weapon whose template carries no stat pair (many
// random-stat and vendor greens) scores 0 whatever its damage, and the item-id tie-break then picks the lowest id. A hunter's damage is
// its ranged weapon's: a melee weapon is worth little to it.
inline int32_t DpsWeight(Role role, bool rangedWeapon = false)
{
    switch (role)
    {
    case Role::Melee: return 4;   // a melee's damage tier is its main upgrade
    case Role::Ranged: return rangedWeapon ? 5 : 1;
    case Role::Tank: return 2;    // threat, below the stamina and avoidance kit
    case Role::Healer: return 1;
    case Role::Caster: return 1;  // a wand or staff still hits
    default: return 0;
    }
}

// The armour subclass a class wears once it has its top tier (ITEM_SUBCLASS_ARMOR_*): a hunter and a shaman wear mail from level 40. 0 when
// the class has no tier above what it started in (the score then ignores the armour type).
inline uint8_t PreferredArmourSubClass(uint8_t playerClass, uint32_t level)
{
    if ((playerClass == 3 || playerClass == 7) && level >= 40)
        return 3;   // mail
    return 0;
}

// 1 for a piece of the class's preferred armour type (an armour item of that subclass), else 0. It is not a stat: it orders candidates
// of one quality (Preferred) and breaks a tie between equal scores (Replaces), so a weak mail piece never displaces better worn leather.
inline uint8_t ArmourRank(uint8_t itemClass, uint8_t subClass, uint8_t playerClass, uint32_t level)
{
    uint8_t const preferred = PreferredArmourSubClass(playerClass, level);
    return preferred && itemClass == 4 /* ITEM_CLASS_ARMOR */ && subClass == preferred ? 1 : 0;
}

inline int32_t ScoreItem(ItemFacts const& facts, Role role, uint8_t playerClass = 0, int specTab = -1)
{
    int32_t score = 0;
    for (uint8_t i = 0; i < facts.statCount && i < kMaxItemStats; ++i)
        score += facts.stats[i].value * StatWeight(role, facts.stats[i].type, playerClass, specTab);
    // Armour is the tank's own stat; a tenth of it keeps it beside the stat weights instead of drowning them.
    if (role == Role::Tank)
    {
        score += int32_t((facts.armour * 3) / 10);
        // A shield's own block value (the ITEM_MOD_BLOCK_VALUE stat line is only an enchant-style extra on it).
        score += int32_t(facts.blockValue) * StatWeight(role, StatBlockValue);
    }
    score += int32_t(facts.weaponDps) * DpsWeight(role, facts.rangedWeapon);
    // The core applies a flagged weapon's implicit caster power on equip; the role's spell weights read it like a stat line.
    score += facts.spellPower * StatWeight(role, StatSpellPower);
    score += facts.spellHealing * StatWeight(role, StatSpellHealing);
    score += facts.spellDamage * StatWeight(role, StatSpellDamage);
    return score;
}

// One candidate as the handler read it from the core's template and the gear index.
struct Candidate
{
    uint32_t itemId = 0;
    uint32_t requiredExpansion = 0;
    uint32_t randomBonusListTemplateId = 0;
    uint32_t allowableClass = 0xFFFFFFFFu;
    uint16_t itemLevel = 0;
    uint8_t requiredLevel = 0;
    uint8_t quality = 0;
    uint8_t inventoryType = 0;
    uint8_t itemClass = 0;
    uint8_t subClass = 0;
    uint8_t armourRank = 0;   // ArmourRank: 1 for the class's preferred armour type
    int32_t score = 0;
};

struct Context
{
    uint8_t playerClass = 0;
    Role role = Role::None;
    int specTab = -1;   // the combat kit's talent tab, -1 when the character has no spec
    uint32_t level = 0;
    uint8_t slot = 0;
    bool canDualWield = false;
    bool mainHandIsTwoHanded = false;
};

inline bool LevelAllows(Candidate const& candidate, uint32_t level)
{
    return TortoiseBots::GearEffectiveRequiredLevel(candidate.requiredLevel, candidate.itemLevel) <= level;
}

// The command draws only from blue and green: a rare is preferred, an uncommon is the fallback.
inline bool QualityAllowed(uint8_t quality)
{
    return quality == kQualityUncommon || quality == kQualityRare;
}

// The armour types a class can wear at all at its level, not only the top one its spec prefers. The gear passes read the spec's own type
// (a feral druid is given leather); the test kit also fills a slot from a lower type the class can still wear, so a level band in which
// the top type has no blue or green item at all (a low-level leather helm) still gets a piece instead of an empty slot.
inline bool ClassCanWearAnyArmorSubClass(uint8_t playerClass, std::string_view specName, uint32_t level, uint8_t slot, uint8_t subClass)
{
    if (slot == 14) // CLOAK
        return subClass == 1; // CLOTH
    if (slot == 1 || slot == 10 || slot == 11 || slot == 12 || slot == 13) // NECK / FINGER / TRINKET
        return subClass == 0; // MISC
    if (slot == 16 && subClass == 6) // SHIELD
        return playerClass == 1 || playerClass == 2 || playerClass == 7;
    if (slot == 16) // HOLDABLE (frill offhand), never for a tank-shield spec
        return !ai::IsTankShieldSpec(playerClass, specName) && subClass == 0;
    if (slot == 17) // RELIC
    {
        if (playerClass == 2) return subClass == 7;  // LIBRAM
        if (playerClass == 11) return subClass == 8; // IDOL
        if (playerClass == 7) return subClass == 9;  // TOTEM
        return false;
    }

    switch (playerClass)
    {
    case 1: // Warrior
    case 2: // Paladin
        return subClass == 1 || subClass == 2 || subClass == 3 || (level >= 40 && subClass == 4);
    case 3: // Hunter
        return subClass == 1 || subClass == 2 || (level >= 40 && subClass == 3);
    case 4: // Rogue
    case 11: // Druid
        return subClass == 1 || subClass == 2;
    case 5: // Priest
    case 8: // Mage
    case 9: // Warlock
        return subClass == 1;
    case 7: // Shaman
        return subClass == 1 || subClass == 2 || (level >= 40 && subClass == 3);
    default:
        return false;
    }
}

// The lower armour type a slot may fall back to: every same checks `ai::CandidateFitsSlotPolicy` makes before the subclass gate, then the
// wider worn-type rule above. Read only when the spec's own type has no candidate for the slot.
inline bool ArmorFallbackFits(Candidate const& candidate, Context const& context)
{
    if (candidate.itemClass != 4) // ITEM_CLASS_ARMOR
        return false;
    if (context.slot == 16 && context.mainHandIsTwoHanded)
        return false;
    if (!ai::IsClassicItemCandidate(candidate.itemId, candidate.requiredExpansion, candidate.quality, candidate.randomBonusListTemplateId))
        return false;
    if (candidate.quality > kQualityRare)
        return false;
    ai::GearLevelBracket const bracket = ai::LevelBracketForLevel(context.level);
    if (TortoiseBots::GearEffectiveRequiredLevel(candidate.requiredLevel, candidate.itemLevel) > bracket.maxRequiredLevel)
        return false;
    if (candidate.itemLevel < bracket.minItemLevel || candidate.itemLevel > bracket.maxItemLevel)
        return false;
    if (candidate.allowableClass != 0 && (candidate.allowableClass & (1u << (context.playerClass - 1))) == 0)
        return false;
    if (!ai::InventoryTypeFitsSlot(candidate.inventoryType, context.slot))
        return false;
    return ClassCanWearAnyArmorSubClass(context.playerClass, SpecForRole(context.playerClass, context.role, context.specTab),
        context.level, context.slot, candidate.subClass);
}

// Assassination and Subtlety need a dagger: Mutilate wants one in each hand, and Backstab/Ambush refuse any other main hand. The random
// gear pass reads the same per-spec rule (ai::RogueWeaponPolicy.h); combat keeps every one-hander its proficiency allows.
inline bool RogueWeaponFitsSpec(Candidate const& candidate, Context const& context, std::string_view specName)
{
    if (context.playerClass != 4 || candidate.itemClass != 2 /* ITEM_CLASS_WEAPON */ ||
        (context.slot != 15 && context.slot != 16) /* main hand / off hand */)
        return true;
    return !ai::RogueSpecWantsDaggers(specName) || candidate.subClass == 15 /* ITEM_SUBCLASS_WEAPON_DAGGER */;
}

// The class/level/role gate: the same policy the gear passes read (armour subclass, weapon subclass, shield, two-hand and off-hand rules).
// `armorFallback` widens only the armour subclass, for a slot the strict gate left without a candidate.
inline bool Eligible(Candidate const& candidate, Context const& context, bool armorFallback = false)
{
    if (!QualityAllowed(candidate.quality))
        return false;
    if (!LevelAllows(candidate, context.level))
        return false;

    ai::GearItemCandidate policy;
    policy.itemId = candidate.itemId;
    policy.requiredExpansion = candidate.requiredExpansion;
    policy.randomBonusListTemplateId = candidate.randomBonusListTemplateId;
    policy.allowableClass = candidate.allowableClass;
    policy.itemLevel = candidate.itemLevel;
    policy.requiredLevel = candidate.requiredLevel;
    policy.quality = candidate.quality;
    policy.inventoryType = candidate.inventoryType;
    policy.itemClass = candidate.itemClass;
    policy.subClass = candidate.subClass;
    policy.score = candidate.score;

    std::string_view const specName = SpecForRole(context.playerClass, context.role, context.specTab);
    if (!RogueWeaponFitsSpec(candidate, context, specName))
        return false;
    if (ai::CandidateFitsSlotPolicy(policy, context.playerClass, specName,
        context.level, context.slot, kQualityRare, context.canDualWield, context.mainHandIsTwoHanded))
        return true;
    return armorFallback && ArmorFallbackFits(candidate, context);
}

// The base order: blue before green, then the role score, then the higher item level, then the lower item id (deterministic). The armour
// type is not in it (see OrderCandidates), so this stays a strict weak order for std::sort.
inline bool Preferred(Candidate const& candidate, Candidate const& other)
{
    if (candidate.quality != other.quality)
        return candidate.quality > other.quality;
    if (candidate.score != other.score)
        return candidate.score > other.score;
    if (candidate.itemLevel != other.itemLevel)
        return candidate.itemLevel > other.itemLevel;
    return candidate.itemId < other.itemId;
}

// Two scores within five percent of each other: the band in which the preferred armour type decides. A positive score only; anything else
// is "within" only when equal.
inline bool WithinArmourBand(int32_t a, int32_t b)
{
    if (a <= 0 || b <= 0)
        return a == b;
    int64_t const high = a > b ? a : b;
    int64_t const low = a > b ? b : a;
    return low * 20 >= high * 19;
}

// Puts the candidates in the order the command attempts them: the base order (Preferred), except that within one quality a piece of the
// class's preferred armour type (armourRank 1) whose score is within five percent of that quality's best moves to the front. The armour type
// is a tie-break inside a small band, never a score of its own: a weak mail piece never goes before much better leather, and the next run
// (Replaces uses the same band) does not flip it back.
inline void OrderCandidates(std::vector<Candidate>& candidates)
{
    std::sort(candidates.begin(), candidates.end(), Preferred);
    for (size_t first = 0; first < candidates.size();)
    {
        size_t last = first;
        while (last < candidates.size() && candidates[last].quality == candidates[first].quality)
            ++last;
        Candidate const top = candidates[first];
        for (size_t i = first + 1; i < last; ++i)
        {
            if (candidates[i].armourRank > top.armourRank && WithinArmourBand(candidates[i].score, top.score))
            {
                std::rotate(candidates.begin() + first, candidates.begin() + i, candidates.begin() + i + 1);
                break;
            }
        }
        first = last;
    }
}

// Whether the equip swap moves the worn off hand into the bags: only a two-hander onto the main hand, and only when Titan Grip
// cannot keep the pair (the core mails the off hand when it finds no room). Numbers so this header needs no core include.
inline bool OffhandMovesForSwap(uint8_t slot, uint8_t inventoryType, bool titanGrip)
{
    return slot == 15 /* EQUIPMENT_SLOT_MAINHAND */ && inventoryType == 17 /* INVTYPE_2HWEAPON */ && !titanGrip;
}

// A slot's final piece is reserved for the rest of the run, equipped or kept: the paired slot must not grant a second copy of a
// piece already worn (a rerun of an unchanged character then makes no change).
inline void ReserveSlot(uint32_t itemId, std::vector<uint32_t>& picked)
{
    if (itemId && std::find(picked.begin(), picked.end(), itemId) == picked.end())
        picked.push_back(itemId);
}

// The other slot of a pair (two rings, two trinkets), or 255 for a single-slot position. Numbers so this header needs no core include.
inline uint8_t PairedSlot(uint8_t slot)
{
    switch (slot)
    {
    case 10: return 11; // FINGER1 <-> FINGER2
    case 11: return 10;
    case 12: return 13; // TRINKET1 <-> TRINKET2
    case 13: return 12;
    default: return 255;
    }
}

// Whether granting this candidate into the slot would duplicate the piece worn in its pair. A non-unique ring or trinket the core lets
// the character wear twice would otherwise be granted again and displace the piece already worn in the other slot.
inline bool DuplicatesPairedSlot(uint32_t candidateId, uint32_t wornHereId, uint32_t wornPairedId)
{
    return candidateId != 0 && candidateId == wornPairedId && candidateId != wornHereId;
}

// Whether a worn piece gives way: the same role score, then the higher item level. An equal piece stays, which is the "only empty or
// worse slots" rule (the id tie-break is for choosing between candidates, not for churning equal gear). Quality is deliberately not
// a gate: a high-level green is not swapped for a low-level blue. Within the five percent band of OrderCandidates the preferred armour type
// decides instead of the score (so a piece the command ordered first replaces the worn one, and the worn one does not replace it back).
inline bool Replaces(Candidate const& candidate, Candidate const& worn)
{
    if (candidate.armourRank != worn.armourRank && WithinArmourBand(candidate.score, worn.score))
        return candidate.armourRank > worn.armourRank;
    if (candidate.score != worn.score)
        return candidate.score > worn.score;
    return candidate.itemLevel > worn.itemLevel;
}

// The pieces a slot may still grant, in the order the handler walks them. With a worn piece only the candidates that beat it stay,
// whatever the mode: `replace` ranks the whole pool, so the worn piece (usually the best or second best) and every weaker piece are
// in the list, and granting one of those would equip a downgrade and destroy the better piece the swap displaced. An empty slot
// keeps the whole list.
inline std::vector<Candidate> GrantableAttempts(std::vector<Candidate> attempts, Candidate const* worn)
{
    if (worn)
        attempts.erase(std::remove_if(attempts.begin(), attempts.end(),
            [worn](Candidate const& candidate) { return !Replaces(candidate, *worn); }), attempts.end());
    return attempts;
}

// Whether granting a two-hander onto the main hand improves the worn weapon setup: it also takes the off hand, so without `replace`
// it must beat the worn main hand and the worn off hand together (no worn main hand scores 0). The two scores add because they are the
// same role value per slot.
inline bool TwoHandBeatsPair(int32_t candidateScore, int32_t wornMainScore, int32_t wornOffhandScore)
{
    return candidateScore > wornMainScore + wornOffhandScore;
}

// The best item id for the slot, or 0 when the pool holds nothing usable. A worn piece passed in restricts the pool to pieces that
// replace it (the same rule as Replaces), so a weaker rare cannot hide an uncommon that would improve the slot.
inline uint32_t ChooseBest(std::vector<Candidate> const& pool, Context const& context, Candidate const* worn = nullptr)
{
    std::vector<Candidate> usable;
    for (Candidate const& candidate : pool)
    {
        if (!Eligible(candidate, context))
            continue;
        if (worn && !Replaces(candidate, *worn))
            continue;
        usable.push_back(candidate);
    }
    if (usable.empty())
        return 0;
    OrderCandidates(usable);
    return usable.front().itemId;
}

// Whether the piece `.tb gearup <character> ... replace` swapped off the body is destroyed (it goes to the bags otherwise). The handler reads
// the facts from the core:
//   replaceAsked:   the command said `replace` (a plain upgrade keeps the piece it displaces, as before);
//   hostBot:        the target is a host bot (the test kit's TB-1 gate; another real player's character is refused before this);
//   senderIsTarget: the target is the sender's own character, a real player's, so it keeps its gear;
//   playerOwned:    an owner's alt, a hired companion or a claimed bot: a real player's bot keeps its gear, soulbound or not;
//   questItem:      a quest item, or an item an active quest requires (TbReplacePure.h IsQuestItem): never destroyed;
//   accountAllowed: the character's account is a pool account (TBPOOL<nnnn>) or a test account that TortoiseBots.Create.TestAccounts names
//                   (the `.tb create` rule, world::CreateAccountAllowed). `.tb login` takes a character from ANY account, so a real player's
//                   alt that a GM logs in is not a test or run bot and keeps its gear.
// Soulbound is not a fact here: a soulbound piece on a test bot is destroyed as well.
inline bool DestroysReplacedPiece(bool replaceAsked, bool hostBot, bool senderIsTarget, bool playerOwned, bool questItem, bool accountAllowed)
{
    return replaceAsked && hostBot && !senderIsTarget && !playerOwned && !questItem && accountAllowed;
}

} // namespace gearup
} // namespace TortoiseBots
