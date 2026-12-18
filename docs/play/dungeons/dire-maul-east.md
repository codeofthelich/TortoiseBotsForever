---
id: play-dungeons-dire-maul-east
title: Dire Maul East Guide
category: play
summary: The proven Dire Maul East route for the run leader, with its four legs, 94 pulls, four bosses, the Conservatory Door and Pusillin, the level-58 full-run proof, its keys, its known spots and its limits.
tags: [guide, dungeon, dire-maul-east, run-leader, route, bosses]
relates_to:
  - play-dungeon-reference
  - play-dungeons-and-raids
  - play-dungeon-run-leader
  - play-known-limitations
plan: dire_maul_east
map: 429
dungeon: Dire Maul East
reference_name: Dire Maul (East)
order: 7
reference_order: 8
level: 58
proof: full run
proof_date: 2026-12-13
players_blurb: "The proven route, four bosses, the Conservatory Door and Pusillin, and the level-58 proof's limits."
guide_blurb: "the four legs, 94 pulls, four bosses and the Conservatory Door, proven at level 58"
---

# Dire Maul East Guide

Dire Maul East is a five-man wing of map 429. The `dire_maul_east` plan is proven end to end: a full self-driven run
finished all 379 steps and all 94 pulls, killed Zevrim Thornhoof, Hydrospawn, Lethtendris and Alzzin the Wildshaper,
with 0 wipes, 0 pauses, 0 helps and 2 member deaths, in 6646 seconds (about 110 minutes). The tank never died.

