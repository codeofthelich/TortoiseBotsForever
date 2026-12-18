#!/usr/bin/env python3
"""Generates forever/src/slice/SliceAiObjectContext.cpp (FOREVER-SLICE1-SPEC section 4, package R2; slice 2 keys added in R3).

    python3 forever/tools/slice_gen_context.py            # rewrite the file
    python3 forever/tools/slice_gen_context.py --check    # exit 1 when the file on disk differs from what would be written
    python3 forever/tools/slice_gen_context.py --report   # also list registered classes whose .cpp is not in SLICE2.txt

The key lists are SLICE_KEYS below (the spec's lists, corrected against the code). For each key the creator text is
copied byte for byte from the full build's context header, inside a context class of the same shape (same
shared/siblings flags). The headers of the classes the creators build are found by scanning ai/playerbot for the class
definition, so the slice file includes only what it registers. slice_registry_check.py proves the copy is faithful.
"""
import os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import slice_registry_check as chk  # noqa: E402

ROOT = chk.ROOT
OUT = chk.SLICE_CTX

# The spec's lists (FOREVER-SLICE1-SPEC section 4). Differences from the spec are recorded in
# forever/docs/SLICE1-R2-NOTES.md; at the time of writing there are none.
# Slice 2 (R3, decision D6): SLICE2_KEYS below are the 69 keys of forever/docs/SLICE2-KEYS.md, added to the slice-1 lists.
SLICE_KEYS = {
    "strategy": "dps assist, close, follow, guard, no aoe, auto cc",
    "action": "melee, reach melee, follow, stop follow, dps assist, select new target, reach leader, set combat state, "
              "set non combat state, set dead state, interrupt current spell, formation station, guard chat shortcut, guard, stance",
    "trigger": "combat start, combat end, death, enemy out of melee, invalid target, in pve, in pvp, in raid fight, "
               "often, very often, random, critical health, almost full health, low health, target critical health, "
               "light rage available, medium rage available, high rage available, melee light aoe, melee medium aoe, "
               "melee high aoe, melee very high aoe, ranged light aoe, ranged medium aoe, not dps target active, "
               "update follow, stop follow, master target active, out of free move range, formation station",
    "value": "action useful, add hazard, and, aoe count, aoe heal, aoe position, attack target, "
             "attacker of non-tank target, attackers, attackers count, attackers targeting me, automated attack target, "
             "bag space, balance, behind, can free move, cc target, closest attacker targeting me, collision, combat, "
             "combat start time, combo, corpse run, current cc target, current target, dead, death count, distance, "
             "dps aoe target, dps target, duel target, durability, durability inventory, enemy healer target, energy, "
             "estimated group dps, explicit attack target, facing, focus heal targets, follow target, formation, "
             "formation position, free move center, free move range, future travel destinations, group, group and, group members, group or, "
             "group ready, has aggro, has area debuff, has attackers, has mana, has strategy, has totem, hazards, "
             "health, ignore rpg target, incoming damage, inside target, interrupt target, invalid target, "
             "inventory items, item count, item for spell, last area trigger, last long move, last movement, "
             "last spell cast, last spell cast time, last taxi, leader travel target, lowest durability, main tank, "
             "mana, mana save level, manual bool, manual follow target, manual int, manual saved int, manual string, "
             "manual time, master target, mounted, move style, moving, my attacker count, my threat, nearest adds, "
             "nearest area triggers no los, nearest damaging traps, nearest dynamic objects no los, nearest friendly players, nearest game objects, "
             "nearest game objects no los, nearest npcs, nearest stealthed units, neglect threat, new player nearby, "
             "old target, party member to protect, party member to remove roots, party member without aura, "
             "party member without my aura, party tank without aura, pet target, pos, position, possible adds, "
             "possible attack targets, possible targets, possible targets no los, possible triggers, pull target, rage, "
             "random bot update, range, rpg target, rti, rti cc, rti cc target, rti target, run cc family, self target, "
             "skip spells list, snare target, spell cast useful, spell id, stance, stay time, stored hazards, swimming, "
             "talent spec, tank target, tank threat, tank to remove roots, threat, travel target, trigger active, "
             "trinkets on use, wait for attack time",
}
SLICE2_KEYS = {
    "strategy": "ranged, food, loot, cast time, default, heal interrupt",
    "action": "reach spell, reach party member to heal, flee, shoot, drink, food, use, loot, open loot, move to loot, "
              "add all loot, store loot",
    "trigger": "enemy out of spell, enemy too close for spell, enemy five yards, medium mana, no mana, high mana, "
               "medium health, healer should attack, healer should wand, melee medium aoe and healer should attack, "
               "medium threat, target of attacker, party member critical health, party member low health, "
               "party member medium health, party member almost full health, party member to heal out of spell range, "
               "group heal setting, medium group heal setting, resume drink, resume eat, loot available, can loot, "
               "far from loot target, timer, loot response, heal target full health",
    "value": "party member to heal, party member to dispel, buff targets, patchwerk soaker to shield, drink duration, "
             "eat duration, drink unfinished, rest to full, should drink, should eat, spell ready, custom position, "
             "nearest npcs no los, loot target, available loot, has available loot, can loot, always loot list, "
             "skip loot list, should loot object, stack space for item, force item usage, nearest corpses, "
             "loot strategy, should get money, inventory item ids, incoming heals",
}
# Slice 3 (porting worker, FOREVER-SLICE3-SPEC section 3, listed with creator file:line in forever/docs/SLICE3-KEYS.md): the tank, the pull, the stay
# and wait strategies and the order actions. Keys the spec deliberately leaves out: `chat` (the three pull rows are in PULL_KEYS).
SLICE3_KEYS = {
    "strategy": "tank assist, threat, stay, free, passive, tank face, wait for attack",
    "action": "tank assist, stay, return to stay position, pull my target, end pull, pull start, pull action, pull end, reach pull, "
              "release pull hold, return to pull position, wait for attack keep safe distance, tank face away, set facing, "
              "successor white cap noop, threat reset white stop noop, attack my target, attack rti target, follow chat shortcut, "
              "stay chat shortcut, follow target",
    "trigger": "tank assist, lose aggro, has aggro, party member attacked, protect party member, blessing of protection target, tank face needed, high threat, "
               "return to stay position, pull start, pull end, pull hold expired, pull anchor done, return to pull position, "
               "wait for attack safe distance, successor white cap, threat reset white stop",
    "value": "master position, blessing of protection target",
}
# Slice 4 (package P4, FOREVER-SLICE4-SPEC section 3, listed with creator file:line in forever/docs/SLICE4-P-NOTES.md section 4): death and resurrection. Left out on
# purpose (each one does less): repop, spirit healer, should spirit healer, find corpse, revive from corpse, corpse near, dead (trigger),
# falling far, move long stuck, bg reset objective force, corpse run, resurrect request (the host calls the action), area trigger, reach area trigger,
# within area trigger, use meeting stone, summon.
SLICE4_KEYS = {
    "strategy": "dead",
    "action": "auto release, accept resurrect, release, reach party member to resurrect, self resurrect",
    "trigger": "party member dead, resurrect",
    "value": "party member to resurrect",
}
# `behind` (the rogue kit's strategy, SetBehindCombatStrategy) and the three keys it fires (`set behind`, `rear flank`, `rear flank needed`) are NOT in the spec's table
# (its closure read only the mage and rogue folders, not the kit): H8 adds them because the spec's rogue kit names `behind` (section 2) and section 5 relies on it.
# Slice 8 (package H8, FOREVER-SLICE-MAGE-ROGUE-SPEC section 3 "Registry keys", forever/docs/SLICE8-K-NOTES.md "Needs from H8"; listed with creator file:line in
# forever/docs/SLICE8-H-NOTES.md): the keys the compiled mage and rogue contexts and their kits name that the slice did not register yet. The give-item values
# (`party member without item/food/water`) are not in the spec's table but `give food`/`give water` read them (K8 notes). Left unregistered on purpose (each one does
# less): apply oil, throw grenade, oil of immolation, thistle tea (item casts); enemy flagcarrier near, player has flag, enemy player target, has enemy player targets
# (PvP); grind target (the stealth trigger then reads `dps target` only); no blink instance; hemorrhage back/front (no context defines them).
SLICE8_KEYS = {
    "strategy": "hold position, behind",
    "action": "give food, give water, cancel channel, set behind, rear flank, reach cc",
    "trigger": "give food, give water, low mana, enemy ten yards, enemy is close, behind target, not behind target, high energy available, "
               "no energy available, has aggro in raid group, rear flank needed",
    "value": "party member without item, party member without food, party member without water",
}
# Slice 10 (package H10, FOREVER-SLICE10-HYBRIDS-SPEC section 3 "Registry keys", forever/docs/SLICE10-K-NOTES.md section 4; listed with creator file:line in
# forever/docs/SLICE10-H-NOTES.md): the keys the compiled druid, paladin and shaman contexts and their kits name that the slice did not register yet. `low mana` and
# `enemy is close` are not in the spec's table but the restoration shaman (`low mana`) and the holy paladin (`enemy is close`) kits fire them (K10 notes: also on
# slice 8's list, listed once). Left unregistered on purpose (each one does less): travel target traveling, enemy player
# target, has enemy player targets, grind target; enemy flagcarrier near, player has flag, new pet, has (greater) blessing of salvation, resist aura swap over, not
# sensing undead, kick, aquatic form; apply oil/stone, oil of immolation, throw grenade, mana/stoneshield potion, remove (greater) blessing of salvation, set pet stance,
# sense undead, switch to melee/ranged, cancel channel, powershift, reach party member for totem (no totem order). Cat, balance, enhancement, elemental and the Turtle
# shaman tank kit are out of the slice (D2), so behind target / not behind target (the feral dps) stay out too. `restore spec aura` (the spec's table lists it) is NOT registered:
# its class RestoreSpecAuraAction is defined in strategy/actions/DungeonActions.cpp (1,036 lines of raid and dungeon actions, not in the list: the option-ON link failed with
# `undefined vtable for ai::RestoreSpecAuraAction`), and its only trigger `resist aura swap over` is on the unregistered list, so the action could never fire.
SLICE10_KEYS = {
    "strategy": "",
    "action": "move out of enemy contact",
    "trigger": "enemy too close for melee, not facing target, rooted, party member rooted, tank rooted, enough mana, healer low mana, medium aoe heal, "
               "chain heal in reach, wild growth in reach, "
               "ranged medium aoe and healer should attack, target of attacker close, loose adds near, low mana, enemy is close",
    "value": "has own totem, have any own totem, possible attack targets count, revive targets, boost targets, healer low mana",
}
# Slice 11 (package H11, FOREVER-SLICE11-PETS-SPEC sections 3 and 10, listed with creator file:line in forever/docs/SLICE11-NOTES.md section 5): the generic pet keys the hunter and
# warlock kits fire, and the hunter's dead-zone and range keys. Left unregistered on purpose (each one makes the bot do less, spec section 3): the chat `tame` action and
# trigger (TameAction.cpp stays out), `flee with pet`, `boss tactics seek pet`, `thaddius *`, the `choice pet` / `choice sting` / `choice aspect` rows
# (so `.bot choice` stays off, as S10 D5), `apply oil`, `apply stone`, `equip upgrades`, `dispel enrage` (Tranquilizing Shot is level 60), `player has flag`,
# `warlock spread attacker my aura` (the raid DoT spread), `aoe fear`. `pet target` is registered since slice 1. `nearest stealthed unit` is registered:
# it is the single-unit form of `nearest stealthed units` (NearestStealthedSingleUnitValue, values/NearestUnitsValue.h), and the hunter's
# `stealthed nearby` trigger and its `flare` action read it, so with only the list form in the context the trigger read the missing-value
# stand-in (null) and the row never fired.
SLICE11_KEYS = {
    "strategy": "",
    "action": "initialize pet, toggle pet spell, set pet stance, pet attack, pet, cancel channel, switch to melee, switch to ranged",
    "trigger": "no pet, has pet, new pet, pet attack, pet, enemy ten yards, enemy fifteen yards, low mana, target of attacker close, has aggro in raid group",
    "value": "pet dead, pet happy, active spell, nearest stealthed unit",
}
# World-life slice W1 (FOREVER-W1-W6A-SPEC section 1.3, forever/docs/W1-NOTES.md): the grind target value and its strategy, the
# actions and triggers of the open-world dead kit, and the graveyard values. Left out of the free kit on purpose (each one does less, spec
# section 1.3): `rpg`, `tfish`, `maintenance`, `attack tagged`, `start duel`, `group`, `guild` (the collision keys are in
# COLLISION_KEYS, which a player can add, still not part of the free kit); the travel keys are TRAVEL_KEYS below and `travel`
# is in the free kit, `rpg` is added by the factory under AutoDoQuests (LIFE_* keys); `need for quest` (false), `enemy flag
# carrier`; the battleground reset action and the `falling far` / `val::gt32::*` triggers (the host's ghost rescue covers
# the first; the stuck triggers are STUCK_KEYS).
W1_KEYS = {
    "strategy": "grind",
    "action": "attack anything, avoid elite, idle wander, find corpse, revive from corpse, spirit healer",
    "trigger": "no target, dangerous elite near, dead, corpse near, val",
    "value": "grind target, can fight elite, dangerous elite, graveyard, best graveyard, should spirit healer, can move around",
}
# World slice W0-A (FOREVER-W0-W4-SPEC.md, round W0-A): the pool composes and creates characters host-side (host/pool), so it registers
# no context key. The block stands so the later W0 rounds and W4 add theirs next to it instead of starting a second list.
WL0_KEYS = {
    "strategy": "",
    "action": "",
    "trigger": "",
    "value": "",
}


