---
id: play-dungeons-zulfarrak
title: Zul'Farrak Guide
category: play
summary: The proven Zul'Farrak route for the run leader, with its ten route areas, seven bosses, the pyramid event and its crew defence, the level-48 full-run proof, its keys and its limits.
tags: [guide, dungeon, zulfarrak, run-leader, route, bosses]
relates_to:
  - play-dungeon-reference
  - play-dungeons-and-raids
  - play-dungeon-run-leader
  - play-known-limitations
plan: zulfarrak
map: 209
dungeon: Zul'Farrak
order: 6
reference_order: 30
level: 48
proof: full run
proof_date: 2026-12-10
proof_note: "Gahz'rilla waived"
players_blurb: "The proven route, seven bosses, the pyramid event and the level-48 proof's limits."
guide_blurb: "the ten areas, seven bosses and the pyramid event, proven at level 48"
---

# Zul'Farrak Guide

Zul'Farrak is a five-man instance on map 209. The `zulfarrak` plan is proven end to end: a full self-driven run
finished all 287 steps, with 0 wipes, 0 helps and 0 pauses; one lead death at step 81 was revived by the priest.
Gahz'rilla, the optional mallet summon, was not fought: this world has no Mallet of
Zul'Farrak, so the plan walks his altar and moves on.

- **Recommended level:** 48 (44-50 range). The proof ran a level-48 party.
- **Party:** one tank, one healer and three damage dealers, all host bots.
- **Plan:** `zulfarrak` (18 legs, 287 steps, 88 pulls).

## Before you start

The run leader is a GameMaster tool. Bind the party to its tank first, then start the plan:

```text
.tb master party <LeadBot> <Commander>
.tb run start <LeadBot> zulfarrak
```

`AiPlayerbot.DungeonSelfClear` must be on (default `1`). The plan walks, pulls, opens the Shallow Graves, loots the
Executioner's Key itself, opens the door it fits and runs the pyramid event; nothing has to be handed to the party.

## The route

The plan is 18 legs; they fall into ten areas, and the run plays them in order. Steps and pulls are the plan's own rows.

| Legs | Area | Steps | Pulls | What it covers |
| :---: | :--- | ---: | ---: | :--- |
| 0-5 | Antu'sul's amphitheatre | 51 | 23 | The amphitheatre route from the entrance to Antu'sul: its packs, then the boss. |
| 6 | Theka's crypt | 10 | 1 | Theka the Martyr's crypt. |
| 7-8 | The pool rooms | 40 | 9 | The rooms around the pool, then Hydromancer Velratha. |
| 9 | The Gahz'rilla altar | 14 | 8 | The altar's packs along the pool; the boss row is skipped (see below). |
| 10 | The courtyard | 24 | 7 | The open courtyard on the way to the grave field. |
| 11 | The grave field | 103 | 31 | All 31 Shallow Graves, the zombies each one releases, and Witch Doctor Zum'rah. |
| 12-13 | The stairs and the first waves | 19 | 0 | The Executioner, the key, the door and waves 1 and 2 of the pyramid event. |
| 14 | The stairs' foot | 7 | 4 | Shadowpriest Sezz'ziz with Nekrum, the guards around the foot, and the last wave. |
| 15-16 | Weegli's door and Bly's crew | 7 | 0 | Weegli's blast, the End Door, and the crew that turns on the party. |
| 17 | Chief Ukorz Sandscalp | 12 | 5 | The last packs and Ukorz with Ruuzlu. |

The route is one continuous clear: the trash between the entrance and each boss is pulled and killed, so most of the
time goes to the grave field (leg 11) and the pyramid event (legs 12-14).

## Bosses and the events

Eight boss steps ship; seven were killed. The per-boss rows are the interrupts and kill-first orders of the
[boss tactics](../boss-tactics.md) page; the rest of each fight is the party's ordinary class AI.

