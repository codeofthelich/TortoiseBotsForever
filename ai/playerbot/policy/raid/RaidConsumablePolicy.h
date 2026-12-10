// Raid consumables for bots (issue #22 round 1): WHICH consumable a bot at raiding level keeps up, when the feature may run
// at all and who pays — the pure rules, with no core include (fully testable on the toolchain alone).
//
// The host (forever/src/host/TbRaidConsumables.cpp) reads forever/data/raid/consumables.csv through the generated
// TbConsumableData.gen.h, turns its rows into RowView and asks these functions: the mode (ModeFromInt), the map gate, the
// mode for one bot, the categories due (no aura of the category on the bot), the state gate of a free cast
// (FreeCastStateOk), the checked row a free cast may use (DueFreeCastRow), the role whose food row the open-world levelling
// path eats when the bot's own role has none (OpenWorldFoodRole) and the slots the table declares uncovered per
// role (NotCoveredCategories). Round 2's brain (strategy/generic/RaidConsumablesStrategy.cpp, its trigger and action) asks
// the host for the due categories and then uses the item in the bags (mode 1) or casts an indexed row's spell (mode 2). A
// weapon row's bag item is a temporary enchantment and is used ON the equipped main hand (BagUseTargetOf, WeaponRowFits),
// never cast at nothing; a refused use waits on one named cooldown (RefusedUseRetry) instead of repeating every trigger.
//
// Roles are the five `BotConsumableRole`s of the bot brain (ai/playerbot/strategy/actions/UseConsumableAction.h:18-25),
// minus the core: melee, ranged, caster, healer, tank, in the CSV's words. Categories are the exclusivity groups of the
// core's spell groups, never bypassed: a flask fills both elixir slots, so a held flask covers battle and guardian
// (FlaskCoversBothElixirs); and an elixir in either slot fills the slot a flask would wipe, so no flask is due while one
// is held. A free cast only ever takes a category that is due (DueFreeCastRow), so the two can never be applied over each
// other.
//
// The weapon rows carry the main-hand weapon family their enchantment goes on (`edged`, `blunt`, `any`): a sharpening stone
// on a blade, a weightstone on a blunt weapon, an oil on any weapon. The row only fits a main hand of that family
// (WeaponFits), and a held stone is one of the table's own temporary-enchant ids (WeaponEnchantHeld): a rogue poison or a
// shaman imbue is a temporary enchantment too, but not the stone the table keeps up.
//
// Nothing here buys, mails or creates anything: mode 1 only ever names an item already in the bot's bags, and mode 2 only
// names a checked row's spell for a triggered cast (the host does the cast; the core's stacking rules decide).
//
// Tests: forever/tools/test_raid_consumable_policy.cpp (OffDoesNothing, BattlegroundNever, DungeonNeedsKey,
// OwnedFreeNeedsOptIn, FlaskCoversBothElixirs, MinLevelRespected, WeaponDueWithoutEnchant, InvalidModeStaysOff,
// FreeCastUsesTheIndex, FreeCastStaysOffInCombat, FreeCastNeverWipesHeldFlaskOrElixir, WeaponFamilyFits, HeldWeaponEnchant,
// WeaponRowTargetsTheMainHand, BagRowPicksTheHeldRowAndRefusesAnUnfitWeapon, RefusedUseDoesNotLoop, OpenWorldFoodRole,
// NotCoveredPerRole, LevellingFoodHoldsWithoutTheBoost).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

// The equipped item a mode-1 weapon use goes on. Only the type is named here (a pointer), never included: this header
// stays core-free.
class Item;