def _join(*ds):
    # One entry per key and kind: a key two slice lists both name (slice 8's and slice 10's `low mana`, `enemy is close`) is
    # registered once, in the order of the first list that names it.
    out = {}
    for k in SLICE_KEYS:
        seen = []
        for d in ds:
            for x in d[k].split(","):
                x = x.strip()
                if x and x not in seen:
                    seen.append(x)
        out[k] = seen
    return out
# Slice 9 (package L9, FOREVER-SLICE9-SPEC section 6, listed with creator file:line in forever/docs/SLICE9-L-NOTES.md): item loot and group loot rolls. The
# `roll` strategy is the one whose `very often` trigger fires `auto loot roll`; `loot start roll` / `loot vote` are the pass-through names of the
# `default` strategy (WorldPacketHandlerStrategy::supported), fed by the poll of TbLootRollHelpers.h. Piece C feeds `loot roll won` from the PollRollWon
# host poll (forever/src/host/TbRollWon.*): it remembers the bot's open rolls and raises the event once when a roll disappears with the bot as
# winner, so `log roll won` logs the win and the already-registered `equip upgrades` action equips it when it is an upgrade. Still left out on
# purpose (each one does less): `delayed roll`, `equip upgrades` (fed by the maintenance strategy, W6_KEYS), `item push result` (fed by the same
# strategy's bag-generation poll); the item usage value's own dependencies (mount list, free money for): their absence
# reads as the empty value, so no mount or purchase is planned. Its craft keys (`craft spells`, `should craft spell`)
# are registered with the town role-play steps in RPG_TOWN_KEYS.
SLICE9_KEYS = {
    "strategy": "roll",
    "action": "loot start roll, loot vote, loot roll, auto loot roll, roll, release loot, log roll won",
    "trigger": "loot start roll, loot vote, loot roll, loot roll won",
    "value": "active rolls, seen need rolls, pending won loot, item usage, skip go loot list",
}
# W6a (package E6): auto-equip upgrades for every bot (`equipment audit` 300 s + `item push result` bag-generation poll); commanded bots self-equip iff ClaimedBotSelfEquip.
# Pool gear top-up rides the same `equipment audit` row (PoolGearTopUpAction.cpp, AiPlayerbot.PoolGearTopUpOnLevel): its gear pass is
# the host's W6b gear index, so only a masterless pool bot with the knob on does anything.
# `use random recipe` and `use random quest item` are R3A_KEYS; `open random item` and `auto complete quest` stay out (see
# R3A_KEYS and the note above W2_KEYS).
# `disenchant random item` / `enchant random item` stay out on purpose: TbHostProfessionUpkeep already does both for the bots the
# design gives the upkeep to (free bots, gated by TortoiseBots.World.Disenchant / .EnchantGear), while the slice gives `maintenance`
# to every bot, so the legacy rows would also dismantle a commanded player's loot and spend its reagents outside those switches (TB
# adds maintenance only to a bot without a live master; their isUseful has no master gate). The enchant row's `has reagents for`
# read is served by REAGENT_KEYS; the exclusion still stands on the upkeep rule above.
W6_KEYS = {
    "strategy": "maintenance",
    "action": "equip upgrades, pool gear top up",
    "trigger": "equipment audit, item push result",
    "value": "",
}
# The milestone gear table (`AiPlayerbot.GearProgressionSystem.Enable`, off by default) rides the same
# `equipment audit` row. The action is one of the two the maintenance strategy fires against it; its gate
# (level 60 pool bot, real-player master, grouped, not a hire or a claimed bot) is in
# runtime/policy/gear/GearProgressionPolicy.h, so the other bots pay one cheap check per audit.
GEAR_PROGRESSION_KEYS = {
    "strategy": "",
    "action": "update gear",
    "trigger": "",
    "value": "",
}
# Level-up money top-up (AiPlayerbot.PoolMoneyTopUp): the `levelup` packet asks for it next to the gear top-up in
# WorldPacketHandlerStrategy.cpp. The action only touches a masterless pool bot and only once per level; the pure
# floor/cap rule is runtime/PoolMoneyTopUpPolicy.h.
MONEY_TOPUP_KEYS = {
    "strategy": "",
    "action": "pool money top up",
    "trigger": "",
    "value": "",
}
# Two more keys the compiled strategies fire stay out for a proved reason, not by oversight.
# `auto complete quest` (AutoCompleteQuestAction.cpp): its completing list holds only the placeholder quest 0, so it can act only
# through the `quest` cheat. The slice never registers the action (its key is not in SliceActionContext), and the quest objective
# credits it calls (the flat ReqItemId/ReqCreatureOrGOId arrays, CastedCreatureOrGO, KilledMonster(CreatureInfo*)) are not
# ForeverCore APIs either; the debug quest command's Forever stub says the same. A creator registered for it would do nothing on
# this build.
# `check mail` (CheckMailAction.cpp): its guild branch takes mail straight into the bags with no mailbox, but every compiled mail
# take and send goes through the core's session handlers, which require an interactable mailbox (WorldSession::CanOpenMailBox,
# MailHandler.cpp:34). It would also take the disenchant and lockbox service mail the host chains own (TbHostGuildOrderDisenchant's
# IsDisenchantServiceMail, TbHostThievery's IsLockboxServiceMail) and delete returned mail behind the core's back. Mail reading and
# delivery stay with `mail` at a mailbox (W2) and the rpg/travel mail rows.
# W2 (D): vendor, repair, trainer, mail read (actions + budget values).
W2_KEYS = {
    "strategy": "",
    "action": "sell, buy, repair, trainer, mail",
    "trigger": "vendor between runs",
    "value": "free money for, total money needed for, money needed for, repair cost, max repair cost, min repair cost, has all money for",
}
# W3 (package E): quests (accept, turn-in with reward choice, drop, share; quest strategies and actions). `answer quest share`
# is the share-answer row alone, which every bot a player commands carries (policy/quest/QuestSharePolicy.h).
W3_KEYS = {
    "strategy": "quest, accept all quests, answer quest share",
    "action": "talk to quest giver, accept quest, accept all quests, accept quest share, drop, clean quest log, share, auto share quest, quest reward",
    "trigger": "quest share",
    "value": "quest reward",
}
# S1-R2 (chat commands in, FOREVER-SMALL-SLICES-SPEC section 3): the `chat` strategy and the keys of the commands the spec's
# table registers. Every other trigger the strategy names stays unregistered on purpose (each one does less): the quest, item, trade
# and guild commands belong to their own packages (`accept`, `q`, `e`, `t`, `s`, `b`, `u`, the guild orders), `castnc` names the
# 1,186-line CastCustomSpellAction.cpp (the `cast` key is CAST_KEYS below), `jump` is out by D5, and the rest (`pet`, `talk`, `grind`, `wander`, `portal`, `summon`, `who`,
# `where`, `stance`, ...) are the kits this slice does not have. Creator file:line of every key here: forever/docs/S1-R2-NOTES.md.
CH_KEYS = {
    "strategy": "chat",
    "action": "tank attack chat shortcut, flee chat shortcut, max dps chat shortcut, "
              "stats, help, spells, spell, los, rti, range, save mana, tell attackers, tell possible attack targets, co, nc, formation",
    "trigger": "follow, stay, attack, tank attack, flee, max dps, "
               "stats, help, spells, spell, los, rti, range, save mana, attackers, possible attack targets, co, nc, formation",
    "value": "",
}
# R4 of PLAYER-COMMANDS-SPEC ("chat grammar A", forever/docs/PC-R1-NOTES.md has the round table): the chat words whose ACTION is
# already registered (or whose class is already compiled), so the bot answers the master's word without a new .cpp. The chat
# strategy's pass-through fires an action of the word's own name, so a word also registers that action when the full build has one;
# where the strategy names another action (`e` -> equip, `u` -> use, `s` -> sell, `b` -> buy, `bb` -> buy back, `free` -> free chat
# shortcut, `pull` -> pull my target, `attack rti` -> attack rti target, `accept` -> accept quest, `revive` -> spirit healer,
# `follow target` -> follow target) only the trigger is new. Left out on purpose: `pullback` (`pullback my target` is not
# registered; `.tb order pullback` exists), `de react all` (strategy edits of other states: with the behaviour toggles later),
# `guard` / `wander` / `grind` / `runaway` / `warning` (those strategies are not registered), the value setters (`boost target`,
# `buff target`, `revive target`, `wait for attack time`, `self res`), `portal` (round 7) and `jump` (D5). Registered keys: forever/docs/PC-R4-NOTES.md.
PC_CHAT_KEYS = {
    "strategy": "",
    "action": "buy back, corpse run, equip, free chat shortcut, position",
    "trigger": "quest reward, drop, roll, share, loot, add all loot, release, repair, u, use, s, b, trainer, attack rti, pull, "
               "end pull, accept, follow target, revive, mail, ah, ah bid, ah cancel, "
               "corpse run, e, equip, bb, free, position",
    "value": "",
}
# R5 of PLAYER-COMMANDS-SPEC ("chat grammar B"): the chat words that need ONE small legacy action file each, now on the build list
# (forever/SLICE-W4.txt): `who` (WhoAction.cpp), `c` / `items` / `inventory` / `inv` (`item count`, TellItemCountAction.cpp), `ue`
# (`unequip`, UnequipAction.cpp), `quests` (ListQuestsActions.cpp), `leave` (LeaveGroupAction.cpp) and `rep` / `reputation`
# (TellReputationAction.cpp). Every trigger copies its ChatTriggerContext.h creator, every action its ChatActionContext.h creator.
# `ll` and `ss` (LootStrategyAction.cpp, SkipSpellsListAction.cpp) are not in this round. Who may use a word is the legacy whisper
# gate's table (PlayerbotAI::AuthTierForCommand), unchanged. Notes: forever/docs/PC-R5-NOTES.md.
PC_CHAT_B_KEYS = {
    "strategy": "",
    "action": "who, item count, unequip, quests, leave, reputation",
    "trigger": "who, c, items, inventory, inv, ue, quests, leave, rep, reputation",
    # The values those actions read and the slice did not register (R5 fix, live batch 4): `focus travel target` is read by the
    # PlayerTravelInfo constructor (TravelMgr.cpp:72) that ListQuestsAction builds on every call (a missing value read as a type the
    # stand-in lacked crashed the worldserver on `quests`), `experience` and `honor` by LeaveGroupAction.cpp (MEM_AI_VALUE derefs them).
    "value": "focus travel target, experience, honor",
}
# W8 (auction house): ah sell/list, ah buy, ah cancel.
W8_KEYS = {
    "strategy": "",
    "action": "ah, ah bid, ah cancel",
    "trigger": "",
    "value": "",
}
# W9 (the round-9 no-answer fix): the damage hook's own order to fight back. `defend self` attacks the unit
# PlayerbotAI::SelfDefenceTarget() remembers (it holds the bot as victim or hit it inside the answer window), and
# `self defence needed` fires only while that unit is unanswered and no other live fight is held. Registered on
# every class kit in both combat and non-combat (ClassStrategy), so a hit bot answers its attacker without a new
# fight even where the possible-attack-targets filters or the travel relevance race dropped it.
W9_KEYS = {
    "strategy": "",
    "action": "defend self",
    "trigger": "self defence needed",
    "value": "",
}
# Reactions: flee, kite, runaway, avoid aoe, racials, mark rti, focus, spread distance, fear/stun/threat triggers, target values.
REACTIONS_KEYS = {
    "strategy": "flee, flee from adds, kite, runaway, react, avoid aoe, racials, mark rti, focus, focus heal targets, focus rti targets",
    "action": "avoid aoe, flee from area, runaway, mark rti, spread distance, "
              "war stomp, berserking, blood fury, cannibalize, escape artist, shadowmeld, stoneform, "
              "perception, will of the forsaken, mana tap, arcane torrent",
    "trigger": "feared, stunned, fear sleep sap, low tank threat, some threat, no threat, "
               "panic, outnumbered, critical health no master, has nearest adds, aoe threat nearby, has area debuff, no rti target, "
               "berserking, blood fury, generic boost, cannibalize, will of the forsaken, stoneform, shadowmeld, "
               "mana tap, arcane torrent, war stomp, perception",
    "value": "least hp target, attacker without aura, attacker without my aura, spread distance",
}
# Combat items (issue #124): potions, healthstones, bandages, trinkets, oils, stones, consumables, soulstone target.
COMBAT_ITEMS_KEYS = {
    "strategy": "potions, consumables",
    "action": "whipper root tuber, healthstone, healing potion, mana potion, dark rune, use bandage, anti-venom, "
              "use consumable, use trinket, apply stone, apply oil, buff",
    "trigger": "has poison debuff, use trinket",
    "value": "party member to soulstone",
}
# The named class and battleground item rows: a rogue's Thistle Tea, an engineer's Goblin Sapper Charge, the tanks'
# Stoneshield Potion, the PvP Free Action Potion, and the battleground Goblin Rocket Boots and Battle Standard.
# `protection potion` is not a key in either build: the boss and fire potions are their own `boss protection potion` /
# `fire protection potion` rows. A pool bot's item cheat covers a non-equipment row it carries no item for; the field
# kit (host/TbFieldKit) stocks the real item for the bots without the cheat, so the row fires either way. The
# battleground rows fire only where their tactics are compiled.
NAMED_COMBAT_ITEMS_KEYS = {
    "strategy": "",
    "action": "thistle tea, goblin sapper, stoneshield potion, free action potion, rocket boots, bg banner",
    "trigger": "",
    "value": "",
}
# Wand casters (TBF #1291): the class kits fire the generic "wand low mana"
# and "finish with wand" rows (MageStrategy.cpp, PriestStrategy.cpp,
# ShadowPriestStrategy.cpp, WarlockStrategy.cpp). Without these two triggers
# in the slice registry Engine::ProcessTriggers skips both rows and a wand
# interrupted by a cast never restarts.
WAND_KEYS = {
    "strategy": "",
    "action": "",
    "trigger": "wand low mana, finish with wand",
    "value": "",
}
CLASS_EXTRAS_KEYS = {
    "strategy": "",
    "action": "tame, use lightwell, reach party member for totem",
    "trigger": "dispel enrage",
    # `bane of havoc target` is read by the Forever Havoc trigger and action (WarlockTriggers.cpp,
    # WarlockActions.h); the full build registers it alone in ValueContext.h, so without this line the slice
    # answered a null second target and the row never fired live.
    "value": "warlock spread attacker my aura, warlock spread attacker, warlock spread attacker manual, "
             "bane of havoc target",
}
# Piece c-store (TBF #133): the persisted "manual saved string" AI value. TB keeps every class choice (totem/blessing/choice keys) as a
# qualified "manual saved string" value persisted by sPlayerbotDbStore into characters.ai_playerbot_db_store; the slice left it
# unregistered (slices 8/10/11 notes above), so no choice reader could resolve it. Registered alone it changes nothing the bot does:
# the triggers and strategies that read it (choice rows, ordered totem/blessing rows) stay unregistered until the #133 pieces land.
STORE_KEYS = {
    "strategy": "",
    "action": "",
    "trigger": "",
    "value": "manual saved string",
}
BEHAVIOR_KEYS = {
    "strategy": "no aoe, auto cc, auto cc off, conserve mana, mimic consumables, spread, no blink instance",
    "action": "",
    "trigger": "",
    "value": "",
}
# AoE fear opt-in: the marker strategy the priest's Psychic Scream, the warlock's Howl of Terror and the
# warrior's Intimidating Shout read through AoeFearPolicy.h. A player adds it per bot (`.bot strategy
# +aoe fear`, the addon's AoE Fear tactic, or `.tb strategy`); no kit adds it, so instances and
# real-player groups keep the safe default until a player opens it.
AOE_FEAR_KEYS = {
    "strategy": "aoe fear",
    "action": "",
    "trigger": "",
    "value": "",
}
STRAT_STORE_KEYS = {
    "strategy": "",
    "action": "de, react, all, reset ai, reset strats, reset values, reset ai soft",
    "trigger": "de, react, all, reset ai, reset strats, reset values",
    "value": "",
}
# Piece P135-C (TBF #135): custom strategy (`custom::<name>`) and `cs` edit chat action/trigger.
PRESET_KEYS = {
    "strategy": "custom",
    "action": "cs",
    "trigger": "cs",
    "value": "",
}
# Rows the compiled kits fire but the slice left unregistered: the AoE dps row, the salvation removal row, the
# check-values pre-warm, the target books the reach and give-up paths write, the corpse-run timers and three
# behaviour toggles that stay off until a player enables them.
S209_KEYS = {
    "strategy": "dps aoe, "
                "map, map full, "
                "attack tagged, preheal, silent",
    "action": "dps aoe, "
              "remove blessing of salvation, remove greater blessing of salvation, "
              "check values",
    "trigger": "not dps aoe target active, "
               "has blessing of salvation, has greater blessing of salvation",
    "value": "all targets, "
             "keepout set aside, runners let go, unreachable entries, unreachable targets, "
             "current position, time since last change",
}
# The pull rows slice 3 left out. A tank's kit keeps "pull" and "pull back" on the combat engine, so the one row that
# can start a fight without an order is the non-combat `should pull`: it fires only in a dungeon, on a tank, with a
# live grouped party where nobody fights and the healer has mana (PullTriggers.cpp), and it pulls a reachable target.
# "pull back" is the return leg the ordered pulls also switch on with ChangeStrategy("+pull back", ALL); the three tank
# kits carry it, which gives an automatic pull its return.
PULL_KEYS = {
    "strategy": "pull back",
    "action": "pull nearest target",
    "trigger": "should pull",
    "value": "",
}
# The collision row: the bot unstacked itself from a real player. SliceAiFactory adds the strategy to every
# non-combat kit (the one common block near the top of AddDefaultNonCombatStrategies, so free, grouped and hired
# bots all get it); the keys below make a player's own `.bot nc collision` work too. The action is useful only
# when the bot overlaps a unit and a non-bot player is within reach (MovementActions.cpp:5492).
COLLISION_KEYS = {
    "strategy": "collision",
    "action": "move out of collision",
    "trigger": "collision",
    "value": "nearest non bot players",
}
# The sit strategy a player adds to a stayed bot: SitTrigger fires once the stay has lasted SitDelay, SitAction puts
# the bot in the sit stand state. Nothing adds it to a kit, in TB either.
SIT_KEYS = {
    "strategy": "sit",
    "action": "sit",
    "trigger": "sit",
    "value": "",
}
# Combat/movement port: the chat `jump` word, the `jump::chase` and `jump::random` rows of the melee and rpg jump
# strategies, the `follow jump` marker that makes a following bot take a jump shortcut, and the `random jump` trigger
# that fires the rpg hop, now that JumpAction drives the core's jump spline instead of the 1.12 jump packets (earlier
# slices left `jump` out because the jump did nothing). The `very often` trigger of `chase jump` is registered already.
JUMP_KEYS = {
    "strategy": "follow jump, chase jump, rpg jump",
    "action": "jump",
    "trigger": "jump, random jump",
    "value": "",
}
# TBF #569 (the default follow spread): TB's `wander` strategy (strategy/generic/WanderStrategy.cpp) is
# FollowMasterStrategy with three range rows: beyond `AiPlayerbot.WanderMaxDistance` the bot follows back,
# inside it drifts, and within `AiPlayerbot.WanderMinDistance` it stops. The rows read the two radii through
# `can free move` ("wandermin"/"wandermax", registered since slice 1) and use the `follow` and `stop follow`
# actions, so no other key is new. The factory picks the mode per bot (SliceAiFactory.cpp, MovementModePolicy.h).
WANDER_KEYS = {
    "strategy": "wander",
    "action": "",
    "trigger": "wander far, wander medium, wander near",
    "value": "",
}
# TBF #142 (diagnostics): the whisper words `debug`/`cdebug` (the DebugAction families that survive on
# ForeverCore plus the stubs in forever/src/slice/SliceDebugStubs.cpp), `log` (LogLevelAction), `set value`
# (SetValueAction) and the log-level value they read. The debug strategies are registered too, so bare
# `debug` can turn the bot's action-line feedback on (`-debug` turns it off). Kept apart from CH_KEYS so the
# chat round's own test keeps its exact list.
DEBUG_KEYS = {
    "strategy": "debug, debug action, debug move, debug rpg, debug spell, debug travel, debug threat, debug mount, "
                "debug grind, debug loot, debug log, debug logname, debug stuck, debug xp, debug equip",
    "action": "debug, cdebug, log, set value",
    "trigger": "debug, cdebug, log, set value",
    "value": "log level",
}
# Riding (#152, forever/docs/MOUNT-RIDE-NOTES.md): the mount state action, the mount list and the mount
# speed values, and the travel-target state the action reads to mount on a long walk. `mounted` is the
# trigger of the same name (IsMountedTrigger, triggers/GenericTriggers.h): the value existed since slice 1,
# the trigger did not, so the class and combat strategies' `mounted` -> `check mount state` rows never fired.
# Left unregistered on purpose (each one does less): `enemy player target` and `has enemy player targets` (EnemyPlayerValue.cpp is
# not in the slice, so the dismount decision sees the dps target only), `possible rpg targets`
# (PossibleRpgTargetsValue.cpp is not in the slice, so the speculative safe-place mount never fires), and the
# purchase values `mount skilltype`, `can train mount`, `can buy mount`, `available mount vendors`,
# `full mount list` (the buy/train package registers them).
MOUNT_KEYS = {
    "strategy": "mount",
    "action": "check mount state",
    "trigger": "check mount state, mounted",
    "value": "mount list, current mount speed, max mount speed, travel target traveling, travel target working",
}
# Travel chooser and walker: the travel strategy rows, the actions that pick a destination and walk
# to it, and the values they read. `travel` joins the free kit (ai/playerbot/policy/world/FreeKitPolicy.h), so a
# free bot picks a destination and walks there; the rpg keys that would sell on arrival belong to #147. Left out
# on purpose: `has focus travel target` (only the rpg-quest row reads it; the factory adds `rpg`/`rpg craft` only, so
# the shipped kits lose nothing, but a player who adds `rpg quest` loses that row silently),
# `travel target traveling`/`travel target working` (registered with the mount keys).
# `or` is the quest-giver gate's inner answer, "group or::{following party,or::{can accept quest npc::<entry>,
# can accept quest low level npc::<entry>}}" (ChooseTravelTargetAction): unregistered, the gate collapses to
# `following party`, and a solo bot drops its giver destination on the first tick instead of walking there.
TRAVEL_KEYS = {
    "strategy": "travel, travel once, explore",
    "action": "travel, choose travel target, choose group travel target, refresh travel target, request travel target, "
              "request named travel target, request quest travel target, reset travel target, move to travel target, "
              "use exit portal",
    "trigger": "",
    "value": "travel target active, travel target ready, no active travel destinations, need travel purpose, "
             "should travel named, should leave outgrown zone, vendor trip needed, not, or, riding lift",
}
# Trainer reserve and sell gate (TBF #302/#583): the gold a trainer visit needs and the rows it would teach now, so
# `free money for::spells` holds the class visit's price back from every later buy and `should sell` flips when the purse is
# short. The qualifier is the trainer type (class 0, mount 1, tradeskill 2, pet 3). Implemented in
# forever/src/slice/SliceTrainerValues.cpp on the host's class/trade/pet catalogs, the same rows the trainer trip and the
# visit count. The full build's `trainable spell map` and `available trainers` stay unregistered: the chooser and these two
# answers ask the host directly.
TRAINER_KEYS = {
    "strategy": "",
    "action": "",
    "trigger": "",
    "value": "train cost, trainable spells",
}
# Stuck rescue: the 5-minute move reset and the 15-minute hearthstone -> repop -> teleport chain, the combat-stuck
# give-up and the four triggers that fire them (MaintenanceStrategy, ClassStrategy, CombatStrategy, DeadStrategy). `repop` is
# the DeadStrategy action for the same trigger; `travel target active` and `no active travel destinations` are the travel-target
# keep/retire state UnstuckAction reads and writes (WP-2's TRAVEL_KEYS also name them; _join registers each once). Values:
# `distance moved since` and `time since last change` (S209) time the triggers, `money` is their earning test, `home bind` is
# the rescue's own location. Left unregistered: `falling far` (the host's ghost rescue covers it), `self resurrect`, `spirit
# healer`, `find corpse`, `revive from corpse` (their strategies' other rows do less on this core).
STUCK_KEYS = {
    "strategy": "",
    "action": "unstuck, reset, hearthstone, repop",
    "trigger": "move stuck, move long stuck, combat stuck, combat long stuck",
    "value": "distance moved since, money, home bind, travel target active, no active travel destinations",
}
# Free-bot life (TBF #147, packages A/B/C + this wiring package): the rpg brain that picks an NPC and runs its verbs,
# the quest values the travel quest rows and the rpg quest verbs read, and the town verbs (smart destroy, the 50-yard
# nearby service, the vendor/repair/mail values). `rpg` is not in the free kit array: the factory adds it on top when
# AiPlayerbot.AutoDoQuests is on, as the full build does. The town role-play rows (`rpg spell`, `rpg craft`,
# `rpg gossip talk`) are RPG_TOWN_KEYS below; `rpg item` is here because the rpg step uses a quest item on the rpg
# target (a world object or unit), the only way the "use X near Y" quest objectives complete. Left unregistered on
# purpose (each row then does less; a missing trigger reads as null in RpgAction's next-action search): `rpg camp`,
# `rpg heal`, `rpg repeat quest`, `rpg taxi`, `rpg discover`, `rpg home bind`, `rpg buy petition`, `rpg queue bg`,
# `rpg trade useful`, `rpg enchant`, `rpg duel`, `rpg guild`, `castnc`, `random jump`, `destroy all gray`
# (no build has a creator for it) and the shared-context values (`vendor map`, `item vendor list`, `entry quest relation`,
# `quest guidp map`, `quest givers`, `trainable spell map`), which have no LOCAL mapping below.
LIFE_RPG_KEYS = {
    "strategy": "rpg, rpg quest, rpg vendor, rpg explore, rpg maintenance",
    "action": "rpg, choose rpg target, move to rpg target, service nearby npc, rpg stay, rpg work, rpg emote, "
              "rpg cancel, rpg use, rpg item, rpg start quest, rpg end quest, rpg sell, rpg buy, rpg repair, rpg train",
    "trigger": "no rpg target, far from rpg target, rpg, rpg wander, rpg start quest, rpg end quest, rpg sell, "
               "rpg buy, rpg repair, rpg train, rpg use, rpg quest use, rpg item",
    "value": "possible rpg targets, next rpg action, can fight equal",
}
# The stock quest values (package B): dialog status for a giver/taker, the log slots, the objective rows and the two
# item-on-quest answers. The `active quest givers/takers/objectives` spawn-index values stay unregistered (TB registers
# them nowhere either) and the shared quest maps cannot be generated.
# `following party` is the group answer every quest travel gate ANDs in before its own verb (TravelMgr.cpp,
# QuestRelationTravelDestination::IsActive and QuestObjectiveTravelDestination::IsActive read
# "group or" of "following party,can accept/turn in quest npc::<entry>" and "following party,need quest objective::<q>,<o>").
# The value answers through the bot's own party, so a free bot with no master is its own authority (PartyFollowPolicy.h);
# the key itself must exist, or the gate reads the inert false and every quest destination is inactive - no bot walks to
# a giver, a taker or an objective, and the quest search parks with "rejected[inactive=...]".
# `can fight boss` (CanFightBossValue, next to `can fight elite` in MaintenanceValues.h) is the group answer the free
# bot's accept gate passes to QuestAcceptSoloCapable: four or more members, every one able to fight an equal-level mob
# and following, nobody leaving for a vendor (AcceptQuestAction.cpp). Unregistered it read as the inert false, so a
# masterless bot turned down every group and dungeon quest; the travel quest rows read the same answer through
# PlayerTravelInfo.
LIFE_QUEST_KEYS = {
    "strategy": "",
    "action": "",
    "trigger": "",
    "value": "following party, free quest log slots, has rewardable finished quest, dialog status, dialog status quest, "
             "can accept quest npc, can accept quest low level npc, need quest reward, can turn in quest npc, "
             "can repeat quest npc, need quest objective, can use item on, need for quest, has nearby quest taker, "
             "can fight boss",
}
# Town verbs (package C): the bag-pressure destroy action, the quest-log-near-full trigger whose upkeep rows are inert
# for host bots (IsRandomBot is false), and the vendor/repair/mail/nearby-service values.
LIFE_TOWN_KEYS = {
    "strategy": "",
    "action": "smart destroy item",
    "trigger": "quest log nearly full",
    "value": "can sell, can buy, can repair, should repair, should sell, can get mail, vendor has useful item, "
             "nearby service target, should service nearby npc, nearby service fail parks",
}
# Auction-house and mailbox travel/arrival kit: the need values (`should ah sell`, `can ah sell`, `can ah buy`,
# `should get mail`; `can get mail` is in LIFE_TOWN_KEYS) and the RpgVendorStrategy arrival rows (`rpg ah sell`,
# `rpg ah buy`, `rpg get mail`) that call `ah`, `ah bid` (W8_KEYS) and `mail` (W2_KEYS) at an auctioneer or mailbox.
# `check mail` stays unregistered (see the note above W2_KEYS): mailbox collection runs through `rpg get mail` -> `mail`.
AH_MAIL_RPG_KEYS = {
    "strategy": "",
    "action": "rpg ah sell, rpg ah buy, rpg get mail",
    "trigger": "rpg ah sell, rpg ah buy, rpg get mail",
    "value": "should ah sell, can ah sell, can ah buy, should get mail",
}
# Town role-play: the three small steps a free bot takes while it idles at an rpg target - a random buff cast, a craft
# at the bench it stands at, and the NPC's gossip. The rows are RpgCraftStrategy's and RpgQuestStrategy's (RpgStrategy.h);
# each calls one action of the same name. The cast and craft classes live in CastCustomSpellAction.h/.cpp (the craft
# values in strategy/values/CraftValues.cpp, whose `has reagents for` stays with REAGENT_KEYS), the gossip in
# GossipHelloAction.h; `rpg craft` is added to a free bot's kit by SliceAiFactory next to `rpg`. Left out on purpose:
# `rpg item` and the `castnc` row (their triggers stay unregistered).
RPG_TOWN_KEYS = {
    "strategy": "rpg craft",
    "action": "rpg spell, rpg craft, rpg gossip talk, cast random spell, craft random item, gossip hello",
    "trigger": "rpg spell, rpg craft, rpg gossip talk",
    "value": "craft spells, can craft spell, should craft spell",
}
# TBF #156 (guild participation): the owner's `speak` chat word. Its action is the legacy SayAction, whose `/g` branch
# calls PlayerbotAI::SayToGuild, now backed by the real guild speak right (forever/src/host/TbAiHelpers.h). The trigger
# is the ordinary chat command trigger every chat word uses. SayAction.cpp is on the build list (forever/SLICE-W4.txt).
GUILD_KEYS = {
    "strategy": "",
    "action": "speak",
    "trigger": "speak",
    "value": "",
}
# TBF #158 (social): greeting. `new player nearby` -> `greet`; the strategy's own emote and mount-animation rows are the
# separate EMOTE_KEYS group below. `already seen players` is the encounter memory GreetAction reads and writes.
# GreetAction.cpp and EmoteStrategy.cpp are on the build list (forever/SLICE-W4.txt).
SOCIAL_KEYS = {
    "strategy": "emote",
    "action": "greet",
    "trigger": "new player nearby",
    "value": "already seen players",
}
# Round 3 of the unregistered-key audit: the item-use rows the maintenance strategy and the class AoE kits name. The
# maintenance rows are gated to masterless bots inside the actions, as TB's factory only adds the strategy without a real
# player master. `open random item` stays out: opening a bag item is unported on Forever (OpenItemCompat), so it could not work.
R3A_KEYS = {
    "strategy": "",
    "action": "use random recipe, use random quest item, throw grenade, oil of immolation",
    "trigger": "",
    "value": "",
}
# TBF #209 round 3 (emote): the two rows of the emote strategy that need no packet. A masterless bot's `random` row plays
# one emote at a real player within AiPlayerbot.TooCloseDistance (EmoteAction::GetTarget skips bots, so an audience of bots
# means no emote) and `last emote` keeps TB's 5-25 second cooldown between them; a `random` row plays the mount-special
# animation of a mounted, still bot. A commanded bot keeps TB's quiet gate (it gets neither the emote nor the talk row).
# The two receive rows (`receive text emote` / `receive emote`) are FEEDBACK_KEYS below. Left out on purpose: `seldom` ->
# `talk` (idle chatter). `talk target` is the book the compiled TalkAction writes; registered so that action never reads a
# missing ObjectGuid, even though no row creates it.
EMOTE_KEYS = {
    "strategy": "",
    "action": "emote, mount anim",
    "trigger": "",
    "value": "last emote, talk target",
}
# TBF #335 (say rows): the four generic say rows of the Turtle build (generic/SayStrategy.cpp) -- critical health,
# low health, low mana and ranged medium aoe -- with one line per bot per 30 s. `SayAction` (actions/SayAction.cpp)
# asks the host for the text (host/TbBotSay.cpp) and says it through PlayerbotAI::Say; the host switch
# TortoiseBots.Chat.Say (0 by default) gates both the strategy in the slice factory and the action. The three triggers
# (critical health, low health, low mana) are registered since slices 1/8/10; `ranged medium aoe` since slice 1.
# `last said` is the per-bot repeat stamp the action reads and writes. The hunter's two ammo rows (`low ammo`
# and `no ammo`) use the same action and are registered by the hunter context, so they need no key here.
SAY_KEYS = {
    "strategy": "say",
    "action": "say",
    "trigger": "",
    "value": "last said",
}
# TBF #335 (suggestion and role-play rows): the two idle suggestion rows of the Turtle EmoteStrategy (`suggest what to
# do`, `suggest trade`) and the `rpg ai chat` row of RpgStrategy. The actions (actions/SuggestAction.cpp,
# actions/RpgSubActions.cpp) ask the host for the text (host/TbBotChat.cpp) and say it through PlayerbotAI::Say; the host
# switches TortoiseBots.Chat.Suggest and TortoiseBots.Chat.Rpg (both 0 by default) gate the rows and the text. The `often`
# trigger is registered since slice 1; `rpg ai chat` (triggers/RpgTriggers.cpp) needs a unit rpg target, a real player in
# say range and the switch. `last said` is the repeat stamp both actions read and write.
IDLE_CHAT_KEYS = {
    "strategy": "",
    "action": "suggest what to do, suggest trade, rpg ai chat",
    "trigger": "rpg ai chat",
    "value": "last said",
}
# Duels: TB's duel strategy (strategy/generic/DuelStrategy.cpp, strategy/generic/DuelStrategy.h): the bot takes
# its duel opponent as the target (`attack duel opponent` reads `duel target`, registered since slice 1) and the class kit
# rotates on it. `duel requested` is registered so the row exists, but the Forever bot session receives no duel packet
# (UnportedFeatures.h), so it never fires; the host answers the core's Player::duel state instead and `accept duel` is
# therefore not registered. No value is new: DuelTargetValue.cpp is already on the build list.
DUEL_KEYS = {
    "strategy": "duel",
    "action": "attack duel opponent",
    "trigger": "no attackers, duel requested",
    "value": "",
}
# Open-world PvP seek (TBF #163 P3): TB's `pvp` strategy for every bot and `world pvp` for the free bots the host gives the
# seek role (forever/src/host/TbHostWorldPvp.cpp). `enemy player near` fires `attack enemy player`, which reads the three
# enemy-player values; outside a battleground EnemyPlayersValue only scans the proximity list for a bot holding `world pvp`
# and only takes a PvP-flagged player (WorldPvpSeekChecks). No value is new: EnemyPlayerValue.cpp is on the build list.
WPVP_KEYS = {
    "strategy": "pvp, world pvp",
    "action": "attack enemy player",
    "trigger": "enemy player near",
    "value": "enemy player target, enemy player targets, has enemy player targets",
}
# Round BG2 (BATTLEGROUNDS-SPEC.md D9, forever/docs/BG2-NOTES.md): the keys of the PvP fight kit that round WPVP did not already register.
# `battleground` is the strategy PlayerbotAI::UpdateAIGroupMaster looks for in the non-combat engine of a bot inside a match, and the
# flag carrier values are what BG3's objective play will read (`pvp`, `attack enemy player`, `enemy player near` and the enemy player
# values came first with the open-world PvP seek port). The two flag triggers fire the carrier speed/escape bursts
# (DruidStrategy's travel form, HunterStrategy's cheetah, BattlegroundStrategy's rows); they read `position` (slice 1) and the
# carrier values below. Left unregistered on purpose: the triggers and actions of the objective play (BG3) and "attack enemy flag
# carrier" (the carrier is the first rule of the target order).
BG2_KEYS = {
    "strategy": "battleground",
    "action": "",
    "trigger": "player has flag, enemy flagcarrier near",
    "value": "enemy flag carrier, team flag carrier",
}
# TBF #532 round 2: the classic raid strategy family, the map-driven enter/leave switch and the per-encounter fight
# strategy every raid strategy arms. Per-raid encounter rows (#534-#539) hang off these names; this round the strategies
# are shells. `dungeon` carries the switch rows, so it comes with the boss-tactics keys it already needed.
BOSS5_KEYS = {
    "strategy": "dungeon, boss tactics, raid boss fight, onyxia's lair, molten core, blackwing lair, naxxramas, "
                "zul'gurub, ruins of ahn'qiraj, ahn'qiraj temple",
    "action": "enable raid dungeon strategy, disable raid dungeon strategy, "
              "surface for breath, "
              "enable raid boss fight strategy, disable raid boss fight strategy, "
              "enable boss tactics strategy, disable boss tactics strategy, boss tactics interrupt, boss tactics dispel sweep, "
              "boss tactics kill first, boss tactics carrier strike, boss tactics hold kill, boss tactics dps hold, "
              "boss tactics linked death, boss tactics freeze, boss tactics flee, boss tactics use object, "
              "boss tactics object anchor, boss tactics tank swap, boss tactics tank swap hold, boss tactics taunt after, "
              "boss tactics tank post, boss tactics tank post healer, boss tactics burn mana, boss tactics ranged only, "
              "boss tactics seek, boss tactics spread slot, boss tactics step behind, boss tactics avoid cast, "
              "boss tactics stand, boss protection potion, immune boss victim escape, bop immune boss victim",
    "trigger": "enter raid dungeon, breath low, charmed ally shoot, charmed ally auto shot, charmed ally melee, leave raid dungeon, raid boss fight start, raid boss fight end, "
               "enter boss tactics, leave boss tactics, boss tactics interrupt, boss tactics dispel sweep, "
               "boss tactics kill first, boss tactics carrier strike, boss tactics hold kill, boss tactics dps hold, "
               "boss tactics linked death, boss tactics freeze, boss tactics flee, boss tactics use object, "
               "boss tactics object anchor, boss tactics tank swap, boss tactics tank swap hold, boss tactics taunt after, "
               "boss tank post, boss tank post healer, boss tactics burn mana, boss tactics ranged only, "
               "boss tactics seek, boss tactics spread slot, boss tactics front, boss tactics avoid cast, "
               "boss tactics stand, boss row protection potion ready, immune boss victim, immune boss victim protect",
    "value": "",
}

