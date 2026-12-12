---
id: classes-warrior
title: Warrior Bot Guide
category: classes
summary: Complete guide to Warrior bot AI, stance dancing, tanking rotations, melee DPS, shouts, and class abilities.
tags: [classes, warrior, tank, dps, melee]
relates_to:
  - classes-overview
---

# Warrior Bot Guide

Warriors serve as primary dungeon tanks or powerful melee DPS, managing dynamic stance switches, rage expenditure, interrupt timing, and defensive cooldowns.

## Specs & roles

| Spec | Role | Primary Focus |
| :--- | :--- | :--- |
| **Protection** | Tank | Defensive Stance holding, Sunder Armor stacking, Shield Slam, and peel taunts. |
| **Arms** | Melee DPS | Battle Stance two-handed strikes, Mortal Strike, Overpower procs, and cleaves. |
| **Fury** | Melee DPS | Berserker Stance dual-wielding, Bloodthirst, Whirlwind, and Execute bursts. |

---

## What the bot does in combat

### Protection (Tank)
- **Pull & Engagement:** With [`AiPlayerbot.WarriorGapCloser`](../server/settings/class-behaviour.md#aiplayerbotwarriorgapcloser) on (off by default), out of combat, with a target 8-25 yards away, swaps to Battle Stance and opens with *Charge*, then swaps back to Defensive Stance. A mob already hitting a party member (a pack a rogue or healer pulled) is charged first; a crowd-controlled mob never is. In a dungeon an unengaged pack is only charged on a melee pull or attack order. Ranged pulls using bows, guns, or thrown weapons fire when line of sight or distance requires it ([`AiPlayerbot.WarriorGapCloser`](../server/settings/class-behaviour.md#aiplayerbotwarriorgapcloser)).
- **Automatic pull-back:** In a dungeon, when the tank starts a pull on its own, it opens from range and then walks the pack back to the group, so the fight happens at the party instead of at the pack. A `pullback` order uses the same return; it ends when the tank reaches the anchor or after `AiPlayerbot.PullBackMaxReturnTime` (15 seconds).
- **Healer Rescue:** In combat, a mob hitting the healer or another non-tank member 8-25 yards away gets *Intercept* (a Berserker Stance swap and back) when the rage left after the swap pays for it; otherwise the tank runs in and taunts.
- **Threat Generation:**
  - Maintains *Shield Block* on cooldown, which opens up *Revenge*.
  - Stacks *Sunder Armor* to 5 stacks, refreshing before expiry. With [`AiPlayerbot.AnnounceSunderStacks`](../server/settings/class-behaviour.md#aiplayerbotannouncesunderstacks) on (off by default), says "5 Sunders on <target>" once per elite or boss target when a real player is in the group; damage-dealing warriors do the same.
  - Casts *Shield Slam* on cooldown (or when procced by Improved Shield Slam).
  - Uses *Thunder Clap* against 2 or more melee attackers. On Forever the spell needs Battle or Defensive Stance; the tank stays in Defensive, so it can cast it.
  - Opens with *Shield Slam* when it is ready and treats *Sunder Armor* as the filler while the stack builds.
  - On Forever, presses *Victory Rush* whenever a killing blow opens its window: a free hit that also heals the warrior and builds threat, above the plain rotation while *Shield Block* and *Revenge* keep their higher band. The core grants the window aura (402975) on the killing blow, so the row fires inside it; the spell itself is class-line and the automated `.tb train` pass did not apply it even though class trainer 23 teaches it at level 20, so a pooled bot needs a trainer visit or `.tb learn` before it can cast. The row exists only in the Forever build.
- **Mitigation & Taunts:**
  - Activates *Shield Wall* at low health (20–50%) and holds *Last Stand* for critical health emergencies (below 20%). Both lines are the `CriticalHealth` (20) and `LowHealth` (50) defaults.
  - Taunts with *Taunt* immediately if any attacker peels onto non-tank party members.
  - Intervenes to intercept attacks aimed at focused group members.
  - Falls back to *Mocking Blow* (from Battle Stance, back to Defensive after) when *Taunt* is on cooldown and the mob left the tank.
  - Saves *Challenging Shout* for real emergencies: 3 or more loose mobs on non-tanks, not for a pack it already holds.
- **Buffs:** Keeps *Battle Shout* on the party like the other specs, under the same *Blessing of Might* and 10-rage checks, and applies a sharpening or weight stone to its weapons between fights. It adds *Demoralizing Shout* on top.

### Arms & Fury (Melee DPS)
- **Opening (both specs):** With `AiPlayerbot.WarriorGapCloser` on (off by default), out of combat and with the target 8-25 yards away, opens with *Charge* (Fury swaps to Battle Stance for it and back to Berserker Stance after); a crowd-controlled mob is never charged, and in a dungeon only a mob already in the fight is.
- **Arms:**
  - Fights in Battle Stance, maintaining *Rend*, casting *Mortal Strike* on cooldown and *Overpower* on dodges. It swaps to Berserker Stance for *Pummel* and *Intercept*, then back to Battle Stance, but never dances for anything else — and never casts *Thunder Clap* in a group (a tank-only spell; solo Arms keeps it).
  - Casts *Spearing Strike* when its build has the talent (a Forever Arms talent: 15 rage, 20 s cooldown, 75% weapon damage with a bonus against giants, dragonkin and mounted targets) between *Mortal Strike* and *Heroic Strike*; it only fires from Battle Stance.
  - On Forever, presses *Victory Rush* whenever a killing blow opens its window: a free hit that also heals the warrior, above the normal rotation and below *Execute*. Fury presses it the same way (its execute row sits lower, so the free hit wins while the window is open). The core grants the window aura (402975) on the killing blow, so the row fires inside it; the automated `.tb train` pass did not apply the spell even though class trainer 23 teaches it at level 20, so a pooled bot needs a trainer visit or `.tb learn` before it can cast. The row exists only in the Forever build.
  - Cleaves packs with *Sweeping Strikes* (Battle Stance, 3 or more attackers in melee) and *Whirlwind* (only while already in Berserker Stance). *Sweeping Strikes* and its rage spenders agree on the pack size, so on two targets Arms keeps its single-target cycle instead of holding damage back for a buff that never fires. *Sweeping Strikes* is never started, and is dropped, beside a mob under the party's crowd control.
- **Fury:**
  - Fights in Berserker Stance, centering rage spend on *Bloodthirst* and *Whirlwind*. The build takes Dual-Wield Specialization.
  - Skips *Thunder Clap* on Forever: the spell needs Battle or Defensive Stance, and the Fury kit is pinned to Berserker Stance. A Battle swap would keep only the Tactical Mastery rage while the Berserker upkeep row pulls it straight back, so the row stands down instead of failing a cast every time.
  - Activates *Death Wish* and *Recklessness* in hard fights; uses *Retaliation* at high health against 2 or more melee attackers.
  - Rests in Berserker Stance between fights, so there is no Battle/Berserker swap per pull.
- **Feared:** breaks the fear with *Berserker Rage*, falling back to *Death Wish* when *Berserker Rage* cannot be cast (on cooldown, or not learned). Protection reads the same fear row.
- **Snaring:** *Piercing Howl* is cast on the runner the snare pick names and only lands on a mob inside its own 10-yard radius (in a raid, only a runner beside the warrior, whatever the current target); a refused Howl falls back to *Hamstring* on that tick in a dungeon, and in a raid no Hamstring chase follows, not even when the Howl itself fails after it was picked.
- **Execute Phase:** When targets drop below 20% health, *Execute* becomes top priority, consuming all available rage.
- **Finishing Runners:** Warriors charge and run after fleeing enemies within 25 yards per [shared runner rules](overview.md#shared-bot-behaviors); *Intercept* closes the last stretch when it is ready.

---

## Custom abilities

- **Master Strike:** Not on ForeverCore yet.
- **Defensive Tactics:** Not on ForeverCore yet.

---

## Utility & interrupts

- **Interrupts:**
  - *Protection:* Relies strictly on *Shield Bash* to remain in Defensive Stance.
  - *Fury:* Uses *Pummel* (in Berserker Stance).
  - *Arms:* Uses *Pummel* first (stepping into Berserker Stance and back to Battle), falling back to *Shield Bash* without stance dancing.
  - Interrupts only fire on active cast bars or channels; delayed instants never trigger interrupts.
- **Shouts:** Maintains *Battle Shout* on party members (skipping if an equal or stronger *Blessing of Might* is active, or below 10 rage). Protection also maintains *Demoralizing Shout*. *Intimidating Shout* is off in dungeons, raids, and real-player groups unless that bot holds the `aoe fear` strategy ([`.bot strategy`](../play/commands/party-actions.md#strategies) `+aoe fear`; `-aoe fear` restores the default).
- **Rage gates:** *Disarm* is only cast on a target that carries a weapon and only with the 20 rage it costs; *Bloodrage* is used on every cooldown while the warrior is in combat, above 50% health (the spell costs health) and under 30 rage, so the pull's opening cast stays and a rage-thin tank keeps its bar filled. *Heroic Strike* keeps its rage until the best builder the level has is also affordable: 25 rage below level 20 (Thunder Clap's 20), 30 from 20 to 39 (Whirlwind's 25 at 36), and 40 from 40 (Bloodthirst, Mortal Strike and Shield Slam cost 30). Unusable rows are skipped, so low-rage ticks go to *Sunder Armor* and *Revenge* instead.

---

## Talent builds

Bots spend one talent point per level from 10 to 60 along a preset build. The server checks each point against the class trait tree before it is spent.

The presets follow the level-60 picks of Forever warriors on aotc.gg (read 2026-11-24): a talent that about 60% of that spec's level-60 players take is spent at their usual rank, while talents players take while levelling and drop by 60 are left out, because a bot cannot respec. Points go in the preset's own order, so a levelling bot holds the final build's talents as its level allows.

| Spec Name | Role | 60 Points (Arms / Fury / Protection) | Key Talents |
| :--- | :--- | :--- | :--- |
| **Fury** | Melee DPS | `17 / 34 / 0` | Bloodthirst, Death Wish, Flurry, Dual Wield Specialization, Improved Whirlwind. |
| **Protection** | Tank | `4 / 15 / 32` | Shield Slam, Concussion Blow, Last Stand, Bastion, Defiance. |
| **Arms** | Melee DPS | `32 / 19 / 0` | Mortal Strike, Sweeping Strikes, Weaponmaster, Impale, Spearing Strike. |

---

## Class settings

- [`AiPlayerbot.WarriorGapCloser`](../server/settings/class-behaviour.md#aiplayerbotwarriorgapcloser): Lets warriors open with *Charge* from 8–25 yards and use *Intercept* to rescue a party member; off by default.
- [`AiPlayerbot.AnnounceSunderStacks`](../server/settings/class-behaviour.md#aiplayerbotannouncesunderstacks): Says "5 Sunders" once per elite or boss target when a real player is in the group; off by default.

General combat, tanking, and pull settings are configured in [Combat settings](../server/settings/combat.md).