| Encounter | Area | What the bots do | What to watch |
| :--- | :--- | :--- | :--- |
| Antu'sul (8127) | amphitheatre | The tank holds him. Bots can interrupt Healing Wave (11895) and Earth Shock (10413), and damage dealers switch to the Servants of Antu'sul (8156) they summon. | The Servants: a lost interrupt is a healed boss. |
| Theka the Martyr (7272) | crypt | Fought with class AI. The healer, ranged and melee take the seven stand seats of its boss-tactics rows. | Nothing scripts the fight; watch the healer's mana. |
| Hydromancer Velratha (7795) | pool | Fought with class AI. The healer and ranged take the two stand seats of its boss-tactics rows. | Her spells; no tactic row names her, so a kick is only what a class AI casts. |
| Gahz'rilla (7273) | altar | Not fought. The Mallet of Zul'Farrak (item 9240) is not in this world's item data, so no bot or player can ring the gong; the run clears the altar's packs and walks on. | Nothing: the boss is waived, not killed. |
| Witch Doctor Zum'rah (7271) | grave field | The run opens all 31 Shallow Graves (128403); each releases its zombies, and the next pull fights them. Then Zum'rah is pulled as a boss step. | The zombies the graves release; no Zul'Farrak row names him, so his adds are class-AI targets. |
| Sandfury Executioner (7274) | stairs top | A boss step. He drops the Executioner's Key (8444), and the plan's next step opens door 141073 with it. | The key loot: the earlier `dev` run's one pause was here (see the limits). |
| Pyramid event (legs 12-14) | stairs | After the door, the party stands with Bly's crew at the ramp head and fights waves 1 and 2 there (40 of 40 trolls in all); the third wave meets it at the stairs' foot with Sezz'ziz and Nekrum. | Weegli must live (see below); do not run down the ramp into the wave stream. |
| Shadowpriest Sezz'ziz (7275) | stairs' foot | Pulled with Nekrum Gutchewer (7796). Bots can interrupt Renew (8362) and Psychic Scream (13704). | Nekrum and the wave-3 trolls; the plan's wait is done only when every one of them is dead. |
| Weegli Blastfuse (7607) | stairs' foot | After the event the plan talks to Weegli; he walks over and blows the End Door (146084). The row retries his gossip for 90 seconds while he walks. | Weegli's life: a Weegli killed in the waves pauses the run, and he respawns in about 5 hours. |
| Sergeant Bly's crew | End Door | The plan talks to Bly (7604); the crew turns hostile and is fought at the door: Bly, Murta, Raven and Oro. | The four turn together; the plan fights them on the spot. |
| Chief Ukorz Sandscalp (7267) | final room | Pulled with Ruuzlu (7797). | Ruuzlu, the row's first unit; non-tanks stay out of Ukorz's Cleave (15496) front cone of 10 yards. |

## The pyramid event

The event is the one part a player must not improvise:

- The Executioner's Key opens the door at the top of the stairs. The plan opens it, then holds the party with Bly's
  crew, at the ramp head, radius 8.
- The script sends its waves up the ramp; the party fights them where it stands, and a hostile that attacks the crew
  is fought at once. A wave-3 straggler is read out to 50 yards and swept after 120 seconds of a flat phase counter,
  so the hold can take a while before it moves on.
- Weegli is the key NPC: the End Door cannot be opened without him. The run pauses at once if he dies, naming him,
  because his respawn is about five hours.

## Known limits

- **Gahz'rilla is skipped, not killed.** The Mallet of Zul'Farrak (9240) is not in this world's item data; the plan's
  altar leg clears the packs and waives the boss.
- **The tactic rows name three bosses.** Antu'sul carries two interrupts and a kill-first, Sezz'ziz two
  interrupts, Ukorz a stay-behind; Gahz'rilla's two interrupt rows never fire because he is not summoned. Theka and
  Velratha have stand seats. Zum'rah, the Executioner and the crew are class-AI fights.
- **Automatic crowd control was off in both proof runs** (`AiPlayerbot.DungeonRunAutoCc = 0`). The run placed no automatic
  mark.
- **The stand-before-pull search is not in this build.** `AiPlayerbot.DungeonRunStandPullPreCc` is forced off, so its
  proof value (`0`) changes nothing.
- **A stalled walk is named, not hidden.** With `AiPlayerbot.DungeonRunStallGuards = 1` the run names a walk that is
  re-sent without motion and pauses a partial route as `stall:partial`.
- **The earlier `dev` run's one pause was the Executioner's Key.** The loot check reported the key was not in that bot's loot (another
  member's turn or already taken). `.tb run resume <leader>` moved the run on and the door opened with the key the
  group held; a party with no key cannot open the door.
- **The grave loot is quest-only.** Each grave is opened and its zombies come; a bot with no quest for the grave
  leaves its loot behind, and the run counts the step done without pausing. Bring the quest for the contents.
- **A boss that is out of reach is waived, not killed.** `.tb run status <leader>` names a waived boss; do not read
  the end note as a kill.
- **If the run pauses,** read `.tb run status <leader>` for the step, fix the situation, or move past the step with
  `.tb run skip <leader>`. A pause is not a wipe: neither full run had a wipe.

## The proof runs

| Run | Party | Result |
| :--- | :--- | :--- |
| Full run, 2026-12-10 | level 48 | Plan done end to end: 287 of 287 steps, 0 wipes, 0 helps, 0 pauses, no ASSERT; one lead death at step 81, revived by the priest. |
| Earlier full run, 2026-12-09 | level 48 | 287 of 287 steps: 0 wipes, 0 deaths, 1 pause and 1 help (the Executioner's Key loot check), 4850 seconds (about 81 minutes). |

## The keys the proof used

| Key | Value | What it does in the run |
| :--- | :---: | :--- |
| `AiPlayerbot.DungeonRunAutoCc` | `0` | Off: the run places no automatic crowd-control mark. |
| `AiPlayerbot.DungeonRunStandPullPreCc` | `0` | Forced off by this build; the stand-before-pull search is not ported. |
| `AiPlayerbot.DungeonRunStallGuards` | `1` | On: names a walk re-sent without motion and pauses a partial route as `stall:partial`. |

The other run settings stayed at their shipped defaults. See the [run leader](../dungeon-run-leader.md) for the whole
command set and the [dungeon reference](../dungeon-reference.md) for the plan tables.