# #22 round 2 (raid consumables, SPEC-TortoiseBotsForever-22.md): the brain wiring. The non-combat strategy
# (generic/RaidConsumablesStrategy.cpp, on forever/SLICE-W4.txt) fires the due trigger (triggers/RaidConsumableTrigger.h)
# that runs the one action (actions/RaidConsumableAction.cpp, also on the list). The factory adds the strategy only when
# TortoiseBots.RaidConsumables is not 0; Turtle's compat twin answers mode 0, so the keys exist there and do nothing. No
# new value key: the action reads the host's due list through the compat pair.
RAIDCONS_KEYS = {
    "strategy": "raid consumables",
    "action": "raid consumable",
    "trigger": "raid consumable due",
    "value": "",
}
# TBF #20 round 2 (SPEC-TortoiseBotsForever-20.md "R2: brain wiring"): the resistance-gear swap's rows, which put a bot's
# resistance pieces on while a listed raid boss is alive inside the arming range and take them off again when the boss is
# gone. They read `possible targets` (registered since slice 1; a boss is hostile, so `nearest npcs` cannot see it) and
# the host's key, range and release delay through ai/playerbot/TbCompatResist.h; no new value is needed. The rows are only given to a bot while
# TortoiseBots.RaidResistGear.Enable is on (SliceAiFactory.cpp), and the swap itself refuses an off key too.
RESIST_KEYS = {
    "strategy": "resist gear",
    "action": "resist gear on, resist gear off",
    "trigger": "resist gear due, resist gear release",
    "value": "",
}
# TBF #355 (the ready check): the answer action and the packet trigger that fires it. The core starts a party ready check
# and broadcasts SMSG_READY_CHECK_STARTED; the bot session keeps it (forever/src/TbBotSession.cpp) and the trigger's
# poll hands it to the engine (host/TbReadyCheck.h, through PollPacketEventCompat). The action is TB's ReadyCheckAction
# rewritten against ForeverCore (actions/ReadyCheckAction.cpp, on forever/SLICE-W4.txt): it answers through the core's
# own response handler and reports readiness with TB's checkers and thresholds (host/TbReadyCheckPure.h). The trigger
# comes from the default strategy's pass-through list (WorldPacketHandlerStrategy.cpp `supported`), so no strategy key is
# new. Left out on purpose: TB's `ready check` strategy and its `timer` row (TB's chat handler used them to run the
# action once; the host runs it directly), `finish ready check` (`ready check finished` is not read) and `force rebuff`
# (the manual order opens the window through the host; no strategy gate is compiled). `ready reply` and its
# `force rebuff pending` trigger carry the deferred confirm: with AiPlayerbot.ForceRebuffOnReadyCheck on, the incoming
# check is held while the bot tops up and the reply answers it by serial, inside the core's 35-second check.
READY_KEYS = {
    "strategy": "",
    "action": "ready check, ready reply",
    "trigger": "ready check, force rebuff pending",
    "value": "",
}
# The `say it` chat command (Audrey's joke feature): a party-chat or whisper `say it` makes the bot say the old TB line
# (catalog key tb_say_it) in /say, so every bot of the party says it at once. The trigger is a ChatCommandTrigger from
# ChatTriggerContext and the chat handler's pass-through list (ChatCommandHandlerStrategy `supported`), the action is
# SayItAction beside SayAction (actions/SayAction.cpp, on the slice through SAY_KEYS' file). It honours
# TortoiseBots.Chat.Say (default 0: the command says nothing).
SAYIT_KEYS = {
    "strategy": "",
    "action": "say it",
    "trigger": "say it",
    "value": "",
}
# Chat conjure/portal: the `cast` action the two `.bot service` branches run and the `cast` whisper word's
# trigger. The action is TB's CastCustomSpellAction (actions/CastCustomSpellAction.cpp rewritten for this build: a spell
# id or a name the bot knows, one PlayerbotAI::CastSpell attempt, the same call the addon's service verb makes). One
# key each so the service command answers ok in chat and the whisper word is answered again.
CAST_KEYS = {
    "strategy": "",
    "action": "cast",
    "trigger": "cast",
    "value": "",
}
# The automatic gather sweep (TBF #608): a herb or ore node a bot passes goes onto its loot list, and the
# `loot` strategy's own rows (registered since slice 2) walk over and open it. TortoiseBots puts `gather`
# in every bot's non-combat kit outside a battleground (AiFactory.cpp:1492-1497); here it joins the free
# kit (ai/playerbot/policy/world/FreeKitPolicy.h) and every commanded bot's kit (SliceAiFactory.cpp), and
# the row's action asks TortoiseBots.World.Professions before it scans anything. `timer` is registered
# since slice 2. Left out on purpose: the `reveal` strategy and `reveal gathering item` (announcing nodes
# to the master is a separate feature; nothing adds the strategy).
GATHER_KEYS = {
    "strategy": "gather",
    "action": "add gathering loot",
    "trigger": "",
    "value": "",
}
# The reagent-count answer ("has reagents for") that the compiled group-buff upgrade (GenericSpellActions.cpp)
# and greater-buff trigger (GenericTriggers.cpp) read. The value answers the casts the bot's bags pay for, so a
# priest, mage or druid upgrades to the group buff only when its reagent is carried. Implemented in
# forever/src/slice/SliceCraftValues.cpp on top of policy/item/ReagentCountPolicy.h, because the rest of CraftValues.h
# (CraftValues.cpp, on forever/SLICE-W4.txt) is built for the town role-play steps and must not define the answer twice.
# `enchant spells` is the one key of that header still unregistered.
REAGENT_KEYS = {
    "strategy": "",
    "action": "",
    "trigger": "",
    "value": "has reagents for",
}
# The guild order trip conditions: the host's farm leg names "has guild travel order" on the travel target it sets,
# and the travel layer keeps a trip with an order condition alive. Implemented in forever/src/slice/SliceGuildOrderValues.cpp
# on the host's order row (the rest of GuildValues.cpp is the full build's planner and is not on the slice list).
ORDER_TRAVEL_KEYS = {
    "strategy": "",
    "action": "",
    "trigger": "",
    "value": "has guild travel order, has guild order delivery",
}
# Server-configured world buffs: the strategy, its trigger and the self-apply action the AiPlayerbot.WorldBuff
# lines feed. The action (WorldBuffAction.cpp) is a slice file; the strategy and trigger were already compiled.
WORLDBUFF_KEYS = {
    "strategy": "wbuff",
    "action": "world buff",
    "trigger": "need world buff",
    "value": "",
}
# The catch-up gate: the attacker selection asks this trigger before it lets a following or wandering bot ignore a
# hostile six or more levels above it (values/AttackersValue.cpp). RangeTriggers.h defines it next to `far from master`
# and it reads only `master target` and `distance`, both registered since slice 1; no other key is new.
CATCHUP_KEYS = {
    "strategy": "",
    "action": "",
    "trigger": "out of react range",
    "value": "",
}
# TBF #619 (the `keep` whisper word): the pin command and its word trigger. The action
# (actions/KeepItemAction.cpp, on forever/SLICE-W4.txt) writes the same per-item `force item usage` value
# (registered since slice 2) that the sell, equip and loot-roll decisions already read, and saves the
# bot's AI values on a change; the word is already in the chat strategy's pass-through list. The parsed
# policy words and their labels are pure (actions/KeepItemPolicy.h, tools/test_keep_item_policy.cpp).
KEEP_KEYS = {
    "strategy": "",
    "action": "keep",
    "trigger": "keep",
    "value": "",
}
# TBF #623 (the gear words): `outfit` saves, wears, lists and forgets named item sets; `destroy` removes one item
# from the bags; `reward`/`r` are the `quest reward` action's aliases. The outfit storage is TB's `outfit list`
# manual value (values/OutfitListValue.cpp) read by PlayerbotAI::InventoryFindOutfitItems; OutfitAction.cpp and
# OutfitListValue.cpp are on forever/SLICE-W4.txt. `outfit` and `destroy` were already in the compiled chat
# strategy's supported list; `reward` joins it there so the word has a row of its own, and `r`'s existing row
# fires the same action.
GEAR_WORDS_KEYS = {
    "strategy": "",
    "action": "outfit, destroy, reward",
    "trigger": "outfit, destroy, reward, r",
    "value": "outfit list",
}
# The whisper `talents [reset]` word: the action runs the module's own talent build table (host/TbTalents.cpp),
# the same pass `.tb talents` and `.bot talents` make, and the trigger routes the word through the chat strategy.
TALENTS_KEYS = {
    "strategy": "",
    "action": "talents",
    "trigger": "talents",
    "value": "",
}
# Queue formation and the group-leader dungeon travel gate: `line target` is the party member each queue follower
# walks behind (QueueFormation::GetTargetName, read by `follow target`), `near leader` is what the dungeon travel
# step ANDs into every member's group check. Unregistered, the missing-key stand-in answers both: a null unit ends
# every follower's column, and a false value refuses the leader's step into a dungeon in sight. `group and` needs
# no key of its own: it ANDs the qualifier over the party.
LINE_KEYS = {
    "strategy": "",
    "action": "",
    "trigger": "",
    "value": "line target, near leader",
}
# The free-bot social kit: the group and guild strategies a free pool bot ran in TortoiseBots, plus the rows
# they need. `group` invites a nearby real player on `often` and a guildmate on `random`, and leaves a party whose leader
# is AFK or far away on `seldom`/`leader is afk` (LeaveFarAwayAction, already compiled for the "leave" chat word);
# `guild` invites an unguilded player into the bot's guild on `random` and buys the guild tabard when the trigger fires;
# the purchase wears the tabard through the compiled equipment audit. Left out on purpose: the charter and
# guild-order rows of TortoiseBots's GuildStrategy (their files are not in the slice), and the guild leave row (the
# host's guild join tick leaves an overfull guild; see TbHostGuildJoin.cpp).
FREE_SOCIAL_KEYS = {
    "strategy": "group, guild",
    "action": "invite nearby, invite guild, guild manage nearby, buy tabard, leave far away",
    "trigger": "seldom, leader is afk, buy tabard",
    "value": "",
}
# The everyday toggles a player adds: `nowar` clears every at-war flag it can, `return` walks a bot back to the
# departure spot, and `mimic` copies the master's consumable. The faction and return actions were already compiled
# (PositionAction.cpp, the nowar and return rows of NonCombatStrategy.cpp); this block registers their creators.
# The mimic action reads the master's used item from the host's item-use hook (host/TbHostMimic.*), not from a packet
# the bot never receives. The rogue poison upkeep stays out (the apply-poison actions are not compiled), so a rogue's
# weapon-imbue mimic does nothing from level 20 on.
TOGGLE_KEYS = {
    "strategy": "nowar, return",
    "action": "faction, set return position, return, mimic consumable",
    "trigger": "at war, return, master use item",
    "value": "",
}
# Bot feedback: the answer to an emote and the words a bot says when its own action failed.
# * Emote replies: the core's PlayerScript::OnTextEmote reaches the bot through host/TbEmoteIn.cpp, which builds the
#   session packet and raises `receive text emote`; the `emote` action (already registered) answers. `receive emote` is
#   registered too, but ForeverCore never sends SMSG_EMOTE, so it stays inert until a producer exists.
# * Failure whispers: the session keeps the core's SMSG_BUY_FAILED / SMSG_INVENTORY_CHANGE_FAILURE (TbBotSession.cpp)
#   and the tell triggers take them through host/TbFeedback.h. `tell not enough money`/`tell not enough reputation` are
#   TellMasterAction.h and `tell cannot equip`/`inventory change failure` are InventoryChangeFailureAction.cpp (on
#   forever/SLICE-W4.txt). `cannot equip` is registered with the same action as `inventory change failure`.
# * Target announcements: the `tell target` strategy (generic/TellTargetStrategy.cpp) fires `tell target` on
#   `target changed` in combat; a player adds it with `.bot strategy +tell target`.
FEEDBACK_KEYS = {
    "strategy": "tell target",
    "action": "tell target, tell not enough money, tell not enough reputation, tell cannot equip, inventory change failure",
    "trigger": "receive text emote, receive emote, target changed, not enough money, not enough reputation, cannot equip, "
               "inventory change failure",
    "value": "",
}
# The rest of the Turtle whisper vocabulary: pass-through triggers of the compiled chat strategy, whose action rows fire
# the strategy's own mapping (`ll`, `trade`, `query quest`, `gossip hello`, ...). The small action files are on
# forever/SLICE-W4.txt. Words a larger feature of their own owns (bank/gbank, mail, craft/wts, unlock traded item,
# cast/portal, keep/outfit/destroy, talents, dungeon finder, battleground, wander, cheat, ready check) are registered by
# their own key blocks.
WHISPER_KEYS = {
    "strategy": "",
    "action": "buff, emote, guard, stance, wait for attack time, grind chat shortcut, runaway chat shortcut, "
              "pull my target, move style, chat, ll, ss, trade, query quest, query item usage, gossip hello, "
              "doquest, skill, home, taxi, go, where, faction, ra, give leader, focus heal targets, "
              "buff targets, boost targets, revive targets, pullback my target, pull rti target, join, invite, "
              "save ai, load ai, list ai",
    "trigger": "buff, chat, emote, grind, guard, move style, pull back, runaway, stance, wait for attack time, "
               "ll, ss, t, nt, q, talk, doquest, skill, home, taxi, go, where, warning, faction, ra, self res, "
               "give leader, focus heal, buff target, boost target, revive target, pullback, pull rti, join, invite, "
               "save ai, load ai, list ai",
    "value": "chat",
}
# Every key block above, in one list: a block left out here is never registered, so its strategies, actions,
# triggers and values read the missing-key stand-ins. _join keeps one entry per key and kind.
KEYS = _join(SLICE_KEYS, SLICE2_KEYS, SLICE3_KEYS, SLICE4_KEYS, SLICE8_KEYS, SLICE10_KEYS, SLICE11_KEYS, W1_KEYS, WL0_KEYS, SLICE9_KEYS, W6_KEYS, GEAR_PROGRESSION_KEYS, MONEY_TOPUP_KEYS, W2_KEYS, W3_KEYS, CH_KEYS, PC_CHAT_KEYS, PC_CHAT_B_KEYS, W8_KEYS, W9_KEYS, REACTIONS_KEYS, COMBAT_ITEMS_KEYS, NAMED_COMBAT_ITEMS_KEYS, CLASS_EXTRAS_KEYS, WAND_KEYS, STORE_KEYS, BEHAVIOR_KEYS, AOE_FEAR_KEYS, STRAT_STORE_KEYS, PRESET_KEYS, S209_KEYS, PULL_KEYS, COLLISION_KEYS, SIT_KEYS, JUMP_KEYS, WANDER_KEYS, DEBUG_KEYS, MOUNT_KEYS, TRAVEL_KEYS, TRAINER_KEYS, STUCK_KEYS, LIFE_RPG_KEYS, LIFE_QUEST_KEYS, LIFE_TOWN_KEYS, AH_MAIL_RPG_KEYS, RPG_TOWN_KEYS, GUILD_KEYS, SOCIAL_KEYS, R3A_KEYS, EMOTE_KEYS, SAY_KEYS, IDLE_CHAT_KEYS, DUEL_KEYS, RESIST_KEYS, WPVP_KEYS, BG2_KEYS, BOSS5_KEYS, RAIDCONS_KEYS, READY_KEYS, SAYIT_KEYS, CAST_KEYS, GATHER_KEYS, REAGENT_KEYS, ORDER_TRAVEL_KEYS, WORLDBUFF_KEYS, CATCHUP_KEYS, KEEP_KEYS, GEAR_WORDS_KEYS, TALENTS_KEYS, LINE_KEYS, FREE_SOCIAL_KEYS, TOGGLE_KEYS, FEEDBACK_KEYS, WHISPER_KEYS)
# Local context class names and the full-build context class each one copies the shape of (order = registration order).
KIND_ORDER = ("strategy", "action", "trigger", "value")
BASE_T = {"strategy": "Strategy", "action": "Action", "trigger": "Trigger", "value": "UntypedValue"}
LOCAL = {"StrategyContext": "SliceStrategyContext", "MovementStrategyContext": "SliceMovementStrategyContext",
         "AssistStrategyContext": "SliceAssistStrategyContext", "QuestStrategyContext": "SliceQuestStrategyContext",
         "ActionContext": "SliceActionContext",
         "ChatActionContext": "SliceChatActionContext", "WorldPacketActionContext": "SliceWorldPacketActionContext",
         "TriggerContext": "SliceTriggerContext", "ChatTriggerContext": "SliceChatTriggerContext",
         "WorldPacketTriggerContext": "SliceWorldPacketTriggerContext",
         "ValueContext": "SliceValueContext"}


