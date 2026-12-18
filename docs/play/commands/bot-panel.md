---
id: play-commands-bot-panel
title: Bot Panel and Inspection
category: play
summary: Chat and addon commands that inspect a bot, show its bags and professions, and set behaviours, totems, blessings and choices.
tags: [commands, inspection, bot-panel, gear]
relates_to:
  - play-commands
  - play-commands-addon
  - play-commands-roster-and-hiring
---

# Bot Panel and Inspection

On ForeverCore, the bot panel is split between chat commands (`.bot ...`) and addon requests the TortoiseBotsForeverManager GUI sends over the addon channel. Chat replies are plain system lines; addon requests get `TBM:` lines plus an ACK or ERR.

## Summary

| Surface | What it covers |
| :--- | :--- |
| `.bot who` / `.bot stats` | Who you can order, and one line of state per bot. |
| `.bot armory` | Gear readiness of the bots you may order: spec and role, hit and defense goals, stats and equipped slots. |
| `.bot version` / `.bot features` / `.bot offers` / `.bot help` | Module metadata, the server's switches, the quest-group offer opt-out, and the command list. |
| Addon `inv`, `professions`, `item`, `trade` | Bags, equipped gear, recipes, equip/unequip and trading. |
| `.bot behavior`, `.bot totem`, `.bot blessing`, `.bot choice`, `.bot service` | Per-bot settings and the mage/lock service query. |
| Addon `lootlog` | The last day of loot and roll rows. |
| `.tb why`, `.tb trace` | GameMaster diagnosis: one bot's AI decisions, or a run recorder. |

## Inspection

### `.bot who` / `.bot roster` / `.bot list`

```text
.bot who [all]
```

Prints the count and one line per online bot you may order: name, level, class, map id, movement (`follow`, `stay`, `free`) and brain (`engine`, or `spike` for a bot without an AI). `roster` and `list` are aliases. A GameMaster's `all` lists every bot in the world.

### `.bot stats`

```text
.bot stats
.bot stats <bot>
```

Without a name: one fleet line with the online bots you can see, how many you own, and how many run an engine. With a name: the bot's level, class, health and mana percent, money, zone, alive/dead and movement.

### `.bot status`

```text
.bot status <bot>
```

One line about one bot: its lifecycle stage (`in world`, `teleporting` or `not in world`), whether an AI is attached (`ai 1` or `ai 0`), its movement word, the raid mark it focuses (`focus skull`, `focus moon`, or `none`) and its master (`you`, `another player` or `none`). The order tier applies: a bot's master, its commander and the leader of its party may read it too. The focus value is the one `.bot focus` writes, so this is the way to check what a bot attacks first.

### `.bot lease`

```text
.bot lease [status]
```

The activity lease each online bot holds, from the host's own table: `Idle`, `Dungeon` (a commanded bot in an instance, or a live run's member) or `PlayerMaster` (a commanded bot with no instance entrance to release into). The first line counts them for the world (`Idle 12, Dungeon 4, PlayerMaster 1 (online 17)`), then one line per non-idle bot you may see (`TortoiseBots: lease Tank: Dungeon`). Any player may ask; the counts are world population, and the rows name only bots you may order.

### `.bot armory`

```text
.bot armory
.bot armory <botName>
```

The gear readiness of the bots you may order: the claimed guild bots you control, your own alts in your guild and your party bots, online or offline. An offline bot keeps its cached name, class and level and sends no equipment strip; the live numbers (role, spec, hit and defense goals, stats) are only for a bot in the world. It is the same snapshot the addon's Armory tab requests. With a name it answers for that bot only; a name outside the set is refused `no-bot`. The answer is `TBM:` protocol lines plus one closing chat line (`TortoiseBots: armory: ok 3 bot(s)`):

