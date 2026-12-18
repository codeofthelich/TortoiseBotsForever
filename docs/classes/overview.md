---
id: classes-overview
title: Class AI & Roles Overview
category: classes
summary: Summary of the nine Vanilla classes, spec detection, combat roles, and shared behaviors in TortoiseBots.
tags: [classes, overview, roles, specs, combat]
relates_to:
  - classes-warrior
  - classes-paladin
  - classes-hunter
  - classes-rogue
  - classes-priest
  - classes-shaman
  - classes-mage
  - classes-warlock
  - classes-druid
---

# Class AI & Roles Overview

Bots cover all nine Vanilla classes. Each bot is assigned a spec for its class and spends its talent points along that spec's preset build, then fights in that spec's style. The presets are built from the level-60 picks of Forever players for each spec (aotc.gg, read 2026-11-24).

## Supported Roles & Classes

| Class | Tank | Healer | Melee DPS | Ranged DPS | Crowd Control (CC) | Interrupts |
| :--- | :---: | :---: | :---: | :---: | :--- | :--- |
| **[Warrior](warrior.md)** | Prot | - | Arms, Fury | - | Intimidating Shout, Concussion Blow | Shield Bash, Pummel |
| **[Paladin](paladin.md)** | Prot | Holy | Retribution | - | Hammer of Justice, Repentance | Hammer of Justice, Repentance |
| **[Hunter](hunter.md)** | - | - | - | BM, MM, Survival | Freezing Trap, Scare Beast | None |
| **[Rogue](rogue.md)** | - | - | All Specs | - | Sap, Blind, Gouge | Kick |
| **[Priest](priest.md)** | - | Holy, Disc | - | Shadow | Shackle Undead, Psychic Scream (PvP and close range only) | Silence (Shadow) |
| **[Shaman](shaman.md)** | - | Resto | Enhancement | Elemental | None | Earth Shock |
| **[Mage](mage.md)** | - | - | - | All Specs | Polymorph | Counterspell |
| **[Warlock](warlock.md)** | - | - | - | All Specs | Fear, Banish | Spell Lock (Felhunter) |
| **[Druid](druid.md)** | Bear | Resto | Cat | Balance | Entangling Roots, Hibernate | Bash |

---

## Spec Detection & Strategy Selection

The bot counts spent talent points in each of its three class trees. The tree with the most points picks the combat strategy. Hybrid classes also read stance, form, and gear to confirm the role.

A player can override the result with `.bot role <self|bot> <tank|healer|dps|clear|spec>`, and with `.tb role <bot> <tank|healer|dps|none>` for their own party or commanded bots; a GameMaster has the same write in `.tb role <bot> <tank|healer|dps|none>` and `.tb spec <bot> <tab|spec|none>`. The forced role also picks the tree the bot's gear is scored against, so a role change re-targets stat weights and upgrade scoring without a respec; a class-spec word (or a forced spec tab) sets the tab itself and wins when set.
Without an override, role detection uses:
- Party composition, stance or form, and tanking gear. A warrior's stance is the tank read from level 10 (Defensive Stance); a shield alone is the starter read below that level, so a shield left from a cleared tank order does not keep a warrior a tank.
- A feral druid plays Bear only when given the tank role; otherwise it plays Cat.
- The shaman tank spec is Not on ForeverCore yet, so no shaman is detected as a tank from its build.

---

## Shared Bot Behaviors

| Subsystem | Trigger | Bot Behavior |
| :--- | :--- | :--- |
| **Resting & Recovery** | Out of combat, health or mana low. | Sits and eats or drinks to recover. A low-mana healer finishes its drink to the stop line before medium/almost-full top-ups; critical and low health still heal at once. See [Combat settings](../server/settings/combat.md). |
| **Buffs & Imbues** | Buff missing on self or party member. | Recasts class buffs, seals, auras, and weapon poisons out of combat. |
| **Targeting & Assist** | Tank or party leader engages. | Assists the leader's target and leaves crowd-controlled mobs alone. |
| **Finishing Runners** | Enemy mob flees below 30% health. | Ranged DPS finish within spell range; eligible melee close distance. See details below. |
| **Threat Back-Off** | AoE threat at 50% of the tank's, single-target threat climbing past the tank's. | Pauses high-threat spells until threat stabilizes. Controlled by the `threat` strategy. |
| **Healer Off-DPS** | Party stable (heal target at or above 90%), own mana above the fight reserve, and the mob already fighting the group. | Contributes damage; healing always wins. Controlled by the `offdps` strategy. |
| **DPS Off-Healing** | An ally drops into a wound band (see below). | Casts emergency heals instead of attacking. Controlled by the `offheal` strategy. |
| **Spell Downranking** | Friendly target wounded but not in critical danger. | Casts the lowest rank that covers the missing health. |
| **Healer Positioning** | Party member out of heal range or line of sight. | Moves toward the tank or the injured member. |
| **Looting & Gathering** | Corpse or nearby gathering node. | Pool and party bots approach corpses, loot quest items, and roll on group loot. |