# Headers nothing includes (forward-ported from the donor module, never wired in): the class they define is the same name as a live one in
# another header, so the class finder must not see them. strategy/triggers/WaitForAttackTriggers.h repeats WaitForAttackSafeDistanceTrigger
# of RangeTriggers.h (grep over ai/: no #include of it; slice 3).
DONOR_ONLY_HEADERS = {"strategy/triggers/WaitForAttackTriggers.h"}


def find_class_headers():
    """class name -> list of headers (paths relative to ai/playerbot) that define it."""
    defs = {}
    pat = re.compile(r'^\s*(?:class|struct)\s+(\w+)\b(?![^{;]*;)[^;{]*\{|^\s*(?:class|struct)\s+(\w+)\s*(?:final\s*)?:[^;{]*$', re.M)
    base = os.path.join(ROOT, "ai", "playerbot")
    for d, _, names in os.walk(base):
        for n in names:
            if not n.endswith(".h"):
                continue
            p = os.path.join(d, n)
            if os.path.relpath(p, base).replace(os.sep, "/") in DONOR_ONLY_HEADERS:
                continue
            text = chk.strip_comments(chk.read(p))
            for m in re.finditer(r'^[ \t]*(?:class|struct)\s+(\w+)\b([^;{]*)(\{|$)', text, re.M):
                if m.group(3) == "{" or ":" in m.group(2):
                    defs.setdefault(m.group(1), set()).add(os.path.relpath(p, base))
            for m in re.finditer(r'^[ \t]*(?:BEGIN_TRIGGER|BUFF_ACTION(?:_U)?|HEAL_ACTION)\(\s*(\w+)\s*,', text, re.M):
                defs.setdefault(m.group(1), set()).add(os.path.relpath(p, base))
    return defs


