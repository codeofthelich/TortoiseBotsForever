#!/usr/bin/env python3
"""Wiring pins for #22 round 2: the bot brain actually uses the due raid consumable.

Round 1 shipped the rules, the table and the read-outs (forever/tools/test_raid_consumable_policy.cpp and
test_raid_consumables_wiring.py pin those). This file pins the round-2 wiring that makes a raiding bot keep its buffs up:
  * the "raid consumables" strategy is non-combat only, fires "raid consumable due" (checked at most once every three
    seconds per bot: one action per 3 s, bounded for a forty-bot raid) and runs "raid consumable";
  * the action uses the item the bags already hold (mode 1: `RaidConsBagUseForCompat` -> the item-target use, and it
    never creates, stores, mails, sells or destroys an item), handing the equipped main hand as the target of a weapon
    stone or oil so the core accepts it; only for a bot whose own mode is 2 it casts the checked index row
    (`RaidConsApplyFreeCompat`): a player's bot without `FreeForOwned` stays in items mode, so a server that turns free
    mode on for everyone never gives an owner's bot something for nothing;
  * a use the game refuses waits on one named cooldown (`RefusedUseRetry`) instead of repeating every three seconds;
  * the bot's own state gates it: never in combat, never mid-cast, never dead, alive, on a map the category allows (a raid,
    a dungeon with the key, or the open world for the levelling food of #1074, never a battleground), and only in a group
    that holds a real player - except the open-world levelling food, which needs none;
  * a category is only taken when the table says it is due (a flask stacks with elixirs, so only the same category is
    exclusive), and a bot never drinks a consumable it does not own (mode 1 reads `BagUseFor`, whose ownership test is the
    item count);
  * the keys are registered in the full context headers, listed in the slice generator (and the generated context is
    current), the two new .cpp files are on the slice build list, and the slice factory adds the strategy only when
    `TortoiseBots.RaidConsumables` is not 0;
  * the docs say what the brain now does (the round-1 "bots do not use them yet" wording is gone).

Run: python3 -m unittest forever/tools/test_raid_cons_wiring.py
     RAIDCONS_MUTATE=1 python3 forever/tools/test_raid_cons_wiring.py   # must pass: every mutation is caught
"""
import os
import pathlib
import re
import subprocess
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
POLICY = "ai/playerbot/policy/raid/RaidConsumablePolicy.h"
HOST_H = "forever/src/host/TbRaidConsumables.h"
HOST = "forever/src/host/TbRaidConsumables.cpp"
COMPAT_F = "forever/src/host/TbRaidConsBridge.h"
STRATEGY_H = "ai/playerbot/strategy/generic/RaidConsumablesStrategy.h"
STRATEGY_CPP = "ai/playerbot/strategy/generic/RaidConsumablesStrategy.cpp"
ACTION_H = "ai/playerbot/strategy/actions/RaidConsumableAction.h"
ACTION_CPP = "ai/playerbot/strategy/actions/RaidConsumableAction.cpp"
TRIGGER_H = "ai/playerbot/strategy/triggers/RaidConsumableTrigger.h"
STRATEGY_CTX = "ai/playerbot/strategy/StrategyContext.h"
ACTION_CTX = "ai/playerbot/strategy/actions/ActionContext.h"
TRIGGER_CTX = "ai/playerbot/strategy/triggers/TriggerContext.h"
GENERATOR = "forever/tools/slice_gen_context.py"
SLICE_CTX = "forever/src/slice/SliceAiObjectContext.cpp"
FACTORY = "forever/src/slice/SliceAiFactory.cpp"
BUILD_LIST = "forever/SLICE-W4.txt"
FEATURES = "docs/play/features.md"
KNOWN = "docs/play/known-limitations.md"
CONFIG = "docs/server/configuration.md"

SOURCES = (POLICY, HOST_H, HOST, COMPAT_F, STRATEGY_H, STRATEGY_CPP, ACTION_H, ACTION_CPP, TRIGGER_H,
           STRATEGY_CTX, ACTION_CTX, TRIGGER_CTX, GENERATOR, SLICE_CTX, FACTORY, BUILD_LIST, FEATURES, KNOWN, CONFIG)


def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")


def sources():
    return {rel: read(rel) for rel in SOURCES}


def code_only(text):
    """The source without its comments: the pins below are about code, and a comment may name a ban word."""
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return "\n".join(line.split("//", 1)[0] for line in text.splitlines())


