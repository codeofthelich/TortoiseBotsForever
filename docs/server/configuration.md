---
id: server-configuration
title: How Configuration Works
category: server
summary: Configuration files, restart rules, a starting preset, the settings index, and keys the Forever build does not read.
tags: [config, server, administration]
relates_to:
  - server-settings-party
  - server-settings-hiring
  - server-settings-class-behaviour
  - server-settings-dungeons-raids
  - server-settings-combat
  - server-settings-world-population
  - server-settings-economy
  - server-settings-queues
  - server-settings-performance
  - server-settings-logging
---

# How Configuration Works

Bot settings live in two files:

1. `aiplayerbot.conf`: in the folder that holds your `worldserver.conf`. Gameplay flags, party behaviour, AI thresholds and the Auction House market. Template: `forever/conf/aiplayerbot.conf.dist`, generated from the code by `forever/tools/gen_aiplayerbot_conf.py`. The server reads it itself; a custom path can be set with `AiPlayerbot.ConfigFile` in `worldserver.conf`. The [key census](config-keys.md) names every key the loader advertises and whether the Forever build consumes it.
2. `worldserver.conf.d/tortoisebots.conf`: module-level options: the master switch, the pool, world services, automatic training, tools and food, the dashboard. Template: `forever/conf/tortoisebots.conf.dist`. The build installs that template into `worldserver.conf.d/`; rename it to `tortoisebots.conf` (the name the deployment uses) so the core reads it.

## Install and update

The `.dist` templates are not your live files. Create `aiplayerbot.conf` next to `worldserver.conf` and `worldserver.conf.d/tortoisebots.conf` from their templates; later updates never overwrite them. When updating, compare your files against the templates to find new keys. A key missing from your file falls back to its built-in default. A line starting with `#` is a comment and sets nothing.

## Restart versus reload

Most settings load once at startup and need a full server restart. `.reload config` re-reads the module file and the keys read on demand:

- Every `TortoiseBots.*` key read at config load: `TortoiseBots.Enable`, the pool keys, the world services, the automatic training/tools/food keys, the dashboard, the command bindings, the `/say`, suggestion and role-play switches.
- Keys read straight from the core config on use, such as `TortoiseBots.World.Auction` and `TortoiseBots.World.GuildOrderBotRank`.
- **Not** the keys in `aiplayerbot.conf`: the engine reads that file once and keeps it. Change one and restart.

`.reload config` never starts a pool reset; `TortoiseBots.Pool.Reset` is read at startup only.

`AiPlayerbot.TankFaceAway = 1` enables the generic tank-facing sidestep. Set it to `0` and restart to disable it without removing tank strategies. Dungeon-run holds/stands always suppress the sidestep.

## First start

A fresh install of the engine build (`TORTOISEBOTS_SLICE1=ON`) is populated: the module, the pool and the battleground fill ship on, so pool bots are created and logged in on the first start and the dungeon finder can fill. The three population services stay behind their switches, so an admin can turn any of them off; the engine's `aiplayerbot.conf` keys need a restart.

| Switch | File | Default | What it turns on |
| :--- | :--- | :---: | :--- |
| `TortoiseBots.Enable` | `tortoisebots.conf` | `1` | The module itself. With it off nothing below runs and `.tb` commands refuse. |
| `TortoiseBots.Pool.Enable` | `tortoisebots.conf` | `1` | The bot pool: it creates its own characters and logs them in and out. |
| `TortoiseBots.Pool.TargetOnline` | `tortoisebots.conf` | `20` | How many pool bots stay online; `0` keeps the schedule idle even with the pool on. |
| `TortoiseBots.Bg.Enable` | `tortoisebots.conf` | `1` | Battleground fill and bot matches. |
| `AiPlayerbot.RandomBotLftEnabled` | `aiplayerbot.conf` | `1` | Dungeon-finder fill. It fills with free bots, so it needs the pool. |

The first start creates the pool's characters: the module makes the tables, the account and the character, at `TortoiseBots.Pool.CreatePerMinute` (30) and up to `TortoiseBots.Pool.MaxCharacters` (50), then logs them in toward `TargetOnline`. The startup reset keys stay off.

```ini
# worldserver.conf.d/tortoisebots.conf
TortoiseBots.Enable = 1
TortoiseBots.Pool.Enable = 1
TortoiseBots.Pool.MaxCharacters = 50
TortoiseBots.Pool.TargetOnline = 20
TortoiseBots.World.Guilds = 1
TortoiseBots.World.Auction = 1

# aiplayerbot.conf
AiPlayerbot.AhMarketEnabled = 1
AiPlayerbot.AhMarketBuyer = 1
```

The shipped defaults already give this preset: the first start creates the characters toward `TargetOnline = 20` and `.tb pool start` (or the automatic start) keeps them online. Bots level from play; raise `TargetOnline` or use `.tb pool population high` for a busier world.

## Settings index

Every setting is documented in a settings page:

| Settings Category | Configuration File | What It Covers |
| :--- | :--- | :--- |
| [Party & quality-of-life](settings/party.md) | `aiplayerbot.conf` | Owned bot management, follow catching up, pack holds, and party loot. |
| [Mercenary hiring & recruiters](settings/hiring.md) | `aiplayerbot.conf` | Recruiters, hiring fees, level and gear tiers, single and raid hiring, and world-buff purchases. |
| [Class behaviour](settings/class-behaviour.md) | `aiplayerbot.conf` | Class-specific AI rules for hunters, paladins, rogues, warlocks, and warriors. |
| [Dungeons & raids](settings/dungeons-raids.md) | `aiplayerbot.conf` | Creature aura hazards, crowd control, bomb runout, raid reactions, and the fight monitor. |
| [Combat & reaction thresholds](settings/combat.md) | `aiplayerbot.conf` | Health and mana lines, follow distances, casting pacing, and commanded pulls. |
| [World population & immersion](settings/world-population.md) | `aiplayerbot.conf` + `tortoisebots.conf` | Pool sizing, wander limits, greetings, guilds, trading and gear upkeep. |
| [Economy & auction house](settings/economy.md) | `aiplayerbot.conf` | The bot-run Auction House market, vendor trips, mounts and gear upkeep. |
| [Guild orders](settings/guild-orders.md) | `tortoisebots.conf` | The shared bot rank and guild bank access. |
| [Group Finder & battlegrounds](settings/queues.md) | `aiplayerbot.conf` + `tortoisebots.conf` | Group Finder fill, bot-led listings and battleground queues. |
| [Performance & tick budget](settings/performance.md) | `aiplayerbot.conf` + `worldserver.conf` | Per-tick AI turn limits and self-tuning tick controllers. |
| [Diagnostic logging](settings/logging.md) | `aiplayerbot.conf` + `tortoisebots.conf` | Module log levels, telemetry streams, CSV logs, and per-bot action log rotation. |

## World buffs for bots

`aiplayerbot.conf` can give bots the aura an event or a city would give a player, without travel or gold. A line lists one or more spell ids; a bot that passes the line's gates and lacks the aura casts it on itself out of combat, wherever it stands. This is separate from the paid [recruiter purchase](settings/hiring.md); the two coexist. The engine reads the lines once, so a change needs a server restart.

```ini
# all bots: Rallying Cry of the Dragonslayer
AiPlayerbot.WorldBuff = 22888
# all level 40 bots: Spirit of Zandalar
AiPlayerbot.WorldBuff.0.0.0.40 = 24425
# Alliance rogues at level 60: Plainsrunning, Sprint and Speed
AiPlayerbot.WorldBuff.1.4.0.60 = 12566,11305,2379
# only while the Darkmoon Faire (event 4) runs: Sayge's Dark Fortune of Damage
AiPlayerbot.WorldBuff.0.0.0.0.0.4 = 23768
```

The key is `AiPlayerbot.WorldBuff` followed by up to six dot-separated fields, in this order; a field that is absent or `0` does not gate.

| Field | Values |
| :--- | :--- |
| Faction | `1` Alliance-side (friendly to the human faction template), `2` Horde-side, `0` either |
| Class | the game's class id (`1` warrior, `2` paladin, `3` hunter, `4` rogue, `5` priest, `7` shaman, `8` mage, `9` warlock, `11` druid), `0` any |
| Spec | the talent tab, `1`-`3`, `0` any |
| Minimum level | no buff below this level, `0` no floor |
| Maximum level | no buff above this level, `0` no ceiling |
| Event id | the buff needs this game event running, `0` any time |

A malformed line (a non-numeric field, more than six fields, or an empty or non-numeric spell list) is logged once at startup and ignored; the other lines still load. A spell id repeated inside one line is applied once; listed in several lines, the bot skips it as soon as it carries the aura. Removing a line stops its buffs at the next config load; a bot that already carries an aura keeps it until it expires or the `wbuff` strategy is removed.

## Decision capture

Off by default and meant for test servers: it writes every tick of a running run leader, roughly 12-40 KB a second. What it records, how the files rotate and how a live failure becomes a replay fixture: [Decision capture](decision-capture.md).

| Key | Default | Meaning |
| :--- | :--- | :--- |
| `AiPlayerbot.DecisionCapture.Enabled` | `0` | Capture the run leader's ticks. |
| `AiPlayerbot.DecisionCapture.Dir` | `decisions` | Output folder, relative to `LogsDir` unless it is an absolute path. |
| `AiPlayerbot.DecisionCapture.SegmentMiB` | `32` | A segment rotates past this many MiB (1..256). |
| `AiPlayerbot.DecisionCapture.CaptureMiB` | `512` | Per capture: segments past this many MiB go oldest first, never the open one. |
| `AiPlayerbot.DecisionCapture.TotalMiB` | `4096` | Per folder: the oldest ended captures go past this many MiB, never a running one. |
| `AiPlayerbot.DecisionCapture.RecordKiB` | `512` | A larger record becomes a stub (64..4096). |
| `AiPlayerbot.DecisionCapture.KeyframeEvery` | `60` | A full keyframe every this many records (1..600). |
| `AiPlayerbot.DecisionCapture.LastRunMinutes` | `5` | How long `.tb run decisions` reads the latest finished run's rows (0..1440; `0` = none). |

## Removed and dead keys

An old `aiplayerbot.conf` that still sets a key the Forever build does not read keeps loading, because the config reader ignores unknown keys. Nothing those keys appeared to control ever changes on this build; delete the lines. The [key census](config-keys.md) marks every such key.

