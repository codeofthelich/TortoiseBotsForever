---
id: play-dungeons-blackfathom-deeps
title: Blackfathom Deeps Guide
category: play
summary: The proven Blackfathom Deeps route for the run leader, with its seven legs, 142 pulls, five bosses, the shrine event, the level-26 full-run proof, its keys, its known gaps and its limits.
tags: [guide, dungeon, blackfathom-deeps, run-leader, route, bosses]
relates_to:
  - play-dungeon-reference
  - play-dungeons-and-raids
  - play-dungeon-run-leader
  - play-known-limitations
plan: blackfathom_deeps
map: 48
dungeon: Blackfathom Deeps
order: 12
reference_order: 4
level: 26
proof: full run
proof_date: 2026-12-15
proof_note: "Old Serra'kis left alone"
players_blurb: "The proven route, its seven legs, 142 pulls, five bosses, the shrine event and the level-26 proof's known gaps and limits."
guide_blurb: "the seven legs, 142 pulls, five bosses and the shrine event, proven at level 26"
---

# Blackfathom Deeps Guide

Blackfathom Deeps is map 48. The `blackfathom_deeps` plan is proven end to end: a full self-driven run finished all
388 steps and all 142 pulls, killed Ghamoo-ra, Lady Sarevess, Gelihast, Twilight Lord Kelris and Aku'mai, with 0
wipes, 0 pauses, 0 helps and 0 assertions, and one member death at step 350. The tank never died. Old Serra'kis is left
alone, not killed. The run needs the swimmer-bring run fix (it ships with this release).

- **Recommended level:** 26 (the proof ran a level-26 party).
- **Party:** one tank, one healer and three damage dealers, all host bots. The proof ran a protection warrior tank with
  a priest, a mage, a rogue and a hunter.
- **Plan:** `blackfathom_deeps` (7 legs, 388 steps, 142 pulls).

## Before you start

The run leader is a GameMaster tool. Bind the party to its tank first, then start the plan:

```text
.tb master party <LeadBot> <Commander>
.tb run start <LeadBot> blackfathom_deeps
```

`AiPlayerbot.DungeonSelfClear` must be on (default `1`). The plan needs no key, door or player hand: it walks, pulls,
rests, opens the four shrine fires, waits for their waves and the portal, and runs every boss step itself. It carries
only move, pull, rest, open, wait_clear, wait_object and boss rows.

The plan marks 40 rows as deep water (28 in leg 0, 6 in leg 1 and 6 in leg 2) with the swim flag, so the swim mode is
on for this map whatever `AiPlayerbot.DungeonRunSwim` says; the breath watch runs. The full run needs the
swimmer-bring run fix, which ships with this release: a swimming member whose walk to the lead bot is refused as
unreachable is brought to the lead bot at once, and a stranded lead waits up to 20 seconds for swimmers behind it
before its teleport.

## The route

The plan is seven legs, and the run plays them in order. Steps and pulls are the plan's own rows.

| Leg | Name | Steps | Pulls | What it covers |
| :---: | :--- | ---: | ---: | :--- |
| 0 | `ghamoo-ra` | 91 | 51 | The instance entrance, the entry walk and the packs it pulls on the way in, the entrance pool and Ghamoo-ra basin, and Ghamoo-ra. |
| 1 | `lady_sarevess` | 18 | 8 | The west-pool pack, the dry south-ledge stand, the seven ledge packs and Lady Sarevess, then the way back across the water. |
| 2 | `gelihast` | 153 | 47 | The long cave and pool route, the two patrols pulled on the way in, two authored stand pulls, the water crossings and Gelihast. |
| 3 | `velthelaxx_the_defiler` | 11 | 3 | The path past Velthelaxx's area with its three packs; no boss step. |
| 4 | `old_serra'kis` | 56 | 11 | The north ledge and corridor packs from dry stands; the spur and pool packs are left alone; no boss step. |
| 5 | `twilight_lord_kelris` | 48 | 19 | The dry corridor packs with authored stand pulls and full rests, Twilight Lord Kelris, the four shrine fires and their waves, and the Portal of Aku'mai. |
| 6 | `aku'mai` | 11 | 3 | Three packs and Aku'mai. |