def func(text, signature):
    """The text of the function whose definition line contains `signature` (up to its closing brace)."""
    i = text.index(signature)
    j = text.index("{", i)
    depth = 0
    for k in range(j, len(text)):
        if text[k] == "{":
            depth += 1
        elif text[k] == "}":
            depth -= 1
            if depth == 0:
                return text[i:k + 1]
    raise AssertionError("unbalanced braces after %r" % signature)


def check_registry(src):
    assert 'creators["raid consumables"] = [](PlayerbotAI* ai) { return new RaidConsumablesStrategy(ai); };' in src[STRATEGY_CTX]
    assert "generic/RaidConsumablesStrategy.h" in src[STRATEGY_CTX]
    assert 'creators["raid consumable"] = [](PlayerbotAI* ai) { return new RaidConsumableAction(ai); };' in src[ACTION_CTX]
    assert '#include "RaidConsumableAction.h"' in src[ACTION_CTX]
    assert 'creators["raid consumable due"] = [](PlayerbotAI* ai) { return new RaidConsumableDueTrigger(ai); };' in src[TRIGGER_CTX]
    assert '#include "RaidConsumableTrigger.h"' in src[TRIGGER_CTX]


def check_generator_and_context(src):
    gen = src[GENERATOR]
    assert "RAIDCONS_KEYS = {" in gen
    assert '"strategy": "raid consumables"' in gen
    assert '"action": "raid consumable"' in gen
    assert '"trigger": "raid consumable due"' in gen
    assert "RAIDCONS_KEYS" in gen[gen.index("KEYS = _join("):]
    result = subprocess.run([sys.executable, str(ROOT / GENERATOR), "--check"], cwd=str(ROOT),
                            capture_output=True, text=True, timeout=300)
    assert result.returncode == 0, "SliceAiObjectContext.cpp is stale: %s%s" % (result.stdout, result.stderr)
    ctx = src[SLICE_CTX]
    assert 'creators["raid consumables"]' in ctx
    assert 'creators["raid consumable"]' in ctx
    assert 'creators["raid consumable due"]' in ctx


def check_build_list(src):
    lines = [line.strip() for line in src[BUILD_LIST].splitlines()]
    assert STRATEGY_CPP in lines, "%s is not on forever/SLICE-W4.txt" % STRATEGY_CPP
    assert ACTION_CPP in lines, "%s is not on forever/SLICE-W4.txt" % ACTION_CPP


def check_strategy_is_non_combat(src):
    header = code_only(src[STRATEGY_H])
    assert "class RaidConsumablesStrategy : public Strategy" in header
    assert "InitCombatTriggers" not in header
    body = func(code_only(src[STRATEGY_CPP]), "void RaidConsumablesStrategy::InitNonCombatTriggers(")
    assert '"raid consumable due"' in body
    assert '"raid consumable"' in body
    assert src[STRATEGY_CPP].count("InitCombatTriggers") == 0


def check_trigger_is_bounded(src):
    trigger = code_only(src[TRIGGER_H])
    assert 'Trigger(ai, "raid consumable due", 3)' in trigger
    body = func(trigger, "bool IsActive() override")
    assert "RaidConsDue(bot)" in body
    assert "TortoiseBots::raidcons::MissingCategories(bot)" in trigger


def check_factory_adds_it_behind_the_key(src):
    body = func(code_only(src[FACTORY]), "void AiFactory::AddDefaultNonCombatStrategies(")
    assert 'nonCombatEngine->addStrategy("raid consumables")' in body
    assert "raidcons::Enabled()" in body
    i = body.index("raidcons::Enabled()")
    guard = body.rfind("AtScopeExit", 0, i)
    assert guard >= 0, "the strategy must be added from a scope guard (after every class kit, whichever return it takes)"
    assert "host/TbRaidConsumables.h" in src[FACTORY]


def check_action_item_mode(src):
    code = code_only(src[ACTION_CPP])
    assert "ai::raidcons::ModeFromInt(static_cast<int>(TortoiseBots::raidcons::ModeFor(bot)), mode)" in code
    assert "tbhost::raidcons::BagUseFor(bot, " in code
    for word in ("StoreNewItem", "AddItem(", "StoreItem", "CreateItem", "MailDraft", "SellItem", "DestroyItem"):
        assert word not in code, "%s must never %s" % (ACTION_CPP, word)