- **Recommended level:** 58 (the plan's own band is 53-58). The proof ran a level-58 party.
- **Party:** one tank, one healer and three damage dealers, all host bots. The proof ran a warrior tank with a priest,
  a mage, a rogue and a hunter.
- **Plan:** `dire_maul_east` (4 legs, 379 steps, 94 pulls).

## Before you start

The run leader is a GameMaster tool. Bind the party to its tank first, then start the plan:

```text
.tb master party <LeadBot> <Commander>
.tb run start <LeadBot> dire_maul_east
```

`AiPlayerbot.DungeonSelfClear` must be on (default `1`). The plan needs no key and no player hand: after Zevrim dies
the run talks to Redeemed Ironbark, whose gossip opens the Conservatory Door, and the run waits for the door at the
door itself before it walks through. Pusillin's Crescent Key is not needed.

## The route

The plan is four legs, and the run plays them in order. Steps and pulls are the plan's own rows.

| Leg | Name | Steps | Pulls | What it covers |
| :---: | :--- | ---: | ---: | :--- |
| 0 | `zevrim_thornhoof` | 198 | 57 | The courtyard, the south pods and the basin corridor on the walk down to Zevrim Thornhoof. |
| 1 | `hydrospawn` | 79 | 30 | The rest of the basin, the Ironbark gossip and Hydrospawn. |
| 2 | `lethtendris` | 28 | 1 | The climb to Lethtendris' balcony; Pimgib first, then Lethtendris. |
| 3 | `alzzin_the_wildshaper` | 74 | 6 | The walk back to the Conservatory Door, its wait, the Conservatory halls and the cave descent to Alzzin. |

Leg 0 carries most of the trash: the courtyard's whip lashers, stompers and tangler formations, the pods around the
pool and the packs that stand on the spiral down into the basin. Leg 1 clears the rest of the basin floor and talks to
Ironbark on the way; its boss step is Hydrospawn. Leg 2 is almost all walking, with a single pull before Lethtendris.
Leg 3 walks back across the wing, waits for the Conservatory Door and clears the six cave pulls on the way down to
Alzzin.

## Bosses and the events

Four boss steps ship. There are no per-boss tactic rows for map 429: a boss step gives the party its target, and the
fight is the party's ordinary class AI. The plan's `kill_first` list does act: damage dealers switch to the listed
trash unit when it joins a pull.

| Encounter | Leg | What the bots do | What to watch |
| :--- | :---: | :--- | :--- |
| Zevrim Thornhoof (11490) | 0 | Pulled as a boss step after 57 pulls. The tank holds him and the party fights with class AI. | He sacrifices a random attacker (22651) every 15-18 seconds, so a member can be out of the fight for a moment. The plan's kill-first list opens with the Warpwood Treant (11462) and the Warpwood Tangler (11464); the Warpwood Guardian (11461) is fourth because its Regrowth heals the pack. |
| Hydrospawn (13280) | 1 | Pulled as a boss step at the end of the basin. | He summons Hydrolings (22714) at 75 percent health; they are ordinary class-AI targets. |
| Lethtendris (14327) | 2 | Her boss row carries Pimgib (14349) as its first unit, so the imp dies first. | Her Shadow Bolt Volley (14887) hits the whole party; the healer's mana is the thing to watch. |
| Alzzin the Wildshaper (11492) | 3 | Pulled as a boss step at the end of the cave, after the six cave pulls. | His Wither (22662) is a stacking damage-over-time effect; a long fight is what makes it hurt. |

A boss the run cannot reach is waived, not killed: `.tb run status <leader>` names it, so do not read the end note as
a kill. This proof killed all four.

## The Conservatory Door and Pusillin

The Conservatory Door (176907) is the gate between the basin and Alzzin's cave. It opens only through Redeemed
Ironbark's (14241) gossip once Zevrim is dead; the plan gossips with him in leg 1, at about step 245, so the door is
already open when the party comes back in leg 3. A fixed floor point before the gossip keeps the party walkable to the
treant; earlier runs stalled there with "no walkable path" when the gossip was read from the far side of the wing.

The halls past the door are Pusillin's (14354). He is not a plan step and the run never targets him. He stands
friendly until his chase starts, and an area-of-effect attack that touches him aggros every Wildspawn Imp within 100
yards. The proof left him alone; a party that trades area damage next to him gets the whole hall at once. Keep the
first pulls in the halls single-target, or expect the chase.

## Known spots

- **Steps 79-82, the Warpwood Guardians (11461).** The proof's rogue died at step 82 to a Warpwood Guardian, and an
  earlier run lost its hunter at step 79 to the same mob. The guardians patrol the courtyard in long loops and their
  Regrowth heals the pack, which is why 11461 is fourth on the kill-first list, after the Warpwood Treant, the Warpwood
  Tangler and the Phase Lasher. Kill it as soon as those three are down and do not let the fight drift into the next
  loop.
- **Step 176, the Phase Lasher pair.** Pull group 46 is the Phase Lasher (13196) and the Fel Lash (13197); their
  spawns are 10 yards apart, so they always come together. The group's stand sits 13.4 yards from the Phase Lasher
  (inside the plan's kill-first reach), 22.7 yards from the Fel Lash, and clear of group 47 and Hydrospawn's patrol
  lane. Fight them at that stand: the lasher's volleys killed the priest in an earlier run, and the proof passed this
  step without a death.
- **Steps 220-222, the Wildspawn Rogues (11452).** This is the Shadowstalker ambush and group 26, the six satyrs at
  the east end of the basin. The proof's priest died at step 222. The approach and the ambush point were moved off
  group 26's camp and the stalker's patrol lane, and group 26 is a stand pull with 60 yards of patrol clearance. If a
  patroller joins anyway, the rogue's damage is usually what kills.

## Known limits

- **Two deaths, no wipe.** The proof lost the rogue at step 82 (Warpwood Guardian) and the priest at step 222
  (Wildspawn Rogue); the priest revived both, and the tank stayed alive for the whole run. 0 wipes, 0 pauses, 0 helps.
- **No boss scripts for this map.** Interrupts, add control, dispels and movement come from the general class AI.
  Only Lethtendris' row carries an order (Pimgib first); the other boss steps only give the party its target.
- **The kill-first list is the plan's own.** It runs in this order: the Warpwood Treant (11462), the Warpwood Tangler
  (11464), the Phase Lasher (13196), the Warpwood Guardian (11461) and the Wildspawn Hellcaller (11457). The treants go
  first because they stand on the tank; the Hellcaller's Fireball and Rain of Fire hurt most.
- **Two trash mobs flee at 15 percent health** (the Wildspawn Betrayer 11454 and the Wildspawn Hellcaller 11457).
  Nothing scripts a chase; finish a fleeing mob before the next pull.
- **Automatic crowd control was off in the proof** (`AiPlayerbot.DungeonRunAutoCc = 0`, the shipped default). The run
  placed no automatic mark; every trash unit in this wing is a demon or an elemental, so no Polymorph lands anyway.
- **The stand-before-pull search is not wired.** `AiPlayerbot.DungeonRunStandPullPreCc` is not read by this build, so
  its proof value (`0`) changes nothing. The plan's own authored stand pulls are the only ones that happen.
- **A stalled walk is named, not hidden.** With `AiPlayerbot.DungeonRunStallGuards = 1` the run names a walk re-sent
  without motion and pauses a partial route as `stall:partial`. The proof had none.
- **The sight pull was on in the proof** (`AiPlayerbot.DungeonRunLosPull = 1`, shipped default `0`): when a pack's
  ranged units stand and shoot, the party steps out of their sight and holds until they come in.
- **The run's time cap was raised for the proof** (`AiPlayerbot.DungeonRunMaxMinutes = 300`, shipped default `180`).
  The run took about 111 minutes, so the default would also have fit.
- **If the run pauses,** read `.tb run status <leader>` for the step and the reason, fix the situation, and retry the
  step with `.tb run resume <leader>`. `.tb run skip <leader>` leaves the step out and `.tb run stop <leader>` ends
  the run. A pause is not a wipe: the proof had none.

## The proof run

| Run | Party | Result |
| :--- | :--- | :--- |
| Full run, 2026-12-13 | level 58 | Plan done end to end: 379 of 379 steps, 94 of 94 pulls, Zevrim Thornhoof (11490), Hydrospawn (13280), Lethtendris (14327) and Alzzin the Wildshaper (11492) dead, 0 wipes, 0 pauses, 0 helps, 2 member deaths (the rogue at step 82, the priest at step 222), the tank alive throughout, 6646 seconds (about 110 minutes). |

## The keys the proof used

| Key | Value | What it does in the run |
| :--- | :---: | :--- |
| `AiPlayerbot.DungeonRunAutoCc` | `0` | Off, the shipped default: the run places no automatic crowd-control mark. |
| `AiPlayerbot.DungeonRunStandPullPreCc` | `0` | Not read by this build; the plan's authored stand pulls are rows, not this search. |
| `AiPlayerbot.DungeonRunStallGuards` | `1` | On, from its shipped default of `0`: names a walk re-sent without motion and pauses a partial route as `stall:partial`. |
| `AiPlayerbot.DungeonRunLosPull` | `1` | On, from its shipped default of `0`: a pack's ranged units that stand and shoot are pulled by stepping the party out of their sight. |
| `AiPlayerbot.DungeonRunMaxMinutes` | `300` | The run's own time cap, from its shipped default of `180`. |

The other run settings stayed at their shipped defaults. See the [run leader](../dungeon-run-leader.md) for the whole
command set and the [dungeon reference](../dungeon-reference.md) for the plan tables.
