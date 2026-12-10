// Raid consumables for bots (issue #22 round 1, SPEC-TortoiseBotsForever-22.md). Host side: it owns the table
// (forever/data/raid/consumables.csv through the generated TbConsumableData.gen.h), the checked index of the rows that
// resolve on this server, the mode of one bot and the two ways to pay for a buff:
//   mode 1 (items)  the item already in the bot's bags, and the equipped main hand a weapon row's use goes on (BagUseFor
//                   hands both to the brain: the core refuses a weapon enchant with no item target);
//   mode 2 (free)   a triggered cast of a checked index row's spell (ApplyFree, by category; a weapon row casts on the
//                   main-hand item, and only on the weapon family the table names).
// Nothing here buys, mails, crafts or creates an item, and forever/ code queries no database: the rows come from the
// compiled table, the facts from the core's stores and the bot manager.
//
// The rules are the pure ones in ai/playerbot/policy/raid/RaidConsumablePolicy.h (the mode, the map gate, the categories
// due, the check of the free cast's row, the not-covered declarations); this file only answers them with the core's facts.
// Off by default (TortoiseBots.RaidConsumables = 0); any other value than 0, 1 or 2 is a config error that stays off.
//
// Compiled with and without TORTOISEBOTS_SLICE1: the config, the index and the read-outs answer in both builds, while the
// bot's role needs the engine's class/spec tables, so without the engine no bot has a role and every answer is empty
// (a built-in feature test only runs with the engine).
//
// Threading: world thread only (the config load, the engine tick and the command handlers all run there).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "ai/playerbot/policy/raid/RaidConsumablePolicy.h"
#include "host/data/TbConsumableData.gen.h"

class Player;

namespace TortoiseBots
{
namespace raidcons
{
// TortoiseBots.RaidConsumables (0 off, 1 items, 2 free), .Dungeons and .FreeForOwned: OnConfigLoad (TbScripts.cpp). A
// value outside 0, 1 and 2 is logged as a config error and stays off.
void LoadConfig();
bool Enabled();

// Builds the index of the rows that resolve on this server: the item exists in the core's item store (< 25000, a classic
// id, or one of the listed custom ids), the item lists that spell, and the spell leaves that aura (a weapon row instead
// carries the temporary-enchant effect, whose enchant id is kept: that id, and no other, is what "the stone is on the
// weapon" means). A row that fails, or a weapon row with an unknown or missing family, is logged and dropped, never
// guessed at. Safe to call again. The table's not-covered lines are logged here too.
void BuildIndex();

// The mode this bot gets now: Off when the key is 0 (or the character is not a bot), else the pure policy's EffectiveMode
// with the bot's kind — a pool bot pays nothing, a player's bot (an owned alt, a hire, anything with a master) gets free
// mode only with FreeForOwned on.
ai::raidcons::Mode ModeFor(Player* bot);

// raid map, or a dungeon with the key, never a battleground or an arena; plus mode not Off for at least one category (the
// food category in the open world when TortoiseBots.RaidConsumables.LevellingFood is on and the bot is below the maximum
// level).
bool MapAllows(Player* bot);

// Whether one category may run on this bot's map now (#1074): every category uses the raid/dungeon gate, and the FOOD
// category is also allowed on a world map for a bot below the server's maximum level when LevellingFood is on.
bool CategoryMapAllows(Player* bot, ai::raidcons::Category category);

// Whether this category's due answer may run WITHOUT a real player in the group: only the food category on the open-world
// levelling path (the core's own world map, LevellingFood on, below the maximum level; an arena is not one). The
// raid/dungeon path keeps GroupHasRealPlayer. The brain's due wrappers use it; MissingCategories itself stays
// group-agnostic for `.tb state`.
bool OpenWorldLevellingFood(Player* bot, ai::raidcons::Category category);

// Whether the bot's group holds a real player (a character the bot manager does not own): round 2's brain gate — the bot
// brain only buffs a group a player is actually in, so a raid of bots alone keeps its bags shut. The read-outs do not
// consult it (MissingCategories names what the table says is due on the map); the engine's due list does.
bool GroupHasRealPlayer(Player* bot);

// The bot's role, mapped from its class and spec the way the brain's UseConsumableAction::GetBotRole does it. False
// without the engine (no role to answer).
bool RoleOf(Player* bot, ai::raidcons::Role& role);

// Mode 1: the item of that category already in the bot's bags (0 when none), by the table's order, and the equipped item
// its use goes on: a weapon row's item is used ON the main hand, whose weapon must be of the family the row names (an unfit
// weapon answers no item, so nothing is cast at nothing); every other category answers no target. Never creates an item.
ai::raidcons::BagUse BagUseFor(Player* bot, ai::raidcons::Category category);

// Mode 1 on the open-world levelling food path (#1074): every table food item the bags hold at or below the bot's level, in
// the row search's priority order (its own role's row, then the best row at its level, then the other roles), with no
// duplicates. Empty off that path (a raid or dungeon keeps the bot's own role and BagUseFor). The action walks the list so
// a food the game refuses, or one on its refusal cooldown, cannot hide another the bot carries.
std::vector<std::uint32_t> FoodBagItems(Player* bot);

// Mode 2: a triggered cast of one checked index row's spell, chosen for the bot's own role and the category asked for (a
// weapon row casts on the main-hand item, and only when that weapon is of the family the row names; on the open-world
// levelling food path the food row may come from another role, #1074). The generated table is
// never accepted at this boundary: a row the startup check dropped is not in the index and cannot be cast. False when the
// mode is not Free for this bot, the map or the bot's state refuses (dead, in combat), the category is not due (already
// held, or a flask or elixir covers it), the index has no row for the role and category at the bot's level on a weapon the
// row fits, or the core refused the cast.
bool ApplyFree(Player* bot, ai::raidcons::Category category);

// Whether the category is held now: one of its rows' auras is on the bot (`auraId` names it), or, for `weapon`, the main
// hand carries one of the table's own weapon enchantments (`auraId` 0; a rogue poison or a shaman imbue does not count).
bool Held(Player* bot, ai::raidcons::Category category, std::uint32_t& auraId);

// Whether the open-world levelling food is held back right now (#1074 follow-up): a core with the food's item and spell but
// no Well Fed XP-boost script never grants the boost, so one meal buys a 30 s wait and then a 10 min hold of the whole food
// category, logged once per bot. Keeps the bot's watch up to date; false off the open-world levelling path's own gates (a
// caller asks it only after them).
bool LevellingFoodHeld(Player* bot);

// Records that the bot ate a levelling meal now (ApplyFree after its cast, the action's bag path after its use): the missing
// boost's 30 s wait starts here.
void NoteLevellingMeal(Player* bot);

// The categories due on this bot, as the table's words (flask, battle, guardian, food, weapon, scroll), in that order:
// what `.tb state` prints as `consmiss=`. Empty while the feature is off, every category's map gate refuses, the bot is
// dead or in combat, or it has no role. The food category may be due in the open world for a levelling bot, every role
// included: the table has food rows only for melee, ranged and caster, so a tank or healer bot eats the best one it meets
// the level of (#1074).
std::vector<std::string> MissingCategories(Player* bot);

// The slots the table declares uncovered for this bot's role, as the table's words, in the table's order: what `.tb
// state` prints as `consnotcovered=`. Empty while the feature is off or the bot has no role.
std::vector<std::string> NotCoveredCategories(Player* bot);

// One line for the boot log and the docs: "raid consumables: 15 rows, 15 kept, 4 uncovered (mode 0, dungeons no, free for
// owned no)".
std::string BootLine();
}
}