def check_weapon_item_uses_the_main_hand_target(src):
    # Mode 1 must hand the equipped main hand to the item use: the core refuses a weapon enchant with no item target
    # (Spell::CheckCast, SPELL_FAILED_ITEM_NOT_FOUND) and the bag item would be tried again every three seconds.
    policy = code_only(src[POLICY])
    assert "enum class BagUseTarget" in policy
    assert "inline BagUseTarget BagUseTargetOf(Category category)" in policy
    assert "return category == Category::Weapon ? BagUseTarget::EquippedWeapon : BagUseTarget::Self;" in policy
    assert "struct BagUse" in policy
    assert "inline bool WeaponRowFits(WeaponFamily family, MainHand const& mainHand)" in policy
    assert "inline RowView const* BagRow(" in policy
    # The row rule needs the held item and, for a weapon row, the main hand's family.
    row_rule = func(policy, "inline RowView const* BagRow(")
    assert "!held(row.item)" in row_rule
    assert "if (category == Category::Weapon && !WeaponRowFits(row.weapon, mainHand))" in row_rule

    host = code_only(src[HOST])
    body = func(host, "ai::raidcons::BagUse BagUseFor(Player* bot, ai::raidcons::Category category)")
    # The weapon row's target is the equipped main hand, chosen through the same row rule as the free cast.
    assert "ai::raidcons::BagUseTargetOf(category)" in body
    assert "ai::raidcons::BagRow(role, category, bot->GetLevel()" in body
    assert "MainHandFacts(equipped)" in body
    assert "if (weaponUse)\n        use.target = equipped;" in body
    assert "return use;" in body

    compat = code_only(src[COMPAT_F])
    assert "inline ai::raidcons::BagUse RaidConsBagUseForCompat(Player* bot, int category)" in compat
    assert "TortoiseBots::raidcons::BagUseFor(" in compat

    action = func(code_only(src[ACTION_CPP]), "bool RaidConsumableAction::Execute(Event& event)")
    # The target travels with the item, and the bag item itself is cast: the item cheat's no-item shortcut refuses the
    # ration the bot really carries (#1074).
    assert "RaidConsBagItemForCompat" not in code_only(src[ACTION_CPP])
    assert "UseItem(event.GetOwner()" not in action
    assert "BagItemNotInTrade(bot, selectedItem)" in action
    trade = func(code_only(src[ACTION_CPP]), "Item* BagItemNotInTrade(Player* bot, uint32 itemId)")
    assert "item->IsInTrade()" in trade
    assert "tbhost::itemcast::CastItemSpell(ai, bot, spellId, selectedItem, 0," in action
    assert "bagItem, nullptr, nullptr, selectedTarget, foodOrDrink)" in action
    # The item use's own pause and food/drink classifier: a moving bot must not walk off mid-meal.
    assert "SetDuration(use.castDuration);" in action
    assert "tbhost::GetItemEffectCategory(tbhost::GetItemEffectBySlot(proto, 0))" in action
    pick = func(code_only(src[ACTION_CPP]), "bool RaidConsumableAction::Pick()")
    assert "tbhost::raidcons::BagUseFor(bot, category)" in pick
    assert "selectedTarget = use.target;" in pick


def check_refused_use_waits_on_one_cooldown(src):
    policy = code_only(src[POLICY])
    assert 'inline constexpr char const* kRefusedUseRetryKey = "raid consumable retry cd ";' in policy
    assert "inline constexpr std::uint32_t kRefusedUseRetryMs = " in policy
    assert "struct RefusedUseRetry" in policy
    assert "bool Ready(std::uint32_t now) const" in policy
    assert "void Refused(std::uint32_t now)" in policy

    action = code_only(src[ACTION_CPP])
    assert "ai::raidcons::kRefusedUseRetryKey" in action
    pick = func(action, "bool RaidConsumableAction::Pick()")
    assert "RetryReady(category, 0)" in pick, "a free mode category waits on its own cooldown"
    assert "if (!use.item || !RetryReady(category, use.item))" in pick, "an item mode row waits on its item's cooldown"
    execute = func(action, "bool RaidConsumableAction::Execute(Event& event)")
    assert "RetryRefused(category, 0)" in execute, "a refused free cast must start its category's cooldown"
    assert "RetryRefused(selectedCategory, selectedItem)" in execute, "a refused item use must start its item's cooldown"
    assert 'GetValue<int32>("manual int"' in action