Leg 0 opens at the instance entrance and pulls the seven packs its entry walk passes, then 44 more on the cave route,
the entrance pool and the Ghamoo-ra basin; the boss step is step 90. Leg 1 pulls group 0 in the west pool, stands on
the dry south ledge, clears seven packs and Lady Sarevess, then takes the way-back rows across the entrance pool. Leg
2 is the longest: the long cave and pool route, the two patrolling 4798s pulled at their spawns on the way in, two
authored stand pulls (groups 20 and 14) and the water crossings to Gelihast; the proof's four water crossings (steps
189, 190, 192 and 196) all swam with no pause and no stop at the surface. Leg 3 walks past the Velthelaxx area,
pulling three packs. Leg 4 stays on the dry north ledge and corridor: it pulls groups 0 and 4 from the probed corridor
stand (the patrolling Twilight Reaver 4810 is pulled from there), pulls groups 14 and 15 on the way in, and takes its
remaining ledge packs; the spur packs, the Deep Pool Threshfin packs and Old Serra'kis's pool are left alone, so the
leg has no boss step. Leg 5 keeps its fights in the dry corridor with its authored stand pulls and three full rests,
then kills Twilight Lord Kelris, opens the four shrine fires (21118, 21119, 21120 and 21121), waits up to
180 seconds for the waves to die and up to 60 seconds for Portal of Aku'mai (21117) to open. Leg 6 pulls three
4825 packs and then Aku'mai.

## Bosses and the events

The plan carries five boss steps; all five were killed. The plan's `kill_first` list does act: damage dealers switch
to the listed unit when it joins a pull, in this order: 4809 (Twilight Acolyte), then 4813 (Twilight Shadowmage).
The boss-tactics table carries one row for map 48: Twilight Lord Kelris (4832), interrupt Sleep (8399) and cleanse
Sleep (8399) from a party member (needs `AiPlayerbot.DungeonRunAuraTactics`).

| Encounter | Leg | What the bots do | What to watch |
| :--- | :---: | :--- | :--- |
| Ghamoo-ra (4887) | 0 | Pulled as a boss step at the end of leg 0, after 51 pulls. The tank holds him and the party fights with class AI. | Trample (5568) is an instant stomp on everyone within 10 yd, first at 5-8 s then every 9-13 s. |
| Lady Sarevess (4831) | 1 | Pulled as a boss step at the end of leg 1 after 8 pulls; her boss row carries 4807 as its first add. | Slow (246) on a random non-tank, Frost Nova (865) on herself (10 yd root), Forked Lightning (8435, a 120-degree cone, not kickable) and Shoot (6660) at the tank. |
| Gelihast (6243) | 2 | Pulled as a boss step at the end of leg 2 after 47 pulls; his boss row carries 4819 and 4820 as its first adds. | Net (12024) roots a victim 0-20 yd away and cuts its threat by 30%, every 15.5-25.3 s. |
| Old Serra'kis (4830) | 4 | Not fought. He stands on the pool floor, out of reach from the surface; no gate or key needs him, so leg 4 stays on the dry ledge and has no boss step. | Nothing: the boss is left alone, not killed. |
| Twilight Lord Kelris (4832) | 5 | Pulled as a boss step after 19 pulls. The boss-tactics row interrupts Sleep and cleanses it from a party member. | Mind Blast (15587, kickable) and Sleep (8399, a 5 yd area centred on him, every 15-20 s, magic). On death he unlocks the four shrine fires. |
| Aku'mai (4829) | 6 | Pulled as a boss step at the end of leg 6 after 3 pulls. | Poison Cloud (3815) on everyone within 8 yd (not kickable) and Frenzied Rage (3490), a self-buff first at 15 s then every 20 s. On death he summons the quest NPC Morridune (6729), who is not fought. |

The plan's leg 3 is named `velthelaxx_the_defiler` but carries no boss step for Velthelaxx the Defiler (62530): it
clears three packs on its path and walks on. After Twilight Lord Kelris dies, the plan opens Four Fire of Aku'mai (objects 21118, 21119,
21120 and 21121) with a stand move before each, waits up to 180 seconds until no hostile remains (the fires spawn
waves of 4825 Snapjaws and 4978 Servants, 3 seconds after each), and waits up to 60 seconds for Portal of Aku'mai
(21117) to become active. Only then does leg 6 start.

A boss the run cannot reach is waived, not killed: `.tb run status <leader>` names a waived boss, so do not read the
end note as a kill. This proof killed all five boss steps.

## Known gaps

- **The Twilight Elementalist pull at step 350 is the proof's one death.** Step 350 (leg 5) is a Twilight Elementalist
  (4814) pull. The full run cleared the pull, finished all 388 steps with no wipe, no pause and no help, and the tank
  stayed alive.
- **Old Serra'kis is left alone.** He stands on the pool floor 6-18 yd below the surface, out of reach from the
  surface, and no gate or key needs him. Leg 4 stays on the dry ledge and has no boss step for him; he is left alive,
  not killed.
