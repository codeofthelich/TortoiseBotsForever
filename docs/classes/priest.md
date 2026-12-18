---
id: classes-priest
title: Priest Bot Guide
category: classes
summary: Complete guide to Priest bot AI, healing ladders, Power Word Shield rules, threat drops, Shadow DPS, and class abilities.
tags: [classes, priest, healer, dps, ranged]
relates_to:
  - classes-overview
---

# Priest Bot Guide

Priests provide comprehensive healing coverage through layered spell ladders, damage absorption shields, party dispels, and viable ranged Shadow DPS.

## Specs & roles

| Spec | Role | Primary Focus |
| :--- | :--- | :--- |
| **Holy** | Healer | Maximum throughput healing, group AoE heals, and spirit scaling. |
| **Discipline** | Healer / Support | Damage absorption shielding, mana efficiency, and support damage. |
| **Shadow** | Ranged DPS | Periodic Shadow damage, Mind Flay channels, and Vampiric Embrace party healing. |

---

## What the bot does in combat

### The Priest Healing Ladder
Priests select healing spells based on health bands (bands follow [Combat settings](../server/settings/combat.md); all lines below use the defaults Critical 20 / Low 50 / Medium 70 / Almost-Full 90):
- **Critical (below 20%):** *Power Word: Shield* + *Penance* (Discipline) + *Flash Heal* (missing *Flash Heal* rows fall through to *Greater Heal* / *Heal* / *Lesser Heal*).
- **Low (20–50%):** *Power Word: Shield* + *Penance* (Discipline) + *Greater Heal* (+ *Heal* / *Lesser Heal* fallbacks at low level). The same heavy-damage and low-mana pace rule as the medium band applies here, so the pick never downgrades from fast *Flash Heal* to a slow cast as the bar crosses the band line; loose mobs on non-tanks keep *Flash Heal* ahead.
- **Medium (50–70%):** *Power Word: Shield* + *Greater Heal* / *Heal* / *Lesser Heal* by deficit (Holy also uses *Renew* for light wounds). Heavy incoming damage (the bar would leave the band before a slow cast lands) switches the pick to fast *Flash Heal* while the healer's mana is comfortable; a low-mana healer keeps the efficient heals unless the member is about to fall into the critical band.
- **Almost-Full (70–90%):** *Renew* (Discipline shields first). The tank also keeps its own *Renew* whenever it is below the almost-full line, even while another member is more wounded and owns the party-wide HoT row.
- The same ladder covers the priest's own health, not only party members: at or below the low line the healer shields itself before starting the cast-time heal, and *Desperate Prayer* still sits above the shield at critical health. *Weakened Soul* (15 seconds) spaces the self-shield out; while it is up the band falls through to the direct heals as usual.
- **Tank Prayer:** *Prayer of Mending* is placed on the main tank whenever the party has no copy of it out; the prayer heals the next damage the tank takes and then jumps to another member.
- **Multiple Injured:** *Prayer of Healing* when 3 or more members of the target's party within 40 yards of the target are hurt at or below 70%. The spell only reaches the target's party, so hurt raid members in other parties do not trigger it.

Direct heals are downranked to match target wounds per [shared downranking rules](overview.md#shared-bot-behaviors), using the lowest rank covering missing health, and never a rank the priest cannot pay: short of the top *Heal* rank, the bot casts the best affordable *Heal* rank instead of falling back to *Lesser Heal*, on party members and on itself alike. *Lesser Heal* is kept out of automatic selection as soon as the priest knows any *Heal* rank (rank 1 at level 16) and can pay the cheapest *Heal* rank it knows; when no *Heal* rank is known or none is affordable, it remains the fallback. Out of combat, a low-mana priest finishes its drink to the stop line before medium/almost-full top-ups (see [healer resting order](overview.md#healer-resting-order)); danger heals still land at once. Full ranks are used at or below critical health (20% default) — or when heavy incoming damage would push the target below it before the cast lands. *Desperate Prayer* serves as a self-only emergency heal.

### Power Word: Shield & Weakened Soul Refusal
The bot verifies that the target does not have the *Weakened Soul* debuff before casting *Power Word: Shield*. If present, the shield is skipped in favor of direct heals. Above 20% health the shield is also held off a warrior or bear tank, in or out of combat, since absorbed hits give no rage and starve the tank's threat (a shield cast between pulls still eats the next pull's opening hits); the shield still lands as the save at or below 20%. A warrior in Defensive Stance or a druid in Bear Form counts as a tank for this rule even without Protection or Feral talents, but an explicitly assigned non-tank role wins over the stance. A damage-dealing warrior who switches to Defensive Stance counts as a tank while he holds it, unless he has an assigned non-tank role.

### Threat Drops & Loose Adds
- **Fade:** Casts *Fade* when climbing toward the tank's threat (60% or more) on a mob the tank holds, or immediately when attacked by a mob in a group (the attacked row runs at the highest priority; the climbing-threat row sits below heal rows).
- **Loose Add Priority:** If loose mobs attack non-tanks, Holy and Discipline priests prioritize fast *Flash Heal* casts over slow *Greater Heal* casts to avoid drawing further aggro.