<details>
<summary>Runner finishing, threat back-off, off-DPS, downranking, and healer positioning details</summary>

### Finishing Runners

When an enemy mob flees below 30% health (fleeing or fleeing for help, still in the fight, and not feared or crowd-controlled):
- Ranged DPS finish the target within spell range (plus a small slack).
- Melee bots, the tank included, chase it up to 25 yards from where they stood when the fight started.
- In a dungeon run, no chase goes further than 30 yards from where that step's first fight started, and that spot is kept for the whole step: a chase that re-enters combat does not move it. A runner that draws within another, unpulled pack's aggro reach (plus 8 yards) is left alone, and the fight counts as fruitless. The bots' own finish pick reads the same pack rule, so they drop such a runner that tick, and a chase order already out is withdrawn: the tank holds its mob and the rest come back to it. A pack read that does not answer within 2 seconds does not hold the fight on an empty order. Groups outside a run have no such bound beyond each bot's own reach.
- During `stay` holds, melee bots hold position while ranged bots shoot within spell range.
- Healers never chase runners.
- The active runner is kept until it dies or escapes, and crowd-controlled targets are never chased.
- In a dungeon run, a bot lets a fleeing enemy go when following means dropping more than 6 yards down or losing the path. Stairs and slopes are still chased, and so is an enemy the player ordered the bot to attack. The enemy is left alone for up to 30 seconds. Pool bots and normal groups are not affected.

### Party Threat Back-Off

In groups with the `threat` strategy active, damage dealers watch their threat against the tank. AoE threat at 50% of the tank's pauses area spells (*Volley*, *Multi-Shot*, *Blizzard*, *Flamestrike*, *Rain of Fire*, *Chain Lightning*) until threat stabilizes. Single-target threat pauses nukes only once it is climbing to pass the tank (at or above 80% with a rising trend), not on a flat 80% reading. Boss-specific threat-successor rows (`ai_boss_tactic` kind `threat_successor`) are **Not on ForeverCore yet**; without one, a taunt-immune boss keeps the highest tank as the reference, so the raid still has a working cap. On a taunt-immune target, with or without the row, the back-off also holds in a commanded group while the mob hits a member; elsewhere it still yields.

### Healer Off-DPS (`offdps`)

Healing specs get `offdps` by default (Discipline and Holy priests, Restoration shamans and druids, Holy paladins). When it is on, the healer only attacks when every condition holds:
- Nobody needs healing: the heal target (worst-off member, tank favored) is at or above 90% health (`AlmostFullHealth` default).
- The healer's own mana is above the fight reserve: 85% in hard fights, 70% in even or easy fights, 95% in raids.
- The mob already fights the group (or the player explicitly ordered the attack); healers never open on a fresh mob.
- No ordered pull is walking in, and the bot is not the run leader's heal-only healer.

Damage rows sit at the lowest priority, so any firing heal outbids them. Solo or far from the group, the healer fights like a normal bot; a solo healer whose damage spell can never land walks into melee and falls back to its weapon rather than standing in the fight, and a fight five minutes long in which the healer has not taken a single point off its target is given up however many targets it swapped through, so it walks on instead.

What each class casts: priests use *Shadow Word: Pain*, *Holy Fire*, *Smite*, *Starshards*, *Mind Blast* (*Holy Nova* into packed melee, wand when mana is spent); druids cast *Moonfire*, *Wrath*, *Starfire*; shamans use *Flame Shock* and *Lightning Bolt* (*Chain Lightning* into packs); paladins use *Hammer of Wrath* on dying targets, *Holy Shock*, *Judgement* and *Exorcism* on Undead or Demon targets (*Consecration* into packed melee). See the class pages for details.

