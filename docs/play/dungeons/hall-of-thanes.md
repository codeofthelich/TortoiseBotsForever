---
id: play-dungeons-hall-of-thanes
title: Hall of Thanes Guide
category: play
summary: The proven Hall of Thanes route for the run leader, with its five legs, 59 pulls, four bosses, the Magmatus Summoner stands, the north-room ramp walk, the level-16 full-run proof, its keys and its limits.
tags: [guide, dungeon, hall-of-thanes, run-leader, route, bosses]
relates_to:
  - play-dungeon-reference
  - play-dungeons-and-raids
  - play-dungeon-run-leader
  - play-known-limitations
plan: hall_of_thanes
map: 3065
dungeon: The Hall of Thanes
order: 10
reference_order: 12
level: 16
proof: full run
proof_date: 2026-12-15
players_blurb: "The proven route, five legs, 59 pulls, four bosses, the Magmatus Summoner stands and north-room ramp walk, and the level-16 proof's limits."
guide_blurb: "the five legs, 59 pulls, four bosses and the Magmatus Summoner stands, proven at level 16"
---

# Hall of Thanes Guide

The Hall of Thanes is a Forever custom five-man on map 3065. The `hall_of_thanes` plan is proven end to end: a full
self-driven run at level 16 finished all 78 steps and all 59 pulls, killed Faldrim Anvilmar, Magmatus, Plunder and
Durgen Dirgehammer, with 0 deaths, 0 wipes, 0 pauses, 0 helps and no assertion, in 2024 seconds (about 34 minutes).
The tank never died.

- **Recommended level:** 16, the dungeon's top level (trash is 13-16). The proof ran a level-16 party.
- **Party:** one tank, one healer and three damage dealers, all host bots. The proof ran a warrior tank with a priest,
  a mage, a rogue and a hunter.
- **Plan:** `hall_of_thanes` (5 legs, 78 steps, 59 pulls, 117 unit rows, 4 bosses).

## Before you start

The run leader is a GameMaster tool. Bind the party to its tank first, then start the plan:

```text
.tb master party <LeadBot> <Commander>
.tb run start <LeadBot> hall_of_thanes
```

`AiPlayerbot.DungeonSelfClear` must be on (default `1`). The plan needs no key and no player hand: Faldrim's death
opens the two Portcullises, Plunder's death opens the Iron Door, and the plan opens the Vault Door itself. The
78 steps are 59 pulls, 4 boss steps, 10 moves, one `rest`, three `wait_object` waits and one `open` row.

## The route

The plan is five legs and the run plays them in order. Steps and pulls are the plan's own rows.

| Leg | Name | Steps | Pulls | What it covers |
| :---: | :--- | ---: | ---: | :--- |
| 0 | `faldrim_anvilmar` | 24 | 18 | The entrance hall and Anvilmar's Rest (groups 0-13), the west-ramp walk to the north room (groups 14-17), Faldrim Anvilmar and the two Portcullis waits. |
| 1 | `magmatus` | 33 | 27 | The southern hall and side rooms (groups 0-12), the Summoner sequence, a full rest, Magmatus, then eight pulls around and behind him. |
| 2 | `plunder` | 10 | 7 | The climb and packs on the way to the vault, Plunder and the Iron Door wait. |
| 3 | `vault_approach` | 5 | 3 | The east hallway past the Iron Door, its three pulls and the Vault Door open row. |
| 4 | `durgen_dirgehammer` | 6 | 4 | The last room's four pulls and Durgen Dirgehammer. |

Leg 0 carries the opening trash and the north room; after Faldrim dies the two Portcullis rows wait for both doors
into the southern hall. Leg 1 is the longest leg, and the Magmatus sequence at its centre is the one to know. Legs 2
and 3 walk through the vault approach to the Iron Door and the Vault Door; leg 4 is the final room.

## Bosses and the events

Four boss steps ship. Map 3065 has tactic rows only for Magmatus and his Dark Iron Summoner; the other three bosses
and the trash are the party's ordinary class AI.

