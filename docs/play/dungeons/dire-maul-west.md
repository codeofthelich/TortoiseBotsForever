---
id: play-dungeons-dire-maul-west
title: Dire Maul West Guide
category: play
summary: The cleared Dire Maul West route for the run leader, with its six legs, 112 pulls, five bosses, the pylon and crystal event holds, the level-60 full-run proof, its keys, its known spots and its limits.
tags: [guide, dungeon, dire-maul-west, run-leader, route, bosses]
relates_to:
  - play-dungeon-reference
  - play-dungeons-and-raids
  - play-dungeon-run-leader
  - play-known-limitations
plan: dire_maul_west
map: 429
dungeon: Dire Maul West
reference_name: Dire Maul (West)
order: 13
reference_order: 27
level: 60
proof: full run
proof_date: 2026-12-15
proof_note: "cleared; the tank died once at step 230"
players_blurb: "The cleared route, its six legs, 112 pulls, five bosses, the pylon and crystal holds, the level-60 proof and the tank death at step 230."
guide_blurb: "the six legs, 112 pulls and five bosses, cleared at level 60 (the tank died once at step 230)"
---

# Dire Maul West Guide

Status: cleared — a bot run finished the whole plan with every boss dead (level 60); the tank died once at one spot, being tuned.

Dire Maul West is a five-man wing of map 429. The `dire_maul_west` plan is cleared end to end: a full self-driven run
finished all 594 steps and all 112 pulls, killed Tendris Warpwood, Illyanna Ravenoak, Magister Kalendris, Immol'thar
and Prince Tortheldrin, with 0 wipes, 0 pauses, 0 helps and 0 assertions, and five member deaths, one of them the
tank at step 230. The run needs the held-lead lift run fix (it ships with this release).

- **Recommended level:** 60 (the proof ran a level-60 party).
- **Party:** one tank, one healer and three damage dealers, all host bots. The proof ran a warrior tank with a priest,
  a mage, a rogue and a hunter.
- **Plan:** `dire_maul_west` (6 legs, 594 steps, 112 pulls).

## Before you start

The run leader is a GameMaster tool. Bind the party to its tank first, then start the plan:

```text
.tb master party <LeadBot> <Commander>
.tb run start <LeadBot> dire_maul_west
```

`AiPlayerbot.DungeonSelfClear` must be on (default `1`). The plan needs no key, door or player hand: it walks, pulls,
rests, waits at the pylon and crystal event holds and runs every boss step itself. It carries only move, pull, rest,
hold and boss rows.

The full run needs the held-lead lift run fix, which ships with this release: when a mob is on a party member the run
lifts its hold so the tank can move and taunt, and puts the hold back once the fight is over.

## The route

The plan is six legs, and the run plays them in order. Steps and pulls are the plan's own rows.

| Leg | Name | Steps | Pulls | What it covers |
| :---: | :--- | ---: | ---: | :--- |
| 0 | `tendris_warpwood` | 201 | 54 | The south-corridor arrival stand, the eight Ironbark Protectors one at a time, the treant and guardian packs and the upper hall's Spectre camp, two pylon holds, then Tendris Warpwood. |
| 1 | `revanchion` | 29 | 8 | The lower hall ring camp, the six Spectre stand pulls, group 0 and the walk back to the corridor; no boss step. |
| 2 | `illyanna_ravenoak` | 152 | 24 | The ramp and lower hall, the pylon ring, the east gallery packs and Illyanna Ravenoak. |
| 3 | `magister_kalendris` | 62 | 10 | The lower hall's Spirit packs and Magister Kalendris. |
| 4 | `immol'thar` | 98 | 14 | The west pylon ring's guardian pulls, the crystal event hold and Immol'thar. |
| 5 | `prince_tortheldrin` | 52 | 2 | The walk to Prince Tortheldrin and his boss step. |

Leg 0 opens on the arrival stand at -74.0 184.0 in the south corridor, 24.2 yd off the outer Protector lane. The
eight Ironbark Protectors (11459) walk two rings round the courtyard; the run pulls the four outer Protectors one at
a time from that stand, with a full rest before each, then the four inner ones from the stand at -60.0 196.0 once
the outer ring is dead. The treants, the pylon guardians and the upper hall follow; the upper hall's eight Eldreth
Spectres are killed first from one camp, before the gallery packs. Leg 1 clears the lower hall's ring of Spectres
from the camp at group 0's spot. Leg 2 walks the ramp and lower hall, rebuilds the pylon ring's guardians as stand
pulls, clears the east gallery packs and then takes Illyanna Ravenoak. Leg 3 clears the lower hall's Spirit packs
and Magister Kalendris. Leg 4 takes the west pylon ring's guardians, waits for the crystal event and then pulls
Immol'thar. Leg 5 walks to Prince Tortheldrin.

## Bosses and the events

The plan carries five boss steps; all five were killed. There are no per-boss tactic rows for map 429: a boss step
gives the party its target, and the fight is the party's ordinary class AI. The plan's `kill_first` list does act:
damage dealers switch to the listed unit when it joins a pull, in this order: entry 14303, then the Eldreth Spectre
(11473), then the Eldreth Sorcerer (11470), then entry 11484.