### DPS Off-Healing (`offheal`)

Damage specs of hybrid classes get `offheal` by default (Shadow priests, Elemental and Enhancement shamans, Retribution paladins, Cat and Balance druids). When it is on, the damage dealer stops attacking and heals once an ally falls into a wound band:

| Class | Ally below 20% (critical) | Ally at 20–50% (low) | Ally at 50–70% (medium) |
| :--- | :--- | :--- | :--- |
| Priest (Shadow) | *Power Word: Shield*, then *Flash Heal* | *Greater Heal* | *Renew* |
| Shaman (Ele/Enh) | - | *Healing Wave* | - |
| Paladin (Ret) | *Lay on Hands* | *Holy Light* | - |
| Druid (Cat/Balance) | *Regrowth*, then *Healing Touch* | *Regrowth* | - |

Retribution's *Blessing of Protection* on an attacked ally sits in the same off-heal kit at critical priority.
Off-heals outbid damage, so they fire the moment an ally enters a band; outside the bands the bot keeps its normal rotation. Out of combat only the low band (20–50%) heals. Off-heals use the same care as real heals (downranking, no wasteful casts at high health), and are never held back at or below 50% ally health (the `LowHealth` default). A Shadow priest in *Shadowform* skips the medium-band *Renew* while another healer covers the ally; at or below 50% it always heals.

### Switching off-spec behavior on and off

Per bot, use [`.bot behavior <bot|party|raid> offheal|offdps <on|off>`](../play/commands/bot-panel.md#bot-behavior) (the addon's bot panel shows the switch that fits the bot's current spec), whisper the bot, or use `.tb strategy` (GameMaster):
- `/w <BotName> co +offheal` or `/w <BotName> co -offdps` (`co ?` lists active combat strategies).
- `.tb strategy <bot> co +offdps`, or use `role:<tank|healer|dps>` in place of the bot, for one bot or every bot of a role.
- Changes are saved per bot.
- A spec change (`.bot role <bot> <spec>`, `.tb spec`, `.tb role <bot> <tank|healer|dps|none>`, the addon's role and spec pickers, or a talent respec) sets the new spec's default again: a healer spec gets `offdps` and loses `offheal`, a damage spec the other way round, a tank spec neither. A spec word is refused while a dungeon run, a group fill or the dungeon finder holds the bot's role.
- Server admins set the default with `AiPlayerbot.EnableOffSpecStrategies` (`1` on by default; `0` leaves every bot on its spec kit only). A per-bot switch still wins for that bot.

### Spell Downranking

Healing bots pick the lowest spell rank that covers the target's missing health plus the damage expected during the cast time, to save mana, and never a rank the healer cannot pay: when the top rank is unaffordable, the line is cast at the most expensive rank the mana covers instead of being skipped for a lower-level spell. A priest therefore keeps casting *Heal* at its affordable rank (party or self) rather than switching to *Lesser Heal* while any *Heal* rank is payable; *Lesser Heal* is only the fallback when no *Heal* rank is known or the cheapest known rank is unaffordable. Full ranks are used at or below critical health (`CriticalHealth`, 20% default). Some lines never downrank: heal-over-time spells, shields, area heals, and cooldown heals.

### Healer Resting Order

Out of combat, when nobody is in combat and nobody is below the low-health line, a healing bot whose mana is under the drink start line (`HighMana` 65% default) sits down to drink to the stop line (`AlmostFullHealth` 90% with the item cheat, 85% otherwise) before topping up a member in the medium or almost-full band. While the bot is drinking or resuming a cut-short drink below that stop line, those top-ups and the priest's *Renew* top-up wait instead of standing the bot up; a danger heal (critical or low health) always fires immediately. A healer with no usable drink, or whose follow/meal gate refuses the drink, falls through to its heals instead of idling.

### Healer Positioning

When a party member is out of heal range or line of sight:
- The healer moves toward that member. The default follow anchor is the tank when nobody is injured.
- If another living healer already has that member in range and sight, the healer does not move unless the member is at or below critical health.
- Silenced, pacified, crowd-controlled, or out-of-mana (below 20%) healers do not count as covering a member.
- Out of combat, healers only move to members below 90% health.

</details>