- `TBM:ARMORY_BEGIN|<n>` and `TBM:ARMORY_END|<n>` delimit one snapshot; both carry the row count.
- `TBM:ARMORY|<name>|<classId>|<level>|<online>|<inGroup>|<role>|<spec>|<avgIlvl>|<meleeHit>|<rangedHit>|<spellHit>|<defense>|<fire>+<nature>+<frost>+<shadow>+<arcane>|<hitCap>|<defCap>|<stats>` describes one bot:
  - `<role>` is `tank`, `healer`, `melee`, `ranged` or `caster`, read from the same spec read the gear code uses (spent talents, with a forced `.bot role` winning where it names a single tree). `<spec>` is the talent tree name (`Protection`, `Holy`, `Fury`, ...), or `-`.
  - The three hit values are the bonuses the core adds in its own miss roll (gear, talents and auras), in percent. `<defense>` is the defense skill value including bonuses. The five resists are total resistance per school.
  - `<hitCap>` is the hit bonus this bot's role needs against an opponent three levels above it (a level-63 boss at 60), from ForeverCore's own miss rules. Melee, tank and ranged use the core's melee roll: 5% base, plus 0.1% per weapon-skill point below the opponent's defense (0.2% when more than 10 below, the boss case), plus the 1% of hit the core throws away against a boss - so 300 weapon skill needs 9.0%. Casters use the core's spell roll: 94% hit against a creature 3 levels up, 11% less per further level, floored at 22%. The core never lets more than 99% hit land, so the last 1% of miss cannot be removed and the level-60 goal is 16.0%. Healers have no goal and read 0.
  - `<defCap>` is the defense a tank needs so an opponent three levels up cannot crit it: 440 at level 60 (`315` for the boss plus `5 / 0.04`), else 0.
  - `<stats>` is `ap=<n>,crit=<pct>,armor=<n>,sta=<n>,sp=<n>,heal=<n>,scrit=<pct>,mp5=<n>,int=<n>`; the addon picks the block by role.
- `TBM:ARMORY_EQ|<name>|<part>/<parts>|<slot>:<itemId>:<enchantId>:<miss>:<quality>,...` follows every online bot with slots `0`-`18` except shirt (`3`) and tabard (`18`), in slot order; an offline bot has no such line:
  - A strip longer than one addon message is split into numbered parts (part 1-based); the addon joins them and knows the strip is complete at `part == parts`.
  - `<miss>` is `0` (fine), `1` (item present but no permanent enchant on a slot that takes one) or `2` (empty slot that should hold something). Neck, ring and trinket slots never report `1`; the ranged slot reports `1` for hunters only (scopes), and a two-hander in the main hand reports the off hand as `0:0:0:0`.
  - `<quality>` is the item quality (0 poor to 5 legendary, 0 for an empty slot), so the addon can colour items the client has not cached yet.
  - Enchantable slots come from the server's permanent-enchant catalogue (the one the gear code enchants from); the off hand counts only for a shield or one-hand weapon, and neck, ring and trinket slots never ask for an enchant.

### `.bot version`

```text
.bot version
```

Aliases: `.bot v`, `.bot about`, `.bot credits`. Prints the build line, the `TBM:VERSION` line the addon handshakes, and the author credit.

### `.bot features`

```text
.bot features
```

Prints one `TortoiseBots: feature <key>=<value> (<label>)` line per server switch the addon's Info window reads: engine by default, pool, battlegrounds, tactical orders, player commands, the add-on hint, quest group offers, bots per player, ritual fill (and its range and hold) and object use, follow distance, master grace, auto-learn, auto-talents, auto-professions, auto-tools, hunter pet, auto food, class quest spells, the free-bot world switches (gathering, fishing, disenchanting, gear enchanting, auction house), group quests, capital errands, guild mail, guild invites by whisper, lockbox by guild mail, rogue pickpocket and lockboxes, and the rest thresholds.

The addon's `features` request adds `features all <text>`, a search of the `TortoiseBots.*` and `AiPlayerbot.*` keys with values masked for secrets.

### `.bot offers`

```text
.bot offers on|off|status
```

The pool bots' quest-group offers (`TortoiseBots.World.QuestGroupOffer`). `off` stops every bot from offering you a group for your quest mob, for your whole Battle.net account, until the server restarts; `on` restores them. `status`, or the bare word, prints your setting and the server switch. The setting lives in RAM: a logout keeps it, a server restart clears it. The command answers even when `TortoiseBots.Player.Commands = 0`. Declining or ignoring one invite already silences the offers for that login session.

### `.bot raidchat`

```text
.bot raidchat off|on|status
```

The bots' mechanic calls in party and raid chat (`TortoiseBots.RaidChat.Enable`). `off` stops the bots' bomb, charm, crowd-control, boss and wipe lines from reaching you in any group, for your whole Battle.net account, until the server restarts; `on` restores them. `status`, or the bare word, prints your setting and the server switch. The other players in your group keep hearing the calls unless they opted out too, and a group where every real player opted out hears nothing. The setting lives in RAM: a logout keeps it, a server restart clears it. The command answers even when `TortoiseBots.Player.Commands = 0`.

