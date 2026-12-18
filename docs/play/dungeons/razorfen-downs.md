---
id: play-dungeons-razorfen-downs
title: Razorfen Downs Guide
category: play
summary: The proven Razorfen Downs route for the run leader, with its three legs, pulls and bosses, the level-40 full-run proof, its keys and its limits.
tags: [guide, dungeon, razorfen-downs, run-leader, route, bosses]
relates_to:
  - play-dungeon-reference
  - play-dungeons-and-raids
  - play-dungeon-run-leader
  - play-known-limitations
plan: razorfen_downs
map: 129
dungeon: Razorfen Downs
order: 4
reference_order: 16
level: 40
proof: full run
proof_date: 2026-12-09
players_blurb: "The proven route, the three bosses and the level-40 proof's limits."
guide_blurb: "the three legs, the 59 pulls and the three bosses, proven at level 40"
---

# Razorfen Downs Guide

Razorfen Downs is a five-man instance on map 129. The `razorfen_downs` plan is proven end to end: a full
self-driven run finished all 488 steps, cleared 59 of 59 pulls and killed the three bosses, with 0 deaths, 0 wipes,
0 pauses and 0 helps, in 4814 seconds (about 80 minutes).

- **Recommended level:** 40 or higher. The proof ran a level-40 party.
- **Party:** one tank, one healer and three damage dealers, all host bots.
- **Plan:** `razorfen_downs` (3 legs, 488 steps, 59 pulls).

## Before you start

The run leader is a GameMaster tool. Bind the party to its tank first, then start the plan:

```text
.tb master party <LeadBot> <Commander>
.tb run start <LeadBot> razorfen_downs
```

`AiPlayerbot.DungeonSelfClear` must be on (default `1`). The plan walks, pulls and fights; it has no door, object,
loot or event steps.

## The route

The plan is three legs, one per boss, and the run plays them in order.

| Leg | Name | Steps | Pulls | What it covers |
| :---: | :--- | ---: | ---: | :--- |
| 0 | `mordresh_fire_eye` | 62 | 10 | The outer ring from the instance entrance to Mordresh Fire Eye. |
| 1 | `glutton` | 150 | 30 | The loop back through the central ring and down into the lower level, to Glutton. |
| 2 | `amnennar_the_coldbringer` | 276 | 19 | The lower level, then back up to the top ring and Amnennar the Coldbringer. |

Every leg is walk, pull, boss: the run gathers the party, pulls each listed pack, and moves on when the pack is
clear. There is no special step to watch for. The route clears the trash between the entrance and each boss, so a
straight run spends most of its time in leg 1 and leg 2.

## Bosses

No per-boss tactic rows ship for Razorfen Downs. The run pulls each boss as a boss step; the tank picks the boss up
and the party fights it with its ordinary class AI. A movement or add order a script would give is not there, so the
party leader watches the fight.

| Boss | Leg | What the bots do | What to watch |
| :--- | :---: | :--- | :--- |
| Mordresh Fire Eye (7357) | 0 | The run clears the ring's pulls, then pulls him as a boss step; the tank holds him and the party assists. | Fireball and Fire Nova. Nothing scripts an interrupt, so a kick is only what a class AI casts on its own. |
| Glutton (8567) | 1 | The run clears 30 pulls on the way down, then pulls him as a boss step. | He casts Enrage; keep the healer's mana for it. |
| Amnennar the Coldbringer (7358) | 2 | The run clears 19 pulls across the lower level, then pulls him as a boss step. | He summons Frost Spectres and casts Amnennar's Wrath and Frost Nova. There is no kill-first row for the spectres, so they are ordinary class-AI targets. |

A named caster, Ragglesnout (7354), is on the plan's kill-first list. If he joins a pull, damage dealers switch to
him until he is down.

## Known limits

- **No boss scripts for this map.** The boss steps give the party a target and nothing else: interrupts, add control,
  stand seats and movement rules come from the general class AI, not from a Razorfen Downs row.
- **Automatic crowd control was off in the proof** (`AiPlayerbot.DungeonRunAutoCc = 0`). The run placed no automatic
  mark; the plan's crowd-control lists were not used.
- **The stand-before-pull search is not in this build.** `AiPlayerbot.DungeonRunStandPullPreCc` is not read on
  ForeverCore, so its proof value (`0`) changes nothing.
- **A stalled walk is named, not hidden.** With `AiPlayerbot.DungeonRunStallGuards = 1` the run names a walk that is
  re-sent without motion and pauses a partial route as `stall:partial`.
- **A boss that is out of reach is waived, not killed.** `.tb run status <leader>` names a waived boss; do not read
  the end note as a kill.
- **If the run pauses,** read `.tb run status <leader>` for the step, fix the situation, or move past the step with
  `.tb run skip <leader>`. A pause is not a wipe: the proof had none.

## The keys the proof used

| Key | Value | What it does in the run |
| :--- | :---: | :--- |
| `AiPlayerbot.DungeonRunAutoCc` | `0` | Off: the run places no automatic crowd-control mark. |
| `AiPlayerbot.DungeonRunStandPullPreCc` | `0` | Not read by this build; the stand-before-pull search is not ported. |
| `AiPlayerbot.DungeonRunStallGuards` | `1` | On: names a walk re-sent without motion and pauses a partial route as `stall:partial`. |

The other run settings stayed at their shipped defaults. See the [run leader](../dungeon-run-leader.md) for the
whole command set and the [dungeon reference](../dungeon-reference.md) for the plan tables.