namespace ai
{
namespace raidcons
{

// TortoiseBots.RaidConsumables: 0 off, 1 items (only what the bags already hold), 2 free (a triggered cast of the row's
// spell, no item). The values are the config key's own numbers.
enum class Mode : std::uint8_t
{
    Off = 0,
    Items = 1,
    Free = 2,
};

// The CSV's `role` column; a bot's role comes from its class and spec (the host maps it the way the brain's
// UseConsumableAction::GetBotRole does).
enum class Role : std::uint8_t
{
    Tank = 0,
    Melee = 1,
    Ranged = 2,
    Caster = 3,
    Healer = 4,
    Count = 5,
};

// The CSV's `category` column: the core's exclusivity groups. A category is satisfied by any of its rows' auras; `weapon`
// by the main hand's temporary enchantment (its rows carry no aura: `aura` is 0).
enum class Category : std::uint8_t
{
    Flask = 0,
    Battle = 1,
    Guardian = 2,
    Food = 3,
    Weapon = 4,
    Scroll = 5,
    Count = 6,
};

inline constexpr std::size_t kRoleCount = static_cast<std::size_t>(Role::Count);
inline constexpr std::size_t kCategoryCount = static_cast<std::size_t>(Category::Count);

// The CSV's `weapon` column: the main-hand weapon family a weapon row's enchantment goes on. Sharpening stones are for
// blades, weightstones for blunt weapons, oils for any weapon. The other categories leave the column empty (Any here,
// unused).
enum class WeaponFamily : std::uint8_t
{
    Edged = 0,
    Blunt = 1,
    Any = 2,
    Count = 3,
};

inline constexpr std::size_t kWeaponFamilyCount = static_cast<std::size_t>(WeaponFamily::Count);

// Mode 1: what the bag item of a category is used on. A weapon row's item is a temporary weapon enchantment, and the core
// needs the equipped weapon as the cast's item target — exactly the item target a player's client sends for such a use;
// cast with no target it is refused (SPELL_FAILED_ITEM_NOT_FOUND). Every other category is a use on the bot itself.
enum class BagUseTarget : std::uint8_t
{
    Self = 0,
    EquippedWeapon = 1,
};

inline BagUseTarget BagUseTargetOf(Category category)
{
    return category == Category::Weapon ? BagUseTarget::EquippedWeapon : BagUseTarget::Self;
}

inline char const* WeaponFamilyWord(WeaponFamily family)
{
    switch (family)
    {
        case WeaponFamily::Edged: return "edged";
        case WeaponFamily::Blunt: return "blunt";
        case WeaponFamily::Any:   return "any";
        case WeaponFamily::Count: break;
    }
    return "";
}

inline bool WeaponFamilyFromWord(std::string_view word, WeaponFamily& out)
{
    for (std::size_t i = 0; i < kWeaponFamilyCount; ++i)
        if (word == WeaponFamilyWord(static_cast<WeaponFamily>(i)))
        {
            out = static_cast<WeaponFamily>(i);
            return true;
        }
    return false;
}

// The core's ItemSubclassWeapon ids (ItemTemplate.h: ItemSubclassWeapon), spelled as numbers because this header includes no
// core file. A fist weapon counts as blunt: the classic weightstones cover it, the shaping stones do not.
inline constexpr std::uint32_t kEdgedWeaponMask =
    (1u << 0) | (1u << 1) |   // axe, two-handed axe
    (1u << 6) | (1u << 7) | (1u << 8) |   // polearm, sword, two-handed sword
    (1u << 15) | (1u << 17);  // dagger, spear
inline constexpr std::uint32_t kBluntWeaponMask =
    (1u << 4) | (1u << 5) |   // mace, two-handed mace
    (1u << 10) | (1u << 13);  // staff, fist weapon

// Whether a main-hand weapon of that core subclass can take the row's enchantment.
inline bool WeaponFits(WeaponFamily family, std::uint32_t subClass)
{
    if (family == WeaponFamily::Any)
        return subClass < 32;
    if (subClass >= 32)
        return false;
    std::uint32_t const bit = 1u << subClass;
    return family == WeaponFamily::Edged ? (kEdgedWeaponMask & bit) != 0 : (kBluntWeaponMask & bit) != 0;
}

// The main hand as the weapon rows need it: whether it carries a weapon, and the core's ItemSubclassWeapon id of it.
struct MainHand
{
    bool weapon = false;
    std::uint32_t subClass = 0;
};

// Whether a weapon row may go on this main hand: a weapon there, of the family the row names. Both modes test the same
// fact — mode 1 picks the bag item with it and hands the weapon as the use's target, mode 2 picks the cast row with it —
// so an unfit weapon is refused before anything is cast.
inline bool WeaponRowFits(WeaponFamily family, MainHand const& mainHand)
{
    return mainHand.weapon && WeaponFits(family, mainHand.subClass);
}

// One mode-1 answer as the host hands it to the brain: the bag item of a due category and the equipped item its use goes
// on (a weapon row: the main hand; every other category: nothing). `target` is the item target a player's client sends
// for a use on an equipped item.
struct BagUse
{
    std::uint32_t item = 0;
    Item* target = nullptr;
};

// Whether the main hand's temporary enchantment is one of the table's own weapon rows' (their spells' enchant ids, gathered
// by the host from the checked index). A rogue poison or a shaman imbue is a temporary enchantment too and never counts.
inline bool WeaponEnchantHeld(std::uint32_t mainHandEnchant, std::uint32_t const* tableEnchants, std::size_t count)
{
    if (mainHandEnchant == 0)
        return false;
    for (std::size_t i = 0; tableEnchants && i < count; ++i)
        if (tableEnchants[i] != 0 && tableEnchants[i] == mainHandEnchant)
            return true;
    return false;
}

// One row of the table, as the host hands it to the rules: a classic item and its on-use spell, the aura that spell puts on
// the bot (0 for a weapon row, whose effect is the temporary enchantment), the level the item needs and, for a weapon row,
// the main-hand family it goes on.
struct RowView
{
    Role role = Role::Melee;
    Category category = Category::Battle;
    std::uint32_t item = 0;
    std::uint32_t spell = 0;
    std::uint32_t aura = 0;
    std::uint8_t minLevel = 0;
    WeaponFamily weapon = WeaponFamily::Any;
};

// Mode 1's row: the first row of the bot's own role and the category asked for, at or below its level, whose item the bags
// hold (`held` answers the bag count), taken from the checked index. A weapon row must also fit the main hand
// (WeaponRowFits): an unfit weapon refuses it, so the use always has the weapon it needs as its target. nullptr when no
// row matches.
template <class HoldsItem>
inline RowView const* BagRow(Role role, Category category, std::uint32_t level, MainHand const& mainHand,
    RowView const* rows, std::size_t count, HoldsItem&& held)
{
    for (std::size_t i = 0; rows && i < count; ++i)
    {
        RowView const& row = rows[i];
        if (row.role != role || row.category != category || level < row.minLevel || !held(row.item))
            continue;
        if (category == Category::Weapon && !WeaponRowFits(row.weapon, mainHand))
            continue;
        return &row;
    }
    return nullptr;
}

// The words the CSV, the generated table and the read-outs share (lower-case, the CSV spelling).
inline char const* CategoryWord(Category category)
{
    switch (category)
    {
        case Category::Flask:    return "flask";
        case Category::Battle:   return "battle";
        case Category::Guardian: return "guardian";
        case Category::Food:     return "food";
        case Category::Weapon:   return "weapon";
        case Category::Scroll:   return "scroll";
        case Category::Count:    break;
    }
    return "";
}

inline char const* RoleWord(Role role)
{
    switch (role)
    {
        case Role::Tank:   return "tank";
        case Role::Melee:  return "melee";
        case Role::Ranged: return "ranged";
        case Role::Caster: return "caster";
        case Role::Healer: return "healer";
        case Role::Count:  break;
    }
    return "";
}

inline bool CategoryFromWord(std::string_view word, Category& out)
{
    for (std::size_t i = 0; i < kCategoryCount; ++i)
        if (word == CategoryWord(static_cast<Category>(i)))
        {
            out = static_cast<Category>(i);
            return true;
        }
    return false;
}

inline bool RoleFromWord(std::string_view word, Role& out)
{
    for (std::size_t i = 0; i < kRoleCount; ++i)
        if (word == RoleWord(static_cast<Role>(i)))
        {
            out = static_cast<Role>(i);
            return true;
        }
    return false;
}

// Where the feature may run: a raid map always, a dungeon only with TortoiseBots.RaidConsumables.Dungeons on, a
// battleground never (a bot must not spend a flask on a flag), and a plain world map never. `mode` Off refuses everything.
inline bool MapAllowed(Mode mode, bool raid, bool dungeon, bool bg, bool dungeonsKey)
{
    if (mode == Mode::Off)
        return false;
    if (bg)
        return false;
    if (raid)
        return true;
    return dungeon && dungeonsKey;
}

// Whether one category may run on this map (#1074). Every category keeps the raid/dungeon gate above; the FOOD category is
// also allowed in the open world when TortoiseBots.RaidConsumables.LevellingFood is on and the bot is below the server's
// maximum level. The open world is the core's own answer, `worldMap` (Map::IsWorldMap): a map that is not instanceable is
// not enough, because an arena is neither a raid, a dungeon nor a battleground there and a bot must not eat a buff in one.
// The food rows' own min_level still gates a bot that is too low.
inline bool CategoryMapAllowed(Mode mode, Category category, bool raid, bool dungeon, bool bg, bool dungeonsKey,
    bool levellingFood, bool belowMaxLevel, bool worldMap)
{
    if (mode == Mode::Off)
        return false;
    if (MapAllowed(mode, raid, dungeon, bg, dungeonsKey))
        return true;
    if (category != Category::Food)
        return false;
    return levellingFood && belowMaxLevel && worldMap && !raid && !dungeon && !bg;
}

// Who pays. A pool bot and a server-run free bot get the configured mode as it stands (mode 2 costs the owner nothing).
// A player's bot — an owned alt, a hire, anything with a master — gets mode 2 only with FreeForOwned on, else mode 1, so
// a server that leaves free mode on globally still makes a player's bags pay. `owned` means "bound to a real player".
inline Mode EffectiveMode(Mode mode, bool pool, bool owned, bool freeForOwned)
{
    if (mode == Mode::Off)
        return Mode::Off;
    if (pool || !owned)
        return mode;
    if (mode == Mode::Free && !freeForOwned)
        return Mode::Items;
    return mode;
}

// TortoiseBots.RaidConsumables as configured: 0, 1 and 2 are the only values. Anything else is a typo, and a typo must
// never enable the item-free casts: false with `mode` Off, so the host can log the value it refused.
inline bool ModeFromInt(std::int32_t value, Mode& mode)
{
    switch (value)
    {
        case 0: mode = Mode::Off;   return true;
        case 1: mode = Mode::Items; return true;
        case 2: mode = Mode::Free;  return true;
        default: break;
    }
    mode = Mode::Off;
    return false;
}

// A role/category pair the table deliberately has no consumable for (the CSV's not-covered section): the read-out names
// the slot instead of leaving it silently ready.
struct NotCovered
{
    Role role = Role::Tank;
    Category category = Category::Food;
};

// The categories due on one bot, in the table's own order (flask, battle, guardian, food, weapon, scroll), as Category
// values in a uint8 vector. A category is due when at least one of the bot's role's rows is at or below its level and no
// aura of that category is on the bot; `weapon` is due while `tableWeaponEnchant` is false (the main hand carries none of the
// table's own stone and oil enchantments: WeaponEnchantHeld). A held flask covers battle and guardian; a held battle or
// guardian elixir keeps the flask away (it would wipe the elixir for nothing). `heldAuras` is every aura of the table the
// bot carries (any role: a flask is a flask), so a caller scans its rows once.
inline std::vector<std::uint8_t> DueCategories(Role role, std::vector<std::uint32_t> const& heldAuras,
    bool tableWeaponEnchant, std::uint32_t level, RowView const* rows, std::size_t count)
{
    bool held[kCategoryCount] = {};
    bool eligible[kCategoryCount] = {};

    for (std::size_t i = 0; rows && i < count; ++i)
    {
        RowView const& row = rows[i];
        if (row.aura != 0)
            for (std::uint32_t aura : heldAuras)
                if (aura == row.aura)
                {
                    held[static_cast<std::size_t>(row.category)] = true;
                    break;
                }
        if (row.role == role && level >= row.minLevel)
            eligible[static_cast<std::size_t>(row.category)] = true;
    }
    if (tableWeaponEnchant)
        held[static_cast<std::size_t>(Category::Weapon)] = true;

    bool const flaskHeld = held[static_cast<std::size_t>(Category::Flask)];
    bool const elixirHeld = held[static_cast<std::size_t>(Category::Battle)] || held[static_cast<std::size_t>(Category::Guardian)];

    std::vector<std::uint8_t> due;
    for (std::size_t i = 0; i < kCategoryCount; ++i)
    {
        Category const category = static_cast<Category>(i);
        if (!eligible[i] || held[i])
            continue;
        if (flaskHeld && (category == Category::Battle || category == Category::Guardian))
            continue;
        if (elixirHeld && category == Category::Flask)
            continue;
        due.push_back(static_cast<std::uint8_t>(i));
    }
    return due;
}

// The categories the table declares uncovered for `role`, in the table's own order (flask, battle, guardian, food, weapon,
// scroll), as Category values in a uint8 vector. A declared slot is never due and never called ready: the read-out names it.
inline std::vector<std::uint8_t> NotCoveredCategories(Role role, NotCovered const* declared, std::size_t count)
{
    std::vector<std::uint8_t> uncovered;
    for (std::size_t i = 0; i < kCategoryCount; ++i)
        for (std::size_t j = 0; declared && j < count; ++j)
            if (declared[j].role == role && declared[j].category == static_cast<Category>(i))
            {
                uncovered.push_back(static_cast<std::uint8_t>(i));
                break;
            }
    return uncovered;
}

// The state gate of a free cast: free mode, a map the gate allows, a living bot out of combat. Pure so a caller removing
// the combat guard fails a test instead of casting a flask mid-fight.
inline bool FreeCastStateOk(Mode mode, bool mapAllowed, bool alive, bool inCombat)
{
    return mode == Mode::Free && mapAllowed && alive && !inCombat;
}

// How long a refused use waits before it is tried again (ms), and the name the brain's one cooldown per used thing is
// kept under: the trigger fires every three seconds, so a core refusal (a weapon the spell will not go on, a spell that
// will not start) would otherwise be attempted on every tick for as long as the category stays due. The key is the prefix
// plus the item id (mode 1) or the category word (mode 2).
inline constexpr std::uint32_t kRefusedUseRetryMs = 30000;
inline constexpr char const* kRefusedUseRetryKey = "raid consumable retry cd ";

// The +5% kill XP aura (kWellFedXpBoostAura) the core's Well Fed script adds with every Well Fed food while its own player
// condition holds. The open-world levelling food is due on that boost, never on a stat aura (#1074).
inline constexpr std::uint32_t kWellFedXpBoostAura = 1243969;

// The open-world levelling food is due while the core would grant its Well Fed XP boost and that boost is not on. On a core
// that has the food's item and spell but not the boost's script the boost never comes, so the food would be eaten again on
// every three-second trigger; worse, the "skip a food whose own buff is up" rule makes two foods alternate and drain both
// stacks. So one meal buys a 30 s wait, and when the boost has still not come the whole food category is held for 10
// minutes, logged once per bot (#1074 follow-up).
inline constexpr std::uint32_t kWellFedBoostWaitMs = 30000;
inline constexpr std::uint32_t kLevellingFoodHoldMs = 600000;

// One bot's levelling food watch: when the last meal was taken (0: none since the last boost), when the hold started (0: not
// holding) and whether the missing boost was already logged for this bot. `logged` is never cleared, so a core without the
// boost's script says so once per bot, not once per hold.
struct LevellingFoodWatch
{
    std::uint32_t mealMs = 0;
    std::uint32_t holdStartMs = 0;
    bool logged = false;
};

// Whether the open-world levelling food may be eaten now, updating the watch; `logNow` asks the caller to log the missing
// boost once. A boost that is on clears the watch and allows the food at once (the eaten food's own buff may still be up,
// the due rules then pick another). While a hold runs the food is refused for kLevellingFoodHoldMs; while a meal is under
// way it is refused until kWellFedBoostWaitMs has passed. Unsigned differences, so a getMSTime wrap reads correctly; a 0
// stamp means "none" and is never stored (the host passes at least 1).
inline bool LevellingFoodAllowed(LevellingFoodWatch& w, std::uint32_t nowMs, bool boostActive, bool& logNow)
{
    logNow = false;
    if (boostActive)
    {
        w.mealMs = 0;
        w.holdStartMs = 0;
        return true;
    }
    if (w.holdStartMs)
    {
        if (nowMs - w.holdStartMs < kLevellingFoodHoldMs)
            return false;
        w.holdStartMs = 0;
        w.mealMs = 0;
        return true;
    }
    if (w.mealMs)
    {
        if (nowMs - w.mealMs < kWellFedBoostWaitMs)
            return false;   // the meal is under way
        w.holdStartMs = nowMs ? nowMs : 1;
        w.mealMs = 0;
        logNow = !w.logged;
        w.logged = true;
        return false;
    }
    return true;
}

// Records that the bot ate a levelling meal now: the missing-boost wait starts here. 0 is never a valid stamp.
inline void NoteLevellingMeal(LevellingFoodWatch& w, std::uint32_t nowMs)
{
    w.mealMs = nowMs ? nowMs : 1;
}

// The named retry cooldown of one refused use: ready on the first attempt, then held until the wait has passed. Pure, so
// the action's gate is tested without a core.
struct RefusedUseRetry
{
    std::uint32_t readyAt = 0;

