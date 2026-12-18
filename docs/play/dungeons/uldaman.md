---
id: play-dungeons-uldaman
title: Uldaman Guide
category: play
summary: The proven Uldaman route for the run leader, with its fourteen legs, 63 pulls and the bosses' tactic rows, the level-44 full-run proof, its keys and its limits.
tags: [guide, dungeon, uldaman, run-leader, route, bosses]
relates_to:
  - play-dungeon-reference
  - play-dungeons-and-raids
  - play-dungeon-run-leader
  - play-known-limitations
plan: uldaman
map: 70
dungeon: Uldaman
order: 2
reference_order: 25
level: 44
proof: full run
proof_date: 2026-12-10
players_blurb: "The proven route, its fourteen legs, the bosses' rows and the level-44 proof's limits."
guide_blurb: "the fourteen legs, the 63 pulls and the bosses' tactic rows, proven at level 44"
reference_bosses: "Baelog (6906), Eric (6907), Olaf (6908), Revelosh (6910), Ironaya (7228), Obsidian Sentinel (7023), Ancient Stone Keeper (7206), Galgann Firehammer (7291), Grimlok (4854), Archaedas (2748, event hold)"
---

# Uldaman Guide

Uldaman is a five-man instance on map 70. The `uldaman` plan is proven end to end: a full self-driven run
finished all 140 steps (plan done 140/140, the plan's last step index 139), cleared 63 of 63 pulls and killed
every boss the plan lists (Archaedas through his event), with 0 wipes, 2 member deaths, 1 pause and 1 resume, in
4598 seconds (about 77 minutes).

- **Recommended level:** 44 or higher. The proof ran a level-44 party.
- **Party:** one tank, one healer and three damage dealers, all host bots.
- **Plan:** `uldaman` (14 legs, 140 steps, 63 pulls).

## Before you start

The run leader is a GameMaster tool. Bind the party to its tank first, then start the plan:

```text
.tb master party <LeadBot> <Commander>
.tb run start <LeadBot> uldaman
```

`AiPlayerbot.DungeonSelfClear` must be on (default `1`). The plan walks, pulls and fights, and it carries its
own object work: object 123329 yields the Gni'kiv Medallion (7740), the medallion is used into the Staff of
Prehistoria (7733), and the staff opens the door (124371) to the inner hall. Nothing there needs a player hand.

## The route

The plan is fourteen legs, and the run plays them in order. Every leg is walk, pull, boss: the run gathers the
party, pulls each listed pack, and moves on when the pack is clear.

| Leg | Name | Steps | Pulls | What it covers |
| :---: | :--- | ---: | ---: | :--- |
| 0 | `baelog` | 16 | 10 | The entrance hall and its side rooms to the Lost Dwarves; the Gni'kiv Medallion (7740) is looted here. |
| 1 | `revelosh` | 7 | 2 | The side hall to Revelosh, the Shaft of Tsol (7741), and the medallion used into the Staff. |
| 2 | `keystone` | 9 | 5 | The Staff opens door 124371; the run waits for object 124372, then clears the hall beyond. |
| 3 | `ironaya` | 3 | 1 | One stealth pack, then Ironaya. |
| 4 | `scorpid_cave` | 5 | 3 | The scorpion cave. |
| 5 | `sentinel` | 14 | 6 | The long hall to the Obsidian Sentinel, with one straight-line hop over a navmesh gap. |
| 6 | `ancient_stone_keeper` | 20 | 10 | Ten packs across the cave to the Ancient Stone Keeper. |
| 7 | `galgann` | 14 | 6 | The forge hall to Galgann Firehammer; group 4 is pulled from a stand. |
| 8 | `grimlok` | 15 | 7 | The tunnel to Grimlok. |
| 9 | `keepers_door` | 15 | 6 | The Keeper's door packs; the last pack is pulled in two halves from a stand, then door 124368 opens. |
| 10 | `keepers_altar` | 6 | 3 | Three packs to the altar and its ritual (object 130511). |
| 11 | `keepers` | 2 | — | The hold that fights the summoned Stone Keepers (4857) on the spot until instance data 1 reads three, then door 124367. |
| 12 | `descent` | 8 | 4 | Down the ramp: the lane Stone Steward, then three packs. |
| 13 | `archaedas` | 6 | — | Door 141869, the altar ritual (object 133234), the Archaedas hold (instance data 2) and door 124369. |

Some packs are authored stand pulls: the party waits at a stand and the tank pulls the pack back to it, and
the tank is walked back to the stand once the pack is engaged. Four of the plan's pulls are marked as
stealthed packs.

## Bosses

Uldaman ships per-boss rows (17 tactic rows and 24 stand rows), so the boss steps do more than give the party
a target: they order interrupts, kill-first picks, a step behind and seats, and the party fights with its
ordinary class AI in between.

| Boss | Leg | What the bots do | What to watch |
| :--- | :---: | :--- | :--- |
| Lost Dwarves: Baelog (6906), Eric (6907), Olaf (6908) | 0 | The boss steps carry a kill-first order, Baelog, then Eric, then Olaf; the healer and ranged seats stand on Baelog's and Olaf's spawns. | Baelog is ranged and flees at 15 percent; nothing chases a fleeing dwarf beyond the fight. |
| Revelosh (6910) | 1 | Healer and ranged seats at the spawn; no interrupt or avoid row. | Any cast is answered by the class AI alone. |
| Ironaya (7228) | 3 | A step-behind row answers her Arcing Smash (8374) front cone within 10 yd. | Keep the tank facing her; the melee step behind is what keeps them out of the cone. |
| Obsidian Sentinel (7023) | 5 | A kill-first row puts the Obsidian Shards (7209) it summons first; healer and ranged seats. | The level-44 proof lost its tank and healer here (step 50) and carried on; a lower party dies. |
| Ancient Stone Keeper (7206) | 6 | Healer and ranged seats at the spawn; no interrupt or avoid row. | Its own casts are class-AI work only. |
| Galgann Firehammer (7291) | 7 | Interrupt rows on Flame Shock (8053) and Flame Lash (3356); an avoid-cast row on Fire Nova (11969) within 12 yd; healer and ranged seats. | Fire Nova is the one to watch if a member is out of position. |
| Grimlok (4854) | 8 | Interrupt rows on Chain Bolt (8292) and Lightning Bolt (9532); healer, ranged and two melee seats. | Chain Bolt hits more than one member, so the interrupt is worth a manual order too. |
| Archaedas (2748) | 13 | The event hold fights on the spot until instance data 2 reads three; a kill-first row puts the Earthen Guardians (7076) he awakens first; healer and ranged seats. | The proof ended the event at 18 percent party health with all 16 event spawns down. |

A boss the run cannot reach is waived, not killed: `.tb run status <leader>` names it, so do not read the end
note as a kill.

## Known limits

- **The proof lost two members at step 50** (the Obsidian Sentinel): the tank and then the healer, with no wipe.
  The run carried on; a party below level 44 should expect more.
- **The lane Stone Steward alone was not exercised.** Leg 12's step 130 pulls the Stone Steward at its lane node
  before the next pack, but in this run it stayed 51 yd away and 13 yd below the lane, outside the pull's 20-yd
  band, and joined the next pack instead. The step is in the plan and was not what the fight proved.
- **One pause:** before a direct step (step 42) the party did not gather within 30 s and the run paused; one
  `.tb run resume` regrouped it and the run finished. A pause is not a wipe.
- **Automatic crowd control was off in the proof** (`AiPlayerbot.DungeonRunAutoCc = 0`). The run placed no
  automatic mark; the plan's crowd-control lists were not used.
- **The stand search before a pull is not in this build.** `AiPlayerbot.DungeonRunStandPullPreCc` is not read, so
  its proof value (`0`) changes nothing; the plan's own authored stand pulls are the only ones that happen.
- **A stalled walk is named, not hidden.** With `AiPlayerbot.DungeonRunStallGuards = 1` the run names a walk that
  is re-sent without motion and pauses a partial route as `stall:partial`.
- **If the run pauses,** read `.tb run status <leader>` for the step and the reason, fix the situation, or move
  past the step with `.tb run skip <leader>`. `.tb run resume` retries the step.

## The keys the proof used

| Key | Value | What it does in the run |
| :--- | :---: | :--- |
| `AiPlayerbot.DungeonRunAutoCc` | `0` | Off: the run places no automatic crowd-control mark. |
| `AiPlayerbot.DungeonRunStandPullPreCc` | `0` | Not read by this build; the plan's authored stand pulls are rows, not this search. |
| `AiPlayerbot.DungeonRunStallGuards` | `1` | On: names a walk re-sent without motion and pauses a partial route as `stall:partial`. |

The other run settings stayed at their shipped defaults. See the [run leader](../dungeon-run-leader.md) for the
whole command set and the [dungeon reference](../dungeon-reference.md) for the plan tables.