def check_action_free_mode_is_the_bots_own(src):
    code = code_only(src[ACTION_CPP])
    assert "ai::raidcons::ModeFromInt(static_cast<int>(TortoiseBots::raidcons::ModeFor(bot)), mode)" in code
    free = code.index("tbhost::raidcons::ApplyFree(bot, ")
    assert code.rindex("if (mode == ai::raidcons::Mode::Free)", 0, free) >= 0
    # The free cast is gated by the bot's own mode, never by the configured one: an owned bot without the opt-in is in
    # items mode and its bags pay.
    body = func(code_only(src[HOST]), "ai::raidcons::Mode ModeFor(Player* bot)")
    assert "ai::raidcons::EffectiveMode(config.mode, pool, owned, config.freeForOwned)" in body


def check_state_gates(src):
    code = code_only(src[ACTION_CPP])
    assert "bot->IsInCombat()" in code
    assert "bot->IsAlive()" in code
    assert "bot->IsNonMeleeSpellCast(" in code
    # The due list itself refuses combat, death, the wrong map and a group without a real player.
    body = func(code_only(src[HOST]), "std::vector<std::string> MissingCategories(Player* bot)")
    assert "!bot->IsAlive() || bot->IsInCombat()" in body
    # The map gate is per category (#1074): the food category may be due in the open world for a levelling bot.
    assert "CategoryMapAllows(bot, category)" in body


def check_map_gate(src):
    policy = code_only(src[POLICY])
    body = func(policy, "inline bool MapAllowed(")
    assert "if (bg)\n        return false;" in body
    # The per-category rule (#1074): only FOOD reaches the open world, and only below the cap with the key on.
    category = func(policy, "inline bool CategoryMapAllowed(")
    assert "if (category != Category::Food)" in category
    assert "levellingFood && belowMaxLevel && worldMap && !raid && !dungeon && !bg" in category
    host_category = func(code_only(src[HOST]), "bool CategoryMapAllows(Player* bot, ai::raidcons::Category category)")
    assert "ai::raidcons::CategoryMapAllowed(" in host_category
    assert "map->IsRaid(), map->IsDungeon()," in host_category
    assert "map->IsBattleground()" in host_category
    # An arena is none of raid, dungeon or battleground in the core's map types: the open world is IsWorldMap only.
    assert "map->IsWorldMap()" in host_category
    host_open = func(code_only(src[HOST]), "bool OpenWorldLevellingFood(Player* bot, ai::raidcons::Category category)")
    assert "!map->IsWorldMap()" in host_open
    host_body = func(code_only(src[HOST]), "bool MapAllows(Player* bot)")
    assert "CategoryMapAllows(bot, ai::raidcons::Category::Food)" in host_body


def check_group_gate(src):
    assert "bool GroupHasRealPlayer(Player* bot);" in src[HOST_H]
    body = func(code_only(src[HOST]), "bool GroupHasRealPlayer(Player* bot)")
    assert "GetMembers()" in body
    assert "BotMgr::Instance().IsBot(" in body
    assert "inline std::vector<int> RaidConsDueCompat(Player* bot)" in src[COMPAT_F]
    # A real player's group is the raid/dungeon ticket; the open-world levelling food of #1074 needs none.
    compat = code_only(src[COMPAT_F])
    assert "bool const grouped = TortoiseBots::raidcons::GroupHasRealPlayer(bot);" in compat
    # The early exit (no group and no open-world food: nothing is ever due) and the per-category group filter.
    assert "if (!grouped && !TortoiseBots::raidcons::OpenWorldLevellingFood(bot, ai::raidcons::Category::Food))" in compat
    assert "if (!grouped && !TortoiseBots::raidcons::OpenWorldLevellingFood(bot, category))" in compat
    assert "bool OpenWorldLevellingFood(Player* bot, ai::raidcons::Category category);" in src[HOST_H]
    trigger = code_only(src[TRIGGER_H])
    assert "OpenWorldLevellingFood(bot, category)" in trigger