| Encounter | Leg | What the bots do | What to watch |
| :--- | :---: | :--- | :--- |
| Faldrim Anvilmar (261306) | 0 | Pulled as a boss step after the leg's 18 pulls. His death opens the two Portcullises out of Anvilmar's Rest. | No tactic row: Anvilmar's Curse (1292602) and Mind Blast (13860) are class-AI business. The plan waits for both Portcullises (642024 and 642025) right after him. |
| Magmatus (261316) | 1 | Pulled from the S_MB stand after the Summoner sequence and a full rest. His Dark Iron Summoner (263438) is killed first, and the tactic rows interrupt Combust (1293228) on Magmatus and Fireball (20793) and Summon Fiery Assistant (1291218) on the Summoner. | Fire Nova (11970) hits the party; a living Summoner keeps casting Fireball and summons Fiery Assistants. See the Magmatus section below. |
| Plunder (261311) | 2 | Pulled as a boss step after the leg's seven pulls. His death opens the Iron Door (645389), which the plan waits for before the east hallway. | No tactic row: Crush Armor (21055), Knock Away (11130) and Charge (22911) are class-AI business. |
| Durgen Dirgehammer (261319) | 4 | Pulled as the last boss step, after the leg's four pulls. | No tactic row: Rend (11977), Heroic Strike (25710) and Intimidating Shout (19134) are class-AI business. |

A boss the run cannot reach is waived, not killed: `.tb run status <leader>` names it, so do not read the end note as
a kill. This proof killed all four.

## Magmatus and the Summoners

Magmatus's arena has two patrolling Dark Iron Summoners and one standing beside him. Pulling either patroller where it
turned near the boss brought Magmatus into the fight in an earlier run: the rogue and then the tank died there. The
plan's leg 1 sequence keeps Magmatus out of every Summoner pull:

- **The static Summoner first.** Pull group 14 is the static Dark Iron Summoner standing 49 yards from Magmatus, taken
  before the patroller whose lane passes 4.6 yards from it.
- **The first patrolling Summoner from S_A.** The plan moves to stand S_A and shoots the first patroller as a no-walk
  stand pull. Only the north half of its lane is inside the tank's 29-yard shot, and every shot point is at least 27.7
  yards from Magmatus; its south turn is only 13.6 yards from him.