    bool Ready(std::uint32_t now) const { return readyAt == 0 || std::int32_t(readyAt - now) <= 0; }
    void Refused(std::uint32_t now) { readyAt = now + kRefusedUseRetryMs; }
};

// The row a free cast (mode 2) may use: the first row of the bot's own role and the category asked for, at or below its
// level, taken from the checked index only — never the generated table, whose dropped rows are not in it. A category that is
// not due is refused (DueCategories): a held flask keeps a battle elixir away and a held elixir keeps the flask away, so a
// free cast can never wipe the other slot. `forceDue` skips that test for the open-world levelling food, which is due on the
// core's XP boost rather than on a stat aura the bot already carries (#1074); the host checks the boost itself. A weapon row
// must also go on the main hand's weapon family (WeaponRowFits); with no weapon there, or none of the family, there is no
// row. nullptr when the index has no such row.
inline RowView const* DueFreeCastRow(Role role, Category category, std::uint32_t level,
    std::vector<std::uint32_t> const& heldAuras, bool tableWeaponEnchant, MainHand const& mainHand,
    RowView const* rows, std::size_t count, bool forceDue = false)
{
    bool due = forceDue;
    for (std::uint8_t id : DueCategories(role, heldAuras, tableWeaponEnchant, level, rows, count))
        if (id == static_cast<std::uint8_t>(category))
        {
            due = true;
            break;
        }
    if (!due)
        return nullptr;
    for (std::size_t i = 0; rows && i < count; ++i)
    {
        RowView const& row = rows[i];
        if (row.role != role || row.category != category || level < row.minLevel)
            continue;
        // A row's buff already on the bot is no use: eating it only refreshes that aura, and Forever's XP boost comes with a
        // fresh meal, so the open-world path must offer another food (#1074).
        if (row.aura != 0 && std::find(heldAuras.begin(), heldAuras.end(), row.aura) != heldAuras.end())
            continue;
        if (category == Category::Weapon && !WeaponRowFits(row.weapon, mainHand))
            continue;
        return &row;
    }
    return nullptr;
}

// The role whose FOOD row an open-world levelling bot eats (#1074): its own role whenever the table has a food row for it
// at or below its level, else the role of the best food row the table has there (the highest minLevel, table order on a
// tie). Only melee, ranged and caster carry food rows, and the Well Fed aura - stamina, spirit and, on Forever, the XP
// boost - is what this path is for, so a tank or healer bot eats the table's food instead of nothing. The raid/dungeon
// path passes false and keeps the bot's own role.
inline Role OpenWorldFoodRole(Role role, bool openWorldLevelling, std::uint32_t level,
    RowView const* rows, std::size_t count)
{
    if (!openWorldLevelling)
        return role;
    Role best = Role::Count;
    std::uint8_t bestLevel = 0;
    for (std::size_t i = 0; rows && i < count; ++i)
    {
        RowView const& row = rows[i];
        if (row.category != Category::Food || level < row.minLevel)
            continue;
        if (row.role == role)
            return role;
        if (best == Role::Count || row.minLevel > bestLevel)
        {
            best = row.role;
            bestLevel = row.minLevel;
        }
    }
    return best == Role::Count ? role : best;
}

} // namespace raidcons
} // namespace ai