Raid diagnostics stay opt-in through
[`AiPlayerbot.RaidBossDiagnostics`](settings/logging.md#aiplayerbotraidbossdiagnostics)
(default `0`); event CSV files alone do not enable boss observations.

## ForeverCore module keys (`tortoisebots.conf`)

| Key | Default | Meaning |
| :--- | :--- | :--- |
| `TortoiseBots.Enable` | `0` | Master switch. With it off the module loads and answers nothing; free bots and host services stay dormant. |
| `TortoiseBots.AutoLearnOnLevel` | `1` | Bots learn class trainer and skill-line spells for free on login and level-up. |
| `TortoiseBots.AutoTalentsOnLevel` | `1` | Bots spend free talent points on login and level-up along a spec build (`.tb spec` wins); an automatic pass never resets spent points. `.tb talents <bot>` shows and applies, and `.bot talents <bot> reset` is the explicit respec. The builds (`forever/data/waterys/talent-builds.csv`, 51 points per spec) follow the class trait trees the server validates and the level-60 picks of Forever players; `python3 forever/tools/talent_builds.py --check` checks them. |
| `TortoiseBots.AutoProfessions` | `1` | Pool bots reaching level 5 learn two primary professions that fit together, plus First Aid and Cooking, for free. A trainer such a bot passes starts only one of that pair, never a third primary or another one; a free bot may learn whatever the trainer offers. |
| `AiPlayerbot.BotProfessionSpecializations` | `2` | Pool bots whose profession skill reaches the specialization gate learn the branch spells for free and the recipes those branches gate: Engineering Goblin/Gnomish at 200, Blacksmithing Armorsmith/Weaponsmith and the weapon masters at 200, Leatherworking Dragonscale/Elemental/Tribal at 225. `0` off, `1` one branch per bot (even/odd guid, never flips), `2` every branch. The key keeps its `AiPlayerbot.` name although it lives in `tortoisebots.conf` with the other host-run keys. |
| `TortoiseBots.AutoTools` | `1` | Pool and free bots get the missing tool of a profession they know (pick, knife, hammer, rod, spanner, fishing pole) into their bags. |
| `TortoiseBots.AutoHunterPet` | `1` | Hunter bots at level 10 without a pet get their race's starter pet and the pet-control spells; an existing pet is never replaced. |
| `TortoiseBots.AutoFood` | `1` | Pool bots, free bots, hired companions and owned companion bots with a real-player master carry level-fitting food (and water for mana users), topped up when they run low, and dungeon-run party members when the run rests them. |
| `TortoiseBots.World.Professions` | `1` | Every bot's automatic gathering: a herb or ore node it passes (for a bot under a player, one near that player) goes onto its loot list and is harvested with its own gathering skill and tool. A node beyond the gathering distance is left alone, as is one with a hostile pack on it, and a bot without the skill or the tool never picks it up. Off, no bot gathers on its own; an ordered gather still works. |
| `TortoiseBots.World.Auction` | `1` | Lets bots use the Auction House: posting, buying and the bot-run market. Off, the market sweep and the buyer do nothing. |
| `TortoiseBots.World.PoolShareMobs` | `0` | Pool bots leave real players' camps and quest mobs alone while the player is actually working them (the mob tagged, fighting there for a few seconds, or holding the quest): no new fight within `NearYd` of such a player, no quest mob he needs within `FarYd`, no grind spot he works, and a cap on bots at one quest spot. Never for owned bots, hires or a bot grouped with a player, and never in a dungeon, raid, battleground or arena. A mob already fighting the bot is still answered. See [World population](settings/world-population.md#pool-bots-and-the-real-players-camps). |
| `TortoiseBots.World.PoolShareMobs.NearYd` | `30` | The ring a working real player stands in, in yards (5-100): inside it a pool bot opens no new fight and leaves a grind spot it holds (once per cooldown, and only with another free spawn point). |
| `TortoiseBots.World.PoolShareMobs.FarYd` | `60` | The wider ring in yards (never tighter than `NearYd`, at most 150): inside it a pool bot leaves a mob the player's open quests still need, and picks no grind spot he works. |
| `TortoiseBots.World.PoolShareMobs.QuestSpotCap` | `3` | Workers one quest objective site feeds (1-10): real players first, then companions, then pool bots, each by character id. A pool bot past the cap gives the objective up. |
| `TortoiseBots.World.PoolShareMobs.GiveUpSeconds` | `600` | How long (60-3600 seconds) a pool bot that lost a quest spot to the cap leaves that objective alone. |
| `TortoiseBots.RaidConsumables` | `0` | Raid consumables for bots: `0` off, `1` items, `2` free; any other value is a configuration error, logged at startup, and the feature stays off. The table is `forever/data/raid/consumables.csv` (twenty rows: a flask for every role, five elixirs, three food buffs, four weapon stones and oils); at startup every row is checked against the item and spell stores, and a row that does not resolve is dropped with a log line. `1` allows only an item already in the bot's bags, `2` a free triggered cast of a checked row's spell for the bot's own role and category, so nothing is bought, mailed or created. Raid maps only (5-man instances with `.Dungeons`), never a battleground, out of combat, at or above the row's level; the food category is also due in the open world for a bot below the server's maximum level when `TortoiseBots.RaidConsumables.LevellingFood` is on (the key is read only while `TortoiseBots.RaidConsumables` is `1` or `2`, so at its shipped default `0` the whole feature stays off); a held flask covers both elixir slots and a held elixir keeps the flask away, so only a category that is actually missing is applied. A weapon stone or oil goes only on the weapon family its row names (sharpen stones on bladed weapons, oils on any) and is used on the equipped main-hand weapon, refused when that weapon does not fit; a use the game refuses waits 30 seconds before it is tried again. A temporary enchantment counts as the slot being kept only when it is one of the table's own (a rogue poison or a shaman imbue does not). The table's not-covered section names every role/category slot it has no item for (a tank's battle elixir, food and weapon; a caster's guardian elixir; a hunter's weapon; a healer's battle elixir and food); the generator refuses a role whose elixir slot is neither a flask row nor both elixir rows nor a declared leg, and a role with neither a row nor such a line. `.tb state` always names the buffs a bot holds (`cons`); the due list (`consmiss`) and the uncovered slots (`consnotcovered`) are printed only at `1` or `2`. With `1` or `2` the bot brain keeps the buffs up itself, only in a real player's group (a raid of bots alone is not touched; the open-world levelling food needs no group), never mid-cast, and at most one consumable per three seconds per bot, so nothing is drunk over a held flask or elixir. Off by default: nothing changes until an operator sets the key. |
| `TortoiseBots.RaidConsumables.Dungeons` | `0` | Also in 5-man instances (never a battleground). |
| `TortoiseBots.RaidConsumables.LevellingFood` | `1` | The food category is also due in the open world for a bot below the server's maximum level (alive, out of combat, never on a raid, dungeon, battleground or arena map), so a levelling bot eats Forever's Well Fed food, whose XP boost the food carries. It acts only while `TortoiseBots.RaidConsumables` is `1` or `2`: the feature is off at the shipped default `0`, so LevellingFood alone turns nothing on. The existing food rows (min level 35 and 45) serve this path; because the table's food rows exist only for the melee, ranged and caster roles, a tank or healer bot eats the best food row it meets the level of, since the Well Fed aura is what this path is for. The open-world food needs no real player in the group. It is due while the server's own condition for Forever's Well Fed XP boost holds and that boost is not already on the bot; a plain Well Fed stamina buff the bot already carries does not block it, since eating another food replaces that buff and the boost comes with the new meal; a food whose own buff is already on the bot is skipped for the same reason. When the XP boost has not come 30 seconds after a meal (a core without the boost's script), the levelling food waits 10 minutes and the server log says so once per bot. |
| `TortoiseBots.RitualFill.Enable` | `0` | The fill of a multi-user object a real player uses: the player's own bots in the group, within range, walk to it, use it and stand still until it is done. `0` records no use and picks no bot for the fill (`Range` is not read). Off by default. The fill and the chat words are independent: the words (`TortoiseBots.ObjectUse.Commands`) and the holds they start work with the fill off, and switching the fill off releases only the holds the fill made. |
| `TortoiseBots.RitualFill.Range` | `30` | How far from the object a bot may be picked, in yards (1-100). |
| `TortoiseBots.RitualFill.HoldSeconds` | `120` | The longest any hold lasts, the fill's and the chat words' alike, in seconds (1-600). Read for a word's hold even with the fill off. |
| `TortoiseBots.ObjectUse.Commands` | `0` | The chat words `use <object>`, `ritual <name>` and `soulstone [name]` to a bot (whisper or party/raid addressed to it), from its master or its commander only. Off by default; `1` answers them, `0` leaves them to the bot's own command list. Works with `TortoiseBots.RitualFill.Enable = 0`: `use` and `ritual` then hold the bots the word names or picks. All three answer `in-run` while a dungeon run drives the bot, and the owner's `follow`/`stay`/`attack` frees a held bot under either setting. |
| `TortoiseBots.RaidConsumables.FreeForOwned` | `0` | Free mode also applies to a player's own bots. Off (default), a player's bot in free mode counts as items mode, so a server that leaves free mode on for everyone still makes the owner's bags pay; pool bots and server-run free bots follow the key as set. |
| `TortoiseBots.World.IsolatedMapPortalExit` | `1` | A free bot that has outgrown its zone, or found nothing to do, on a map with no walk, taxi or portal link off it walks to a teleport portal standing on that map and uses it, the way a player does. It prefers a landing that is not a town hostile to its team, then a capital. The real exit is a quest-gated teleport the bots do not do yet, so when the object refuses the bot it is moved to the portal's own destination. A guild order's mail leg that holds deliverable mail on such a map with no mailbox on it also takes this exit: the order holds the ordinary leave rule, but its own travel has no route to a mailbox there. Never an owned, hired or grouped bot, and never in a dungeon, raid or battleground. |
| `TortoiseBots.World.Downtime` | `0` | `.bot downtime`: an owned alt that follows its player walks to its class trainer (learning every rank it can pay for), sells its grey junk at a vendor, repairs its gear and comes back. Only the owner's own alt may go, and only where the two of them stand together, never a pool bot, a hire or an alt playing on its own; any accepted order, the bot's death, a battleground, the owner leaving its map or entering a dungeon ends the window, and a give-up puts the bot back where it started or with its owner. An owner still loading into a dungeon is waited for, the hand-back counts only once the bot has landed, and a dungeon that refuses it on arrival sends the bot home and tells the owner. A teleport that combat or a running teleport blocks is retried for up to five minutes, and a hand-back that still cannot land tells the owner and leaves the bot where it stopped. Off by default. |
| `TortoiseBots.World.Downtime.MaxDistance` | `300` | How far the bot looks for a class trainer, vendor or repair NPC, in yards (50-1000). |
| `TortoiseBots.World.Downtime.MaxMinutes` | `15` | How long one errand may run before the bot gives up and comes back, in minutes (1-60). |
| `TortoiseBots.World.Fishing` | `1` | Free bots fish an occasional session at a fishing hole or nearby open water: one session per hour, at most 5 casts or 5 minutes. An unskilled bot is taught the secondary skill and given a plain pole; the catch goes into its own bags. |
| `TortoiseBots.World.GuildOrderBotRank` | `1` | Bots in a guild with a real player share one rank for guild bank access; open the bank tabs to that rank. |
| `TortoiseBots.Pool.Reset` | `off` | Rebuild the pool on world startup (`off`, `once:<token>` or `always`). Startup only; `.reload config` never starts it. Deletes only `ready` pool rows, keeps other characters on pool accounts, and refuses on a pool-led guild with an outsider, an owned auction listing or a player session. See [Managing & Resetting the Bot Pool](bot-pool.md). |
| `TortoiseBots.Pool.GearOnCreate` | `1` | A fresh pool bot's one-time spawn kit, on its first login at level 5 or above: level- and spec-fitting classic and Forever items, a rolled white/green/blue quality mix per level band, never above its own level's item-level cap. A bot that spawns below level 5 keeps the starter outfit for good, and no bot is seeded twice. Off = every bot keeps the core's starter outfit. |
| `TortoiseBots.Pool.ScatterMinLevel` | `10` | Minimum level of a fresh pool bot moved once on its first login to a level-fitting zone (never a capital, custom start island, enemy home or guarded hostile town); lower levels keep their racial start position, custom island starts included. Also gates the later misplaced-zone repair (a bot in a zone ten or more levels below its own, or on an island start). Clamped to 1-60; `AiPlayerbot.EnableRandomTeleports = 0` turns both moves off. Read on use, so `.reload config` applies it. |
| `TortoiseBots.Pool.CensusComposition` | `1` | New pool characters take their class, race and gender from the live server's shares; `0` keeps the balanced vanilla sequence. The faction still alternates. See [World population](settings/world-population.md). |
| `TortoiseBots.Pool.ClientPairs` | `0` | Kept for older configurations: the pool now always takes only race/class pairs the Forever client offers (`forever/data/forever-race-class-pairs.csv`), so the key has no remaining effect beyond the same filter. |
| `TortoiseBots.Pool.CensusSpec` | `1` | A pool bot's spec tree is rolled with the live server's spec shares of its class; `0` keeps the pool's own roll. |
| `TortoiseBots.Names.Surnames` | `1` | Assigns a race-flavoured surname (`Name Surname`) to pool bots and lineage alts at creation, and backfills existing pool characters without one at startup. Only registered pool characters are touched, never real players or owned alts. Writes nothing when `0` or when `Classic.CharacterSurnames = 0`. |
| `AiPlayerbot.WorldDayRhythm` | `0` | The pool's population follows the server-local clock: `TargetOnline` is the day's peak, `WorldDayRhythm.Curve` (24 hourly percentages) a ceiling under it, and the effective target ramps at `WorldDayRhythm.RampPerMinute` bots a minute. A departing bot walks into an inn or out of sight before logging out, and a returning bot waits while a real player stands at its old spot. Off = today's schedule exactly. See [The scheduler](bot-pool.md#day-rhythm). |
| `AiPlayerbot.WorldDayRhythm.Curve` / `.MinOnline` / `.RampPerMinute` / `.WalkSeconds` / `.MaxWalking` / `.WatchYards` / `.InnYards` | `"55,45,35,30,30,30,35,45,55,60,65,70,75,75,75,80,85,90,95,100,100,100,90,70"` / `5` / `3` / `90` / `10` / `100` / `200` | The rhythm's knobs: the hourly percentages, the floor, the target ramp, the walk timeout, how many walks at once, the watcher distance and the inn search distance. Each clamps to its documented range; a curve that is not 24 values in 0..100 keeps the default and logs one line. See [World population](settings/world-population.md#day-rhythm). |
| `TortoiseBots.World.Pickpocket` | `1` | Free and pool rogue bots that know Stealth and Pick Pocket pick the pockets of a nearby humanoid that still has pickpocket loot, then take the coins and items. A creature is not retried before its own refill timer; bots without the two spells are skipped. |
| `TortoiseBots.World.Lockboxes` | `1` | Free and pool rogue bots with enough Lockpicking open the lockboxes in their own bags and take the loot. A rogue bot also picks a locked box a player parks in an open trade window's Do Not Trade slot; accepting the trade finishes the pick and the box stays with the player, unlocked. A bot about to pick keeps a set of Thieves' Tools in its bags (the classic requirement of Pick Lock) and fetches one when it has none; a window that still cannot be picked stops holding the bot's accept instead of leaving the trade open. |
| `TortoiseBots.World.LockboxMail` | `1` | A bot holding a lockbox it cannot open mails it to the best rogue bot in its own guild (online or offline), which opens it and mails the contents, coins minus the return postage, back to the sender. Only bots are served; a real player's mail is never taken. |
| `TortoiseBots.World.Disenchant` | `1` | Free bots with Enchanting break down disenchantable armor and weapons they carry (uncommon and above; rare and better only when no real player shares their guild) and keep the materials. |
| `TortoiseBots.World.EnchantGear` | `1` | Free bots with Enchanting apply the best permanent enchant they know and can pay for to their worn gear, when it scores higher than the enchant already there. At level 60 they leave alone the slots the level-60 per-spec table covers (the common Forever player choice, or no enchant where players leave the slot empty). |
| `TortoiseBots.Player.MaxBots` | `4` | How many of a player's own characters (on the player's Battle.net account, one session each) `.bot add` may log in at once, `0` to `39` (39 = the player and 39 of their bots, a full 40-player raid); a higher value is clamped to `39` with one log line at startup. With a value above `4` and `TortoiseBots.Raid.Enable = 1`, the sixth member turns the party into a raid and it fills up to 40, except while a member of the party is inside a five-player instance (a raid group gets no credit for its quests); with raids off the party stays at five. Read at world startup. |
| `TortoiseBots.AltBots.LevelZone` | `1` | An alt that starts playing on its own outside its level band (a zone whose average level is within 5 of its level, never a capital) is moved once to a graveyard of a zone that fits, so it starts questing there. Never below level 10, never in an instance, never while a player shares its group or while it fights; a hostile faction's home zone and a guarded hostile town (`AiPlayerbot.AvoidHostileTowns`) are skipped. The spots are `forever/data/zones/alt-level-spots.csv`, one graveyard per row (several rows per zone), each checked at startup against the core's own stores: a row is kept only when the server's loaded terrain data places its point in the zone the row names, and a destination is rated by the server's own zone level, so a changed world database moves alts by its values. `.reload config` applies it. |
| `TortoiseBots.Player.Revive` | `1` | Players may use `.bot revive <bot\|all> [here]` to raise a dead bot of theirs (or a hire they made) with full health and mana at once, or bring it to them with `here`. `0` leaves revive to GameMasters, and a player is told `revive-off`. `.tb revive` and the whisper `revive` are unchanged. Read at world startup. |
| `TortoiseBots.Player.ReviveTestMode` | `0` | Test servers only: lifts, for a non-GameMaster caller, the revive rules "the caller is alive" and "out of combat on both sides" and the per-bot wait, so a raid test raises bots at once mid-fight. Ownership, the running-dungeon-run refusal, a hardcore realm and a battleground still apply. Read at world startup. |
| `TortoiseBots.Player.AddonHint` | `0` | Tell a real player whose client sent no add-on message in that session where to get TortoiseBotsForeverManager, once per character. Off by default; a server turns it on with `1`. GameMasters and higher security levels never get the line. The flag is a row in the characters table `tortoise_bots_player_flag`; `.tb addonhint reset <character>` clears it. Read at world startup. |
| `TortoiseBots.Player.AddonHintDelay` | `45` | Seconds between entering the world and that line; a value outside `10`..`300` is clamped. Read at world startup. |
| `TortoiseBots.Player.AddonHintUrl` | `https://gitlab.com/tortoisebots/TortoiseBotsForeverManager/-/releases` | The download page the line names. Empty drops the `Get it at ...` part and keeps the rest of the sentence. Read at world startup. |
| `TortoiseBots.BotTexts.Enable` | `0` | Load the engine's own reply lines from the world table `ai_playerbot_texts` (the 52 English rows shipped in `forever/sql/world/2026_11_27_00_tortoisebots_bot_texts.sql`): quest answers, equip, loot and use replies, stay/grunt lines and the travel waits. A name with several rows answers one at random. `0` reads no table: every lookup answers empty, so those reply lines are not sent; a placeholder lookup still answers the engine's own literal English lines, but never an internal key such as `use_command_item_error`. Read when the bot engine loads its configuration; a restart applies a change. |
| `TortoiseBots.Texts.Localize` | `0` | Send module whispers (`tbtext::Whisper` and the add-on hint) in the receiver's client language (`WorldSession::GetSessionDbLocaleIndex`) when `forever/src/host/TbTextCatalog.h` has a translation (`esMX` → `esES`, `zhTW` → `zhCN`, else `enUS`). `0` = English everywhere; players can also toggle `.bot language en\|auto`. Engine reply lines (`TortoiseBots.BotTexts.Enable`) stay English. |
| `TortoiseBots.RaidChat.Enable` | `0` | Bots call out six group-useful mechanics in party or raid chat: a bomb debuff on the bot, the bot charmed by a creature, crowd control the bot applied, that crowd control breaking early, a dungeon or world boss killed, and a wipe in an instance. Only a group with a real player in the world hears anything (never a bots-only group, never a battleground or arena). Off by default: with it at `0` the hooks do nothing and no packet is sent. Players may opt out with `.bot raidchat off`. See [Party settings](settings/party.md#raid-and-party-chat-calls). |
| `TortoiseBots.RaidChat.Bombs` | `1` | Trigger switch: a bomb debuff (Living Bomb, Burning Adrenaline, Mutating Injection, Emerald Rot, Detonate Mana) appears on the bot. Bomb ids missing from this core's spell store are skipped at load. |
| `TortoiseBots.RaidChat.Charm` | `1` | Trigger switch: a creature charms the bot. |
| `TortoiseBots.RaidChat.CrowdControl` | `1` | Trigger switch: the bot applied a polymorph, banish, shackle undead, sap or sleep, and whether that crowd control broke early. |
| `TortoiseBots.RaidChat.Boss` | `1` | Trigger switch: a dungeon or world boss died, and a wipe inside an instance. |
| `TortoiseBots.RaidChat.BotCooldownSeconds` | `8` | How long one bot waits between two lines of any kind, in seconds (2-120, clamped). |
| `TortoiseBots.RaidChat.GroupGapSeconds` | `3` | The shortest gap between two lines in one group, in seconds (1-30, clamped); bomb and charmed calls skip it. |
| `TortoiseBots.RaidChat.GroupPerMinute` | `6` | The most lines one group hears in any 60 seconds (1-30, clamped). |
| `TortoiseBots.Chat.Say` | `0` | Bots call out a combat condition in `/say` to the players around them: critically low health, low health, low mana, three or more attackers on them, and a hunter's carried ammo under 100 rounds. The `say it` chat command uses the same switch (at most one line per bot every 10 s, outside the 30 s window; a dead bot stays silent). One line per bot per 30 s, one of three English lines per row; the line is a normal `/say`, so it reaches the players around the bot. Off by default: with it at `0` a bot gets neither the rows nor the lines, and an order that adds the rows by hand still says nothing. See [Social interaction](../world/social.md#battle-calls). |
| `TortoiseBots.Chat.Suggest` | `0` | Free pool bots that are not grouped and not inside an instance say a suggestion in `/say` when a real player is within say range: a level-appropriate dungeon, an unfinished quest, a general offer of help, or a trade-goods stack with a price. One line per bot per 5 minutes across both suggestion rows. Off by default: with it at `0` a bot gets neither row and an order that adds them by hand still says nothing. Read at load and on `.reload config`. See [Social interaction](../world/social.md#idle-suggestions). |
| `TortoiseBots.Chat.Rpg` | `0` | A free bot standing at its rpg target says one short role-play line in `/say` when a real player is within say range, at most once per 5 minutes. The Turtle build held a language-model conversation; this build uses checked-in English lines and makes no network call. Off by default: with it at `0` the row and the lines refuse. Read at load and on `.reload config`. See [Social interaction](../world/social.md#role-play-chatter). |
| `TortoiseBots.RaidResistGear.Enable` | `0` | The resistance-gear swap for a bot grouped with a real player on a raid map: the bag pieces carrying the nearest listed boss's damage school go on in place, stay on through the fight, and the bot's own pieces come back when a release is asked for. Each hold is stored in the characters table `tortoise_bots_resist_hold` (the state and the boss entry included), so a crash or a restart puts the bot's pieces back; the swap is refused when that row cannot be written, and it waits while the bot casts or channels. Off: nothing swaps. Turning it off while a set is held releases the set (a bot that cannot take its pieces back yet keeps them on and the world tick finishes the release). See [Resist gear](../play/resist-gear.md). |
| `TortoiseBots.RaidResistGear.Range` | `60` | Arming distance in yards (5-200) for the automatic boss-range step of the swap: the nearest listed boss inside this distance, alive, arms that boss's set before the pull. The release distance is 20 yd wider, so a bot at the arming edge keeps the set; another school's boss inside this distance releases a held set the bot is wearing for a fight that is over. Read at load. |
| `TortoiseBots.RaidResistGear.ReleaseSeconds` | `15` | Release delay in seconds (0-600) for the automatic boss-range step: how long the reason has to be gone before the set comes off, counted from the first moment it is seen gone (the rows only run out of combat, so a kill's delay starts when the fight ends); `0` releases as soon as that reason is gone, never while it is still there. A bot that dies keeps the set through the ghost and the run back while a boss of its school is alive, or while its boss's grid is unloaded (the core drops it when the raid waits outside). Read at load. |

| `TortoiseBots.Run.RestLines` | `"80 50 35 90 80 60"` | The run's rest gate lines as six percentages (start health, start healer mana, start other mana, end health, end healer mana, end other mana; each 1-100, an end at least its start): the gate starts under a start line after a fight or before a boss, a hold or a big pull, and ends at the end lines or the rest cap. A line that is not exactly six numbers keeps the default; an out-of-range value (a negative one too) is clamped and named in one log line. Read at load and on `.reload config`, and a running run uses the new value on its next tick. See [Dungeon run leader](../play/dungeon-run-leader.md#tuning-a-run-live). |
| `TortoiseBots.Run.LightRestLines` | `"60 35 25 75 60 45"` | The rest gate's light lines, same six-value form: used before a small pull, and the lines a rest lets go at. Each line is the lower of the two sets, so these never raise a rest above `RestLines`. Read at load and on `.reload config`; a running run uses the new value on its next tick. |
| `TortoiseBots.Run.WalkFloorHealthPct` | `50` | A member under this health never starts a walk step; the run rests it first, once a step, on the ordinary end lines. 1-100, clamped. Read at load and on `.reload config`; a running run uses the new value on its next tick. |
| `TortoiseBots.Run.RestCapSec` | `60` | The longest one rest holds the party, in seconds (10-600, clamped), the rest row's own cap included; the cap ends a rest, it never pauses the run by itself. Read at load and on `.reload config`; a running run uses the new value on its next tick. |
| `TortoiseBots.Run.PatrolWaitSec` | `60` | How long a pull step waits for a hostile patrol of its entries that stands outside its radius, in seconds (5-600, clamped); a shorter authored `timeout_s` on the row, and `PatrolWaitCapSec` (a lower ceiling ends a wait already running on the next tick), still cap it. Read at load and on `.reload config`; a running run uses the new value on its next tick. |
| `TortoiseBots.Run.PatrolLapSec` | `90` | One full loop a patrol needs, in seconds (10-600, clamped), used when the glue could not read the loop from the waypoint path: a stand pull then waits one loop (two when it may pause) for the patrol. Read at load and on `.reload config`; a running run uses the new value on its next tick. |
| `TortoiseBots.Run.PatrolWaitCapSec` | `1800` | The hard ceiling of a patrol wait, in seconds (60-3600, clamped): no lap wait, stand pull or patroller hold goes past it, and at it every wait there is expired. Read at load and on `.reload config`, a lower value ends a wait already running on the next tick. |
| `TortoiseBots.Run.PullStallSec` | `180` | Out-of-combat seconds (30-1800, clamped) after one fight-end cycle with the pull counter frozen before the pull round is declared stalled; two cycles past the fruitless count stall it at once. Read at load and on `.reload config`; a running run uses the new value on its next tick. |
| `TortoiseBots.Run.IdleStallSec` | `90` | Seconds (30-1800, clamped) after a fight-end cycle nobody fought before the step is declared stalled, with the two other such cycles. Read at load and on `.reload config`; a running run uses the new value on its next tick. |
| `TortoiseBots.Run.WalkMovingCapSec` | `120` | How long (30-1800 seconds, clamped) a walk may go on making progress that is not toward its point (a spiral ramp) before the walk is stalled. Read at load and on `.reload config`; a running run uses the new value on its next tick. |
| `TortoiseBots.Run.DeepUnitYd` | `5.0` | How far under the liquid surface (1-20 yd, clamped), and under the lead bot, a unit must stand to count as too deep to fight: the run never dives, so such a unit is out of the party's reach unless it hurts a party bot or pet from where it stands. Read at load and on `.reload config`; a running run uses the new value on its next tick. |
| `TortoiseBots.Run.WadeDepthYd` | `2.03128` | The deepest water (0.5-5 yd, clamped) a run-issued move may wade; deeper water would make the bot swim and refuses the move. Lava, slime and dark water are refused at any depth. Read at load and on `.reload config`; a running run uses the new value on its next tick. |
| `TortoiseBots.Run.StandHoldRecallSec` | `0` | On a stand-pull row's engaged fight, a member other than the tank that has had attackers for 3 s while off the stand is walked back to the stand and the tank keeps holding, deferred for up to this many seconds (0-20, clamped) from the member's first recall walk; `0` keeps the old release. Scholomance step 10 (the mage at the shaft 15.9 yd from the stand): without it the tank left the stand and the run wiped. Read at load and on `.reload config`; a running run uses the new value on its next tick. |
| `TortoiseBots.Run.StealthPassedDeadClear` | `0` | A pull or boss row the run walked past while its pack was stealthed stays a live unpulled pack (the held lead's target bounds refuse its camp) until the pack dies in a later fight. On, the row leaves that set once the glue proves the pack dead: a unit of the row's entries in its camp read dead, with no live unit of its entries in the fight, a complete combat read while the party fights, and no other pull or boss row listing that unit's entry at that place. Off, the row stays counted as unpulled. Read at load and on `.reload config`; a running run uses the new value on its next tick. |
| `TortoiseBots.Run.QuestSteps` | `1` | The run leader performs a plan's `quest` rows: it holds the party passive for the row (no auto-attack, no AoE, no pull), has the bot that can still take or hand in the quest buy the row's item from its vendor first (waiting for a restock when the vendor is sold out), then accepts and turns the quest in `param` times and waits for the row's object to read its wanted state. `0` makes a `quest` row pause with "quest steps off". |
| `TortoiseBots.Run.EnterServerAreaTriggers` | `0` | `.tb enter <bot\|party> map <id>` for an instance entered through a server-side area trigger: an `areatrigger` spawn whose action teleports to a `world_safe_locs` row on the instance map (Ruins of Lordaeron, Hall of Thanes). On, a bot is walked into that spawn's real shape (box, polygon, cylinder, disk or sphere, with the spawn's rotation, tested the way the core's own trigger tests it) on the spawn's map and in its phase, where the trigger's own conditions and flags would act on it, and the CORE's trigger teleports it (the host never teleports an entrance itself); the leader is checked first and its party follows into the same instance, a member waiting at a point checked to be outside the shape until the core selects its leader's instance for it, refused when the core would select another copy, and sent back to that outside point if it lands there anyway. The same follower rules apply to a client area trigger's entry. The reply says `via=server-at`; off, the map keeps the old `no-trigger` answer. Read on use, so `.reload config` applies it. |
| `TortoiseBots.Run.RestCapExtend` | `1` | A plan `rest` row with flag `1048576` that reaches its cap (`RestCapSec`, 60 s by default) with the party still under the ordinary rest lines does not pause while the party is out of combat, no living hostile holds a member within its own aggro reach, and every reading the party is short of is higher than one rest window (10 s) ago: the party is still drinking or regenerating, so the rest waits on, to a hard cap of 3 x the rest cap (180 s at the default). A stalled party (no rise, e.g. drinking blocked) or a hostile near pauses at the rest cap as before. `0` restores the cap and pause everywhere. Read every tick, so `.reload config` applies it. |
