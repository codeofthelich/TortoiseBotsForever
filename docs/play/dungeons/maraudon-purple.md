---
id: play-dungeons-maraudon-purple
title: Maraudon Purple Guide
category: play
summary: The proven Maraudon purple-side route for the run leader, with its six legs, 135 pulls, five bosses, the level-50 full-run proof, its keys, its known gaps and its limits.
tags: [guide, dungeon, maraudon-purple, run-leader, route, bosses]
relates_to:
  - play-dungeon-reference
  - play-dungeons-and-raids
  - play-dungeon-run-leader
  - play-known-limitations
plan: maraudon_purple
map: 349
dungeon: Maraudon (purple side)
order: 11
reference_order: 15
level: 50
proof: full run
proof_date: 2026-12-15
proof_note: "Rotgrip left alone"
players_blurb: "The proven route, its six legs, 135 pulls, five bosses, the sludge pull at step 193 and the level-50 proof's limits."
guide_blurb: "the six legs, 135 pulls and five bosses, proven at level 50"
---

# Maraudon Purple Guide

Maraudon purple is the purple-side wing of map 349. The `maraudon_purple` plan is proven end to end: a full
self-driven run finished all 1513 steps and all 135 pulls, killed Lord Vyletongue, Celebras the Cursed, Landslide,
Tinkerer Gizlock and Princess Theradras, with 0 wipes, 0 pauses, 0 helps and 0 assertions, and one member death at
step 193. The tank never died. Rotgrip and the two lake-floor Thessala Hydras are left alone, not killed.

- **Recommended level:** 50 (Maraudon's own band is 45-55). The plan's migration notes recommend 50: at 48 the
  sludge formations can wipe a party. The proof ran a level-50 party.
- **Party:** one tank, one healer and three damage dealers, all host bots. The proof ran a warrior tank with a
  priest, a mage, a rogue and a hunter.
- **Plan:** `maraudon_purple` (6 legs, 1513 steps, 135 pulls).

## Before you start

The run leader is a GameMaster tool. Bind the party to its tank first, then start the plan:

```text
.tb master party <LeadBot> <Commander>
.tb run start <LeadBot> maraudon_purple
```

`AiPlayerbot.DungeonSelfClear` must be on (default `1`). The plan needs no key, door or player hand: it walks, pulls,
rests, waits for patrolling packs and runs every boss step itself. It carries only move, pull, rest, wait_clear and
boss rows.

## The route

The plan is six legs, and the run plays them in order. Steps and pulls are the plan's own rows.

| Leg | Name | Steps | Pulls | What it covers |
| :---: | :--- | ---: | ---: | :--- |
| 0 | `lord_vyletongue` | 572 | 70 | The purple-side entrance and first caves: sludge, lurker, satyr and trickster packs pulled before the walk reaches them, the two ambush rows, three two-lap patrol waits, authored stand pulls and full rests, then Lord Vyletongue. |
| 1 | `celebras_the_cursed` | 127 | 15 | The route to Celebras the Cursed and his boss step. |
| 2 | `landslide` | 209 | 16 | The route down to Landslide and his boss step. |
| 3 | `tinkerer_gizlock` | 379 | 19 | The long cavern and lake-shore route to Tinkerer Gizlock; it stays off the lake floor. |
| 4 | `rotgrip` | 106 | 5 | Five packs and the walk to the dry upper floor before Princess Theradras' chamber; Rotgrip and the lake-floor hydras are left alone, so the leg has no boss step. |
| 5 | `princess_theradras` | 120 | 10 | The ten packs around the upper chamber and Princess Theradras. |

Leg 0 is the long approach and carries most of the plan's authored rows: its packs along the first pass are pulled
before the walk reaches their ground, the three patrol lanes 800546520, 800545800 and 800543360 are waited out for two
laps each (300 s, 10 yd), and the twelve stand pulls (flag 8192) are preceded by full rests. Two pulls are ambush walks
(flag 1) where stealthed 11792 patrollers fight where they show: the stealthed pack at step 112 and the crossroads at
step 123. The route no longer takes the old ledge detour through the endlessly respawning Spewed Larva (13533). Leg 3
walks the central cavern and lake shore to Tinkerer Gizlock, leg 4 climbs to the dry upper floor, and leg 5 clears the
upper chamber to Princess Theradras.

## Bosses and the events

Five boss steps ship; all five were killed. There are no per-boss tactic rows for map 349: a boss step gives the party
its target, and the fight is the party's ordinary class AI. The plan's `kill_first` list does act: damage dealers
switch to the listed unit when it joins a pull, in this order: entry 12224, then the Deeprot Tangler (13142), then
entry 12220, then entry 12217.

| Encounter | Leg | What the bots do | What to watch |
| :--- | :---: | :--- | :--- |
| Lord Vyletongue (12236) | 0 | Pulled as a boss step after 70 pulls. The tank holds him and the party fights with class AI. | Smoke Bomb (7964) stuns everyone within 8 yd; Blink (21655), Multi-Shot (21390) chaining to five nearby targets, and Shoot (16100) at the tank are his other casts. |
| Celebras the Cursed (12225) | 1 | Pulled as a boss step after 15 pulls. Three Corrupt Forces of Nature (13743) are linked to him and join the fight, and he summons more. | Wrath (21807) and Entangling Roots (12747) are kickable class AI casts; the adds are what make the fight long. |
| Landslide (12203) | 2 | Pulled as a boss step after 16 pulls. | Knock Away (18670) knocks the tank back and Trample (5568) hits the party. Below 50 percent health he roots and stuns himself every 60 seconds and summons a Theradrim Shardling (11783), which cannot be kicked. |
| Tinkerer Gizlock (13601) | 3 | Pulled as a boss step after 19 pulls. | Flash Bomb (29419) fears around its impact, Goblin Dragon Gun (21833) is a cone and Bomb (9143) hits a random member; keep the party from bunching in front of him. |
| Rotgrip (13596) | 4 | Not fought. He patrols the lake bed 70+ yards below the party's floor (z -199..-207 against the party floor's z -108..-128); no stand within 25 yd exists and he gates no door. The plan has no boss step for him. | Nothing: the boss is left alone, not killed. |
| Princess Theradras (12201) | 5 | Pulled as a boss step after 10 pulls. | Dust Field (21909) roots her and pulses damage and a knockback within 20 yards, Boulder (21832) knocks down a random member, Repulsive Gaze (21869) fears the area and Thrash (3391) adds attacks on the tank. On death she summons 12238, who is not fought. |

