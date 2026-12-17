---
id: classes-hunter
title: Hunter Bot Guide
category: classes
summary: Complete guide to Hunter bot AI, pet management, ranged rotations, melee Survival, and Aspect of the Viper logic.
tags: [classes, hunter, dps, ranged, pet, melee]
relates_to:
  - classes-overview
---

# Hunter Bot Guide

Hunters deliver consistent ranged physical damage, pet management, crowd control via traps, and melee-weaving Survival combat.

## Specs & roles

| Spec | Role | Primary Focus |
| :--- | :--- | :--- |
| **Beast Mastery** | Ranged DPS | Pet empowerment, high physical damage, and enrage burst. |
| **Marksmanship** | Ranged DPS | Heavy ranged shot rotations, party attack power, and *Trueshot Aura*. |
| **Survival** | Ranged DPS | Front-line melee strikes and trap talents (keeps the full ranged shot kit and weaves melee). |

---

## What the bot does in combat

### Beast Mastery & Marksmanship (Ranged DPS)
- Opens with *Hunter's Mark* and *Auto Shot*. With a living tank in the group the mark goes only on the mob the tank is fighting.
- *Auto Shot* needs a bow, gun or crossbow in the ranged slot and matching arrows or bullets in the bags. Bots keep a level-fitting ammo stack topped up on login, on level-up and while playing, and a hunter below level 5 whose ranged slot is empty gets the starter bow back. A hunter with no ranged weapon logs one line on login and fights in melee until it gets one.
- Fires *Aimed Shot* (Marksmanship, once trained, within range) or *Arcane Shot* on cooldown.
- On Forever, a Beast Mastery hunter casts *Summon Hawk* on cooldown: a dive-bomb at range that shares *Arcane Shot*'s cooldown, so it takes that slot and never fires into a mob under the party's crowd control. A Marksmanship hunter adds *Sniper Shot* above *Aimed Shot*: a 4.5-second cast on its own 15-second cooldown, so it fires first when both are ready and *Aimed Shot* fills the gap. Both rows exist only in the Forever build.
- Uses *Steady Shot* as a filler when it is trained.
- Uses *Multi-Shot* only when the splash around the target catches a second fighting enemy, and never into a crowd-controlled mob standing beside it.
- Channels *Volley* against grouped mobs, cancelling the channel if fewer than 2 mobs remain in the area or a mob under the party's crowd control stands in it.
- Multi-Shot and Volley respect [party threat back-off](overview.md#shared-bot-behaviors) when holding 50% or more of the tank's threat.
- Keeps *Serpent Sting* ticking on high-health targets (skipping targets near death).
- Replaces Serpent Sting with *Viper Sting* when the hunter's mana is below 50% and the target has mana (10% or more); a `.bot choice <bot> sting ...` order overrides this gate.
- [`.bot choice <bot> sting <serpent|scorpid|viper|auto>`](../play/commands/bot-panel.md#bot-choice) orders one sting per hunter: it goes on any target without a sting, and the automatic Serpent and Viper rows stand down while it is set.
- Beast Mastery activates *Bestial Wrath* on cooldown. *Rapid Fire* fires for all specs on cooldown.
- Switches between *Aspect of the Hawk* for damage and *Aspect of the Viper* when low on mana. On ForeverCore no trainer teaches the Viper (415423), so the switch only fires for a hunter that has been given the spell (see [Custom abilities](#custom-abilities)). [`.bot choice`](../play/commands/bot-panel.md#bot-choice) orders one aspect per hunter instead; the Hawk upkeep and the low-mana Viper switch both stand down.
- Threat handling (Feign Death, Disengage, multi-mob kiting): see [Threat drops](#threat-drops).

### Survival (Melee / Ranged Hybrid)
- Fights at range with the full shot kit and weaves melee strikes when enemies close in.
- On Forever, the Survival hunter casts *Strider Kick* whenever a mob is in melee reach; the row exists only in the Forever build. No trainer on this core teaches the spell and the automated `.tb train` pass did not apply it, so a pooled bot needs `.tb learn` before the row can fire.
- Uses *Raptor Strike* and *Mongoose Bite* on cooldown without requiring a dodge proc.

### Dead-Zone & Melee Weaving
- If enemies close inside Auto Shot minimum range, ranged hunters trade into melee using *Wing Clip*, *Raptor Strike*, and *Mongoose Bite*, then step back out.
- In the melee kit the hunter always swings: the kit's own attack row arms the auto-attack, so *Raptor Strike* and *Mongoose Bite* (both on-next-swing) land even while the pet or a tank holds the mob's attention.
- When stepping out to shooting range, the hunter prefers a spot with line of sight to its target that steers clear of unpulled hostile packs and enemies approaching from the sides or behind, fanning out away from threats.
- In a party, an open-world hunter walking in sight holds while its path would pass within aggro distance of an idle hostile pack; in dungeons the approach steps back to a pack-safe spot when one exists and still fights when none does.
- When a target is out of line of sight, the hunter moves (rate-limited) to the nearest walkable spot with clear line of sight inside shooting range (outside the dead zone); if none is found after a few tries (or on the first try when the target is already inside minimum range), it switches to melee and closes in.
- The bot switches back to ranged attacks once the mob is pulled off the hunter by the tank or pet, or is rooted (and any active no-LOS melee fallback episode has cleared) — not on distance alone.

### Threat drops
- When the mob the hunter is fighting is on the hunter itself (or about to be) and stands in melee reach, and a living tank is in the group, the hunter casts *Disengage* to drop off the mob's threat list so the tank can take it back. *Disengage* does not move the hunter and is not used as an escape.
- Drops threat more heavily with *Feign Death* upon reaching medium threat. The bot holds back Feign Death if the attacking mob has only the hunter on its threat list to avoid causing scripted encounters to evade.
- When two or more mobs are on the hunter itself, it stops trading: *Wing Clip* on the nearest attacker and a step back out to shooting range, then shoots the mobs chasing it (repeating until the tank takes them back or they die).

<details>
<summary>Pet management and lifecycle details</summary>

- **Lifecycle:** Hunters obtain their pet at level 10; pool hunters logging in below level 10 give up any previously seeded pet, while player-owned or adopted hunters keep theirs.
- A newly summoned pet that appears more than 30 yards away, more than 5 yards above or below the hunter, or out of the hunter's sight is moved beside the hunter once. A normal summon is left alone, and a replacement pet is checked again.
- Automatically summons, feeds, and revives pets out of combat.
- A revive that ends with the pet still dead (the pet was only in its stable slot) waits five minutes before the next try instead of repeating every mana cycle; a revive that works clears the wait at once, so resting and travel keep their turns in between.
- A pet slot that names a pet which is not out — a summon that never reached the world, or a pet the core left behind on a teleport — is not treated as having a pet: once no load can still be in flight, the hunter calls the pet back instead of standing petless.
- When the pet is already fighting a hostile creature while the hunter is out of combat — for example after *Feign Death* dropped the hunter's combat and threat — the hunter attacks the pet's target again and rejoins the fight.
- Sends pets to attack the primary target, holding them back for about two seconds after the group enters combat so a grouped tank can build a lead first (solo hunters and tankless groups send the pet in at once).
- Casts *Mend Pet* below 40% in combat (channeled, below rotation shots in priority) and below 70% out of combat.
- Controls pets in Defensive stance. Solo hunters keep *Growl* on autocast; when grouped with a tank, *Growl* is automatically disabled and the pet uses *Cower* on threat spikes — as soon as the pet's threat on the target passes the tank's, before the mob turns on the pet.
- When an enemy is crowd-controlled, pets are strictly prevented from attacking the controlled target (except a skull-marked focus target).

</details>

---

## Custom abilities

- **Aspect of the Beast:** manual only (`.bot choice aspect beast`); on ForeverCore the class-line autotrain teaches it (13161).
- **Aspect of the Viper:** a hunter aspect that trades damage for mana regeneration; the bot switches to it when mana is low and back to *Aspect of the Hawk* once mana recovers. On ForeverCore no trainer row, preset or class-line pass grants the client's Viper (415423), so a pooled hunter never switches; a GM can teach it with `.tb learn <bot> 415423`, and only a hunter that knows it reaches the low-mana row.
- **Aspect of the Wolf:** Not on ForeverCore yet.
- **Lacerate:** the client's Lacerate on ForeverCore is a pet ability (Survival-line ranks); the hunter's own `lacerate` action has no trigger, so the bot never casts it itself.

---

## Utility & interrupts

- **Enrage Dispel:** Dispels enrage with *Tranquilizing Shot* via the dispel-enrage trigger.
- **Crowd Control:**
  - Deploys *Freezing Trap* on assigned crowd control marks; with `auto cc` on (the default for a real player's party) it also traps a loose extra attacker on its own — a non-tank attacker the tank is not on, above 80% health, not dotted and not already held by another crowd control — and walks into reach to lay the trap. The damage dealers leave a frozen mob for the tank's target or the next valid one. The trap freezes only a mob that walks over it.
  - Casts *Scare Beast* on assigned CC marks only; it sends the beast running, so the automatic pick does not use it.
- **Combat Traps:**
  - Lays *Immolation Trap*, *Frost Trap*, or *Explosive Trap* via *Feign Death*, avoiding melee suicide walks.
- **Snares:** Uses *Concussive Shot* and *Wing Clip* to slow fleeing or pursuing enemies.
- **Flare:** a hunter with *Flare* learned casts it at a hidden enemy within 30 yards — in combat as a high-priority row and out of combat as a normal one — revealing a stealthing rogue or druid.

---

## Talent builds

Bots spend one talent point per level from 10 to 60 along a preset build. The server checks each point against the class trait tree before it is spent.

The presets follow the level-60 picks of Forever hunters on aotc.gg (read 2026-11-24): a talent that about 60% of that spec's level-60 players take is spent at their usual rank, while talents players take while levelling and drop by 60 are left out, because a bot cannot respec. Points go in the preset's own order, so a levelling bot holds the final build's talents as its level allows.

| Spec Name | Role | 60 Points (Beast Mastery / Marksmanship / Survival) | Key Talents |
| :--- | :--- | :--- | :--- |
| **Beast Mastery** | Ranged DPS | `31 / 20 / 0` | Bestial Wrath, Frenzy, Intimidation, Unleashed Fury, Careful Aim. |
| **Marksmanship** | Ranged DPS | `5 / 41 / 5` | Trueshot Aura, Mortal Shots, Barrage, Sniper Shot, Rapid Recuperation. |
| **Survival** | Ranged DPS | `5 / 15 / 31` | Predator's Edge, Improved Tracking, Lethal Attacks, Expose Prey, Survivalist's Discipline. |

---

## Class settings

- [`AiPlayerbot.HunterCarveInReachOnly`](../server/settings/class-behaviour.md#aiplayerbothuntercarveinreachonly): When the hunter has Carve, only uses it on a target already in melee reach.
- [`AiPlayerbot.HunterViperOnLowMana`](../server/settings/class-behaviour.md#aiplayerbothunterviperonlowmana): Controls whether hunters swap to Aspect of the Viper when low on mana. On ForeverCore no trainer teaches the spell (415423), so a pooled hunter stays on Hawk until a GameMaster grants it with `.tb learn`.
