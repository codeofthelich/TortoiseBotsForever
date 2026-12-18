---
id: play-dungeons-razorfen-kraul
title: Razorfen Kraul Guide
category: play
summary: The proven Razorfen Kraul route for the run leader, with its nine legs, six bosses, the level-30 full-run proof, its keys and its limits.
tags: [guide, dungeon, razorfen-kraul, run-leader, route, bosses]
relates_to:
  - play-dungeon-reference
  - play-dungeons-and-raids
  - play-dungeon-run-leader
  - play-known-limitations
plan: razorfen_kraul
map: 47
dungeon: Razorfen Kraul
order: 5
reference_order: 17
level: 30
proof: full run
proof_date: 2026-12-10
players_blurb: "The proven route, six bosses and the level-30 proof's limits."
guide_blurb: "the nine legs, 107 pulls and six bosses, proven at level 30"
---

# Razorfen Kraul Guide

Razorfen Kraul is a five-man instance on map 47. The `razorfen_kraul` plan is proven end to end: a full
self-driven run finished all 449 steps, killed every one of the six boss entries in plan order, and ended with
0 wipes, 1 pause and 1 help; four member deaths were raised by the run's own teleport to the lead bot, and the
server logged no ASSERT.

- **Recommended level:** 30 (25-35 range, the band the plan's own LFG row uses). The proof ran a level-30 party.
- **Party:** one tank, one healer and three damage dealers, all host bots.
- **Plan:** `razorfen_kraul` (9 legs, 449 steps, 107 pulls).

Every row of the plan is a walk, a pull or a boss: the route carries no door, loot, object or gossip step, and
nothing has to be handed to the party.

## Before you start

The run leader is a GameMaster tool. Bind the party to its tank first, then start the plan:

```text
.tb master party <LeadBot> <Commander>
.tb run start <LeadBot> razorfen_kraul
```

`AiPlayerbot.DungeonSelfClear` must be on (default `1`). The party starts at the instance's entrance ramp
(1954.5 1582.3 82.6) and walks down into the first hall.

## The route

The plan is nine legs, one area each, and the run plays them in order. Steps and pulls are the plan's own rows.

| Legs | Area | Steps | Pulls | What it covers |
| :---: | :--- | ---: | ---: | :--- |
| 0 | The first hall and terrace | 41 | 23 | The entrance ramp's hall and its packs, the terrace packs pulled from the ramp's top, the mound pulled from the east, then Roogug (6168) with his escort. |
| 1 | The lower floor | 47 | 20 | Down the ramp and round the lower floor under the terrace, then Aggem Thorncurse (4424). |
| 2 | Death Speaker Jargba's room | 20 | 8 | The way up into Jargba's room; Death Speaker Jargba (4428) with 4515 and 4523 killed first. |
| 3 | Overlord Ramtusk's floor | 27 | 8 | Back across the terrace to the north floor; Overlord Ramtusk (4420) with 4438 killed first. |
| 4 | The way round to the pens | 124 | 6 | The walkable way round from Ramtusk to the pen floor (118 walk points) and the packs on it. |
| 5 | The pens and Agathelos | 26 | 10 | The pen floor's packs, then Agathelos the Raging (4422). |
| 6 | The den | 17 | 6 | The den east of the pens and its packs. |
| 7 | The lower pit | 74 | 22 | The walk back and down to the lower pit and its packs of Agam'ar (4511) and Raging Agam'ar (4514). |
| 8 | The way up and Charlga Razorflank | 73 | 4 | Back up to the top floor and across the pen floor, then Charlga Razorflank (4421) with 4517 killed first. |

The route is one continuous clear, but most of it is walking: 336 of the 449 steps are walk points. Legs 4, 7
and 8 are the long way round, because the plan's own rows note that this world has no ledge route between
those floors; the proof spent about 115 minutes on the whole run.

## Bosses

Six boss steps ship, and the proof killed all six. No Razorfen Kraul boss carries a row on the
[boss tactics](../boss-tactics.md) page, so each fight is the party's ordinary class AI: the tank holds, the
healer heals, and a kick is only what a class AI casts. What the plan does add is the escort each boss is
pulled with.

| Encounter | Leg | What the bots do | What to watch |
| :--- | :---: | :--- | :--- |
| Roogug (6168) | 0 | Pulled with its escort; the plan kills 4516 and 4442 first. | The two escort units; no tactic row, so the fight is class AI. |
| Aggem Thorncurse (4424) | 1 | A plain boss step; the floor's packs are pulled before it. | Nothing scripts the fight; watch the healer's mana over the long trash run before it. |
| Death Speaker Jargba (4428) | 2 | Pulled with 4515 and 4523, which the plan kills first. | A caster boss with no interrupt row: a kick is only what a class AI casts. |
| Overlord Ramtusk (4420) | 3 | Pulled with 4438 first. | The adds; the boss's own damage is the party's AI to handle. |
| Agathelos the Raging (4422) | 5 | A plain boss step at the end of the pen floor's packs. | The pen floor's packs are dense; the run pulls them one at a time. |
| Charlga Razorflank (4421) | 8 | Pulled with 4517 first; it is the plan's last step. | The last fight: the run ends when she dies, so a member left dead afterwards stays dead. |

## Known limits

- **Most of the time goes to walking.** Legs 4, 7 and 8 are long detours round the floors this world does not
  link directly, and the proof took 115 minutes. Do not read the step count as a short run.
- **The one pause was a pull that would not come.** At step 148 (leg 4) a pack unit spawned 1.9 yards from its
  pack's centre stood 51.5 yards out and did not close within 60 seconds; the run paused and named it.
  `.tb run resume <leader>` carried the run on without moving the party. A paused step names the unit: pull it
  yourself and resume, or move past the step with `.tb run skip <leader>`.
- **Members die to a pack's own joins.** The proof lost four members: two at step 9 and one at step 27 to the
  terrace's Agam'ar (4511) and Raging Agam'ar (4514) packs, and one at step 256 to a Quilguard Champion (4623).
  The run raised each by teleporting the released member next to the lead bot; the party is not left scattered.
- **Automatic crowd control was off in the proof** (`AiPlayerbot.DungeonRunAutoCc = 0`), so the plan's own
  `cc_priority` and `cc_always` entry lists placed nothing.
- **The stand-before-pull search is not in this build.** `AiPlayerbot.DungeonRunStandPullPreCc` is forced off,
  so its proof value (`0`) changes nothing.
- **A stalled walk is named, not hidden.** With `AiPlayerbot.DungeonRunStallGuards = 1` the run names a walk
  that is re-sent without motion and pauses a partial route as `stall:partial`.
- **The plan row still says `draft`.** The proof is recorded on the [dungeon reference](../dungeon-reference.md)
  page; the plan's own `comment` column changes only when the plan is exported again.
- **If the run pauses,** read `.tb run status <leader>` for the step, fix the situation, or move past the step
  with `.tb run skip <leader>`. A pause is not a wipe: the proof had none.

## The proof run

| Run | Party | Result |
| :--- | :--- | :--- |
| Full run, 2026-12-10 | level 30 | Plan done end to end: 449 of 449 steps, 0 wipes, 1 pause and 1 help (step 148's 4623), four member deaths revived by the run, no ASSERT; 6895 seconds (about 115 minutes). |

The run's own minute cap was raised for the proof (205 instead of the default 180) so the cap could not end a
run before the run's own limit; the run finished well inside both.

## The keys the proof used

| Key | Value | What it does in the run |
| :--- | :---: | :--- |
| `AiPlayerbot.DungeonRunAutoCc` | `0` | Off: the run places no automatic crowd-control mark. |
| `AiPlayerbot.DungeonRunStandPullPreCc` | `0` | Forced off by this build; the stand-before-pull search is not ported. |
| `AiPlayerbot.DungeonRunStallGuards` | `1` | On: names a walk re-sent without motion and pauses a partial route as `stall:partial`. |
| `AiPlayerbot.DungeonRunMaxMinutes` | `205` | The run's time cap, raised from its shipped `180` for the proof. |

The other run settings stayed at their shipped defaults. See the [run leader](../dungeon-run-leader.md) for the
whole command set and the [dungeon reference](../dungeon-reference.md) for the plan tables.