def check_owned_items_only(src):
    body = func(code_only(src[HOST]), "ai::raidcons::BagUse BagUseFor(Player* bot, ai::raidcons::Category category)")
    assert "bot->GetItemCount(item, false) != 0" in body
    assert "ai::raidcons::BagRow(role, category, bot->GetLevel()" in body
    # A refused food must not hide another table food the bags hold (#1074): the host lists every food the bags hold, and
    # the action walks the list through the item precheck, holding a refused one on its own cooldown.
    foods = func(code_only(src[HOST]), "std::vector<std::uint32_t> FoodBagItems(Player* bot)")
    assert "ai::raidcons::OpenWorldFoodRole(" in foods
    # A food whose buff is already on the bot is skipped: eating it only refreshes the aura and carries no XP boost.
    assert "row.aura != 0 && bot->HasAura(row.aura)" in foods
    pick = func(code_only(src[ACTION_CPP]), "bool RaidConsumableAction::Pick()")
    assert "tbhost::raidcons::FoodBagItems(bot)" in pick
    assert "if (UseItemIdAction::isPossible())" in pick
    assert "RetryRefused(category, item);" in pick


def check_well_fed_suppresses_outdoor_food(src):
    host = code_only(src[HOST])
    body = func(host, "bool WellFedXpBoostActive(Player* bot)")
    assert "ai::raidcons::kWellFedXpBoostAura" in body
    assert "bot->HasAura(" in body
    # The core only grants the +5% kill XP when its own player condition holds: no meal for a boost it will not give.
    assert "ConditionMgr::IsPlayerMeetingCondition(bot, 142418)" in func(host, "bool WellFedXpGranted(Player* bot)")
    # A world map answers the food question before the raid-wide work, on that boost and never on a stat aura the bot
    # already carries (#1074).
    missing = func(host, "std::vector<std::string> MissingCategories(Player* bot)")
    assert "map->IsWorldMap()" in missing
    assert "WellFedXpGranted(bot)" in missing
    assert "WellFedXpBoostActive(bot)" in missing
    assert "missing.push_back(ai::raidcons::CategoryWord(Category::Food));" in missing
    # Both use paths re-check the same rule, and the free cast skips the stat-aura due test for the outdoor food.
    for fn in ("std::vector<std::uint32_t> FoodBagItems(Player* bot)", "bool ApplyFree(Player* bot, ai::raidcons::Category category)"):
        assert "WellFedXpGranted(bot)" in func(host, fn), fn
    apply = func(host, "bool ApplyFree(Player* bot, ai::raidcons::Category category)")
    assert "for (Role candidate : { role, best," in apply
    assert "indexViews.data(), indexViews.size(), true)" in apply
    policy = code_only(src[POLICY])
    assert "inline constexpr std::uint32_t kWellFedXpBoostAura = 1243969;" in policy


def check_compat_twin_is_inert(src):
    # The Turtle build has no Define.h on its include path (a bare core include there is a fatal error), so the twin must
    # stand on the standard library alone: this round's first Turtle build stopped on exactly that.
    assert '#include "Define.h"' not in src[COMPAT_T]
    assert "inline std::vector<int> RaidConsDueCompat(Player*)" in src[COMPAT_T]
    assert "return {};" in func(src[COMPAT_T], "inline std::vector<int> RaidConsDueCompat(Player*)")
    for name in ("inline int RaidConsModeForCompat(Player*)", "inline ai::raidcons::BagUse RaidConsBagUseForCompat(Player*, int)",
                 "inline bool RaidConsApplyFreeCompat(Player*, int)"):
        assert name in src[COMPAT_T]
    assert "return {};" in func(src[COMPAT_T], "inline ai::raidcons::BagUse RaidConsBagUseForCompat(Player*, int)")


def check_docs_match_the_wiring(src):
    assert "do not use them yet" not in src[FEATURES]
    assert "TortoiseBots.RaidConsumables" in src[FEATURES]
    assert "a bot does not use or cast one yet" not in src[KNOWN]
    assert "real player's group" in src[CONFIG]


