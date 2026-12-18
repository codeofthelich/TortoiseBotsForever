---
id: play-dungeons-sunken-temple
title: Sunken Temple Guide
category: play
summary: The cleared Sunken Temple route for the run leader, with its eight legs, 101 pull groups, six boss steps, the Jammal'an room and Hakkar patroller holds, the Eranikus sweep, the level-54 full-run proof, its keys, its known spots and its limits.
tags: [guide, dungeon, sunken-temple, run-leader, route, bosses]
relates_to:
  - play-dungeon-reference
  - play-dungeons-and-raids
  - play-dungeon-run-leader
  - play-known-limitations
plan: sunken_temple
map: 109
dungeon: Sunken Temple
order: 3
reference_order: 26
level: 54
proof: full run
proof_date: 2026-12-16
proof_note: "cleared; one member died at the Shade"
players_blurb: "The cleared route, its eight legs, 101 pulls, six bosses, the Jammal'an room and the Eranikus sweep, and the level-54 proof's limits."
guide_blurb: "the eight legs, 101 pull groups and six bosses, cleared at level 54 (one member died at the Shade)"
reference_bosses: "Jammal'an the Prophet (5710), Weaver (5720), Dreamscythe (5721), Morphaz (5719), Shade of Eranikus (5709); Atal'alarion (8580) is a statue event hold"
---

# Sunken Temple Guide

Status: cleared — a bot run finished the whole plan with every boss dead (level 54); the tank never died, and one member died at the Shade of Eranikus.

Sunken Temple is a five-man dungeon of map 109. The `sunken_temple` plan is cleared end to end: a full self-driven run
finished all 4357 steps and all 101 pull groups, with every boss dead, 0 wipes, 0 pauses, 0 helps and 0 assertions.
The tank survived the whole run; one member died, at the Shade of Eranikus (step 4356).

- **Recommended level:** 54 (the proof ran a level-54 party).
- **Party:** one tank, one healer and three damage dealers, all host bots. The proof ran a warrior tank, a priest, a
  mage, a rogue and a second mage.
- **No pet class.** Do not add a hunter: in an earlier run a hunter's pet pulled an extra pack. The proof had no hunter.
- **Plan:** `sunken_temple` (8 legs, 4357 steps, 101 pull groups).

## Before you start

The run leader is a GameMaster tool. Bind the party to its tank first, then start the plan:

```text
.tb master party <LeadBot> <Commander>
.tb run start <LeadBot> sunken_temple
```

`AiPlayerbot.DungeonSelfClear` must be on (default `1`). The plan needs no key, door or player hand: it walks, pulls,
rests, waits at its event holds and runs every boss step itself.

## The route

The plan is eight legs, and the run plays them in order.

| Leg | Name | What it covers |
| :---: | :--- | :--- |
| 0 | `atalalarion` | The entrance walk, the ring of Spawn of Hakkar patrollers around groups 3 and 4, the pulls of the courtyard packs, and the Atal'alarion statue event. |
| 1 | `protectors_east` | The east protector packs, pulled one at a time from stands. |
| 2 | `protectors_west` | The west protector packs, pulled one at a time from stands. |
| 3 | `jammalan` | The Jammal'an room: the Atal'ai Deathwalker packs, groups 2 to 9, and Jammal'an the Prophet. |
| 4 | `weaver` | The Weaver's area and the Weaver. |
| 5 | `dreamscythe` | The Dreamscythe's area and the Dreamscythe. |
| 6 | `morphaz` | The Morphaz area and Morphaz. |
| 7 | `shade_of_eranikus` | The Nightmare dragonkin sweep, the rest north of the Shade, and the Shade of Eranikus. |

## Bosses and the events

The plan carries six boss steps, in this order. Each is a plain boss step: the party's ordinary class AI fights it.
The plan does not carry a per-boss tactic row for each one.

| Encounter | Leg | What the run does |
| :--- | :---: | :--- |
| Atal'alarion (8580) | 0 | A statue event hold. The step waits for his death; if his summon is missing, the run pauses rather than going on. |
| Jammal'an the Prophet (5710) | 3 | The Jammal'an room's boss step. Ogom (5711) is the step's add. |
| Weaver (5720) | 4 | The leg's boss step. |
| Dreamscythe (5721) | 5 | The leg's boss step. |
| Morphaz (5719) | 6 | The leg's boss step. |
| Shade of Eranikus (5709) | 7 | The leg's boss step, after the Nightmare dragonkin sweep and the rest. |

A boss the run cannot reach is waived, not killed: `.tb run status <leader>` names it, so do not read the end note as
a kill. This proof reported every boss dead.

## The tricky parts

- **The Jammal'an room (leg 3).** The room holds the Atal'ai Deathwalkers, the High Priest and the mummified packs
  that stand next to each other. The plan pulls the packs from stands, so that a pack's neighbours do not join its
  fight. It rests to full before group 4 and before group 7. The Deathwalkers' Fear (Atal'ai Deathwalker 5271) is
  interrupted, so a feared tank does not run into the next pack.
- **The Hakkar patroller wait (leg 0).** Two Spawn of Hakkar patrollers walk a long ring around groups 3 and 4. The
  plan pulls them from one point on that ring, as each walks by, before groups 3 and 4 are pulled. Left alone, one of
  them joins the group 3 fight and leashes off. The wait runs for two laps and then moves on.
- **The Eranikus sweep (leg 7).** The Shade's encounter zones in every living dragonkin of the Nightmare packs within
  300 yards of him, and those packs respawn. Before his pull, the run sweeps the ten pack spots, pulls
  each pack that has respawned, and rests to full 77 yards north of the Shade. Only then does it pull him.

## How to start a run

Start from a full party at level 54, with the tank bound to the lead bot. Check the status after the first few legs
with `.tb run status <leader>`. If the run pauses, read the status for the step and the reason, fix the situation and
retry with `.tb run resume <leader>`. `.tb run skip <leader>` leaves the step out and `.tb run stop <leader>` ends the
run. A pause is not a wipe: the proof had none.

## The proof run

| Run | Party | Result |
| :--- | :--- | :--- |
| Full run, 2026-12-16 | level 54 | CLEARED: plan done end to end, 4357 of 4357 steps, every boss dead, 0 wipes, 0 pauses, 0 helps, 0 assertions, the tank never died, 1 member death at the Shade of Eranikus (step 4356). |

## The keys the proof used

| Key | Value | What it does in the run |
| :--- | :---: | :--- |
| `AiPlayerbot.DungeonRunAutoCc` | `0` | Off, the shipped default: the run places no automatic crowd-control mark. |
| `AiPlayerbot.DungeonRunStallGuards` | `1` | On, from its shipped default of `0`: names a walk re-sent without motion and pauses a partial route as `stall:partial`. |
| `AiPlayerbot.DungeonRunLosPull` | `1` | On, from its shipped default of `0`: a pack's ranged units that stand and shoot are pulled by stepping the party out of their sight. |

The other run settings stayed at their shipped defaults. See the [run leader](../dungeon-run-leader.md) for the whole
command set and the [dungeon reference](../dungeon-reference.md) for the plan tables.

## Known limits

- **One member death.** The proof lost one member, at the Shade of Eranikus at step 4356. The tank did not die.
- **The Shade's first pull is the hard step.** The sweep and the rest before it are what keep his pull safe; a run that
  skips the sweep can meet respawned dragonkin during his fight.
- **Kill order is the party's own.** The plan carries no per-boss tactic rows for these bosses, so interrupts, add
  control and dispels come from the general class AI.
- **Automatic crowd control was off in the proof.** The run placed no automatic mark.