### Shadow DPS Rotation
1. Maintains *Shadowform*.
2. Keeps *Vampiric Embrace* active on primary targets (party healing comes from the server spell effect).
3. Applies and maintains *Shadow Word: Pain* (plus *Devouring Plague* wherever known — an undead racial, gated by the spellbook).
4. Casts *Mind Blast* on cooldown.
5. Channels *Mind Flay* as primary filler, stacking *Shadow Weaving* where talented.
6. Casts *Silence* to interrupt dangerous enemy spellcasters and healers.
7. Off-heals wounded allies (*Power Word: Shield*, *Greater Heal*, *Renew* by wound band) per [off-healing rules](overview.md#shared-bot-behaviors) (the `offheal` default kit, `AiPlayerbot.EnableOffSpecStrategies`). In *Shadowform* the priest leaves a *Renew* to another healer who already covers that ally, and drops the form only when its heal can go out at once (not during a global cooldown or a wand swing).

<details>
<summary>Healer off-spec damage and wand stops</summary>

- **Off-spec DPS:** Enabled by default via the `offdps` strategy (`AiPlayerbot.EnableOffSpecStrategies`) per [healer off-DPS rules](overview.md#shared-bot-behaviors), casting *Shadow Word: Pain*, *Holy Fire*, *Smite*, *Starshards* (only above 50% mana and beyond 15 yards), or *Mind Blast* (*Holy Nova* into packed melee) against engaged mobs.
- **Wand threshold and finish:** Below `AiPlayerbot.LowMana` (default 15 %) a shadow priest wands as its main damage, keeping mana for heals, shields and emergencies; solo, a mob within three wand hits dies to the wand instead of another nuke. Healer priests keep their `healer should wand` rules (heals always outrank the wand) and use `AiPlayerbot.HealerWandManaPct` for their reserve.
- **Wand Stops:** Healing or casting breaks the running wand by itself; the bot stops a healer's wand as soon as somebody needs a heal, the wand's mob is not engaged, or the run leader keeps the healer to heals. A `wand blocks cc` trigger also covers a queued *Shackle Undead*.

</details>

---

## Custom abilities

- **Chastise:** a ranged disorient at interrupt priority, used to stop enemy casters.
- **Ascendance:** Not on ForeverCore yet; no priest ability carries the name, so the kit has no row.

---

## Utility & interrupts

- **Party Buffs:** Maintains *Power Word: Fortitude*, *Divine Spirit*, and *Shadow Protection*. Replaces single-target casts with group prayers (*Prayer of Fortitude*, etc.) when trained and reagents are stocked.
- **Fear Ward:** Casts *Fear Ward* on the party tank first to prevent fear-based wipes, re-applying once the cooldown clears.
- **Dispels:** Uses *Dispel Magic* on allies, and *Abolish Disease* (falling back to *Cure Disease*) on infected party members.
- **Crowd Control:** Casts *Shackle Undead* on an undead CC target: an assigned mark always wins, and with `auto cc` on (the default for a real player's party in the open world and 5-man dungeons) it also shackles a loose undead that hits a non-tank group member or that member's pet, that the tank is not attacking or targeting and that is above 80% health. A healing priest leaves the add to a non-tank party bot whose automatic crowd control fits the creature first; open world and raids also free-pick. Damage dealers leave a shackled mob for the tank's target or the next valid one. *Psychic Scream* is off in dungeons, raids, and real-player groups unless that bot holds the `aoe fear` strategy ([`.bot strategy`](../play/commands/party-actions.md#strategies) `+aoe fear`; `-aoe fear` restores the default).
- **Resurrection:** Revives fallen allies out of combat with *Resurrection* (dropping *Shadowform* first).

---

## Talent builds

Bots spend one talent point per level from 10 to 60 along a preset build. The server checks each point against the class trait tree before it is spent.

The presets follow the level-60 picks of Forever priests on aotc.gg (read 2026-11-24): a talent that about 60% of that spec's level-60 players take is spent at their usual rank, while talents players take while levelling and drop by 60 are left out, because a bot cannot respec. Points go in the preset's own order, so a levelling bot holds the final build's talents as its level allows.

| Spec Name | Role | 60 Points (Discipline / Holy / Shadow) | Key Talents |
| :--- | :--- | :--- | :--- |
| **Holy** | Healer | `18 / 33 / 0` | Spirit of Redemption, Spiritual Guidance, Spiritual Healing, Prayer of Mending, Divine Fury. |
| **Shadow** | Ranged DPS | `13 / 0 / 38` | Mind Flay, Shadowform, Vampiric Embrace, Shadow Weaving, Darkness. |
| **Discipline** | Healer / Support | `31 / 20 / 0` | Power Infusion, Penance, Divine Aegis, Renewed Hope, Soul Warding. |

---

## Class settings

There are no class-specific configuration flags for Priests. General healing thresholds, mana reserves, and reaction times are configured in [Combat settings](../server/settings/combat.md).