def classes_of(expr):
    return re.findall(r'\bnew\s+(\w+)', expr)


def main(argv):
    full = chk.full_registry()
    entries = {k: [] for k in KIND_ORDER}
    for kind in KIND_ORDER:
        for key in KEYS[kind]:
            e = full[kind].get(key)
            if e is None:
                sys.exit("slice_gen_context: %s key '%s' is not a key of the full build" % (kind, key))
            entries[kind].append(e)

    defs = find_class_headers()
    headers, problems, used = set(), [], []
    for kind in KIND_ORDER:
        for e in entries[kind]:
            for c in classes_of(e["expr"]):
                used.append((c, kind, e["key"]))
                hs = defs.get(c, set())
                if not hs:
                    problems.append("no header defines class %s (%s '%s')" % (c, kind, e["key"]))
                elif len(hs) > 1:
                    problems.append("class %s is defined in several headers: %s" % (c, ", ".join(sorted(hs))))
                else:
                    headers.add(next(iter(hs)))
    if problems:
        print("\n".join(problems))
        sys.exit("slice_gen_context: cannot place every class")

    # group the entries by their full-build context class, keeping each class's flags
    groups = {}
    order = []
    for kind in KIND_ORDER:
        for e in entries[kind]:
            if e["cls"] not in groups:
                groups[e["cls"]] = (kind, e["flags"], [])
                order.append(e["cls"])
            groups[e["cls"]][2].append(e)
    for cls in order:
        if cls not in LOCAL:
            sys.exit("slice_gen_context: unknown full-build context class %s" % cls)
    # registration order of the full build (AiObjectContext.cpp:21-35): StrategyContext, Movement, Assist, ..., then the rest
    order.sort(key=lambda c: list(LOCAL).index(c))

    L = []
    w = L.append
    w("// GENERATED by forever/tools/slice_gen_context.py: do not edit by hand, change the key lists there and rerun it.")
    w("// forever/tools/slice_registry_check.py proves every entry below is a key of the full build with the same creator.")
    w("//")
    w("// Slice 1 (FOREVER-SLICE1-SPEC section 4): the AiObjectContext constructor of the slice build. The full build's")
    w("// constructor (strategy/AiObjectContextRegistry.cpp, strategy/AiObjectContext.cpp before the R1 split) adds ~1,800")
    w("// creators from eight context headers; the slice registers only the keys the warrior's follow / assist / melee")
    w("// kit uses. Each creator is the text of the full header's, inside a context class of the same shape. The warrior")
    w("// entries are not here: WarriorAiObjectContext (compiled as it is) adds them on top of this constructor.")
    w("#include \"playerbot/playerbot.h\"")
    w("#include \"SliceLog.h\"")
    w("#include \"playerbot/strategy/AiObjectContext.h\"")
    w("#include \"playerbot/strategy/NamedObjectContext.h\"")
    for h in sorted(headers):
        w("#include \"playerbot/%s\"" % h.replace(os.sep, "/"))
    w("")
    w("using namespace ai;")
    w("")
    w("namespace ai")
    w("{")
    w("namespace slice")
    w("{")
    for cls in order:
        kind, flags, es = groups[cls]
        t = BASE_T[kind]
        w("    // the registry of %s (%d of its keys)" % (cls, len(es)))
        w("    class %s : public NamedObjectContext<%s>" % (LOCAL[cls], t))
        w("    {")
        w("    public:")
        init = " : NamedObjectContext<%s>(%s, %s)" % (t, flags[0], flags[1]) if flags != ("false", "false") else ""
        w("        %s()%s" % (LOCAL[cls], init))
        w("        {")
        for e in es:
            w("            creators[\"%s\"] = %s;" % (e["key"], e["expr"]))
        w("        }")
        w("    };")
        w("")
    w("    // Counted when the constructor runs; SliceRegisteredCounts() reports them for the one-line boot log.")
    w("    constexpr unsigned kStrategies = %d, kActions = %d, kTriggers = %d, kValues = %d;"
      % tuple(len(entries[k]) for k in KIND_ORDER))
    w("}")
    w("}")
    w("")
    w("// The slice's constructor. Same signature as the full build's: only the registry differs.")
    w("AiObjectContext::AiObjectContext(PlayerbotAI* ai) : PlayerbotAIAware(ai)")
    w("{")
    for kind in KIND_ORDER:
        member = {"strategy": "strategyContexts", "action": "actionContexts", "trigger": "triggerContexts",
                  "value": "valueContexts"}[kind]
        for cls in order:
            if groups[cls][0] == kind:
                w("    %s.Add(new slice::%s());" % (member, LOCAL[cls]))
    w("")
    w("    static bool logged = false;")
    w("    if (!logged)")
    w("    {")
    w("        logged = true;")
    w("        slice::LogInfo(\"slice: registered \" + std::to_string(slice::kStrategies) + \"/\" + std::to_string(slice::kActions) + \"/\"")
    w("            + std::to_string(slice::kTriggers) + \"/\" + std::to_string(slice::kValues) + \" (strategies/actions/triggers/values)\");")
    w("    }")
    w("}")
    text = "\n".join(L) + "\n"

    if "--report" in argv:
        inslice = set(l.strip() for l in chk.read(chk.SLICE_LIST).splitlines() if l.strip() and not l.startswith("#"))
        cpp_defs = {}
        for d, _, names in os.walk(os.path.join(ROOT, "ai")):
            for n in names:
                if n.endswith(".cpp"):
                    p = os.path.join(d, n)
                    cpp_defs[os.path.relpath(p, ROOT)] = chk.strip_comments(chk.read(p))
        print("registered classes with out-of-line members in a .cpp that is NOT in forever/SLICE1.txt:")
        seen, nout = set(), 0
        for c, kind, key in used:
            if c in seen:
                continue
            seen.add(c)
            where = [f for f, t in cpp_defs.items() if re.search(r'\b%s::~?\w+\s*\(' % re.escape(c), t)]
            miss = [f for f in where if f not in inslice]
            if where and not any(f in inslice for f in where):
                print("  %s (%s '%s') defined in %s" % (c, kind, key, ", ".join(where)))
                nout += 1
        print("  (%d classes checked, %d with no defining .cpp in the slice list)" % (len(seen), nout))
    if "--check" in argv:
        cur = chk.read(OUT) if os.path.exists(OUT) else ""
        if cur != text:
            print("SliceAiObjectContext.cpp is out of date: rerun forever/tools/slice_gen_context.py")
            return 1
        print("SliceAiObjectContext.cpp is up to date")
        return 0
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", newline="\n") as f:
        f.write(text)
    print("wrote %s: %s" % (os.path.relpath(OUT, ROOT),
                            ", ".join("%d %s" % (len(entries[k]), {"strategy": "strategies"}.get(k, k + "s")) for k in KIND_ORDER)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