def check_levelling_food_holds_without_the_boost(src):
    # A core with the levelling food's item and spell but not the Well Fed XP-boost script never puts the boost on: the
    # food would be eaten on every three-second trigger and two foods would alternate. One meal buys a 30 s wait and then
    # a 10 min hold, logged once per bot (#1074 follow-up).
    policy = code_only(src[POLICY])
    assert "inline constexpr std::uint32_t kWellFedBoostWaitMs = 30000;" in policy
    assert "inline constexpr std::uint32_t kLevellingFoodHoldMs = 600000;" in policy
    assert "struct LevellingFoodWatch" in policy
    assert "bool& logNow" in func(policy, "inline bool LevellingFoodAllowed(")
    assert "inline void NoteLevellingMeal(LevellingFoodWatch& w, std::uint32_t nowMs)" in policy

    assert "bool LevellingFoodHeld(Player* bot);" in src[HOST_H]
    assert "void NoteLevellingMeal(Player* bot);" in src[HOST_H]
    host = code_only(src[HOST])
    held = func(host, "bool LevellingFoodHeld(Player* bot)")
    assert "LevellingFoodAllowed(" in held
    assert "WellFedXpBoostActive(bot)" in held
    assert "getMSTime()" in held
    # One line per bot, never one per trigger; it names the missing boost and the hold it starts.
    assert "ate levelling food but no Well Fed XP boost came within 30 s: the levelling food waits 10 min" in held

    # The three open-world gates hold the food while the watch says so, and ask the watch before the boost: a gate that
    # short-circuits on the boost first never lets the watch see it, so the meal stamp survives and, once the boost
    # expires, the bot logs "no boost came" and holds the food for ten minutes on a core where it works.
    for fn in ("ai::raidcons::BagUse BagUseFor(Player* bot, ai::raidcons::Category category)",
               "bool ApplyFree(Player* bot, ai::raidcons::Category category)",
               "std::vector<std::string> MissingCategories(Player* bot)"):
        body = func(host, fn)
        assert "LevellingFoodHeld(bot)" in body, fn
        watch = body.index("LevellingFoodHeld(bot)")
        assert watch < body.index("WellFedXpGranted(bot)"), fn
        assert watch < body.index("WellFedXpBoostActive(bot)"), fn

    # A meal is recorded only on the open-world path and only after the cast went through.
    execute = func(code_only(src[ACTION_CPP]), "bool RaidConsumableAction::Execute(Event& event)")
    assert "TortoiseBots::raidcons::NoteLevellingMeal(bot);" in execute
    cast = execute.index("if (use.cast)")
    note = execute.index("TortoiseBots::raidcons::NoteLevellingMeal(bot);", cast)
    assert execute.index("SetDuration(use.castDuration);", cast) > note
    assert "selectedCategory == static_cast<int>(ai::raidcons::Category::Food)" in execute[cast:note]
    assert "TortoiseBots::raidcons::OpenWorldLevellingFood(bot, ai::raidcons::Category::Food)" in execute[cast:note]


CHECKS = {
    "registry": check_registry,
    "generator": check_generator_and_context,
    "build-list": check_build_list,
    "non-combat": check_strategy_is_non_combat,
    "bounded": check_trigger_is_bounded,
    "factory": check_factory_adds_it_behind_the_key,
    "item-mode": check_action_item_mode,
    "weapon-target": check_weapon_item_uses_the_main_hand_target,
    "refused-cooldown": check_refused_use_waits_on_one_cooldown,
    "owned-free": check_action_free_mode_is_the_bots_own,
    "state-gates": check_state_gates,
    "map-gate": check_map_gate,
    "group-gate": check_group_gate,
    "owned-items": check_owned_items_only,
    "twin": check_compat_twin_is_inert,
    "docs": check_docs_match_the_wiring,
    "well-fed": check_well_fed_suppresses_outdoor_food,
    "levelling-hold": check_levelling_food_holds_without_the_boost,
}


