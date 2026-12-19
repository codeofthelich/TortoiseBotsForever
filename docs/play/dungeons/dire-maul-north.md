---
id: play-dungeons-dire-maul-north
title: Dire Maul North Guide
category: play
summary: The proven Dire Maul North route for the run leader, with its five legs, 74 pulls, four boss steps, the Guard Fengus and ledge-edge stand pulls, the level-60 full-run proof, its keys, its known pauses and its limits.
tags: [guide, dungeon, dire-maul-north, run-leader, route, bosses]
relates_to:
  - play-dungeon-reference
  - play-dungeons-and-raids
  - play-dungeon-run-leader
  - play-known-limitations
plan: dire_maul_north
map: 429
dungeon: Dire Maul North
reference_name: Dire Maul (North)
order: 14
reference_order: 9
level: 60
proof: full run
proof_date: 2026-12-18
proof_note: "cleared; Guard Slip'kik left alone"
players_blurb: "The proven route, its five legs, 74 pulls, four bosses, the Guard Fengus and ledge-edge stand pulls, and the level-60 proof's known pauses fixed and its limits."
guide_blurb: "the five legs, 74 pulls and four bosses, proven at level 60 with the step-94 body pull"
---

# Dire Maul North Guide

Dire Maul North is a five-man wing of map 429. The `dire_maul_north` plan is proven end to end at level 60: a full
self-driven run reached the end of the plan (194 of 194 steps, 74 pulls), killed Guard Mol'dar, Guard Fengus, Captain
Kromcrush and King Gordok (with Cho'Rush the Observer), with 0 wipes and 0 member deaths. Guard Slip'kik (14323)
cannot be attacked on this core and is left alone; nothing after him needs him dead.

- **Recommended level:** 60.
- **Party:** one tank, one healer and three damage dealers, all host bots. The proof ran a five-bot party.
- **Plan:** `dire_maul_north` (5 legs, 194 steps, 74 pulls, 236 unit rows).

## Before you start

The run leader is a GameMaster tool. Bind the party to its tank first, then start the plan:

```text
.tb master party <LeadBot> <Commander>
.tb run start <LeadBot> dire_maul_north
```

`AiPlayerbot.DungeonSelfClear` must be on (default `1`). The plan needs no key and no player hand: its first step is
the instance entrance (the areatrigger 3189 landing at 254.920 -19.463 -2.560), the run teleports the party there,
and the plan has no object or gossip rows. Guard Slip'kik is walked past, not attacked.

## The route

The plan is five legs, and the run plays them in order. Steps and pulls are the plan's own rows.

| Leg | Name | Steps | Pulls | What it covers |
| :---: | :--- | ---: | ---: | :--- |
| 0 | `guard_mol_dar` | 67 | 19 | The instance entrance, the opening hall with the entrance-corridor Brute and both patrolling Mastiff packs shot from stands first, the courtyard packs and Guard Mol'dar. |
| 1 | `guard_fengus` | 72 | 33 | The north ramp and ledge, Guard Fengus pulled before groups 6 and 7, the ramp Mage-Lord, the four ledge-edge Brutes (both mirrored Brutes and the 20134821 formation), the ring Brutes and the courtyard packs; the leg closes on Fengus's boss step. |
| 2 | `guard_slip_kik` | 21 | 9 | The hall past the inner door: Warlocks, Reavers and the ten Carrion Swarmers, all nine pulls; Guard Slip'kik is left alone and the route walks through. |
| 3 | `captain_kromcrush` | 25 | 9 | The ramp to Captain Kromcrush's floor: the Reaver and Warlock packs, full rests before the two three-elite pulls, group 9's formation and a full rest before Captain Kromcrush. |
| 4 | `king_gordok` | 9 | 4 | The inner court's four packs, then King Gordok with Cho'Rush the Observer. |

Leg 0 carries the opening: both Mastiff patrol pulls and the corridor Brute 20197229 come from stands before the
rest of the hall is walked, and the Mastiff patrols are shot before pull group 16. Leg 1 is the ledge and courtyard
work: Guard Fengus is pulled first on his lane at seq 15 from stand F (seq 14), before groups 6 and 7; the four
ledge-edge Brutes follow, the 20134821 formation fights at the ramp foot, and the ring Brutes are shot from stand Q.
Leg 2 crosses the hall where Slip'kik walks; leg 3 climbs to Kromcrush's floor; leg 4 is the inner court and the King.

## Bosses and the events

Four boss steps ship. Map 429 also carries tactic rows for Captain Kromcrush (14325), the Gordok Mage-Lord (11444)
and the Gordok Warlock (11448); the other bosses are fought by the party's class AI.

| Encounter | Leg / step | What the bots do | What to watch |
| :--- | :---: | :--- | :--- |
| Guard Mol'dar (14326) | 0 / seq 66 | Pulled as a boss step after the hall's 19 pulls. Class AI fights him. | All three Gordok guards share one script: Shield Charge hits the farthest party member in line of sight (first at 0.5 s, then every 12-16 s), Shield Bash only while its victim casts, Strike, and Knock Away (which also cuts his threat by 50%). Below 50% he casts Enrage (8269), calling every ogre within 50 yd; clear the hall packs before the pull. |
| Guard Fengus (14321) | 1 / seq 15 pull, seq 71 boss step | His lane 800843790 runs through pull groups 6 and 7, so he is pulled first on his lane at seq 15 from stand F (seq 14, 480.0 322.0 2.97), 20.7 yd from the lane's east turn 470.6 340.4 and 41.7+ yd from group 6. Same guard script as Mol'dar. | Enrage (8269) below 50% calls every ogre within 50 yd; groups 6 and 7 are pulled after him, not before. |
| Captain Kromcrush (14325) | 3 / seq 24 | A full rest on stand B (537.61 483.58 29.73) precedes him at seq 23, 90.0 yd from his spawn. Tactic rows: kill_first 11450 (the two Gordok Reavers he calls below 50%) and behind 22859 (Mortal Cleave front cone, so non-tanks leave its front). | Intimidating Shout (19134) is a 10 yd fear and is not interruptible, so no interrupt row exists. He cannot be pulled away from King Gordok: a 2.5 s link check sends the King at Kromcrush's victim. |
| King Gordok (11501) with Cho'Rush the Observer (14324) | 4 / seq 8 | The boss row lists Cho'Rush as its first unit; the two are pulled together by a 2.5 s link check in both directions. Cho'Rush keeps one random kit per run (mage, shaman or priest) with that kit's spells; King Gordok casts Sunder Armor (15572), Mortal Strike (15708), War Stomp (16727, AoE) and Berserker Charge (22886, random target that skips the top threat). No map 429 tactic rows for either: class AI fights them. | Cho'Rush's kit is random per run; his healing and Bloodlust go to the King within 30 yd. |

Guard Slip'kik (14323) has no boss step: he cannot be attacked on this core (his spawn flags hold him) and the plan
leaves him alone. The plan's crowd-control priority list is `11448,11444,11445`; its `kill_first` list is empty, and
the map 429 tactic rows add the Gordok Warlock (11448) as kill-first for the Warlock's ranged casts, the Gordok
Mage-Lord's interrupt rows for Polymorph (13323) and Flamestrike (16102), and a dispel-priority row for Polymorph.

## Known pauses fixed

- **Step 94, leg 1 seq 27 (full run 3).** The full run paused at step 94 because the old row's stand had no line of
  sight to the east edge Brute 20201617. The row is now a body pull from T (seq 26) with the party at S2b (seq 25)
  first and way clearance 10 yd; the fix was proved on its own segment 88-100 with 0 wipes, 0 pauses and 0 deaths.
- **Guard Slip'kik (leg 2, steps 126 and 136).** His stand pull and his boss step each paused for 300 s and stopped the
  run because he cannot be attacked here. Both rows are plain moves now (leg 2 seq 10 and seq 20); the party walks
  through the hall and waits for nothing.
- **The opening Mastiff patrols (leg 0, steps 11-14).** The old stands sat above the loop floor and could not see the
  patrols, and the resumed plain pulls woke pull group 16. Both Mastiff patrols are now shot from the ramp-foot stand
  333.333 -3.2 -17.585 (38 yd from group 16) and from the altered floor stand, before group 16; the rest and move
  rows sit on the floor stand, so the walk back up no longer pauses `stall:no-motion`.
- **The dead-end group 7 detour (leg 0, step 43).** The old walk into the side room had no navmesh way back after a
  dragged fight and the return move was refused twice. The route now walks the corridor; group 7's three units are
  not pulled.
- **Group 1 (leg 1 seq 9).** The old plain pull fought 10-13 yd from group 2 and drew its Brute 20134817. Group 1 is
  now a stand pull from seq 8 (25.1 yd from the Brute, 38.5+ yd from group 2) that fights 38+ yd from group 2.
- **The ledge-edge Brutes (leg 1 seq 23-36).** Their stands were moved up to sight the y 296-298 edge lanes, and each
  fight is at S2b (393.3 324.0 8.17) or the ramp foot A (393.067 336.0 2.971) out of the edge laps' sight, with a
  full rest before each. The ledge-edge Brute 20134835 is a stand pull from seq 23, the two mirrored edge Brutes
  20201617 and 20201615 are body pulls from T (seq 26 and 30), and the 20134821 formation is a body pull from T at
  seq 34.
- **Captain Kromcrush's floor (leg 3).** The two three-elite pulls used to open at 65% health 18 s after the previous
  fight. Full rests now precede them (seq 14 and 20) and Captain Kromcrush (seq 23); groups 6+7 and group 9 are
  stand pulls, and group 9 is one formation stand pull from stand B (537.61 483.58 29.73) with the Warlock in the row.
- **The Carrion Swarmers (leg 2 seq 9).** The old plain pull walked the tank 43 yd off the party into the ten
  Swarmers. They are now a stand pull from S (453.5 540.2 -22.1).

## Known limits

- **Guard Slip'kik 14323 cannot be attacked.** He is not a boss step and the route leaves him alone; nothing after
  him needs him dead.
- **Tactic rows cover three encounters on the map.** Only Captain Kromcrush (14325), the Gordok Mage-Lord (11444) and
  the Gordok Warlock (11448) have map 429 `ai_boss_tactic` rows. Guard Mol'dar, Guard Fengus, Cho'Rush and King
  Gordok use the general class AI.
- **Automatic crowd control was off in the proof** (`AiPlayerbot.DungeonRunAutoCc = 0`, the shipped default). The run
  placed no automatic mark. `AiPlayerbot.DungeonRunStandPullPreCc` is not read by this build; the plan's authored
  stand pulls are the rows that happen.
- **A stalled walk is named, not hidden.** With `AiPlayerbot.DungeonRunStallGuards = 1` the run names a walk re-sent
  without motion and pauses a partial route as `stall:partial`. The proof set it on from its default of `0`.
- **The sight pull was off in the proof** (`AiPlayerbot.DungeonRunLosPull = 0`, the shipped default). The plan uses
  its own body pulls and stand pulls instead.
- **The interrupt and aura orders were on in the proof** (`AiPlayerbot.DungeonRunInterruptOrder = 1` and
  `AiPlayerbot.DungeonRunAuraTactics = 1`, both default `0`), so the Mage-Lord's Polymorph and Flamestrike are
  interrupted and its Polymorph is dispelled.
- **The proof's live branch also set two run-code keys not present in this plan branch:**
  `TortoiseBots.Run.StandHoldRangedHitKeep = 1` and `TortoiseBots.Run.StandPullAdoptArrival = 1`.
- **If the run pauses,** read `.tb run status <leader>` for the step and the reason, fix the situation, and retry the
  step with `.tb run resume <leader>`. `.tb run skip <leader>` leaves the step out and `.tb run stop <leader>` ends
  the run.

## The proof run

| Run | Party | Result |
| :--- | :--- | :--- |
| Full run 3, 2026-12-18 | level 60 | Plan done end to end: 194 of 194 steps, 74 of 74 pulls, Guard Mol'dar (14326), Guard Fengus (14321), Captain Kromcrush (14325) and King Gordok (11501) dead, 0 wipes and 0 member deaths (Guard Slip'kik 14323 left alone). The one live fix (step 94) was proved on segment 88-100 with 0 wipes, 0 pauses and 0 deaths. |