A boss the run cannot reach is waived, not killed: `.tb run status <leader>` names a waived boss, so do not read the
end note as a kill. This proof killed all five boss steps.

## Known gaps

- **The sludge pull at step 193 is the proof's one death.** Step 193 (leg 0) is the four Creeping Sludges (12222) of
  the approach, pulled as a stand pull from 777.81 -140.79 (radius 6.8). The full run cleared the pull, but one member
  died there; the run went on to finish all 1513 steps with no wipe, no pause and no help, and the tank stayed alive.
- **Rotgrip and the two lake-floor Thessala Hydras are left alone.** Rotgrip's row is not in the plan and he gates no
  door: his lane lies below every walk and no stand within 25 yd exists. The two hydras (12207) stand under the lake
  surface; the old leg 3 and leg 4 detours into the lake are now shore points. The route climbs to Princess Theradras
  on the dry upper floor instead.

## Known limits

- **One member death.** The proof lost one member at step 193; 0 wipes, 0 pauses, 0 helps and 0 assertions. The tank
  stayed alive for the whole run.
- **No boss tactic rows for this map.** Interrupts, add control, dispels and movement come from the general class AI.
  No boss step carries a per-boss order from the boss-tactics tables.
- **The kill-first list is the plan's own.** It runs in this order: entry 12224, then the Deeprot Tangler (13142),
  then entry 12220, then entry 12217. It orders the focus inside a fight; it does not make a pack hit the party at once.
- **Automatic crowd control was off in the proof** (`AiPlayerbot.DungeonRunAutoCc = 0`, the shipped default). The plan's
  `cc_priority` names the Celebrian Dryad (11793) and the Sister of Celebrian (11794); the run placed no automatic mark.
- **The stand-before-pull search is not wired.** `AiPlayerbot.DungeonRunStandPullPreCc` is not read by this build, so
  its proof value (`0`) changes nothing. The plan's own authored stand pulls are the only ones that happen.
- **A stalled walk is named, not hidden.** With `AiPlayerbot.DungeonRunStallGuards = 1` the run names a walk re-sent
  without motion and pauses a partial route as `stall:partial`. The proof had none.
- **The sight pull was on in the proof** (`AiPlayerbot.DungeonRunLosPull = 1`, shipped default `0`): when a pack's
  ranged units stand and shoot, the party steps out of their sight and holds until they come in.
- **The run's time cap was raised for the proof** (`AiPlayerbot.DungeonRunMaxMinutes = 410`, shipped default `180`).
- **If the run pauses,** read `.tb run status <leader>` for the step and the reason, fix the situation, and retry the
  step with `.tb run resume <leader>`. `.tb run skip <leader>` leaves the step out and `.tb run stop <leader>` ends
  the run. A pause is not a wipe: the proof had none.

## The proof run

| Run | Party | Result |
| :--- | :--- | :--- |
| Full run, 2026-12-15 | level 50 | CLEAN: plan done end to end: 1513 of 1513 steps, 135 of 135 pulls, Lord Vyletongue (12236), Celebras the Cursed (12225), Landslide (12203), Tinkerer Gizlock (13601) and Princess Theradras (12201) dead, 0 wipes, 0 pauses, 0 helps, 1 member death (the sludge pull at step 193), the tank alive throughout. Rotgrip (13596) left alone. |

## The keys the proof used

| Key | Value | What it does in the run |
| :--- | :---: | :--- |
| `AiPlayerbot.DungeonRunAutoCc` | `0` | Off, the shipped default: the run places no automatic crowd-control mark. |
| `AiPlayerbot.DungeonRunStandPullPreCc` | `0` | Not read by this build; the plan's authored stand pulls are rows, not this search. |
| `AiPlayerbot.DungeonRunStallGuards` | `1` | On, from its shipped default of `0`: names a walk re-sent without motion and pauses a partial route as `stall:partial`. |
| `AiPlayerbot.DungeonRunLosPull` | `1` | On, from its shipped default of `0`: a pack's ranged units that stand and shoot are pulled by stepping the party out of their sight. |
| `AiPlayerbot.DungeonRunMaxMinutes` | `410` | The run's own time cap, from its shipped default of `180`. |

The other run settings stayed at their shipped defaults. See the [run leader](../dungeon-run-leader.md) for the whole
command set and the [dungeon reference](../dungeon-reference.md) for the plan tables.
