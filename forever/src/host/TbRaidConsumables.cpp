// Raid consumables for bots (issue #22 round 1): see host/TbRaidConsumables.h.
//
// The table is compiled in (forever/src/host/data/TbConsumableData.gen.h, from forever/tools/gen_data_tables.py); building
// the index checks every row against the core's own stores, so a wrong id can never hand a bot the wrong buff: a row whose
// item is missing, whose item does not list that spell, or whose spell leaves another aura is dropped with a log line.
//
// Nothing here creates, buys or mails an item: mode 1 only names an item the bags already hold, and mode 2 only casts the
// row's spell (the core's spell groups decide the stacking, never this file).
#include "host/TbCoreGlue.h"
#include "host/TbRaidConsumables.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
#endif

#include "Conditions/ConditionMgr.h"
#include "Config.h"
#include "Group.h"
#include "GroupReference.h"
#include "Item.h"
#include "Log.h"
#include "Map.h"
#include "ObjectGuid.h"
#include "Player.h"
#include "SharedDefines.h"
#include "SpellInfo.h"
#include "SpellMgr.h"

#include "TbBotMgr.h"
#include "ItemTemplate.h"
#include "ObjectMgr.h"
#include "host/TbItemTemplateHelpers.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
#include "playerbot/AiFactory.h"
#include "playerbot/PlayerbotAI.h"
#endif