### `.bot help`

```text
.bot help
```

Prints the usage rows for the commands you may use: version, features, offers, who, follow, stay, attack, flee, stats, summon, add, logout, maintenance, totem, behavior, blessing, choice, service and the dungeon-finder fill.

### `.tb state` (GameMaster)

```text
.tb state <bot|party [leader]>
```

The detailed state record: role, class, level, health, power, target, movement and hold, stuck reason, engine, position, map and instance, last order, strategies, rest flags, life state, corpse, free flag, kills/deaths/XP, gear and more. It is the inspection view for a GameMaster; players get `.bot stats <bot>`.

## Bags, Gear and Recipes (Addon)

These requests come from the addon; the replies are `TBM:` lines.

```text
inv <bot>
item <bot> trade
item <bot> equip|unequip|give <bag> <slot> [mainhand|offhand|finger1|finger2|trinket1|trinket2]
professions <bot>
trade [<bot>]
```

- `inv` emits `TBM:INV_BEGIN|<bot>|<copper>`, one `TBM:INV_EQ` per equipped slot (with the bag size for worn bags), one `TBM:INV_ITEM` per carried item with flags (`e` can equip, `u` an upgrade, `b` cannot be traded now; `-` for none), and `TBM:INV_END|<bot>|<free>|<total>`.
- `item ... equip`/`unequip`/`give` moves one item and normally follows with a fresh `inv` snapshot. An explicit slot is checked by the core's own equip rules.
- `professions` emits the skill values, the known recipes with their colour steps and whether each may be ordered, and the missing recipes the bot could still learn.
- `trade` opens a trade window with the named bot or your selected bot; `item <bot> trade` does the same from the inventory view. The bot accepts on its own side.

There is no `.bot inv`, `.bot item` or `.bot professions` chat command on Forever.

## Loot History

```text
lootlog [cursor]
```

The addon request replays the last 24 hours of loot and roll rows for the bots in your current group (or your own bots when ungrouped), newest first, at most 40 rows per page. Send the returned cursor back for the next page; `expired` means the pointed-at piece was pruned. A GameMaster may run the same read in chat with `.tb lootlog [cursor]`; the output is `TBM:` lines meant for the addon.

## Behaviours

`party` and `raid` both mean the caller's group. **Raids and raid subgroups** are covered: both scopes resolve every member slot of the group, so a raid line reaches the whole raid roster, not only the caller's subgroup. Any other first word is a bot name.

```text
.bot behavior <bot|party|raid> <key> <on|off>
.bot behavior <bot|party|raid> status
```

Keys: `loot`, `aoe`, `autocc`, `savemana`, `boost`, `threat`, `potions`, `mimic`, `spread`, `hold`, `noblink`, `offheal`, `offdps`. `offheal` and `offdps` exist only on paladins, priests, shamans and druids (other classes answer `class`); a strategy this build does not register answers `not-in-build`, and a change the engine does not hold answers `failed`. `autocc` (auto CC) starts on for a bot owned by a real player in a party (open world and 5-man dungeons) and an explicit choice is saved with the bot's strategies, so it survives a reload and wins over the default; the other values live until logout.

The addon's behavior verb takes `bot`, `party` or `raid` and refreshes each changed bot's `TBM:BOTSTATE` line.

Area-of-effect fears are a strategy, not a behaviour key: the priest's *Psychic Scream*, the warlock's *Howl of Terror* and the warrior's *Intimidating Shout* stay off inside dungeons and raids and with a real player master until that bot holds `aoe fear`. Set it with `.bot strategy +aoe fear` (the addon's AoE Fear tactic sends the same change) and clear it with `.bot strategy -aoe fear`.

## Totems

```text
.bot totem <bot|party|raid> <earth|fire|water|air> <totem|auto|none>
.bot totem <bot|party|raid> set <earth>,<fire>,<water>,<air>
.bot totem <bot|party|raid> mode <auto|prepull|manual>
.bot totem <bot|party|raid> status
```

A shaman's per-slot orders; `auto` keeps the automatic pick, `none` leaves the slot to the automatic pick. `set` validates all four slots before changing any. A totem the bot has not trained is refused `not-known`. An order saved for a totem this server no longer offers reads as `auto`, so the slot falls back to the automatic pick instead of waiting for a totem the bot cannot train. Values live until logout.