## The keys the proof used

| Key | Value | What it does in the run |
| :--- | :---: | :--- |
| `AiPlayerbot.DungeonRunAutoCc` | `0` | Off, the shipped default: the run places no automatic crowd-control mark. |
| `AiPlayerbot.DungeonRunStandPullPreCc` | `0` | Not read by this build; the plan's authored stand pulls are rows, not this search. |
| `AiPlayerbot.DungeonRunStallGuards` | `1` | On, from its shipped default of `0`: names a walk re-sent without motion and pauses a partial route as `stall:partial`. |
| `AiPlayerbot.DungeonRunLosPull` | `0` | Off, the shipped default: the plan's body pulls and stand pulls are its own rows. |
| `AiPlayerbot.DungeonRunInterruptOrder` | `1` | On, from its shipped default of `0`: the interrupt order ranks the Mage-Lord's Polymorph and Flamestrike casts. |
| `AiPlayerbot.DungeonRunAuraTactics` | `1` | On, from its shipped default of `0`: the map 429 dispel rows act on the Mage-Lord's Polymorph. |
| `AiPlayerbot.DungeonRunMaxMinutes` | `280` | The proof's time cap, from its shipped default of `180`. |

The other run settings stayed at their shipped defaults. See the [run leader](../dungeon-run-leader.md) for the whole
command set and the [dungeon reference](../dungeon-reference.md) for the plan tables.
