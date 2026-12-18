---
id: docs-index
title: TortoiseBots Documentation
category: reference
summary: Start page, role-based navigation, task finder, and audience directory for the ForeverCore documentation catalog.
tags: [index, start, navigation, directory]
relates_to:
  - play-getting-started
  - play-features
  - play-commands
  - play-known-limitations
  - server-install
---

# TortoiseBots Documentation

Welcome to the TortoiseBots documentation catalog for **ForeverCore**. This knowledge base covers player commands, class mechanics, the living world, server configuration and developer architecture.

## Start Here

- [Getting started](play/getting-started.md) — install the addon, log your own characters in as bots, and build your party.
- [What bots can do](play/features.md) — catalog of what the Forever build does, with its switches and defaults.
- [Commands](play/commands/README.md) — the player command directory.
- [Known limitations](play/known-limitations.md) — what is not built yet, deliberate gaps, and timers.
- [Glossary](play/glossary.md) — what the abbreviations and bot terms mean.
- [Install (for admins)](server/install.md) — build and configure TortoiseBots for ForeverCore.

## I Want To...

| I want to... | Where to go |
| :--- | :--- |
| Log my own alt in as a bot and summon it | [Getting started](play/getting-started.md) |
| See every bot feature and switch in one place | [What bots can do](play/features.md) |
| Pull a pack around a corner | [Pullback](play/commands/party-actions.md#addon-action-buttons) |
| Stop bots from breaking crowd control | [Toggles](play/commands/party-actions.md#toggles) |
| Direct my party to interrupt a caster | [Interrupt](play/commands/party-actions.md#addon-action-buttons) |
| Inspect a bot's stats | [Bot panel](play/commands/bot-panel.md#inspection) |
| Read the kill orders and mechanics of a 5-man dungeon | [Dungeon reference](play/dungeon-reference.md) (Turtle data: layouts only, not Forever IDs) |
| Run Gnomeregan with a bot party | [Gnomeregan guide](play/dungeons/gnomeregan.md) |
| Run Uldaman with a bot party | [Uldaman guide](play/dungeons/uldaman.md) |
| Run Sunken Temple with a bot party | [Sunken Temple guide](play/dungeons/sunken-temple.md) |
| Run Razorfen Downs with a bot party | [Razorfen Downs guide](play/dungeons/razorfen-downs.md) |
| Run Razorfen Kraul with a bot party | [Razorfen Kraul guide](play/dungeons/razorfen-kraul.md) |
| Run Zul'Farrak with a bot party | [Zul'Farrak guide](play/dungeons/zulfarrak.md) |
| Run Dire Maul East with a bot party | [Dire Maul East guide](play/dungeons/dire-maul-east.md) |
| Run Krol'dok Stronghold with a bot party | [Krol'dok Stronghold guide](play/dungeons/kroldok-stronghold.md) |
| Run Maraudon (orange side) with a bot party | [Maraudon Orange guide](play/dungeons/maraudon-orange.md) |
| Run The Hall of Thanes with a bot party | [Hall of Thanes guide](play/dungeons/hall-of-thanes.md) |
| Run Maraudon (purple side) with a bot party | [Maraudon Purple guide](play/dungeons/maraudon-purple.md) |
| Run Blackfathom Deeps with a bot party | [Blackfathom Deeps guide](play/dungeons/blackfathom-deeps.md) |
| Run Dire Maul West with a bot party | [Dire Maul West guide](play/dungeons/dire-maul-west.md) |
| Run Dire Maul North with a bot party | [Dire Maul North guide](play/dungeons/dire-maul-north.md) |
| Handle a wipe and get back to the instance | [Dead bots and wipes](play/dungeons-and-raids.md#dead-bots) |
| Fill a missing tank or healer role with free bots | [Dungeon fill](play/commands/roster-and-hiring.md) and [Queues](world/queues.md) |
| Send a bot in my guild to farm, buy or craft for the bank | [Guild orders](play/guild-orders.md) |
| Join a bot-run guild by whispering one of its bots | [Social](world/social.md#guilds) |
| See how bots use the auction house | [Living AH](world/economy.md#living-auction-house) |
| Summon a lost or stuck companion | [Summon](play/commands/roster-and-hiring.md#summon) |
| Understand the class AI | [Class overview](classes/overview.md) |
| Watch the bot fleet on a live web map | [Observability dashboard](server/dashboard.md) |
| Create, start or reset the bot pool | [Bot pool](server/bot-pool.md) |
| Trace a party's dungeon run | [Run trace](server/run-trace.md) |
| Build the module from source | [Server install](server/install.md) |
| Port a feature or fix a bug | [Developer index](developers/README.md) |

## Players

| Page | What you find there |
| :--- | :--- |
| [Getting started](play/getting-started.md) | Client setup, `/tbfm`, your own alts, first party, free bots. |
| [What bots can do](play/features.md) | The feature catalog, default states and setting names per area, plus what is not on Forever. |
| [Command directory](play/commands/README.md) | All player commands, permissions and channel syntax. |
| [Party actions](play/commands/party-actions.md) | Combat intents: attack, pull, pullback, interrupt, CC clear, toggles and object tasks. |
| [Roster and character commands](play/commands/roster-and-hiring.md) | Adding and logging out your alts, summoning, maintenance and gearing. |
| [Bot panel](play/commands/bot-panel.md) | Inspection, gear, inventory and behaviour toggles. |
| [Whisper commands](play/commands/whispers.md) | One-to-one bot orders grouped by combat, rest, trade and town. |
| [Addon (TortoiseBotsForeverManager)](play/commands/addon.md) | The `/tbfm` UI and the `TBM:` message protocol. |
| [Line of sight query](play/commands/los-query.md) | Ask the server whether two units can see each other, with the distance: `.tb los`. |
| [Bot snapshot](play/commands/bot-snapshot.md) | What a bot has, as data: talents with their ranks, and worn items with their level, stats, enchant and source. |
| [Guild orders](play/guild-orders.md) | Sending a bot in your guild to farm, buy or craft; order states and delivery. |
| [Dungeons and raids](play/dungeons-and-raids.md) | Pulling, CC, interrupts, hazards, wipes, loot and the GameMaster run leader. |
| [Dungeon reference](play/dungeon-reference.md) | Creature IDs and events of Turtle WoW 5-mans; layouts only for Forever. |
| [Gnomeregan guide](play/dungeons/gnomeregan.md) | The proven route, 79 pulls, four bosses and the level-34 proof's limits. |
| [Uldaman guide](play/dungeons/uldaman.md) | The proven route, its fourteen legs, the bosses' rows and the level-44 proof's limits. |
| [Sunken Temple guide](play/dungeons/sunken-temple.md) | The cleared route, its eight legs, 101 pulls, six bosses, the Jammal'an room and the Eranikus sweep, and the level-54 proof's limits. |
| [Razorfen Downs guide](play/dungeons/razorfen-downs.md) | The proven route, the three bosses and the level-40 proof's limits. |
| [Razorfen Kraul guide](play/dungeons/razorfen-kraul.md) | The proven route, six bosses and the level-30 proof's limits. |
| [Zul'Farrak guide](play/dungeons/zulfarrak.md) | The proven route, seven bosses, the pyramid event and the level-48 proof's limits. |
| [Dire Maul East guide](play/dungeons/dire-maul-east.md) | The proven route, four bosses, the Conservatory Door and Pusillin, and the level-58 proof's limits. |
| [Krol'dok Stronghold guide](play/dungeons/kroldok-stronghold.md) | The proven route, six legs, 63 pulls, six bosses and the level-45 proof's limits. |
| [Maraudon Orange guide](play/dungeons/maraudon-orange.md) | The proven route, its seven legs, 139 pulls, six bosses, the sludge pull's known gap and the level-52 proof's limits. |
| [Hall of Thanes guide](play/dungeons/hall-of-thanes.md) | The proven route, five legs, 59 pulls, four bosses, the Magmatus Summoner stands and north-room ramp walk, and the level-16 proof's limits. |
| [Maraudon Purple guide](play/dungeons/maraudon-purple.md) | The proven route, its six legs, 135 pulls, five bosses, the sludge pull at step 193 and the level-50 proof's limits. |
| [Blackfathom Deeps guide](play/dungeons/blackfathom-deeps.md) | The proven route, its seven legs, 142 pulls, five bosses, the shrine event and the level-26 proof's known gaps and limits. |
| [Dire Maul West guide](play/dungeons/dire-maul-west.md) | The cleared route, its six legs, 112 pulls, five bosses, the pylon and crystal holds, the level-60 proof and the tank death at step 230. |
| [Dire Maul North guide](play/dungeons/dire-maul-north.md) | The proven route, its five legs, 74 pulls, four bosses, the Guard Fengus and ledge-edge stand pulls, and the level-60 proof's known pauses fixed and its limits. |
| [Run leader](play/dungeon-run-leader.md) | `.tb run` and the plan tables, for server admins. |
| [Boss tactics](play/boss-tactics.md) | The five-man per-boss rows and stand seats, and what of the raid rules still does not run. |
| [Resist gear](play/resist-gear.md) | The raid-boss resistance swap, its settings, read-outs and crash-safe store. |
| [Known limitations](play/known-limitations.md) | Missing features, the unported list, timers and workarounds. |
| [Glossary](play/glossary.md) | Abbreviations and TortoiseBots terms. |
| [Classes overview](classes/overview.md) | Shared class AI, spec detection, roles and interrupts. |
| [Warrior](classes/warrior.md), [Paladin](classes/paladin.md), [Hunter](classes/hunter.md), [Rogue](classes/rogue.md), [Priest](classes/priest.md), [Shaman](classes/shaman.md), [Mage](classes/mage.md), [Warlock](classes/warlock.md), [Druid](classes/druid.md) | Per-class rotations and utility. |

## What Bots Do on Their Own

| Page | What you find there |
| :--- | :--- |
| [Living world](world/living-world.md) | Questing, grinding, gear upkeep, professions and travel. |
| [Social](world/social.md) | Invites, guild participation, greetings and trading. |
| [Queues and matchmaking](world/queues.md) | The dungeon fill and WSG/AB battlegrounds. |
| [Economy](world/economy.md) | Vendors, repairs, the auction market and gold flow. |

## Server Admins

| Page | What you find there |
| :--- | :--- |
| [Installation](server/install.md) | CMake build for ForeverCore, config and SQL delivery, version checks. |
| [Configuration](server/configuration.md) | Config files, templates, restart and reload rules, presets. |
| [Admin commands](server/admin-commands.md) | `.tb` commands for the pool, fill, battlegrounds, guild orders, runs and diagnostics. |
| [Bot pool](server/bot-pool.md) | Registry, scheduler, pruning and the startup reset. |
| [Observability dashboard](server/dashboard.md) | UDP telemetry, the web dashboard, metrics and APIs. |
| [Run trace](server/run-trace.md) | The `.tb trace` recorder, the `bt-trace` schema and the offline scorer. |
| [Decision capture](server/decision-capture.md) | The run-leader decision recorder and the replay fixture workflow. |
| [Party settings](server/settings/party.md) | Follow distances, summoning, formations and loot. |
| [Class behavior settings](server/settings/class-behaviour.md) | AI flags for Aspect of the Viper, Judgements, threat drops and demons. |
| [Dungeon and raid settings](server/settings/dungeons-raids.md) | Encounter flags, hazard ranges and aura avoidance. |
| [Combat settings](server/settings/combat.md) | Health and mana thresholds, ranges, GCD delays and pull pacing. |
| [World population settings](server/settings/world-population.md) | Pool sizes, level seeding, wandering, greetings and trade. |
| [Economy settings](server/settings/economy.md) | Auction market pacing, supply and vendor batches. |
| [Guild order settings](server/settings/guild-orders.md) | Bank withdrawals, gold and sub-orders. |
| [Queue settings](server/settings/queues.md) | Dungeon-fill intervals and battleground parameters. |
| [Performance settings](server/settings/performance.md) | Tick budgets, activity and core tuning. |
| [Logging settings](server/settings/logging.md) | Module log level, action logs, traces and telemetry. |
| [Hire gear sets](reference/hire-gear.md) | Generated level-60 hire sets from the Turtle-era generator; the Forever build has no hire system. |

## Developers

| Page | What you find there |
| :--- | :--- |
| [Developer index](developers/README.md) | Contributor workflows, coding standards, tools and tests. |
| [Architecture invariants](developers/architecture.md) | Modularity, headless sessions and the core boundary. |
| [Guild supply chain](developers/guild-supply.md) | Supply ladder, bank withdrawals and sub-orders. |
| [Strategy engine](developers/strategy-engine.md) | AI update loop, action baskets, triggers and multipliers. |
| [Bot mechanics](developers/bot-mechanics.md) | Targeting, threat, movement, interrupts and resting. |
| [Donor hierarchy](developers/donor-hierarchy.md) | Provenance precedence across donors. |
| [Host API contract](developers/host-api.md) | Host seams, session hooks and packet bridges. |
| [Licensing audit](developers/licensing-audit.md) | AGPL/GPL lineage and release gates. |
| [Data tables](developers/data/README.md) | Capabilities, donor map, spell coverage and talent builds. |