class RaidConsumablesWiring(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.src = sources()

    def test_the_keys_are_registered_in_the_full_context_headers(self):
        check_registry(self.src)

    def test_the_slice_generator_knows_the_keys_and_the_context_is_generated(self):
        check_generator_and_context(self.src)

    def test_the_new_translation_units_are_on_the_slice_build_list(self):
        check_build_list(self.src)

    def test_the_strategy_is_non_combat_only(self):
        check_strategy_is_non_combat(self.src)

    def test_the_trigger_checks_at_most_once_every_three_seconds(self):
        check_trigger_is_bounded(self.src)

    def test_the_factory_adds_the_strategy_only_behind_the_key(self):
        check_factory_adds_it_behind_the_key(self.src)

    def test_mode_1_uses_the_bag_item_and_creates_nothing(self):
        check_action_item_mode(self.src)

    def test_mode_1_weapon_rows_target_the_equipped_main_hand(self):
        check_weapon_item_uses_the_main_hand_target(self.src)

    def test_a_refused_use_waits_on_one_named_cooldown(self):
        check_refused_use_waits_on_one_cooldown(self.src)

    def test_mode_2_is_the_bots_own_mode_and_owned_bots_need_the_opt_in(self):
        check_action_free_mode_is_the_bots_own(self.src)

    def test_combat_death_and_mid_cast_gate_the_action(self):
        check_state_gates(self.src)

    def test_the_map_gate_keeps_battlegrounds_out(self):
        check_map_gate(self.src)

    def test_a_real_player_must_be_in_the_group(self):
        check_group_gate(self.src)

    def test_mode_1_never_drinks_an_item_the_bot_does_not_own(self):
        check_owned_items_only(self.src)

    def test_the_docs_describe_the_wiring(self):
        check_docs_match_the_wiring(self.src)

    def test_a_well_fed_aura_suppresses_the_outdoor_food(self):
        check_well_fed_suppresses_outdoor_food(self.src)

    def test_the_levelling_food_waits_when_the_boost_script_is_missing(self):
        check_levelling_food_holds_without_the_boost(self.src)


# (name, check, source, old, new): one source mutation the named check must reject.
MUTATIONS = (
    ("owned-free", "owned-free", HOST,
     "ai::raidcons::EffectiveMode(config.mode, pool, owned, config.freeForOwned)",
     "config.mode"),
    ("bg-allowed", "map-gate", POLICY,
     "if (bg)\n        return false;",
     "if (false)\n        return false;"),
    ("any-bag-item", "owned-items", HOST,
     "bot->GetItemCount(item, false) != 0",
     "true"),
    ("no-group-gate", "group-gate", COMPAT_F,
     "if (!grouped && !TortoiseBots::raidcons::OpenWorldLevellingFood(bot, ai::raidcons::Category::Food))",
     "if (false)"),
    ("no-cast-guard", "state-gates", ACTION_CPP,
     "bot->IsNonMeleeSpellCast(",
     "false && ("),
    ("weapon-no-target", "weapon-target", HOST,
     "if (weaponUse)\n        use.target = equipped;",
     "if (false)\n        use.target = equipped;"),
    ("target-every-category", "weapon-target", HOST,
     "if (weaponUse)\n        use.target = equipped;",
     "use.target = equipped;"),
    ("weapon-null-target-path", "weapon-target", ACTION_CPP,
     "bagItem, nullptr, nullptr, selectedTarget, foodOrDrink)",
     "bagItem, nullptr, nullptr, nullptr, foodOrDrink)"),
    ("weapon-family-ignored", "weapon-target", POLICY,
     "if (category == Category::Weapon && !WeaponRowFits(row.weapon, mainHand))",
     "if (false)"),
    ("pick-ignores-retry", "refused-cooldown", ACTION_CPP,
     "if (!use.item || !RetryReady(category, use.item))",
     "if (!use.item)"),
    ("no-refused-cooldown", "refused-cooldown", ACTION_CPP,
     "RetryRefused(selectedCategory, selectedItem)",
     "no_retry_getter(selectedCategory, selectedItem)"),
    ("food-hold-dropped", "levelling-hold", HOST,
     "|| LevellingFoodHeld(bot)",
     "|| false"),
    ("no-levelling-meal-note", "levelling-hold", ACTION_CPP,
     "TortoiseBots::raidcons::NoteLevellingMeal(bot);",
     ""),
    ("food-hold-after-boost-check", "levelling-hold", HOST,
     "(LevellingFoodHeld(bot) || !WellFedXpGranted(bot) || WellFedXpBoostActive(bot))",
     "(!WellFedXpGranted(bot) || WellFedXpBoostActive(bot) || LevellingFoodHeld(bot))"),
)


def run_mutations():
    base = sources()
    failed = []
    for name, check, rel, old, new in MUTATIONS:
        if old not in base[rel]:
            failed.append("%s: target text not found in %s" % (name, rel))
            continue
        mutated = dict(base)
        mutated[rel] = base[rel].replace(old, new, 1)
        try:
            CHECKS[check](mutated)
        except AssertionError:
            print("MUTATION CAUGHT: %s" % name)
            continue
        failed.append("%s: mutation was NOT caught" % name)
    if failed:
        print("MUTATE FAIL:\n  " + "\n  ".join(failed))
        return 1
    print("MUTATE OK: %d/%d mutations caught" % (len(MUTATIONS), len(MUTATIONS)))
    return 0


if __name__ == "__main__":
    if os.environ.get("RAIDCONS_MUTATE") == "1" or "--mutate" in sys.argv:
        sys.exit(run_mutations())
    unittest.main()