#include <algorithm>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace TortoiseBots
{
namespace raidcons
{
namespace
{
using ai::raidcons::Category;
using ai::raidcons::Mode;
using ai::raidcons::Role;

// The logging goes straight to the core's logger: in the engine build the compat shim has already replaced the legacy
// `sLog` with its printf proxy, so the TC_LOG_ macros do not compile there (the same reason host/TbResistGear.cpp does it).
template <typename... Args>
void LogAt(char const* logger, LogLevel level, fmt::format_string<Args...> message, Args&&... args)
{
    Log::instance()->OutMessage(logger, level, message, std::forward<Args>(args)...);
}

struct Config
{
    Mode mode = Mode::Off;
    bool dungeons = false;
    bool freeForOwned = false;
    bool levellingFood = false;
};
Config config;

// One row of the table that resolved on this server, with its words already turned into the policy's enums.
struct Row
{
    Role role = Role::Melee;
    Category category = Category::Battle;
    std::uint32_t item = 0;
    std::uint32_t spell = 0;
    std::uint32_t aura = 0;
    std::uint8_t minLevel = 0;
    ai::raidcons::WeaponFamily weapon = ai::raidcons::WeaponFamily::Any;
    char const* note = "";
};

std::vector<Row> rows;
std::vector<ai::raidcons::RowView> indexViews;   // `rows` as the pure rules ask for them, rebuilt when the index is
std::vector<std::uint32_t> weaponEnchants;       // the weapon rows' enchant ids: what counts as the slot being held
bool indexBuilt = false;

// A classic item id. A Turtle custom consumable (250000+) must be named here before the table may use it, so a typo in
// a large id is dropped at boot instead of naming an unrelated custom item.
constexpr std::uint32_t kClassicItemCeiling = 25000;
bool ListedCustomItem(std::uint32_t /*itemId*/)
{
    return false;   // none yet: the R1 seeds are all classic ids, and later rounds list their custom rows here
}

// Whether the spell leaves `aura` on its caster: the aura is the spell itself (a flask, an elixir, a food spell that
// applies its own buff) or a spell one of its effects triggers (the pin's food rows: "Nutritious Food" triggers the
// 15-minute "Well Fed"). A spell with no aura effect of its own and no such trigger does not qualify.
bool AuraOfSpell(SpellInfo const& spell, std::uint32_t aura)
{
    if (aura == spell.Id)
        for (SpellEffectInfo const& effect : spell.GetEffects())
            if (effect.ApplyAuraName != 0)
                return true;
    for (SpellEffectInfo const& effect : spell.GetEffects())
        if (effect.TriggerSpell == aura)
            return true;
    return false;
}

// A weapon row's effect: the temporary enchantment of the main-hand item (sharpen stones and the oils), and the enchant id
// it leaves there (the spell effect's misc value). The core names two spell effects for it (SharedDefines.h: the classic
// 1.60 one and the older one); 0 means the spell is not such an effect.
std::uint32_t TemporaryEnchantId(SpellInfo const& spell)
{
    for (SpellEffectInfo const& effect : spell.GetEffects())
        if (effect.Effect == SPELL_EFFECT_ENCHANT_ITEM_TEMPORARY ||
            effect.Effect == SPELL_EFFECT_ENCHANT_ITEM_TEMPORARY_2)
            return static_cast<std::uint32_t>(effect.MiscValue);
    return 0;
}

void EnsureIndex()
{
    if (!indexBuilt)
        BuildIndex();
}

Item* MainHandItem(Player* bot)
{
    return bot ? bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND) : nullptr;
}

// The main hand as the policy asks it: whether it carries a weapon, and that weapon's item subclass.
ai::raidcons::MainHand MainHandFacts(Item* equipped)
{
    ai::raidcons::MainHand hand;
    ItemTemplate const* const proto = equipped ? equipped->GetTemplate() : nullptr;
    hand.weapon = proto && proto->GetClass() == ITEM_CLASS_WEAPON;
    hand.subClass = proto ? proto->GetSubClass() : 0;
    return hand;
}

// The main hand's temporary enchantment when it is one of the table's own weapon rows (a stone or an oil), else 0: a rogue
// poison or a shaman imbue sits in the same slot and is not this feature's.
std::uint32_t TableWeaponEnchant(Player* bot)
{
    Item* const mainHand = MainHandItem(bot);
    if (!mainHand)
        return 0;
    std::uint32_t const enchant = mainHand->GetEnchantmentId(TEMP_ENCHANTMENT_SLOT);
    if (enchant == 0)
        return 0;
    EnsureIndex();
    return ai::raidcons::WeaponEnchantHeld(enchant, weaponEnchants.data(), weaponEnchants.size()) ? enchant : 0;
}

// A player's bot — an owned alt, a hire, anything bound to a real player — rather than a pool bot or a server-run free
// bot. The master is the binding (`.bot add`, a hire); an owned alt keeps that binding while it plays on its own (free
// mode, no master), and a bot with neither fails closed as owned, so a test login never gets something for free that an
// owner would pay for.
bool PlayerBound(Player* bot)
{
    ObjectGuid const guid = bot->GetGUID();
    BotMgr& mgr = BotMgr::Instance();
    if (mgr.IsPoolBot(guid))
        return false;
    if (mgr.IsOwnedBot(guid) || mgr.MasterOf(guid) != ObjectGuid::Empty)
        return true;
    return !mgr.IsFreeBot(guid);
}

// One bot's levelling food watch (ai::raidcons::LevellingFoodWatch), keyed by the character guid's counter. A mutex guards
// it because the brain's bots may tick on map threads while the command read-outs run on the world thread.
std::mutex levellingFoodWatchesMutex;
std::unordered_map<std::uint64_t, ai::raidcons::LevellingFoodWatch> levellingFoodWatches;
} // namespace

bool Enabled()
{
    return config.mode != Mode::Off;
}

void LoadConfig()
{
    std::int32_t const mode = sConfigMgr->GetIntDefault("TortoiseBots.RaidConsumables", 0);
    if (!ai::raidcons::ModeFromInt(mode, config.mode))
        LogAt("server.loading", LOG_LEVEL_ERROR, "TortoiseBots.RaidConsumables = {} is not a mode (0 off, 1 items, 2 free); raid consumables stay off", mode);
    config.dungeons = sConfigMgr->GetBoolDefault("TortoiseBots.RaidConsumables.Dungeons", false);
    config.freeForOwned = sConfigMgr->GetBoolDefault("TortoiseBots.RaidConsumables.FreeForOwned", false);
    config.levellingFood = sConfigMgr->GetBoolDefault("TortoiseBots.RaidConsumables.LevellingFood", true);
}

void BuildIndex()
{
    rows.clear();
    indexViews.clear();
    weaponEnchants.clear();
    indexBuilt = false;

    for (std::size_t i = 0; i < tbdata::raidcons::kConsumableCount; ++i)
    {
        tbdata::raidcons::ConsumableRow const& source = tbdata::raidcons::kConsumables[i];
        Role role = Role::Count;
        Category category = Category::Count;
        if (!ai::raidcons::RoleFromWord(source.role, role) || !ai::raidcons::CategoryFromWord(source.category, category))
        {
            LogAt("server.loading", LOG_LEVEL_WARN, "TortoiseBots: raid consumable row {} ({}) dropped: unknown role or category", uint32(source.item), source.note);
            continue;
        }
        if (source.item >= kClassicItemCeiling && !ListedCustomItem(source.item))
        {
            LogAt("server.loading", LOG_LEVEL_WARN, "TortoiseBots: raid consumable row {} ({}) dropped: a custom item id is not listed", uint32(source.item), source.note);
            continue;
        }
        ItemTemplate const* item = sObjectMgr->GetItemTemplate(source.item);
        if (!item)
        {
            LogAt("server.loading", LOG_LEVEL_WARN, "TortoiseBots: raid consumable row {} ({}) dropped: the item is not in the item store", uint32(source.item), source.note);
            continue;
        }
        bool listsSpell = false;
        for (ItemEffectEntry const* effect : item->Effects)
            if (tbhost::GetItemEffectSpellId(effect) == source.spell)
            {
                listsSpell = true;
                break;
            }
        if (!listsSpell)
        {
            LogAt("server.loading", LOG_LEVEL_WARN, "TortoiseBots: raid consumable row {} ({}) dropped: the item's spells do not include {}", uint32(source.item), source.note, uint32(source.spell));
            continue;
        }
        SpellInfo const* spell = sSpellMgr->GetSpellInfo(source.spell, DIFFICULTY_NONE);
        if (!spell)
        {
            LogAt("server.loading", LOG_LEVEL_WARN, "TortoiseBots: raid consumable row {} ({}) dropped: spell {} is not in the spell store", uint32(source.item), source.note, uint32(source.spell));
            continue;
        }
        ai::raidcons::WeaponFamily weapon = ai::raidcons::WeaponFamily::Any;
        std::uint32_t enchant = 0;
        if (source.aura != 0)
        {
            if (!AuraOfSpell(*spell, source.aura))
            {
                LogAt("server.loading", LOG_LEVEL_WARN, "TortoiseBots: raid consumable row {} ({}) dropped: spell {} leaves no aura {}", uint32(source.item), source.note, uint32(source.spell), uint32(source.aura));
                continue;
            }
        }
        else
        {
            enchant = TemporaryEnchantId(*spell);
            if (enchant == 0)
            {
                LogAt("server.loading", LOG_LEVEL_WARN, "TortoiseBots: raid consumable row {} ({}) dropped: spell {} carries no temporary weapon enchantment", uint32(source.item), source.note, uint32(source.spell));
                continue;
            }
        }
        if (category == Category::Weapon)
        {
            if (!ai::raidcons::WeaponFamilyFromWord(source.weapon, weapon))
            {
                LogAt("server.loading", LOG_LEVEL_WARN, "TortoiseBots: raid consumable row {} ({}) dropped: unknown weapon family '{}'", uint32(source.item), source.note, source.weapon);
                continue;
            }
        }
        else if (source.weapon[0] != '\0')
        {
            LogAt("server.loading", LOG_LEVEL_WARN, "TortoiseBots: raid consumable row {} ({}) dropped: a weapon family on a {} row", uint32(source.item), source.note, ai::raidcons::CategoryWord(category));
            continue;
        }
        Row row;
        row.role = role;
        row.category = category;
        row.item = source.item;
        row.spell = source.spell;
        row.aura = source.aura;
        row.minLevel = source.minLevel;
        row.weapon = weapon;
        row.note = source.note;
        rows.push_back(row);
        if (category == Category::Weapon)
            weaponEnchants.push_back(enchant);
    }
    indexViews.reserve(rows.size());
    for (Row const& row : rows)
    {
        ai::raidcons::RowView view;
        view.role = row.role;
        view.category = row.category;
        view.item = row.item;
        view.spell = row.spell;
        view.aura = row.aura;
        view.minLevel = row.minLevel;
        view.weapon = row.weapon;
        indexViews.push_back(view);
    }
    indexBuilt = true;
    LogAt("server.loading", LOG_LEVEL_INFO, "TortoiseBots: {}", BootLine());
    for (std::size_t i = 0; i < tbdata::raidcons::kNotCoveredCount; ++i)
    {
        tbdata::raidcons::NotCoveredRow const& gap = tbdata::raidcons::kNotCovered[i];
        LogAt("server.loading", LOG_LEVEL_INFO, "TortoiseBots: raid consumables: {}/{} not covered: {}", gap.role, gap.category, gap.reason);
    }
}

std::string BootLine()
{
    std::string line = "raid consumables: " + std::to_string(tbdata::raidcons::kConsumableCount) + " rows, " +
        std::to_string(rows.size()) + " kept, " + std::to_string(tbdata::raidcons::kNotCoveredCount) + " uncovered (mode " +
        std::to_string(uint32(config.mode)) + ", dungeons " + (config.dungeons ? "yes" : "no") + ", free for owned " +
        (config.freeForOwned ? "yes" : "no") + ")";
    return line;
}

ai::raidcons::Mode ModeFor(Player* bot)
{
    if (!Enabled() || !bot)
        return Mode::Off;
    if (!BotMgr::Instance().IsBot(bot->GetGUID()))
        return Mode::Off;   // a real player's character is never given one
    bool const pool = BotMgr::Instance().IsPoolBot(bot->GetGUID());
    bool const owned = !pool && PlayerBound(bot);
    return ai::raidcons::EffectiveMode(config.mode, pool, owned, config.freeForOwned);
}

bool CategoryMapAllows(Player* bot, ai::raidcons::Category category)
{
    Map* const map = bot ? bot->GetMap() : nullptr;
    if (!map)
        return false;
    return ai::raidcons::CategoryMapAllowed(ModeFor(bot), category, map->IsRaid(), map->IsDungeon(),
        map->IsBattleground(), config.dungeons, config.levellingFood, bot->GetLevel() < MaxLevelCompat(),
        map->IsWorldMap());
}

bool MapAllows(Player* bot)
{
    // The feature runs here for at least one category: the food category in the open world when levelling food is on,
    // else exactly the raid/dungeon gate. Per-category questions use CategoryMapAllows.
    return CategoryMapAllows(bot, ai::raidcons::Category::Food);
}

bool OpenWorldLevellingFood(Player* bot, ai::raidcons::Category category)
{
    if (!bot || category != ai::raidcons::Category::Food)
        return false;
    Map* const map = bot->GetMap();
    // Map::IsWorldMap, not the absence of the instance flags: an arena is none of raid, dungeon or battleground in the core's
    // map types, and the levelling food must never run in one.
    if (!map || !map->IsWorldMap())
        return false;
    return ModeFor(bot) != ai::raidcons::Mode::Off && config.levellingFood &&
        bot->GetLevel() < MaxLevelCompat();
}

// The Well Fed XP-boost aura (1243969), which the core adds with every Well Fed food, on the bot (#1074): the open-world
// levelling food is not due then, because another Well Fed food would only spend a ration to replace the same boost.
bool WellFedXpBoostActive(Player* bot)
{
    return bot && bot->HasAura(ai::raidcons::kWellFedXpBoostAura);
}

// Whether the core would grant Forever's +5% kill XP with the Well Fed aura now: the aura's script asks PlayerCondition
// 142418 (the levelling event's world state and level range). Eating only for a boost the core will not give spends the
// ration for the stamina alone, so the open-world food is not due then either (#1074).
bool WellFedXpGranted(Player* bot)
{
    return bot && ConditionMgr::IsPlayerMeetingCondition(bot, 142418);
}

// Whether the open-world levelling food is held back now (#1074 follow-up): LevellingFoodAllowed keeps one watch per bot, so
// a core whose boost script is missing waits 30 s after a meal, then holds the whole food category for 10 minutes instead
// of eating again on every three-second trigger. The missing boost is logged once per bot, from the watch.
bool LevellingFoodHeld(Player* bot)
{
    if (!bot)
        return false;
    bool const boostActive = WellFedXpBoostActive(bot);
    bool logNow = false;
    bool allowed = false;
    {
        std::lock_guard<std::mutex> lock(levellingFoodWatchesMutex);
        allowed = ai::raidcons::LevellingFoodAllowed(levellingFoodWatches[bot->GetGUID().GetCounter()], getMSTime(),
            boostActive, logNow);
    }
    if (logNow)
        LogAt("tortoisebots", LOG_LEVEL_WARN,
            "TortoiseBots: {} ate levelling food but no Well Fed XP boost came within 30 s: the levelling food waits 10 min",
            bot->GetName());
    return !allowed;
}

// Records that the bot ate a levelling meal now: the 30 s missing-boost wait starts here, whichever path fed it.
void NoteLevellingMeal(Player* bot)
{
    if (!bot)
        return;
    std::lock_guard<std::mutex> lock(levellingFoodWatchesMutex);
    ai::raidcons::NoteLevellingMeal(levellingFoodWatches[bot->GetGUID().GetCounter()], getMSTime());
}

bool GroupHasRealPlayer(Player* bot)
{
    if (!bot)
        return false;
    Group* const group = bot->GetGroup();
    if (!group)
        return false;
    for (GroupReference const& reference : group->GetMembers())
    {
        Player* const member = reference.GetSource();
        if (!member || member == bot)
            continue;
        if (!BotMgr::Instance().IsBot(member->GetGUID()))
            return true;
    }
    return false;
}

bool RoleOf(Player* bot, ai::raidcons::Role& role)
{
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    if (!bot)
        return false;
    // The same table the brain's own consumable picker uses (UseConsumableAction::GetBotRole: the class, the spec tab, and
    // for the shaman and druid tank tabs the engine's tank view). Karrz's file is read-only, so the mapping lives here.
    std::uint8_t const playerClass = bot->GetClass();
    int const tab = AiFactory::GetPlayerSpecTab(bot);
    switch (playerClass)
    {
        case CLASS_WARRIOR:
            role = tab == 2 ? Role::Tank : Role::Melee;
            return true;
        case CLASS_PALADIN:
            role = tab == 0 ? Role::Healer : tab == 1 ? Role::Tank : Role::Melee;
            return true;
        case CLASS_HUNTER:
            role = Role::Ranged;
            return true;
        case CLASS_ROGUE:
            role = Role::Melee;
            return true;
        case CLASS_PRIEST:
            role = tab == 2 ? Role::Caster : Role::Healer;
            return true;
        case CLASS_SHAMAN:
            if (tab == 1 && PlayerbotAI::IsTank(bot, true))
                role = Role::Tank;
            else if (tab == 0)
                role = Role::Caster;
            else if (tab == 1)
                role = Role::Melee;
            else
                role = Role::Healer;
            return true;
        case CLASS_MAGE:
        case CLASS_WARLOCK:
            role = Role::Caster;
            return true;
        case CLASS_DRUID:
            if (tab == 0)
                role = Role::Caster;
            else if (tab == 1)
                role = PlayerbotAI::IsTank(bot, true) ? Role::Tank : Role::Melee;
            else
                role = Role::Healer;
            return true;
        default:
            role = Role::Melee;
            return true;
    }
#else
    (void)bot;
    (void)role;
    return false;
#endif
}

ai::raidcons::BagUse BagUseFor(Player* bot, ai::raidcons::Category category)
{
    ai::raidcons::BagUse use;
    if (!Enabled() || !bot)
        return use;
    if (!CategoryMapAllows(bot, category))
        return use;
    // The levelling food is held after a meal that brought no boost, the core would not give the boost now, or the XP boost
    // is already on: spend no ration on another (#1074, and its follow-up), open world only. The watch runs first, so a boost
    // that arrives after a meal clears the watch instead of being short-circuited past it.
    if (category == Category::Food && OpenWorldLevellingFood(bot, category) &&
        (LevellingFoodHeld(bot) || !WellFedXpGranted(bot) || WellFedXpBoostActive(bot)))
        return use;
    Role role = Role::Count;
    if (!RoleOf(bot, role))
        return use;
    EnsureIndex();
    // The open-world levelling food serves every class, not only the roles the table has a food row for (#1074).
    if (category == Category::Food)
        role = ai::raidcons::OpenWorldFoodRole(role, OpenWorldLevellingFood(bot, category), bot->GetLevel(),
            indexViews.data(), indexViews.size());
    bool const weaponUse = ai::raidcons::BagUseTargetOf(category) == ai::raidcons::BagUseTarget::EquippedWeapon;
    Item* const equipped = weaponUse ? MainHandItem(bot) : nullptr;
    auto held = [bot](std::uint32_t item) { return bot->GetItemCount(item, false) != 0; };
    auto bagRow = [&](Role role)
    {
        return ai::raidcons::BagRow(role, category, bot->GetLevel(), MainHandFacts(equipped),
            indexViews.data(), indexViews.size(), held);
    };
    ai::raidcons::RowView const* row = bagRow(role);
    // A levelling bot eats whatever table food it carries: the best row's role first, then every other role, so a healer
    // holding only the caster food keeps eating after the melee row's level comes in (#1074).
    if (!row && category == Category::Food && OpenWorldLevellingFood(bot, category))
        for (Role candidate : { Role::Tank, Role::Melee, Role::Ranged, Role::Caster, Role::Healer })
            if ((row = bagRow(candidate)))
                break;
    if (!row)
        return use;
    // A buff the bot already carries would only be refreshed, and the XP boost comes with a fresh meal (#1074).
    if (category == Category::Food && row->aura != 0 && bot->HasAura(row->aura))
        return use;
    use.item = row->item;
    // A weapon row is used ON the weapon: the main hand is the item target the core needs, so an unfit weapon was already
    // refused above rather than leaving the use with no target.
    if (weaponUse)
        use.target = equipped;
    return use;
}

std::vector<std::uint32_t> FoodBagItems(Player* bot)
{
    std::vector<std::uint32_t> items;
    if (!bot || !CategoryMapAllows(bot, Category::Food) || !OpenWorldLevellingFood(bot, Category::Food))
        return items;
    // The XP boost is already on, or the core would not grant it now: nothing to eat (#1074). A stat Well Fed alone does
    // not count, because eating another food is exactly what puts the boost on.
    if (!WellFedXpGranted(bot) || WellFedXpBoostActive(bot))
        return items;
    Role own = Role::Count;
    if (!RoleOf(bot, own))
        return items;
    EnsureIndex();
    auto held = [bot](std::uint32_t item) { return bot->GetItemCount(item, false) != 0; };
    ai::raidcons::MainHand const noWeapon;
    auto add = [&](Role role)
    {
        for (ai::raidcons::RowView const& row : indexViews)
        {
            if (row.role != role || row.category != Category::Food || bot->GetLevel() < row.minLevel ||
                !held(row.item))
                continue;
            // A buff the bot already carries would only be refreshed, and the core's script grants the XP boost on a fresh
            // meal: offer another food instead (#1074).
            if (row.aura != 0 && bot->HasAura(row.aura))
                continue;
            if (std::find(items.begin(), items.end(), row.item) == items.end())
                items.push_back(row.item);
            return;
        }
    };
    // The order BagUseFor's food pick uses: its own row, the best row at its level, then the table's other food roles.
    add(own);
    add(ai::raidcons::OpenWorldFoodRole(own, true, bot->GetLevel(), indexViews.data(), indexViews.size()));
    for (Role role : { Role::Tank, Role::Melee, Role::Ranged, Role::Caster, Role::Healer })
        add(role);
    return items;
}

bool ApplyFree(Player* bot, ai::raidcons::Category category)
{
    if (!Enabled() || !bot)
        return false;
    if (!ai::raidcons::FreeCastStateOk(ModeFor(bot), CategoryMapAllows(bot, category), bot->IsAlive(), bot->IsInCombat()))
        return false;
    // The outdoor levelling food answers on the core's XP boost, never on a stat Well Fed the bot already carries (#1074);
    // while a meal that brought no boost holds it back, the free cast waits too (#1074 follow-up). The watch runs first so
    // the boost that arrives after a meal clears it.
    bool const openWorldFood = category == Category::Food && OpenWorldLevellingFood(bot, category);
    if (openWorldFood && (LevellingFoodHeld(bot) || !WellFedXpGranted(bot) || WellFedXpBoostActive(bot)))
        return false;
    Role role = Role::Count;
    if (!RoleOf(bot, role))
        return false;

    // The cast row comes from the checked index: the bot's own role, the category asked for, at or below its level, a
    // category that is due (a held flask keeps a battle elixir away and a held elixir keeps the flask away) and, for a
    // weapon row, a main hand the enchantment goes on. A generated row the startup check dropped is not in the index and can
    // never be cast, and the spell cast here is the indexed row's, never a caller's.
    EnsureIndex();
    std::vector<std::uint32_t> heldAuras;
    for (Row const& row : rows)
        if (row.aura != 0 && bot->HasAura(row.aura))
            heldAuras.push_back(row.aura);
    bool const weaponHeld = TableWeaponEnchant(bot) != 0;
    Item* const equipped = category == Category::Weapon ? MainHandItem(bot) : nullptr;
    ai::raidcons::MainHand const mainHand = MainHandFacts(equipped);
    ai::raidcons::RowView const* row = nullptr;
    if (openWorldFood)
    {
        // Every role's food in the pick order, the first row whose buff is not already on the bot: a refresh would spend
        // nothing but the cast and grant no XP boost (#1074).
        Role const best = ai::raidcons::OpenWorldFoodRole(role, true, bot->GetLevel(), indexViews.data(), indexViews.size());
        for (Role candidate : { role, best, Role::Tank, Role::Melee, Role::Ranged, Role::Caster, Role::Healer })
            if ((row = ai::raidcons::DueFreeCastRow(candidate, category, bot->GetLevel(), heldAuras, weaponHeld, mainHand,
                indexViews.data(), indexViews.size(), true)))
                break;
    }
    else
        row = ai::raidcons::DueFreeCastRow(role, category, bot->GetLevel(), heldAuras, weaponHeld, mainHand,
            indexViews.data(), indexViews.size());
    if (!row)
        return false;

    if (category == Category::Weapon)
    {
        if (!equipped)
            return false;
        SpellCastResult const result = bot->CastSpell(CastSpellTargetArg(equipped), row->spell, CastSpellExtraArgs(true));
        if (result != SPELL_CAST_OK)
            LogAt("tortoisebots", LOG_LEVEL_WARN, "TortoiseBots raid consumables: {}: the core refused the free {} cast of item {} ({})", bot->GetName(), ai::raidcons::CategoryWord(category), uint32(row->item), uint32(result));
        return result == SPELL_CAST_OK;
    }

    SpellCastResult const result = bot->CastSpell(CastSpellTargetArg(static_cast<WorldObject*>(bot)), row->spell, CastSpellExtraArgs(true));
    if (result != SPELL_CAST_OK)
        LogAt("tortoisebots", LOG_LEVEL_WARN, "TortoiseBots raid consumables: {}: the core refused the free {} cast of item {} ({})", bot->GetName(), ai::raidcons::CategoryWord(category), uint32(row->item), uint32(result));
    else if (openWorldFood)
        NoteLevellingMeal(bot);
    return result == SPELL_CAST_OK;
}

bool Held(Player* bot, ai::raidcons::Category category, std::uint32_t& auraId)
{
    auraId = 0;
    if (!bot)
        return false;
    if (category == Category::Weapon)
        return TableWeaponEnchant(bot) != 0;
    // The compiled table, not the checked index: a bot's auras are a fact even while the feature is off, and `.tb state`
    // still says what the bot carries. The weapon slot is the exception: which enchantments count is the table's own
    // answer, so it needs the checked index.
    for (std::size_t i = 0; i < tbdata::raidcons::kConsumableCount; ++i)
    {
        tbdata::raidcons::ConsumableRow const& source = tbdata::raidcons::kConsumables[i];
        Category rowCategory = Category::Count;
        if (!ai::raidcons::CategoryFromWord(source.category, rowCategory) || rowCategory != category || source.aura == 0)
            continue;
        if (bot->HasAura(source.aura))
        {
            auraId = source.aura;
            return true;
        }
    }
    return false;
}

std::vector<std::string> MissingCategories(Player* bot)
{
    std::vector<std::string> missing;
    if (!Enabled() || !bot)
        return missing;
    if (!bot->IsAlive() || bot->IsInCombat())
        return missing;
    // No category can run on this map (not a raid, not a keyed dungeon, not the open-world levelling food): return before
    // the role, aura and row work, because the brain asks this for every bot every three seconds.
    if (!MapAllows(bot))
        return missing;
    EnsureIndex();
    // A world map can only want the levelling food, so answer it before the raid-wide work (the spec, every table aura and
    // the main-hand enchant) (#1074): due when the core would grant its XP boost now, the boost itself is not on, and a
    // food row the bot meets the level of exists. A stat Well Fed the bot already carries does not block it - eating another
    // food replaces that aura, and the core's script adds the boost - and a bot below the first food row's level is never due.
    Map* const map = bot->GetMap();
    if (map && map->IsWorldMap())
    {
        if (!OpenWorldLevellingFood(bot, Category::Food) || LevellingFoodHeld(bot) || !WellFedXpGranted(bot) ||
            WellFedXpBoostActive(bot))
            return missing;
        bool foodAvailable = false;
        for (Row const& row : rows)
            if (row.category == Category::Food && row.minLevel <= bot->GetLevel() &&
                (row.aura == 0 || !bot->HasAura(row.aura)))
                foodAvailable = true;
        if (!foodAvailable)
            return missing;
        missing.push_back(ai::raidcons::CategoryWord(Category::Food));
        return missing;
    }
    Role role = Role::Count;
    if (!RoleOf(bot, role))
        return missing;

    std::vector<std::uint32_t> heldAuras;
    for (Row const& row : rows)
        if (row.aura != 0 && bot->HasAura(row.aura))
            heldAuras.push_back(row.aura);

    bool const weaponHeld = TableWeaponEnchant(bot) != 0;
    std::vector<std::uint8_t> const due = ai::raidcons::DueCategories(role, heldAuras, weaponHeld, bot->GetLevel(),
        indexViews.data(), indexViews.size());

    for (std::uint8_t id : due)
    {
        Category const category = static_cast<Category>(id);
        if (!CategoryMapAllows(bot, category))
            continue;
        missing.push_back(ai::raidcons::CategoryWord(category));
    }
    return missing;
}

std::vector<std::string> NotCoveredCategories(Player* bot)
{
    std::vector<std::string> uncovered;
    if (!Enabled() || !bot)
        return uncovered;
    Role role = Role::Count;
    if (!RoleOf(bot, role))
        return uncovered;

    std::vector<ai::raidcons::NotCovered> declared;
    declared.reserve(tbdata::raidcons::kNotCoveredCount);
    for (std::size_t i = 0; i < tbdata::raidcons::kNotCoveredCount; ++i)
    {
        ai::raidcons::NotCovered gap;
        if (!ai::raidcons::RoleFromWord(tbdata::raidcons::kNotCovered[i].role, gap.role) ||
            !ai::raidcons::CategoryFromWord(tbdata::raidcons::kNotCovered[i].category, gap.category))
            continue;
        declared.push_back(gap);
    }
    for (std::uint8_t id : ai::raidcons::NotCoveredCategories(role, declared.data(), declared.size()))
        uncovered.push_back(ai::raidcons::CategoryWord(static_cast<Category>(id)));
    return uncovered;
}
} // namespace raidcons
} // namespace TortoiseBots