- **The corridor pulls, then S_B.** The corridor patroller and its pair are pulled before the second patroller. The
  plan moves to stand S_B (the static Summoner's spot) and shoots the second patroller as a no-walk stand pull. Every
  shot point from S_B is at least 53.6 yards from Magmatus.
- **A full rest at S_MB, then Magmatus.** The plan rests the party to full lines at S_MB, 27.5 yards from Magmatus
  (inside the 29-yard shot), 25.1 yards from his Summoner and at least 30.3 yards from every other live pack. Magmatus
  is pulled from S_MB as a stand pull, so he and his Summoner come to the party, away from the Engineers around him.
- **Kill the Summoner first and interrupt.** The boss tactic rows put Magmatus's Dark Iron Summoner (263438) first on
  the kill-first list. They interrupt Magmatus's Combust (1293228, a 3-second cast on a random player) and the
  Summoner's Fireball (20793, a 3-second cast) and Summon Fiery Assistant (1291218, a 4-second cast).
- **The trash around him follows his death.** The pulls around and behind Magmatus, and a row for a surviving
  Summoner, come after the boss is dead.

The exact stand points are plan rows; the party walks to them itself and shoots from there.

## The doors and the waits

The plan has no gossip, loot or event hold. Three `wait_object` rows wait for doors that a death opens, and one `open`
row opens the last door:

- **Portcullis 642024 and Portcullis 642025** (leg 0): Faldrim Anvilmar's death opens both out of Anvilmar's Rest.
  The plan waits for each door active after the boss; a shut door keeps the way to Magmatus closed.
- **Iron Door 645389** (leg 2): Plunder's death opens it, the way east to Durgen Dirgehammer's hallway. The plan
  waits for it active after Plunder.
- **Vault Door 645393** (leg 3): the plan's `open` row opens it on the way to the last room.

## The north-room ramp walk

In leg 0 the upper hall stands at z 500 and the north room below it at z 489.6. An earlier full run stopped at pull
group 14: part of the party stayed on the upper hall while the tank pulled the north room below, and the fight tether
walked three members toward the tank in a straight line and off the edge into the pit between the ramps.

The plan now walks the whole party down before those pulls. After pull group 13 it gathers at M_A at the head of the
west ramp (26.5, 33.0, 500.2), walks down the ramp and gathers on the north-room floor at M_B (22.0, 64.0, 489.5),
and only then runs pull groups 14-17. The two move rows are leg 0 steps 15 and 16. Both points stay off the pit and on
the navmesh.

## Known spots

- **The north-room ramp walk.** Two authored move rows put the party on the north-room floor before pull groups 14-17;
  see above. A run that stops there is naming a walk row, not a party problem.
- **The Magmatus Summoner stands.** The static Summoner is pulled first; both patrolling Summoners are no-walk stand
  pulls from S_A and S_B, and Magmatus is pulled from S_MB after a full rest. Do not move the stands closer to
  Magmatus's group: the shot windows and the 30.3-yard clearance from every other live pack are what keep him out of
  the patroller pulls.
- **Pulls named by group, not by spawn.** A pull row names its pack by creature entry and position; the unit rows
  under it are the bodies the run expects in that group. A patroller that joins a pull is ordinary class-AI business.
- **The doors wait on deaths, not on a player.** Faldrim and Plunder each open their doors when they die, and the plan
  reads each door with a `wait_object` row before walking on. The Vault Door is an `open` row.

## Known limits

- **Only Magmatus has boss tactic rows.** The four map 3065 tactic rows are the Summoner kill-first order and the
  Combust, Fireball and Summon Fiery Assistant interrupts. Faldrim, Plunder and Durgen have none: interrupts, add
  control, dispels and movement there come from the general class AI.
- **Automatic crowd control was off in the proof** (`AiPlayerbot.DungeonRunAutoCc = 0`, the shipped default). The run
  placed no automatic mark.
- **The stand-before-pull search is not wired.** `AiPlayerbot.DungeonRunStandPullPreCc` is not read by this build, so
  its proof value (`0`) changes nothing. The plan's own authored stand pulls, moves and rest are the rows that happen.
- **The stall guards and the sight pull were on in the proof** (`AiPlayerbot.DungeonRunStallGuards = 1` and
  `AiPlayerbot.DungeonRunLosPull = 1`, shipped defaults `0`). With the guards on, a walk re-sent without motion is
  named and a partial route pauses as `stall:partial`; with the sight pull on, a pack's ranged units that stand and
  shoot are pulled by stepping the party out of their sight and holding.
- **The run stayed inside the default time cap.** The proof took about 34 minutes against
  `AiPlayerbot.DungeonRunMaxMinutes = 180`, so the shipped value fits this plan.
- **No deaths and no wipe.** The proof had 0 member deaths, 0 wipes, 0 pauses and 0 helps; the tank stayed alive for
  the whole run.
- **If the run pauses,** read `.tb run status <leader>` for the step and the reason, fix the situation, and retry the
  step with `.tb run resume <leader>`. `.tb run skip <leader>` leaves the step out and `.tb run stop <leader>` ends
  the run. A pause is not a wipe: the proof had none.

## The proof run

| Run | Party | Result |
| :--- | :--- | :--- |
| Full run, 2026-12-15 | level 16 | Plan done end to end: 78 of 78 steps, 59 of 59 pulls, all four bosses dead (Faldrim Anvilmar, Magmatus, Plunder, Durgen Dirgehammer), 0 deaths, 0 wipes, 0 pauses, 0 helps, no assertion, 2024 seconds (about 34 minutes). The tank never died. |

## The keys the proof used

| Key | Value | What it does in the run |
| :--- | :---: | :--- |
| `AiPlayerbot.DungeonRunAutoCc` | `0` | Off, the shipped default: the run places no automatic crowd-control mark. |
| `AiPlayerbot.DungeonRunStandPullPreCc` | `0` | Not read by this build; the plan's authored stand pulls are rows, not this search. |
| `AiPlayerbot.DungeonRunStallGuards` | `1` | On, from its shipped default of `0`: names a walk re-sent without motion and pauses a partial route as `stall:partial`. |
| `AiPlayerbot.DungeonRunLosPull` | `1` | On, from its shipped default of `0`: a pack's ranged units that stand and shoot are pulled by stepping the party out of their sight. |

The other run settings stayed at their shipped defaults. See the [run leader](../dungeon-run-leader.md) for the whole
command set and the [dungeon reference](../dungeon-reference.md) for the plan tables.
