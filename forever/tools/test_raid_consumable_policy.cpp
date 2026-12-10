// Standalone test of the raid-consumable policy (ai/playerbot/policy/raid/RaidConsumablePolicy.h, issue #22 round 1):
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_raid_consumable_policy.cpp -o /tmp/test_raid_consumable_policy && /tmp/test_raid_consumable_policy
//
// The cases the host and the brain depend on: the mode switch (0, 1, 2 and nothing else), the map gate (raids, a dungeon
// only with its key, never a battleground), a player's bot gets free mode only with the opt-in, a held flask covers both
// elixir slots, a row below the bot's level is not applied, a weapon row is due exactly while the main hand carries no
// temporary enchant, a free cast is chosen from the checked index by the bot's own role and category, and the table's
// not-covered declarations answer per role.
#include "ai/playerbot/policy/raid/RaidConsumablePolicy.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace rc = ai::raidcons;

// BagUse names the core's Item through a forward declaration in the policy header: defining the same global type here
// proves the field points at it (a namespace-scoped Item would not accept this assignment).
class Item {};

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { ++g_checks; auto va = (a); auto vb = (b); if (!(va == vb)) { ++g_fail; std::printf("FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, (long long)va, (long long)vb); } } while (0)

namespace
{
// The aura and item ids are the pin's (the CSV is forever/data/raid/consumables.csv): the flask of the titans, the
// elixir of giants, the elixir of superior defense and the dumplings' Well Fed, one per category.
constexpr std::uint32_t kTitansAura = 17626;
constexpr std::uint32_t kElixirOfGiantsAura = 11405;
constexpr std::uint32_t kGreatArmorAura = 11348;
constexpr std::uint32_t kFoodAura = 1248422;

rc::RowView Row(rc::Role role, rc::Category category, std::uint32_t item, std::uint32_t spell, std::uint32_t aura,
    std::uint8_t level, rc::WeaponFamily weapon = rc::WeaponFamily::Any)
{
    rc::RowView row;
    row.role = role;
    row.category = category;
    row.item = item;
    row.spell = spell;
    row.aura = aura;
    row.minLevel = level;
    row.weapon = weapon;
    return row;
}

// The core's ItemSubclassWeapon ids the weapon cases use (ItemTemplate.h: sword 7, dagger 15, mace 4, staff 10, bow 2).
constexpr std::uint32_t kSword = 7;
constexpr std::uint32_t kMace = 4;
constexpr std::uint32_t kStaff = 10;
constexpr std::uint32_t kBow = 2;

// A main hand holding a weapon of that subclass, and an empty one.
rc::MainHand Hand(std::uint32_t subClass)
{
    rc::MainHand hand;
    hand.weapon = subClass != 0;
    hand.subClass = subClass;
    return hand;
}

// One tank's dinner as the table seeds it: a flask, a battle elixir, a guardian elixir, food and a weapon stone.
std::vector<rc::RowView> TankRows()
{
    return {
        Row(rc::Role::Tank, rc::Category::Flask, 13510, 17626, kTitansAura, 50),
        Row(rc::Role::Tank, rc::Category::Battle, 9206, 11405, kElixirOfGiantsAura, 48),
        Row(rc::Role::Tank, rc::Category::Guardian, 13445, 11348, kGreatArmorAura, 43),
        Row(rc::Role::Tank, rc::Category::Food, 20452, 1248401, kFoodAura, 45),
        Row(rc::Role::Tank, rc::Category::Weapon, 12404, 16138, 0, 35, rc::WeaponFamily::Edged),
    };
}

std::vector<std::uint8_t> Due(std::vector<std::uint32_t> const& heals, bool weaponEnchant, std::uint32_t level,
    std::vector<rc::RowView> const& rows, rc::Role role = rc::Role::Tank)
{
    return rc::DueCategories(role, heals, weaponEnchant, level, rows.data(), rows.size());
}

bool Has(std::vector<std::uint8_t> const& due, rc::Category category)
{
    for (std::uint8_t id : due)
        if (id == static_cast<std::uint8_t>(category))
            return true;
    return false;
}
} // namespace

int main()
{
    // OffDoesNothing: no map allows it and no bot gets a mode, whatever its kind.
    {
        CHECK(!rc::MapAllowed(rc::Mode::Off, true, true, false, true));
        CHECK_EQ(static_cast<int>(rc::EffectiveMode(rc::Mode::Off, true, true, true)), 0);
        CHECK_EQ(static_cast<int>(rc::EffectiveMode(rc::Mode::Off, false, false, false)), 0);
    }

    // BattlegroundNever: not even with the dungeon key on and a raid flag set by a custom map.
    {
        CHECK(!rc::MapAllowed(rc::Mode::Items, false, false, true, true));
        CHECK(!rc::MapAllowed(rc::Mode::Free, true, false, true, true));
        CHECK(!rc::MapAllowed(rc::Mode::Items, false, true, true, true));
    }

    // DungeonNeedsKey: dungeons only with the key, raids always (a plain world map never).
    {
        CHECK(!rc::MapAllowed(rc::Mode::Items, false, true, false, false));
        CHECK(rc::MapAllowed(rc::Mode::Items, false, true, false, true));
        CHECK(rc::MapAllowed(rc::Mode::Items, true, false, false, false));
        CHECK(rc::MapAllowed(rc::Mode::Free, true, true, false, true));
        CHECK(!rc::MapAllowed(rc::Mode::Free, false, false, false, true));
    }

    // OwnedFreeNeedsOptIn: a player's bot in free mode falls back to items unless FreeForOwned is on; a pool bot and a
    // server-run bot do not.
    {
        CHECK_EQ(static_cast<int>(rc::EffectiveMode(rc::Mode::Free, true, false, false)), 2);
        CHECK_EQ(static_cast<int>(rc::EffectiveMode(rc::Mode::Free, false, false, false)), 2);
        CHECK_EQ(static_cast<int>(rc::EffectiveMode(rc::Mode::Free, false, true, false)), 1);
        CHECK_EQ(static_cast<int>(rc::EffectiveMode(rc::Mode::Free, false, true, true)), 2);
        CHECK_EQ(static_cast<int>(rc::EffectiveMode(rc::Mode::Items, false, true, true)), 1);
        CHECK_EQ(static_cast<int>(rc::EffectiveMode(rc::Mode::Items, true, false, false)), 1);
    }

    // FlaskCoversBothElixirs: a held flask covers both elixir slots (and itself); the food and the weapon stay due. A held
    // elixir instead fills the
    // slot a flask would replace, so the flask is not due while a battle or guardian elixir is on the bot.
    {
        std::vector<rc::RowView> const rows = TankRows();
        std::vector<std::uint8_t> const flask = Due({ kTitansAura }, false, 60, rows);
        CHECK(!Has(flask, rc::Category::Flask));
        CHECK(!Has(flask, rc::Category::Battle));
        CHECK(!Has(flask, rc::Category::Guardian));
        CHECK(Has(flask, rc::Category::Food));
        CHECK(Has(flask, rc::Category::Weapon));

        std::vector<std::uint8_t> const battle = Due({ kElixirOfGiantsAura }, false, 60, rows);
        CHECK(!Has(battle, rc::Category::Battle));
        CHECK(!Has(battle, rc::Category::Flask));
        CHECK(Has(battle, rc::Category::Guardian));

        std::vector<std::uint8_t> const guardian = Due({ kGreatArmorAura }, false, 60, rows);
        CHECK(!Has(guardian, rc::Category::Guardian));
        CHECK(!Has(guardian, rc::Category::Flask));
        CHECK(Has(guardian, rc::Category::Battle));
    }

    // MinLevelRespected: a row above the bot's level is not due. At 42 the flask (50), the battle elixir (48) and the food (45) wait, the
    // guardian elixir (43) waits one more level, and the stone (35) is due.
    {
        std::vector<rc::RowView> const rows = TankRows();
        std::vector<std::uint8_t> const level42 = Due({}, false, 42, rows);
        CHECK(!Has(level42, rc::Category::Flask));
        CHECK(!Has(level42, rc::Category::Battle));
        CHECK(!Has(level42, rc::Category::Guardian));
        CHECK(!Has(level42, rc::Category::Food));
        CHECK(Has(level42, rc::Category::Weapon));

        std::vector<std::uint8_t> const level43 = Due({}, false, 43, rows);
        CHECK(Has(level43, rc::Category::Guardian));
        CHECK(!Has(level43, rc::Category::Food));

        // A prompt for every due category, in the table's own order (flask, battle, guardian, food, weapon, scroll).
        std::vector<std::uint8_t> const empty = Due({}, false, 60, rows);
        CHECK_EQ(empty.size(), std::size_t(5));
        CHECK_EQ(static_cast<int>(empty[0]), static_cast<int>(rc::Category::Flask));
        CHECK_EQ(static_cast<int>(empty[1]), static_cast<int>(rc::Category::Battle));
        CHECK_EQ(static_cast<int>(empty[2]), static_cast<int>(rc::Category::Guardian));
        CHECK_EQ(static_cast<int>(empty[3]), static_cast<int>(rc::Category::Food));
        CHECK_EQ(static_cast<int>(empty[4]), static_cast<int>(rc::Category::Weapon));
    }

    // WeaponDueWithoutEnchant: the weapon slot is held by the main hand's temporary enchantment alone (its rows carry no aura).
    {
        std::vector<rc::RowView> const rows = TankRows();
        std::vector<std::uint8_t> const without = Due({}, false, 60, rows);
        CHECK(Has(without, rc::Category::Weapon));
        std::vector<std::uint8_t> const with = Due({}, true, 60, rows);
        CHECK(!Has(with, rc::Category::Weapon));
        CHECK(Has(with, rc::Category::Flask));
    }

    // Another role's rows never answer for this one, and a role with no row has nothing due.
    {
        std::vector<rc::RowView> const rows = TankRows();
        std::vector<std::uint8_t> const healer = Due({}, false, 60, rows, rc::Role::Healer);
        CHECK_EQ(healer.size(), std::size_t(0));
        std::vector<std::uint8_t> const melee = Due({}, false, 60, rows, rc::Role::Melee);
        CHECK_EQ(melee.size(), std::size_t(0));
    }

    // The words the CSV and the read-outs share round-trip.
    {
        CHECK(std::string_view(rc::CategoryWord(rc::Category::Flask)) == "flask");
        CHECK(std::string_view(rc::CategoryWord(rc::Category::Weapon)) == "weapon");
        CHECK(std::string_view(rc::RoleWord(rc::Role::Ranged)) == "ranged");
        rc::Category category = rc::Category::Count;
        CHECK(rc::CategoryFromWord("guardian", category));
        CHECK_EQ(static_cast<int>(category), static_cast<int>(rc::Category::Guardian));
        CHECK(!rc::CategoryFromWord("potions", category));
        rc::Role role = rc::Role::Count;
        CHECK(rc::RoleFromWord("caster", role));
        CHECK_EQ(static_cast<int>(role), static_cast<int>(rc::Role::Caster));
        CHECK(!rc::RoleFromWord("healers", role));
    }

    // ModeFromInt: exactly 0, 1 and 2 are the documented values. Anything else is a typo and must not enable a mode: it
    // falls back to off (the host logs the configured value once), so `3` never turns on the item-free casts.
    {
        rc::Mode mode = rc::Mode::Free;
        CHECK(rc::ModeFromInt(0, mode));
        CHECK_EQ(static_cast<int>(mode), 0);
        CHECK(rc::ModeFromInt(1, mode));
        CHECK_EQ(static_cast<int>(mode), 1);
        CHECK(rc::ModeFromInt(2, mode));
        CHECK_EQ(static_cast<int>(mode), 2);
        CHECK(!rc::ModeFromInt(3, mode));
        CHECK_EQ(static_cast<int>(mode), 0);
        CHECK(!rc::ModeFromInt(7, mode));
        CHECK_EQ(static_cast<int>(mode), 0);
        CHECK(!rc::ModeFromInt(-1, mode));
        CHECK_EQ(static_cast<int>(mode), 0);
    }

    // FreeCastUsesTheIndex: a free cast uses one row of the checked index, the bot's own role and the category asked for, at
    // or below its level, and only while the category is due. A category the index has no row for answers nothing, so a row
    // the startup check dropped can never be cast.
    {
        std::vector<rc::RowView> const index = TankRows();
        std::vector<std::uint32_t> const none;
        rc::RowView const* row = rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Flask, 60, none, false,
            Hand(kSword), index.data(), index.size());
        CHECK(row != nullptr);
        CHECK_EQ(row ? row->item : 0, 13510u);
        CHECK_EQ(row ? row->spell : 0, 17626u);
        CHECK_EQ(row ? row->aura : 0, kTitansAura);
        // The bot's role decides: a healer never gets the tank's flask even when a flask is asked for.
        CHECK(rc::DueFreeCastRow(rc::Role::Healer, rc::Category::Flask, 60, none, false,
            Hand(kSword), index.data(), index.size()) == nullptr);
        // Level: the flask needs 50, the stone 35.
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Flask, 49, none, false,
            Hand(kSword), index.data(), index.size()) == nullptr);
        rc::RowView const* stone = rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Weapon, 35, none, false,
            Hand(kSword), index.data(), index.size());
        CHECK(stone != nullptr);
        CHECK_EQ(stone ? stone->item : 0, 12404u);
        // The weapon row is cast on the main hand, so it carries no aura.
        CHECK_EQ(stone ? stone->aura : 1, 0u);
        // An empty index (the table did not resolve on this server) answers nothing.
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Flask, 60, none, false,
            Hand(kSword), nullptr, 0) == nullptr);
    }

    // FreeCastNeverWipesHeldFlaskOrElixir: the category asked for must be due. A held flask keeps the battle and guardian
    // elixirs away (they would only be wiped by the flask's slots); a held elixir keeps the flask away.
    {
        std::vector<rc::RowView> const index = TankRows();
        std::vector<std::uint32_t> const none;
        std::vector<std::uint32_t> const flask = { kTitansAura };
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Battle, 60, flask, false,
            Hand(kSword), index.data(), index.size()) == nullptr);
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Guardian, 60, flask, false,
            Hand(kSword), index.data(), index.size()) == nullptr);
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Food, 60, flask, false,
            Hand(kSword), index.data(), index.size()) != nullptr);
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Weapon, 60, flask, false,
            Hand(kSword), index.data(), index.size()) != nullptr);

        std::vector<std::uint32_t> const battle = { kElixirOfGiantsAura };
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Flask, 60, battle, false,
            Hand(kSword), index.data(), index.size()) == nullptr);
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Battle, 60, battle, false,
            Hand(kSword), index.data(), index.size()) == nullptr);
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Guardian, 60, battle, false,
            Hand(kSword), index.data(), index.size()) != nullptr);

        std::vector<std::uint32_t> const guardian = { kGreatArmorAura };
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Flask, 60, guardian, false,
            Hand(kSword), index.data(), index.size()) == nullptr);
        // A category with no row at all is never due, whatever the caller asks for.
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Scroll, 60, none, false,
            Hand(kSword), index.data(), index.size()) == nullptr);
    }

    // FreeCastStaysOffInCombat: the state gate is free mode, an allowed map, a living bot and no combat. The host hands its
    // own facts; a guard dropped here fails this case.
    {
        CHECK(rc::FreeCastStateOk(rc::Mode::Free, true, true, false));
        CHECK(!rc::FreeCastStateOk(rc::Mode::Free, true, true, true));
        CHECK(!rc::FreeCastStateOk(rc::Mode::Free, true, false, false));
        CHECK(!rc::FreeCastStateOk(rc::Mode::Free, false, true, false));
        CHECK(!rc::FreeCastStateOk(rc::Mode::Items, true, true, false));
        CHECK(!rc::FreeCastStateOk(rc::Mode::Off, true, true, false));
    }

    // WeaponFamilyFits: a stone goes on a blade, a weightstone on a blunt weapon, an oil on any weapon; a bow takes none
    // (the table declares the ranged weapon slot uncovered instead).
    {
        CHECK(rc::WeaponFits(rc::WeaponFamily::Edged, kSword));
        CHECK(rc::WeaponFits(rc::WeaponFamily::Edged, 15));   // dagger
        CHECK(rc::WeaponFits(rc::WeaponFamily::Edged, 0));    // one-handed axe
        CHECK(rc::WeaponFits(rc::WeaponFamily::Edged, 6));    // polearm
        CHECK(!rc::WeaponFits(rc::WeaponFamily::Edged, kMace));
        CHECK(!rc::WeaponFits(rc::WeaponFamily::Edged, kStaff));
        CHECK(!rc::WeaponFits(rc::WeaponFamily::Edged, kBow));
        CHECK(rc::WeaponFits(rc::WeaponFamily::Blunt, kMace));
        CHECK(rc::WeaponFits(rc::WeaponFamily::Blunt, kStaff));
        CHECK(rc::WeaponFits(rc::WeaponFamily::Blunt, 13));   // fist weapon
        CHECK(!rc::WeaponFits(rc::WeaponFamily::Blunt, kSword));
        CHECK(rc::WeaponFits(rc::WeaponFamily::Any, kBow));
        CHECK(rc::WeaponFits(rc::WeaponFamily::Any, 19));     // wand
        CHECK(!rc::WeaponFits(rc::WeaponFamily::Any, 32));    // not a weapon subclass
        // The row only goes on the family the table names, and only with a weapon in the main hand.
        std::vector<rc::RowView> const index = TankRows();
        std::vector<std::uint32_t> const none;
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Weapon, 60, none, false,
            Hand(kMace), index.data(), index.size()) == nullptr);
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Weapon, 60, none, false,
            Hand(0), index.data(), index.size()) == nullptr);
        rc::RowView const* stone = rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Weapon, 60, none, false,
            Hand(kSword), index.data(), index.size());
        CHECK(stone != nullptr);
        CHECK_EQ(stone ? static_cast<int>(stone->weapon) : -1, static_cast<int>(rc::WeaponFamily::Edged));
        // A weapon row already on the main hand (the table's own enchant) is not cast again.
        CHECK(rc::DueFreeCastRow(rc::Role::Tank, rc::Category::Weapon, 60, none, true,
            Hand(kSword), index.data(), index.size()) == nullptr);
        rc::WeaponFamily family = rc::WeaponFamily::Count;
        CHECK(rc::WeaponFamilyFromWord("edged", family));
        CHECK_EQ(static_cast<int>(family), static_cast<int>(rc::WeaponFamily::Edged));
        CHECK(rc::WeaponFamilyFromWord("any", family));
        CHECK_EQ(static_cast<int>(family), static_cast<int>(rc::WeaponFamily::Any));
        CHECK(!rc::WeaponFamilyFromWord("sharp", family));
        CHECK(std::string_view(rc::WeaponFamilyWord(rc::WeaponFamily::Blunt)) == "blunt");
    }

    // WeaponRowTargetsTheMainHand: mode 1 uses a weapon row's bag item on the equipped main hand, the item target a
    // player's client sends, and only when that weapon is of the family the row names. Every other category is a use on
    // the bot itself.
    {
        rc::BagUse use;
        Item weapon;
        use.target = &weapon;
        CHECK(use.item == 0 && use.target == &weapon);
        CHECK_EQ(static_cast<int>(rc::BagUseTargetOf(rc::Category::Weapon)), static_cast<int>(rc::BagUseTarget::EquippedWeapon));
        CHECK_EQ(static_cast<int>(rc::BagUseTargetOf(rc::Category::Flask)), static_cast<int>(rc::BagUseTarget::Self));
        CHECK_EQ(static_cast<int>(rc::BagUseTargetOf(rc::Category::Battle)), static_cast<int>(rc::BagUseTarget::Self));
        CHECK_EQ(static_cast<int>(rc::BagUseTargetOf(rc::Category::Guardian)), static_cast<int>(rc::BagUseTarget::Self));
        CHECK_EQ(static_cast<int>(rc::BagUseTargetOf(rc::Category::Food)), static_cast<int>(rc::BagUseTarget::Self));
        CHECK_EQ(static_cast<int>(rc::BagUseTargetOf(rc::Category::Scroll)), static_cast<int>(rc::BagUseTarget::Self));

        // The stone row's own family decides whether it may go on this weapon: a sword takes the edged stone, a mace
        // refuses it, and an empty main hand refuses it too.
        CHECK(rc::WeaponRowFits(rc::WeaponFamily::Edged, Hand(kSword)));
        CHECK(rc::WeaponRowFits(rc::WeaponFamily::Edged, Hand(15)));   // dagger
        CHECK(!rc::WeaponRowFits(rc::WeaponFamily::Edged, Hand(kMace)));
        CHECK(!rc::WeaponRowFits(rc::WeaponFamily::Edged, Hand(kStaff)));
        CHECK(!rc::WeaponRowFits(rc::WeaponFamily::Edged, Hand(0)));
        CHECK(rc::WeaponRowFits(rc::WeaponFamily::Blunt, Hand(kMace)));
        CHECK(!rc::WeaponRowFits(rc::WeaponFamily::Blunt, Hand(kSword)));
        CHECK(rc::WeaponRowFits(rc::WeaponFamily::Any, Hand(kMace)));
    }

    // BagRowPicksTheHeldRowAndRefusesAnUnfitWeapon: mode 1's row is the first of the bot's role and category whose item the
    // bags hold, at or below its level; a weapon row needs the main hand's family, so a stone on a mace (or on nothing) is
    // refused rather than used with no weapon target. A non-weapon category ignores the main hand.
    {
        std::vector<rc::RowView> const rows = TankRows();
        auto noneHeld = [](std::uint32_t) { return false; };
        auto stoneHeld = [](std::uint32_t item) { return item == 12404u; };   // Dense Sharpening Stone, the tank row
        CHECK(rc::BagRow(rc::Role::Tank, rc::Category::Weapon, 60, Hand(kSword), rows.data(), rows.size(), stoneHeld) != nullptr);
        CHECK(rc::BagRow(rc::Role::Tank, rc::Category::Weapon, 60, Hand(kMace), rows.data(), rows.size(), stoneHeld) == nullptr);
        CHECK(rc::BagRow(rc::Role::Tank, rc::Category::Weapon, 60, Hand(0), rows.data(), rows.size(), stoneHeld) == nullptr);
        CHECK(rc::BagRow(rc::Role::Tank, rc::Category::Weapon, 60, Hand(kSword), rows.data(), rows.size(), noneHeld) == nullptr);
        CHECK(rc::BagRow(rc::Role::Tank, rc::Category::Weapon, 34, Hand(kSword), rows.data(), rows.size(), stoneHeld) == nullptr);
        CHECK(rc::BagRow(rc::Role::Tank, rc::Category::Weapon, 60, Hand(kSword), nullptr, 0, stoneHeld) == nullptr);
        CHECK(rc::BagRow(rc::Role::Melee, rc::Category::Weapon, 60, Hand(kSword), rows.data(), rows.size(), stoneHeld) == nullptr);

        auto flaskHeld = [](std::uint32_t item) { return item == 13510u; };
        rc::RowView const* const flask = rc::BagRow(rc::Role::Tank, rc::Category::Flask, 60, Hand(0), rows.data(), rows.size(), flaskHeld);
        CHECK(flask != nullptr);
        CHECK_EQ(flask ? flask->item : 0, 13510u);
        // The first held row wins inside one role and category (the table's row order is the mode-1 priority).
        std::vector<rc::RowView> const meleeRows = {
            Row(rc::Role::Melee, rc::Category::Weapon, 18262, 22756, 0, 50, rc::WeaponFamily::Edged),
            Row(rc::Role::Melee, rc::Category::Weapon, 12404, 16138, 0, 35, rc::WeaponFamily::Edged),
        };
        auto bothHeld = [](std::uint32_t item) { return item == 18262u || item == 12404u; };
        rc::RowView const* const first = rc::BagRow(rc::Role::Melee, rc::Category::Weapon, 60, Hand(kSword), meleeRows.data(), meleeRows.size(), bothHeld);
        CHECK(first != nullptr);
        CHECK_EQ(first ? first->item : 0, 18262u);
    }

    // RefusedUseDoesNotLoop: a refused use is held on one named cooldown instead of being retried on every three-second
    // trigger. The first attempt is ready, a refusal blocks the wait, and the wait's end frees it again.
    {
        CHECK(std::string_view(rc::kRefusedUseRetryKey) == "raid consumable retry cd ");
        CHECK(rc::kRefusedUseRetryMs >= 3000u);
        rc::RefusedUseRetry retry;
        CHECK(retry.Ready(1000u));
        retry.Refused(1000u);
        CHECK(!retry.Ready(1001u));
        CHECK(!retry.Ready(1000u + rc::kRefusedUseRetryMs - 1u));
        CHECK(retry.Ready(1000u + rc::kRefusedUseRetryMs));
        CHECK(retry.Ready(1000u + rc::kRefusedUseRetryMs + 5000u));
    }

    // HeldWeaponEnchant: only the table's own enchant ids count. A rogue poison or a shaman imbue is a temporary enchantment
    // too, but not the sharpening stone or the oil.
    {
        std::uint32_t const table[] = { 2647u, 2648u };
        CHECK(rc::WeaponEnchantHeld(2647u, table, 2));
        CHECK(rc::WeaponEnchantHeld(2648u, table, 2));
        CHECK(!rc::WeaponEnchantHeld(2649u, table, 2));   // a poison or an imbue
        CHECK(!rc::WeaponEnchantHeld(0u, table, 2));
        CHECK(!rc::WeaponEnchantHeld(2647u, nullptr, 0));
        CHECK(!rc::WeaponEnchantHeld(2647u, table, 0));
        // A row whose spell leaves no enchant id never matches.
        std::uint32_t const zero[] = { 0u };
        CHECK(!rc::WeaponEnchantHeld(2647u, zero, 1));
    }

    // NotCoveredCategories: the declarations of the bot's role, in the table's order, whatever order the file lists them
    // in; another role's declarations never answer.
    {
        rc::NotCovered const declared[] = {
            { rc::Role::Tank, rc::Category::Weapon },
            { rc::Role::Ranged, rc::Category::Food },
            { rc::Role::Tank, rc::Category::Food },
        };
        std::vector<std::uint8_t> const tank = rc::NotCoveredCategories(rc::Role::Tank, declared, 3);
        CHECK_EQ(tank.size(), std::size_t(2));
        CHECK_EQ(static_cast<int>(tank[0]), static_cast<int>(rc::Category::Food));
        CHECK_EQ(static_cast<int>(tank[1]), static_cast<int>(rc::Category::Weapon));
        std::vector<std::uint8_t> const healer = rc::NotCoveredCategories(rc::Role::Healer, declared, 3);
        CHECK_EQ(healer.size(), std::size_t(0));
        CHECK_EQ(rc::NotCoveredCategories(rc::Role::Tank, nullptr, 0).size(), std::size_t(0));
    }

    // LevellingFood (#1074): the open world also allows the FOOD category, and only for a bot below the server's maximum
    // level with TortoiseBots.RaidConsumables.LevellingFood on, on a world map. Every other category keeps today's
    // raid/dungeon gate, a battleground or an arena never allows anything, and mode Off allows nothing anywhere.
    {
        // Open world, levelling food on, below the cap: only food. (The last argument is the core's world-map answer.)
        CHECK(rc::CategoryMapAllowed(rc::Mode::Free, rc::Category::Food, false, false, false, false, true, true, true));
        // At the cap, or with the key off: not due.
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Free, rc::Category::Food, false, false, false, false, true, false, true));
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Free, rc::Category::Food, false, false, false, false, false, true, true));
        // An arena is none of raid, dungeon or battleground in the core's map types, and it is not a world map either:
        // without the world-map answer the food would run in an arena.
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Free, rc::Category::Food, false, false, false, false, true, true, false));
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Free, rc::Category::Food, false, false, true, true, true, true, false));
        // Every other category keeps the raid/dungeon gate: never due in the open world.
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Free, rc::Category::Flask, false, false, false, false, true, true, true));
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Free, rc::Category::Battle, false, false, false, false, true, true, true));
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Free, rc::Category::Guardian, false, false, false, false, true, true, true));
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Free, rc::Category::Weapon, false, false, false, false, true, true, true));
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Items, rc::Category::Scroll, false, false, false, false, true, true, true));
        // Mode Off allows nothing, even the open-world food.
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Off, rc::Category::Food, false, false, false, false, true, true, true));
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Off, rc::Category::Food, true, false, false, false, true, true, false));
        // The raid/dungeon gate is unchanged for every category.
        CHECK(rc::CategoryMapAllowed(rc::Mode::Items, rc::Category::Food, true, false, false, false, false, false, false));
        CHECK(rc::CategoryMapAllowed(rc::Mode::Items, rc::Category::Battle, true, false, false, false, false, false, false));
        CHECK(rc::CategoryMapAllowed(rc::Mode::Items, rc::Category::Food, false, true, false, true, false, false, false));
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Items, rc::Category::Food, false, true, false, false, false, false, false));
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Free, rc::Category::Food, false, false, true, true, true, true, false));
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Free, rc::Category::Food, true, false, true, true, true, true, false));

        // The food row of the table reaches the due list at its own level (the dumplings need 45), and it is the only
        // category the open-world gate keeps for a levelling bot.
        std::vector<rc::RowView> const index = TankRows();
        std::vector<std::uint8_t> const openWorld = Due({}, false, 50, index);
        CHECK(Has(openWorld, rc::Category::Food));
        CHECK(rc::CategoryMapAllowed(rc::Mode::Items, rc::Category::Food, false, false, false, false, true, true, true));
        CHECK(!rc::CategoryMapAllowed(rc::Mode::Items, rc::Category::Battle, false, false, false, false, true, true, true));
    }

    // The open-world food serves every class (#1074): the table has food rows only for melee, ranged and caster, so a tank
    // or healer bot eats the best row it is old enough for instead of nothing. The raid/dungeon path keeps its own role.
    {
        std::vector<rc::RowView> const index = {
            Row(rc::Role::Melee, rc::Category::Food, 20452, 1248401, kFoodAura, 45),
            Row(rc::Role::Ranged, rc::Category::Food, 18254, 1248396, 1248421, 35),
            Row(rc::Role::Caster, rc::Category::Food, 13931, 1249513, 1249520, 35),
        };
        // A role with its own row keeps it.
        CHECK(rc::OpenWorldFoodRole(rc::Role::Melee, true, 50, index.data(), index.size()) == rc::Role::Melee);
        CHECK(rc::OpenWorldFoodRole(rc::Role::Ranged, true, 35, index.data(), index.size()) == rc::Role::Ranged);
        CHECK(rc::OpenWorldFoodRole(rc::Role::Caster, true, 60, index.data(), index.size()) == rc::Role::Caster);
        // A tank or healer takes the best food row at its level: the level-45 row from 45, the level-35 one below it.
        CHECK(rc::OpenWorldFoodRole(rc::Role::Tank, true, 50, index.data(), index.size()) == rc::Role::Melee);
        CHECK(rc::OpenWorldFoodRole(rc::Role::Healer, true, 45, index.data(), index.size()) == rc::Role::Melee);
        CHECK(rc::OpenWorldFoodRole(rc::Role::Tank, true, 44, index.data(), index.size()) == rc::Role::Ranged);
        CHECK(rc::OpenWorldFoodRole(rc::Role::Healer, true, 36, index.data(), index.size()) == rc::Role::Ranged);
        // Below every food row's level there is nothing to eat, and the role stays its own.
        CHECK(rc::OpenWorldFoodRole(rc::Role::Tank, true, 30, index.data(), index.size()) == rc::Role::Tank);
        // The raid/dungeon path never substitutes.
        CHECK(rc::OpenWorldFoodRole(rc::Role::Tank, false, 50, index.data(), index.size()) == rc::Role::Tank);
        CHECK(rc::OpenWorldFoodRole(rc::Role::Healer, false, 50, index.data(), index.size()) == rc::Role::Healer);
        // The substituted role makes the food row due and pickable for a tank at its own level.
        std::vector<std::uint8_t> const tankDue = Due({}, false, 46, index, rc::Role::Melee);
        CHECK(Has(tankDue, rc::Category::Food));
    }

    // The outdoor levelling food is due on the core's XP boost, not on a stat aura the bot already carries (#1074): the
    // host forces the due answer, and the row still comes from the index at the bot's level.
    {
        std::vector<rc::RowView> const index = { Row(rc::Role::Melee, rc::Category::Food, 20452, 1248401, kFoodAura, 45) };
        rc::MainHand const noWeapon;
        CHECK(rc::DueFreeCastRow(rc::Role::Melee, rc::Category::Food, 50, { kFoodAura }, false, noWeapon,
            index.data(), index.size()) == nullptr);
        // The same buff on the bot would only be refreshed, which never carries the XP boost: no row, forced or not.
        CHECK(rc::DueFreeCastRow(rc::Role::Melee, rc::Category::Food, 50, { kFoodAura }, false,
            noWeapon, index.data(), index.size(), true) == nullptr);
        rc::RowView const* forced = rc::DueFreeCastRow(rc::Role::Melee, rc::Category::Food, 50, {}, false,
            noWeapon, index.data(), index.size(), true);
        CHECK(forced && forced->item == 20452);
        CHECK(rc::DueFreeCastRow(rc::Role::Melee, rc::Category::Food, 44, {}, false, noWeapon,
            index.data(), index.size(), true) == nullptr);
    }

    // LevellingFoodHoldsWithoutTheBoost: a core with the food data but no Well Fed XP-boost script never puts the boost
    // on, so the food would be eaten again on every three-second trigger, and the "skip a food whose own buff is up"
    // rule would make two foods alternate and drain both stacks. One meal buys a 30 s wait and then a 10 min hold, and
    // the bot logs it once (#1074 follow-up).
    {
        rc::LevellingFoodWatch w;
        bool logNow = false;
        CHECK(rc::LevellingFoodAllowed(w, 1000, false, logNow) && !logNow);       // no meal yet: food is due
        rc::NoteLevellingMeal(w, 1000);
        CHECK(!rc::LevellingFoodAllowed(w, 20000, false, logNow) && !logNow);     // the meal is under way
        CHECK(!rc::LevellingFoodAllowed(w, 31000, false, logNow) && logNow);      // 30 s gone: the hold starts, log once
        CHECK(!rc::LevellingFoodAllowed(w, 40000, false, logNow) && !logNow);     // still held, not logged again
        CHECK(rc::LevellingFoodAllowed(w, 631000, false, logNow) && !logNow);     // the ten minutes are over
        rc::NoteLevellingMeal(w, 700000);
        CHECK(!rc::LevellingFoodAllowed(w, 731000, false, logNow) && !logNow);    // a second hold logs nothing
        // A boost that comes during a hold clears the watch: the food is due again, and a meal before the boost is too.
        CHECK(rc::LevellingFoodAllowed(w, 740000, true, logNow) && !logNow);
        CHECK_EQ(w.mealMs, 0u);
        CHECK_EQ(w.holdStartMs, 0u);
        rc::NoteLevellingMeal(w, 800000);
        CHECK(rc::LevellingFoodAllowed(w, 805000, true, logNow) && !logNow);
        CHECK_EQ(w.mealMs, 0u);
        CHECK_EQ(w.holdStartMs, 0u);
        // The sequence the host sees on a core whose boost works: the meal, the boost arriving (that call clears the
        // stamp), then the boost expiring well past the 30 s wait. The food is due and nothing was logged or held, so the
        // host gates must run this watch before they ask about the boost.
        rc::LevellingFoodWatch served;
        bool servedLog = false;
        rc::NoteLevellingMeal(served, 1000);
        CHECK(rc::LevellingFoodAllowed(served, 5000, true, servedLog) && !servedLog);
        CHECK(rc::LevellingFoodAllowed(served, 60000, false, servedLog) && !servedLog);
        CHECK_EQ(served.mealMs, 0u);
        CHECK_EQ(served.holdStartMs, 0u);
        // 0 is never a valid stamp (it means "none"): the host maps it to 1.
        rc::LevellingFoodWatch zero;
        rc::NoteLevellingMeal(zero, 0);
        CHECK_EQ(zero.mealMs, 1u);
        CHECK(!rc::LevellingFoodAllowed(zero, 20000, false, logNow) && !logNow);
    }

    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    std::printf("RESULT: %s (%d checks)\n", g_fail == 0 ? "PASS" : "FAIL", g_checks);
    return g_fail == 0 ? 0 : 1;
}
