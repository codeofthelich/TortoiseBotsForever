---
id: classes-shaman
title: Shaman Bot Guide
category: classes
summary: Complete guide to Shaman bot AI, totem sets, weapon imbues, chain heals, shocks, and class abilities.
tags: [classes, shaman, healer, dps, totems, melee]
relates_to:
  - classes-overview
---

# Shaman Bot Guide

Shamans provide unmatched group utility through versatile totem sets, elemental shocks, weapon imbues, and potent chain spells across Melee DPS, Caster DPS, and Healing roles.

## Specs & roles

| Spec | Role | Primary Focus |
| :--- | :--- | :--- |
| **Restoration** | Healer | Chain Heal throughput, single-target wave downranking, and totem support. |
| **Enhancement** | Melee DPS | Front-line melee damage, Windfury burst, Stormstrike, and totem utility. |
| **Elemental** | Ranged DPS | High-damage Lightning Bolt and Chain Lightning spells with instant crits. |

The shaman tank spec is Not on ForeverCore yet.

---

## What the bot does in combat

### Restoration (Healer)
- Casts *Chain Heal* when at least two hurt allies stand within the chain's 12.5-yard jump reach of the primary target; cast on a party member it only jumps to that party.
- Opens the low and medium wound bands (20–50% and 50–70%, party and self) with an instant *Riptide* (heal plus HoT), then chooses the direct cast by damage pace: *Lesser Healing Wave* when incoming melee damage would drop the target out of its band before *Healing Wave* lands (while healer mana is comfortable, or when predicted to hit critical health), and downranked *Healing Wave* otherwise. Keeps *Riptide* on a wounded ally so its *Chain Heal* gets the bonus.
- On a critically wounded ally, pops *Nature's Swiftness* and follows with an instant *Healing Wave*; when it is spent or on cooldown the fast *Lesser Healing Wave* lands before the slow *Healing Wave*.
- Out of combat, heals the party's low (20–50%) and medium (50–70%) bands with *Healing Wave* and nearly full members with *Lesser Healing Wave*; a low-mana shaman finishes its drink to the stop line before medium/almost-full top-ups (see [healer resting order](overview.md#healer-resting-order)).
- Deals off-spec damage (*Flame Shock*, *Lightning Bolt*, *Chain Lightning* into packs) per [healer off-DPS rules](overview.md#shared-bot-behaviors) (the `offdps` default kit, `AiPlayerbot.EnableOffSpecStrategies`).

### Enhancement (Melee DPS)
- Fights in melee, keeping weapon imbues active.
- Casts *Stormstrike* on cooldown to amplify nature burst.
- Cycles *Flame Shock* for periodic damage and *Earth Shock* for burst damage.
- Off-heals allies at 20–50% health with *Healing Wave* per [off-healing rules](overview.md#shared-bot-behaviors) (the `offheal` default kit, `AiPlayerbot.EnableOffSpecStrategies`).

### Elemental (Ranged DPS)
- Attacks from range with *Lightning Bolt* and casts *Chain Lightning* against enemy packs.
- Keeps *Water Shield* active for mana regeneration (falling back to *Lightning Shield* before training it).
- Saves *Earth Shock* as a finishing execute below 25% health and below 1500 absolute HP while reserving interrupts for casting targets.
- Respects [party threat back-off](overview.md#shared-bot-behaviors) on *Chain Lightning* when holding 50% or more of tank threat.
- Off-heals allies at 20–50% health with *Healing Wave* per [off-healing rules](overview.md#shared-bot-behaviors) (the `offheal` default kit, `AiPlayerbot.EnableOffSpecStrategies`).

<details>
<summary>Totem orchestration details</summary>

Shamans maintain 4-element totem sets tailored to group composition:
- **Earth Totem:** Drops *Strength of Earth Totem* if melee allies are present and the spell is known; otherwise the slot stays empty.
- Reacts to fears with *Tremor Totem* and to runners with *Earthbind Totem*.
- **Fire Totem:** Drops *Searing Totem* on single targets and *Magma Totem* on packs.
- **Fire Nova:** a burst around whichever fire totem is standing (10 yd, 10 s cooldown), fired on packs. It leaves the totem up, so a tank can drop *Magma Totem* and burst from it.
- **Water Totem:** Drops *Mana Spring Totem* if mana users are present; *Healing Stream Totem* otherwise. Reacts to poison and disease with cleansing totems.
- **Air Totem:** Drops *Windfury Totem* for melee groups; drops *Grace of Air Totem* for casters. Reacts to incoming enemy spells with *Grounding Totem*.
- **Out of Combat:** Totems drop in combat and in the pre-pull window (ready check / rebuff) only — never otherwise out of combat, so a following bot leaves no totems behind in town.
- After the fight *Totemic Recall* refunds the standing set, and nothing re-drops it out of combat, so the refund sticks until the next fight.
- `.bot totem` `mode manual` quiets the automatic rows.
- The reactive rows (*Tremor*, cleansing, *Grounding*, *Earthbind*) still fire on need.
- A slot with a `.bot totem` order takes only the ordered totem, so the reactive rows skip it. *Tremor Totem* alone still takes an ordered earth slot when the group is feared or charmed, and hands it back when it expires.

</details>

---

## Custom abilities

- **Water Shield:** a shaman shield that restores mana; the elemental kit keeps it up.
- **Riptide:** instant heal plus a HoT on a 12 s cooldown; the restoration ladder opens the low and medium bands with it.
- **Fire Nova:** bursts fire damage around the active fire totem (10 yd, 10 s cooldown). It needs a totem standing; no totem, no burst.
- **Totemic Recall:** refunds the standing totem set after a fight. The class line teaches it on Forever, so the row runs there.
- **Earth Shield:** Not on ForeverCore yet; no class line teaches it there (the client's 379 has no skill-line row), so no bot can learn it and there is no row.
- **Earthquake:** Not on ForeverCore yet; no class can learn it there, so the kit has no row.
- **Lightning Strike:** Not on ForeverCore yet; no class can learn it there, so the Enhancement and tank kits have no row.
- **Elemental Mastery:** Not on ForeverCore yet; no shaman ability carries the name, so the kit has no row.
- **Totemic Slam:** Not on ForeverCore yet; the name is absent, so there is no row or action node.
- **Nature's Swiftness:** a Restoration talent: the next nature spell with a cast time under 10 s is instant. The kit pops it on a critically wounded ally and spends the aura on an instant *Healing Wave*. TBC's *Ancestral Swiftness* is not on ForeverCore and has no row.
- **Bloodlust:** Not on ForeverCore yet.
- **Earthshaker Slam:** Not on ForeverCore yet; the shaman tank kit has no taunt, so its lost-aggro answer is *Earth Shock*.

---

## Utility & interrupts

- **Interrupts:** Casts *Earth Shock* to interrupt dangerous enemy spellcasters and healing mobs.
- **Weapon Imbues:** Enhancement prioritizes *Windfury Weapon*, others *Flametongue Weapon*; first-known fallback is *Frostbrand Weapon*, then *Rockbiter Weapon*.
- **Dispels:** Strips enemy buffs with *Purge* and cleanses allies using *Cure Poison* and *Cure Disease*.
- **Resurrection:** Revives dead allies out of combat with *Ancestral Spirit*.
- **Ghost Wolf:** Shifts to *Ghost Wolf* when carrying a flag in PvP.
- **Player Totem Controls:** Players can customize totem sets via [`.bot totem`](../play/commands/bot-panel.md#bot-totem) (`set`, per-element slot, `mode <auto|prepull|manual>`, and `status`); the addon's totem action can also `drop` the set.

---

## Talent builds

Bots spend one talent point per level from 10 to 60 along a preset build. The server checks each point against the class trait tree before it is spent.

The presets follow the level-60 picks of Forever shaman on aotc.gg (read 2026-11-24): a talent that about 60% of that spec's level-60 players take is spent at their usual rank, while talents players take while levelling and drop by 60 are left out, because a bot cannot respec. Points go in the preset's own order, so a levelling bot holds the final build's talents as its level allows.

| Spec Name | Role | 60 Points (Elemental / Enhancement / Restoration) | Key Talents |
| :--- | :--- | :--- | :--- |
| **Restoration** | Healer | `0 / 10 / 41` | Nature's Swiftness, Riptide, Mana Tide Totem, Healing Way, Water Shield. |
| **Enhancement** | Melee DPS | `12 / 34 / 5` | Stormstrike, Flurry, Maelstrom Weapon, Elemental Devastation, Rage of the Farseer. |
| **Elemental** | Ranged DPS | `32 / 8 / 11` | Elemental Fury, Lightning Mastery, Lightning Overload, Call of Thunder, Elemental Focus. |

---

## Class settings

The shaman tank spec is Not on ForeverCore yet; there is no tank talent build on this server. An Enhancement shaman can still be put in the tank role, where it uses its melee kit, but it has no taunt.