- **The run needs the swimmer-bring fix.** A swimming member whose walk to the lead bot is refused as unreachable is
  brought to the lead bot at once, and a stranded lead waits up to 20 seconds for swimmers behind it before its
  teleport. The fix ships with this release; without it a wet step can stall on a swimmer off the navmesh.

## Known limits

- **One member death.** The proof lost one member at step 350; 0 wipes, 0 pauses, 0 helps and 0 assertions. The tank
  stayed alive for the whole run.
- **One boss tactic row for this map.** The boss-tactics table carries only Twilight Lord Kelris (4832): interrupt
  Sleep (8399) and cleanse Sleep (8399) from a party member (needs `AiPlayerbot.DungeonRunAuraTactics`). The other
  boss fights are the party's ordinary class AI.
- **The kill-first list is the plan's own.** It runs in this order: 4809 (Twilight Acolyte), then 4813 (Twilight
  Shadowmage). It orders the focus inside a fight; it does not make a pack hit the party at once.
- **Automatic crowd control was off in the proof** (`AiPlayerbot.DungeonRunAutoCc = 0`, the shipped default). The
  plan's `cc_priority` names 4820, 4809 (Twilight Acolyte), 4811 (Twilight Aquamancer), 4799 and 4814 (Twilight
  Elementalist), and `cc_always` names 4820 and 4809; the run placed no automatic mark.
- **The stand-before-pull search is not wired.** `AiPlayerbot.DungeonRunStandPullPreCc` is not read by this build, so
  its proof value (`0`) changes nothing. The plan's own eight authored stand pulls are the only ones that happen.
- **A stalled walk is named, not hidden.** With `AiPlayerbot.DungeonRunStallGuards = 1` the run names a walk re-sent
  without motion and pauses a partial route as `stall:partial`. The proof had none.
- **The sight pull was on in the proof** (`AiPlayerbot.DungeonRunLosPull = 1`, shipped default `0`): when a pack's
  ranged units stand and shoot, the party steps out of their sight and holds until they come in. Leg 5's group 8 is a
  plain pull that relies on it: its waiting point has no line of sight to the Shadowmage (4813), so the tank opens
  from where it has sight.
- **The run's time cap was raised for the proof** (`AiPlayerbot.DungeonRunMaxMinutes = 230`, shipped default `180`).
  The run took about 103 minutes.
- **The swim mode is on for this map whatever the key says.** The plan's 40 deep-water rows (flag `524288`) switch
  the swim mode on for map 48 even with `AiPlayerbot.DungeonRunSwim` at its shipped default `0`.
- **If the run pauses,** read `.tb run status <leader>` for the step and the reason, fix the situation, and retry the
  step with `.tb run resume <leader>`. `.tb run skip <leader>` leaves the step out and `.tb run stop <leader>` ends
  the run. A pause is not a wipe: the proof had none.

## The proof run

| Run | Party | Result |
| :--- | :--- | :--- |
| Full run, 2026-12-15 | level 26 | CLEAN: plan done end to end: 388 of 388 steps, 142 of 142 pulls, Ghamoo-ra (4887), Lady Sarevess (4831), Gelihast (6243), Twilight Lord Kelris (4832) and Aku'mai (4829) dead, 0 wipes, 0 pauses, 0 helps, 0 assertions, 1 member death (step 350, leg 5, a Twilight Elementalist 4814), the tank alive throughout, 6196 seconds (about 103 minutes). Old Serra'kis (4830) left alone. |

## The keys the proof used

| Key | Value | What it does in the run |
| :--- | :---: | :--- |
| `AiPlayerbot.DungeonRunAutoCc` | `0` | Off, the shipped default: the run places no automatic crowd-control mark. |
| `AiPlayerbot.DungeonRunStandPullPreCc` | `0` | Not read by this build; the plan's authored stand pulls are rows, not this search. |
| `AiPlayerbot.DungeonRunStallGuards` | `1` | On, from its shipped default of `0`: names a walk re-sent without motion and pauses a partial route as `stall:partial`. |
| `AiPlayerbot.DungeonRunLosPull` | `1` | On, from its shipped default of `0`: a pack's ranged units that stand and shoot are pulled by stepping the party out of their sight. |
| `AiPlayerbot.DungeonRunMaxMinutes` | `230` | The run's own time cap, from its shipped default of `180`. |
| `AiPlayerbot.DungeonRunSwim` | `0` | The shipped default; not needed for this map, because the plan's 40 deep-water rows switch the swim mode on for map 48 whatever the key says. |

The other run settings stayed at their shipped defaults. See the [run leader](../dungeon-run-leader.md) for the whole
command set and the [dungeon reference](../dungeon-reference.md) for the plan tables.