The addon's totem verb adds `drop`, which queues the configured totems now, and reads `TBM:TOTEM|<bot>|earth=...,fire=...,water=...,air=...,mode=...,known=...`.

## Blessings

```text
.bot blessing <bot|party|raid> <class> <blessing|auto>
.bot blessing <bot|party|raid> player <name> <blessing|auto>
.bot blessing <bot|party|raid> status
```

Classes are `warrior`, `paladin`, `hunter`, `rogue`, `priest`, `shaman`, `mage`, `warlock`, `druid`; blessings are `might`, `wisdom`, `kings`, `salvation`, `sanctuary`, `light` or `auto`. A non-paladin is refused `not-paladin`; an untrained blessing is refused `not-known` and not stored. A `player` exception wins over that character's class row and is capped at 20 exceptions per paladin. Values live until logout.

The addon's blessing verb also accepts `raid` as a party scope and reads `TBM:BLESSING|<bot>|warrior=...,...,known=...,players=...`.

## Choices

```text
.bot choice <bot|party|raid> <aura|aspect|curse|poison_mh|poison_oh|sting|pet> <value|auto>
.bot choice <bot|party|raid> status
```

| Kind | Values |
| :--- | :--- |
| `aura` (paladin) | `devotion`, `retribution`, `concentration`, `sanctity`, `shadow`, `fire`, `frost` |
| `aspect` (hunter) | `hawk`, `monkey`, `cheetah`, `pack`, `wild`, `beast`, `wolf`, `viper` |
| `curse` (warlock) | `agony`, `elements`, `shadow`, `recklessness`, `weakness`, `tongues`, `doom`, `exhaustion` |
| `poison_mh` / `poison_oh` (rogue) | `instant`, `deadly`, `crippling`, `mind`, `wound` |
| `sting` (hunter) | `serpent`, `scorpid`, `viper` |
| `pet` (warlock) | `imp`, `voidwalker`, `succubus`, `felhunter` |

`auto` clears the order. A bot whose class does not have the kind is refused `class` (a party summary counts it as refused), and an untrained value is refused `not-known`. Values live until logout.

On Forever, Curse of Shadow was merged into Curse of the Elements: the `shadow` and `elements` words both order *Curse of the Elements*, so a bot trained in it is never refused `not-known` for `shadow`, and an order already saved as `shadow` keeps casting it.

## Service

```text
.bot service <bot|party>
.bot service <bot|party> portal <spellId>
.bot service <bot|party> conjure <food|water|healthstone>
```

The bare query answers `food=`, `water=`, `healthstone=` (1 when any rank of the conjure line is known, else 0) and `portals=` (`spellId:City` pairs, or `-`). `portal <spellId>` casts a learned mage portal (out of combat, not dead, not casting, grouped with you; the rune is granted), and `conjure <food|water|healthstone>` casts the best rank of that line, so the food, water or healthstone lands in the bot's bags and can be traded like any other item. A city outside the portal list, or one the bot has not learned, is refused `unknown`; a conjure line the bot has not trained is refused `not-known`. The whisper word `cast` runs the same cast. Writes are owner tier; the query is tactical.

## Diagnostics (GameMaster)

### `.tb why`

```text
.tb why <bot> [seconds]
```

Writes every AI tick of one bot to the server log for up to 120 seconds (default 30), one trace at a time. Lines start `TBWHY|`, and a tick line carries the bot name, elapsed time, tick number, engine state, the chosen action and relevance, the target and its victim, and the actions that lost with their reason (`lower-relevance`, `not-possible`, `not-useful`, `cooldown`, `gcd`, `out-of-range`, `no-target`, `strategy-inactive`, `vetoed`, `backoff`, `prereq`, `failed`). At most 20 lines per second.

### `.tb trace`

```text
.tb trace start <run_id> [party [<leader>] | bot <Name>] [driver=<model>:<effort>:<run>]
.tb trace stop [<run_id>]
.tb trace status
```

The opt-in run recorder (`AiPlayerbot.RunTrace.Enabled`). Schema, files and the scorer: [Run Trace](../../server/run-trace.md).

## Not on ForeverCore Yet

`.bot inv`, `.bot professions`, `.bot lootlog`, `.bot item`, `.bot trace` and `.bot why` as player chat commands do not exist here; the addon serves the inventory and profession panels, and the GameMaster uses `.tb` for loot history and diagnosis. There is no `.bot totem ... drop` in chat (the addon sends it), and no persistence for behaviour, totem, blessing or choice values across a logout.