| Encounter | Leg | What the bots do | What to watch |
| :--- | :---: | :--- | :--- |
| Tendris Warpwood (11489) | 0 | Pulled as a boss step at the end of leg 0, after 54 pulls. The tank holds him and the party fights with class AI. | No per-boss tactic row; the fight is ordinary class AI. |
| Illyanna Ravenoak (11488) | 2 | Pulled as a stand-pull boss step (flag 8192) after 24 pulls. Her boss row carries 14308 as its first unit, so it dies first. | No per-boss tactic row; the plan's kill-first list names 14308 first. |
| Magister Kalendris (11487) | 3 | Pulled as a boss step at the end of leg 3, after 10 pulls. | No per-boss tactic row; the fight is ordinary class AI. |
| Immol'thar (11496) | 4 | Pulled as a boss step at the end of leg 4, after 14 pulls and the crystal event hold. | The crystal event hold reads instance data 1 = 3 (flags 8); the crystal object's own state is not a gate. |
| Prince Tortheldrin (11486) | 5 | Pulled as a boss step at the end of leg 5, after 2 pulls. | No per-boss tactic row; the fight is ordinary class AI. |

The plan carries five event holds. Four require the pylon object to be active after both guardian types are cleared:
object 177259 (leg 0), object 177258 (leg 0), object 177257 (leg 2) and object 179504 (leg 4). The fifth is
Immol'thar's crystal event: the row requires instance data 1 to read 3, because the script switches crystal 179505
only by the guardians it bound at the instance's first guardian death.

A boss the run cannot reach is waived, not killed: `.tb run status <leader>` names it, so do not read the end note as
a kill. This proof killed all five.

## Known gaps

- **The tank died once, at step 230.** Step 230 (leg 2) is the corridor Eldreth Spirit pack the walk passes; the run
  finished the whole plan with every boss dead, but the tank was one of the five member deaths there. The spot is
  being tuned. A tank death is allowed in CLEARED.
- **The run needs the held-lead lift fix.** When a mob is on a party member the run lifts its hold so the tank can
  move and taunt, and puts the hold back after the fight. The fix ships with this release; without it a held lead can
  stay held while the pack hits the party.

## Known limits

- **Five member deaths.** The proof lost five members, one of them the tank at step 230; 0 wipes, 0 pauses, 0 helps
  and 0 assertions.
- **No boss tactic rows for this map.** Interrupts, add control, dispels and movement come from the general class AI.
  No boss step carries a per-boss order from the boss-tactics tables.
- **The kill-first list is the plan's own.** It runs in this order: entry 14303, then the Eldreth Spectre (11473),
  then the Eldreth Sorcerer (11470), then entry 11484. It orders the focus inside a fight; it does not make a pack
  hit the party at once.
- **Automatic crowd control was off in the proof** (`AiPlayerbot.DungeonRunAutoCc = 0`, the shipped default). The run
  placed no automatic mark.
- **The stand-before-pull search is not wired.** `AiPlayerbot.DungeonRunStandPullPreCc` is not read by this build, so
  its proof value (`0`) changes nothing. The plan's own authored stand pulls are the only ones that happen.
- **A stalled walk is named, not hidden.** With `AiPlayerbot.DungeonRunStallGuards = 1` the run names a walk re-sent
  without motion and pauses a partial route as `stall:partial`. The proof had none.
- **The sight pull was on in the proof** (`AiPlayerbot.DungeonRunLosPull = 1`, shipped default `0`): when a pack's
  ranged units stand and shoot, the party steps out of their sight and holds until they come in.
- **The run's time cap was raised for the proof** (`AiPlayerbot.DungeonRunMaxMinutes = 290`, shipped default `180`).
- **If the run pauses,** read `.tb run status <leader>` for the step and the reason, fix the situation, and retry the
  step with `.tb run resume <leader>`. `.tb run skip <leader>` leaves the step out and `.tb run stop <leader>` ends
  the run. A pause is not a wipe: the proof had none.

## The proof run

| Run | Party | Result |
| :--- | :--- | :--- |
| Full run, 2026-12-15 | level 60 | CLEARED: plan done end to end: 594 of 594 steps, 112 of 112 pulls, Tendris Warpwood (11489), Illyanna Ravenoak (11488), Magister Kalendris (11487), Immol'thar (11496) and Prince Tortheldrin (11486) dead, 0 wipes, 0 pauses, 0 helps, 0 assertions, 5 member deaths (the tank at step 230). |

## The keys the proof used

| Key | Value | What it does in the run |
| :--- | :---: | :--- |
| `AiPlayerbot.DungeonRunAutoCc` | `0` | Off, the shipped default: the run places no automatic crowd-control mark. |
| `AiPlayerbot.DungeonRunStandPullPreCc` | `0` | Not read by this build; the plan's authored stand pulls are rows, not this search. |
| `AiPlayerbot.DungeonRunStallGuards` | `1` | On, from its shipped default of `0`: names a walk re-sent without motion and pauses a partial route as `stall:partial`. |
| `AiPlayerbot.DungeonRunLosPull` | `1` | On, from its shipped default of `0`: a pack's ranged units that stand and shoot are pulled by stepping the party out of their sight. |
| `AiPlayerbot.DungeonRunMaxMinutes` | `290` | The run's own time cap, from its shipped default of `180`. |

The other run settings stayed at their shipped defaults. See the [run leader](../dungeon-run-leader.md) for the whole
command set and the [dungeon reference](../dungeon-reference.md) for the plan tables.
