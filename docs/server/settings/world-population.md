---
id: server-settings-world-population
title: World population & immersion settings
category: server
summary: The module's bot pool settings, the immersion keys the Forever build acts on, and the keys that do nothing here.
tags: [config, world, population, immersion]
relates_to:
  - world-living-world
  - world-social
  - server-bot-pool
  - server-configuration
---

# World Population & Immersion Settings

On the Forever build the world's bot population is the module's own pool, configured in `tortoisebots.conf`. The Turtle version's random-bot population keys (`AiPlayerbot.MinRandomBots` and its neighbours) were never ported and are not read here.

Free pool bots run the bot engine automatically once `TortoiseBots.Enable = 1` and the pool is enabled and started; they do not need `TortoiseBots.Slice.EngineByDefault = 1` or `.tb engine <bot> on`. A player's own bot (`.bot add`) runs it too. Only a bot a GameMaster logs in by hand stays on the simple follow-and-assist behaviour unless that switch is on or `.tb engine <bot> on` is used. See [Living world & autonomous bots](../../world/living-world.md#before-anything-moves).

## Population: the pool

| Setting | Default | What it does |
| :--- | :---: | :--- |
| `TortoiseBots.Pool.Enable` | `1` | The bot pool: module-created level-1 characters on module-created accounts, logged in on a schedule. On by default, so a fresh install is populated. |
| `TortoiseBots.Pool.MaxCharacters` | `50` | Ceiling on the pool's total size. `0` creates nothing. |
| `TortoiseBots.Pool.CensusComposition` | `1` | New characters follow the live server's class, race and gender shares. `0` keeps the balanced vanilla sequence. |
| `TortoiseBots.Pool.CensusSpec` | `1` | A pool bot's spec is rolled with the live server's spec shares. `0` keeps the pool's own roll. |
| `TortoiseBots.Pool.CreatePerMinute` | `30` | How many characters `pool create` may make per minute. `0` creates nothing. |
| `TortoiseBots.Pool.TargetOnline` | `20` | How many pool bots `.tb pool start` keeps in the world. `0` runs the schedule but logs nobody in. |
| `TortoiseBots.Pool.LoginsPerMinute` | `1800` | Login cap per minute (and at most 30 per second). |
| `TortoiseBots.Pool.SessionMinutes.Min` / `.Max` | `30` / `90` | A session's length, rolled per login. |
| `TortoiseBots.Pool.OfflineMinutes.Min` / `.Max` | `5` / `20` | How long a bot stays away between sessions. |
| `TortoiseBots.Pool.PopulationLow` / `.PopulationHigh` | `10` / `50` | The presets behind `.tb pool population low` and `high`. |
| `AiPlayerbot.RandomBotLoginWithPlayer` | `0` | `aiplayerbot.conf`: with `1` the pool waits for a real player: no bot logs in on an empty server, and the random pool bots in the world drain when the last real player leaves. `0` keeps the pool independent of the player population. |
| `AiPlayerbot.LevelLadder` | `1` | `aiplayerbot.conf`: chooses logins by level band, not only by the bot offline longest. `0` restores the plain order. |
| `AiPlayerbot.LevelLadderBandSize` | `5` | `aiplayerbot.conf`: levels per band, 1-5, 6-10, ... 56-59, and the level cap alone. |
| `AiPlayerbot.LevelLadderMaxLevelShare` | `10` | `aiplayerbot.conf`: percent of `TargetOnline` the level cap's band may hold; a hard cap, the rest stay offline as a reserve. |
| `AiPlayerbot.LevelLadderLogMinutes` | `5` | `aiplayerbot.conf`: how often the online/target/pool count of every band is logged. |
| `AiPlayerbot.RandomBotLineage` | `1` | `aiplayerbot.conf`: a level 60 pool bot rolls a level 1 successor when the bands below the cap hold fewer characters than the reserve times their online target. Nothing is ever deleted; `0` stops new alts. |
| `AiPlayerbot.LineageLowBandReserve` | `2` | How much low-level stock the lineages keep: the reserve times the bands' online target. |
| `AiPlayerbot.LineagePerHour` | `10` | Alts per hour at most, spaced evenly; `0` rolls none. |
| `AiPlayerbot.LineagePoolCeiling` | `10` | Pool-size ceiling as a multiple of `TargetOnline`: at or above it no alt is rolled (and nothing is deleted). |
| `AiPlayerbot.LineageJoinParentGuild` | `1` | An alt joins its parent's guild when every member of that guild is a pool character; a real player's guild is never joined unasked. |
| `AiPlayerbot.GuildMaxBotLimit` | `1000` | A guild at or above this many members takes no new lineage alt, and a free bot already in one leaves it. `0` keeps free bots in their guild; the lineage check then never joins one. |
| `AiPlayerbot.RelocateHopelessDeaths` | `1` | `aiplayerbot.conf`: a masterless bot that keeps dying where its level cannot survive is moved once to level-fitting ground after a revival, and a sub-10 bot woken outside its band is sent home. `0` turns both off. |
| `TortoiseBots.Pool.Reset` | `"off"` | Rebuilds the pool on world startup. Read only at startup. |

The scheduler logs in one bot per second at most, alternates factions and takes the bot that has been offline longest first. The level ladder (on by default) puts the band with the largest shortfall first and the highest level inside it, with the level cap's band held to its percent of the target as a reserve of offline max-level characters; `LevelLadder = 0` turns it off. One session per account is the rule, so the online count is capped by the number of accounts the pool sits on. A bot that gets a master leaves the count and is never logged out by the pool. A lowered target logs out the newest sessions first, never a dead or fighting bot. Characters, commands and the reset's safety checks are in [The bot pool](../bot-pool.md). `.reload config` re-reads every pool key except `TortoiseBots.Pool.Reset`, which is read only at world startup.

With `AiPlayerbot.RandomBotLoginWithPlayer = 1` the pool is quiet on an empty or test realm: no random pool bot logs in until a real player is online, and when the last real player leaves the bots in the world drain at the ordinary five per second and no new login is planned. A claimed guild bot keeps its own login path. The shipped `0` keeps the pool independent of the player population. The key is read with the rest of `aiplayerbot.conf` when the engine configuration loads, so a change needs a server restart.

With `TortoiseBots.Pool.CensusComposition = 1` (the default) new characters follow what real WoW Forever players run (aotc.gg, read 2026-11-24): the class by its share of its faction, the race within the faction and only where ForeverCore can make the pair, and the gender by the class's female share. The faction still alternates, so the pool stays 50/50 Alliance and Horde. The two Skyborne races (95 High Order, 96 Windshaper) are part of the mix. At `0` the pool uses the balanced vanilla sequence it had before. With `TortoiseBots.Pool.CensusSpec = 1` (the default) a pool bot's spec tree is rolled with the live spec shares of its class; `0` keeps the pool's own roll, and a commanded bot always gets the spec its role needs. The Server tab of the [dashboard]…
Pool lineages (on by default) keep the bands below the cap stocked. Once a minute, when those bands hold fewer characters than `AiPlayerbot.LineageLowBandReserve` times their online target, the level 60 whose line is smallest rolls a level 1 alt on a new pool account: the class the line does not have yet, in the parent's faction, at most `AiPlayerbot.LineagePerHour` alts an hour and never past `AiPlayerbot.LineagePoolCeiling` times the online target. The alt is a normal pool character from then on (the level ladder raises it in its turn); nothing is ever deleted, and a pool reset is the only thing that clears the lineage history. The lineage intent is stored on the pool character claim before the character is made, so a crash in between is finished at the next start. With `AiPlayerbot.LineageJoinParentGuild` an alt joins its parent's guild at creation, and only when every member of that guild is a pool character: a real player's guild is never joined unasked, and a guild at `AiPlayerbot.GuildMaxBotLimit` members takes no more. The Server tab's POOL · LINEAGES panel and each character's profile page show the lines; `.tb pool status` carries one lineage line.

## Strategy sets and their rotation

The class, spec and role kit is built at login and on every rebuild (`.tb role`, `.tb master`, `.tb free`). Four `aiplayerbot.conf` lists then add to or remove from it with TB's `+name`/`-name` grammar, one per engine. A free pool bot takes the `RandomBot*` list; every other bot (a hire, an owned alt, a GM's bot) takes the generic one. A bot whose kit a forced role or a real player's party built keeps it, so a healer the dungeon finder placed keeps its healing kit and a party bot keeps the party's.

| Setting | Default | What it does |
| :--- | :---: | :--- |
| `AiPlayerbot.CombatStrategies` | *(empty)* | Generic combat list for a non-pool bot, e.g. `+threat`. |
| `AiPlayerbot.NonCombatStrategies` | `+return,+delayed roll,+loot` | Generic non-combat list for a non-pool bot. |
| `AiPlayerbot.ReactStrategies` | *(empty)* | Generic reaction list for a non-pool bot. |
| `AiPlayerbot.DeadStrategies` | *(empty)* | Generic dead list for a non-pool bot. |
| `AiPlayerbot.RandomBotCombatStrategies` | `+dps assist,-threat` | A free pool bot's combat list. |
| `AiPlayerbot.RandomBotNonCombatStrategies` | `+grind,+loot,+custom::say,+wander` | A free pool bot's non-combat list. |
| `AiPlayerbot.RandomBotReactStrategies` | *(empty)* | A free pool bot's reaction list. |
| `AiPlayerbot.RandomBotDeadStrategies` | *(empty)* | A free pool bot's dead list. |
| `AiPlayerbot.MinRandomBotChangeStrategyTime` | `1800` | Shortest time, in seconds, a free pool bot keeps a set before the pool lists are re-applied. `0` switches the rotation off. |
| `AiPlayerbot.MaxRandomBotChangeStrategyTime` | `7200` | Longest time, in seconds; each bot rolls an interval in this range. |

The rotation runs on the pool scheduler once a second: every `Min..MaxRandomBotChangeStrategyTime` seconds (30 minutes to 2 hours by default) the `RandomBot*` lists are re-applied to a free pool bot that is not held by a dungeon crew, not in a real player's party and carries no forced role. A bot that leaves the world starts a whole new interval when it comes back. Player orders survive: the rotation puts back only a `threat` back-off the bot already holds (so `.bot behavior <bot> threat off` stays off), and a tank's `tank assist` is never swapped for `dps assist`.

TB's pool list also carries `tfish` and `rpg craft`. The slice build compiles neither the fishing rows nor the `craft spells` value, so the engine drops both names; the shipped list leaves them out until that port lands, and a list that names them today gets neither activity.

## Pool health

Two sweeps keep a large pool useful, and one small store remembers what the bot actions must not forget between searches.

| Setting | Default | What it does |
| :--- | :---: | :--- |
| `AiPlayerbot.RandomBotStallRelogMinutes` | `45` | A free pool bot below level 60 that earns no experience for this long is logged out and requeued. Battlegrounds, a bot bound to a master, a player's guild bot and a bot on an unfinished guild order are busy, not stalled. `0` turns it off. |
| `AiPlayerbot.MinRandomBotRandomizeTime` / `MaxRandomBotRandomizeTime` | `21600` / `86400` | The unseeded-gear backstop's window: each online free pool bot is checked once per rolled interval in this range (seconds), and a level-5+ bot with zero played time and no `seeded` mark gets its one-time kit then. `0` / `0` turns it off. |
| `AiPlayerbot.PinnedBots` | *(empty)* | Comma-separated character names the quest-travel diagnostics log for. It does not keep a bot online; the pool schedule still owns logins and logouts. |
| `AiPlayerbot.MaxRandomBotsPriceChangeInterval` | `172800` | How long a bot keeps its rolled buy/sell price multipliers (seconds). |

The per-bot values behind the gear `seeded` mark, the quest-giver stall back-off, the auto hand-in retry counts, the always-online flag, the buy/sell price multipliers and the repeat-trade discount live in memory and reset with the world process. Only the gear gate has a persisted partner (`characters.totaltime`), so a restart never re-seeds a bot that has played.

## Day rhythm

`AiPlayerbot.WorldDayRhythm = 1` makes the pool's population follow the server's local time and lets a departing bot walk out of sight instead of disappearing. Off by default; with `0` every pass plans exactly what it planned before. The keys keep the `AiPlayerbot.` names the issue asked for although they live in `tortoisebots.conf.dist` with the other pool keys.

| Setting | Default | What it does |
| :--- | :---: | :--- |
| `AiPlayerbot.WorldDayRhythm` | `0` | Master switch. `1` = the online target follows the curve; busy bots are not logged out; departures walk. |
| `AiPlayerbot.WorldDayRhythm.Curve` | `"55,45,35,30,30,30,35,45,55,60,65,70,75,75,75,80,85,90,95,100,100,100,90,70"` | Percent of the target per server-local hour 00..23, comma separated, exactly 24 values 0..100. A refused string keeps the default curve and logs one line. |
| `AiPlayerbot.WorldDayRhythm.MinOnline` | `5` | Floor under the curve's goal (capped at the target itself). |
| `AiPlayerbot.WorldDayRhythm.RampPerMinute` | `3` | Bots per minute the effective target may change, both ways. |
| `AiPlayerbot.WorldDayRhythm.WalkSeconds` | `90` | Longest walk of one departure before it logs out anyway (10-300 s). |
| `AiPlayerbot.WorldDayRhythm.MaxWalking` | `10` | Departures walking at the same time (1-50). |
| `AiPlayerbot.WorldDayRhythm.WatchYards` | `100` | A real player inside this distance is watching: the bot walks away, and a returning bot waits while someone is this close to its old spot (30-200). |
| `AiPlayerbot.WorldDayRhythm.InnYards` | `200` | Farthest straight-line distance to the innkeeper it walks to; with none, it looks for cover instead (50-500). |

The peak is `TortoiseBots.Pool.TargetOnline` or the `.tb pool population` value; the curve is a ceiling under it. `.tb pool rhythm` prints the switch's fragment and `hour=<0-23>` pins the hour for a live check (memory only). In the last seconds of a server shutdown (as many as the bots in the world need at five logouts per second) the pool drains at that rate, so a long restart warning keeps the population playing and the final teardown normally has only the bots a player holds or a match keeps. The behaviour, the busy list and what is not done are in [The scheduler](../bot-pool.md#day-rhythm).

## Free-bot behaviour (`aiplayerbot.conf`)

### `AiPlayerbot.EnableGreet`
Turns the "greet a passing real player" row on or off.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

### `AiPlayerbot.GreetCooldown`
Seconds before a bot may greet the same player again.
**Default:** `600` · **Values:** seconds · **Restart:** needed

Leaving and coming back is a new meeting, but the cooldown still spaces the wave.

### `AiPlayerbot.RandomBotGreet`
Lets masterless pool bots greet players, not only bots with a player master.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

Bots never greet other bots, whatever this says.

### `AiPlayerbot.PassingBuffs`
Pool bots buff (and sometimes heal) real players they pass.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

1 in 5 per meeting for a buff, 1 in 2 for a heal on a player below 35% health, with per-pair cooldowns. See [Passing buffs](../../world/social.md#passing-buffs).

### `AiPlayerbot.TalentsInPublicNote`
Bots in a guild write their spec, talents and professions into its public note.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

### `AiPlayerbot.RpgDelay`
Milliseconds of roleplay pause at a town NPC.
**Default:** `10000` · **Values:** milliseconds · **Restart:** needed

A pool bot idling next to a service NPC it needs uses the full pause; one with nothing to do there takes a fifth of it and moves on.

### `AiPlayerbot.LevelUpMounts`
Gives a free pool bot its riding and a mount from its own race at the 40 and 60 gates.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

At level 40 the bot is set to riding 75 and learns one of its race's normal mounts; at 60, riding 150 and one of its epic mounts. The grant also runs on login for a bot already at 40 or above, and it is idempotent per tier, so a relog or a second level-up adds nothing. Hires and the player's own alts are never granted. With `0` the bot falls back to the capital mount errand: it pays its race's riding trainer and mount vendor from its own purse.

### `AiPlayerbot.RandomBotShopMounts`
Lets a pool bot's mount choices include shop and other-race mounts.
**Default:** `0` · **Values:** `0` own-race mounts only, `1` any mount · **Restart:** needed

The grant and the capital errand always use the bot's own race's vendor mounts; this only widens the AI's mount list. Shop mounts are never granted or bought by the module.

### `AiPlayerbot.RandomBotNameStyleWeights`
How new pool names are drawn from the three name styles.
**Default:** `55,20,25` · **Values:** three non-negative integers with a positive sum — race-flavour, compound, fun · **Restart:** needed

### `AiPlayerbot.RandomBotNamesFile`
An external text file of extra names and name patterns for new pool characters.
**Default:** empty · **Values:** a file path · **Restart:** needed

Empty uses the built-in name tables.

### `TortoiseBots.Names.Surnames`
Assigns a race-flavoured surname (`Name Surname`) to pool bots and lineage alts at creation and backfills existing pool characters without one at startup.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed for startup backfill

Surnames are drawn from per-race lore-flavoured pools (whole surnames and race compounds; orcs and trolls may occasionally have no surname, and undead mix grim surnames with former human ones). Real Blizzard named-character surnames are excluded. Only registered pool characters are ever touched; with `Classic.CharacterSurnames = 0` or this key at `0`, the module writes nothing.

## Trading with pool bots

### `AiPlayerbot.PoolBotTradeMode`
How a masterless pool bot answers a stranger's trade window.
**Default:** `0` · **Values:** `0` off, `1` trusted, `2` buy-only, `3` sell-only, `4` on · **Restart:** needed

- `0` off: a stranger's window is cancelled at once; its master, party members or hire master still pass.
- `1` trusted: its master, its party members or its hire master only; a stranger is refused.
- `2` buy-only: a stranger may give to the bot; only a trade where the player gives and the bot gives nothing completes (the bot never gives items or gold).
- `3` sell-only: a stranger may take from the bot; only a trade where the bot gives and the player gives nothing completes (the bot never takes items or gold).
- `4` on: both directions.

The mode decides both whether the window stays open and whether the bot completes it. A direction it forbids cancels the window, and the bot says `I can't complete that trade.` A window with nothing on either side (an enchant-style hand-off) completes under an open mode. The bot skips its conjured offer when the mode forbids it to give. Owned and hired bots keep their own owner rule, and `.bot trade` stays owner/GameMaster tier: the mode covers a stranger's own trade request from the client. Out-of-range values fail closed to `0`.

## Cheats (`aiplayerbot.conf`)

Two settings list small quality-of-life cheats, one word per comma. `AiPlayerbot.RndBotCheats` (default `repair,breath,item`) answers for a random-pool bot; `AiPlayerbot.BotCheats` (default `repair,breath`) answers for every other bot (an owned companion, a hire, an alt, a free bot the pool did not start). Give a key an empty value to turn its cheats off. A word this build does not know enables nothing and is logged at startup. Both keys are read at startup: restart the world after changing them.

| Word | What it does here |
| :--- | :--- |
| `repair` | Repairs all worn equipment for free whenever a piece is below full durability. |
| `breath` | Accepted but inert: ForeverCore has no per-bot water-breathing interval. |
| `item` | Refills the equipped ammo stack on every update, keeps a pool bot's food and drink full, keeps the tools its fights need stocked, and hands a pool rogue or warrior the level's thrown weapon (equipped when the ranged slot is empty; a worn bow, gun or crossbow is never replaced). |
| `health` | Sets health to maximum on every update. |
| `mana` / `power` | Sets mana (or the bot's non-mana power) to maximum on every update. |
| `cooldown` | Clears all spell cooldowns on every update. |
| `movespeed` | Walk, run and swim speed are ten times normal. |
| `attackspeed` | Test switch: a successful bot cast sets its action delay to one second. It applies no haste aura here. |
| `taxi` | Lets the bot use flight paths it has not learned. |
| `gold` | Vendor buys, trainer training and repairs are made without spending the bot's money (the purse is put back after the call). |
| `quest` | Accepted but inert: the quest auto-complete action is not part of this build. |

`item` also answers for an owner's autonomous alt (a character the module plays with no master), so its ammo, reagents and free casts work without a key; that path does not hand out thrown weapons or pool rations. Hired companions receive their own field kit, including a rogue's or warrior's thrown weapon, so they do not need the cheat.

## Follow mode

### `AiPlayerbot.UseWanderAsDefaultFollowStrategy`
The follow style of a bot whose master is not a real player: `1` gives it the `wander` style, `0` tight `follow`.
**Default:** `1` · **Values:** `0` tight follow, `1` wander · **Restart:** needed

A wandering bot follows its master back beyond `AiPlayerbot.WanderMaxDistance`, drifts inside that band and stops within `AiPlayerbot.WanderMinDistance`, so a group spreads instead of standing on one spot. A real player's own bot and a hire always follow tightly, whatever this says, and a battleground installs neither style.

A player who wants their own bot to drift puts it on the style with `.bot strategy +wander` and brings it back with `.bot strategy +follow`. The follow, stay, guard, free and wander styles are one movement mode, so adding one drops the others.

### `AiPlayerbot.WanderMinDistance` / `AiPlayerbot.WanderMaxDistance`
The inner and outer radius of a wandering bot's band around its master, in yards.
**Default:** `5` / `50` · **Values:** yards · **Restart:** needed

Inside the minimum the bot stands still and stops following; between the radii it drifts after its master, mounting up when it has to keep up; past the maximum it runs back to its master.

## Travel, death & getting unstuck

### `AiPlayerbot.AvoidHostileTowns`
Keeps a masterless bot out of a hostile faction's guarded towns.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

Both the destination pick and the walk itself are checked, so a route through the other side's town or an area far above the bot is refused. Neutral towns stay open.

### `AiPlayerbot.LeaveOutgrownZones`
Stops a masterless bot from taking errands in areas it outgrew.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

A destination whose area is ten or more levels below the bot is refused unless it is a capital city.

### `AiPlayerbot.WalkTargetOffset`
Yards of lateral spread added to open-world walk destinations.
**Default:** `2.5` · **Values:** yards, `0` disables · **Restart:** needed

Keeps bots from walking single file along the same line. Instances and very short trips are left exact.

### `AiPlayerbot.HuntRares`
Lets a free bot go for a living rare creature of its level within sight.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

### `AiPlayerbot.AllowRepairedTaxiPaths`
Lets a bot board the two taxi paths whose data needs repair.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

Bots do fly taxi routes. Two paths in the shipped flight data are incomplete (paths 274 and 355: missing node data). At `0` a bot refuses to board a flight that uses either path; at `1` it may fly them, which assumes the core has repaired that data.

### `TortoiseBots.World.AllFlightPaths` (`tortoisebots.conf`)
A bot knows every flight path its faction can use from login.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** not needed (read at each bot login)

It boards the flight master it reaches and picks a route towards its destination instead of visiting every master first, which is what guild orders and free travel need. Fares and the money, faction and classic-continent checks are unchanged. A player's own characters and alts keep the paths they learned themselves. At `0` a bot learns a master's node only when it talks to one.

### `TortoiseBots.World.BotResurrectionSickness` (`tortoisebots.conf`)
Whether a bot revived at a spirit healer keeps Resurrection Sickness.
**Default:** `0` · **Values:** `0` no sickness for bots, `1` keep it · **Restart:** not needed

A bot runs back to its body by default and takes the spirit healer only when the body is out of reach, lies among the mobs that killed it, or it keeps dying on it. At `0` the sickness is taken off the bot right after the healer revives it, so it does not go back into a fight at a quarter of its stats. Players are never affected.

### `AiPlayerbot.StuckTravelTeleport`
Lets a stuck masterless bot skip the rest of a trip.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

A trip that makes no progress until its retry limit teleports the bot next to its destination (or to the nearest route node), once every ten minutes, and only when no real player is within 150 yards of either end.

### `AiPlayerbot.UnstuckHearthLevelFit`
Requires the hearthstone bind point to be within ten levels of the bot.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

A bot whose bind point is far below its level repops instead of hearthing.

### `AiPlayerbot.UnstuckHearthMinDistance`
Yards from its bind point below which a bot does not hearth to get unstuck.
**Default:** `300` · **Values:** yards, `0` disables · **Restart:** needed

Hearthing from next door is no rescue; the bot repops to the nearest graveyard instead.

### `AiPlayerbot.RepopAtGraveyard`
A dead masterless bot comes back at the nearest graveyard of its faction instead of its starting zone.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

### `AiPlayerbot.DeathReleasePauseMinSec` / `DeathReleasePauseMaxSec`
The random pause, in seconds, before a free bot releases its spirit.
**Default:** `3` / `10` · **Values:** seconds · **Restart:** needed

### `AiPlayerbot.AbandonedInstanceGraceSec`
How long a pool or autonomous bot may stay in a dungeon or raid that no real player is in before the server brings it home.
**Default:** `90` · **Values:** seconds, `0` disables · **Restart:** needed

The server sweeps these instances every 15 seconds. After the grace the bot leaves its bot-only party, is revived if dead, and teleports to its home bind with its travel target cleared, so the instance copy can close. A party with no real player is disbanded over the same grace, except bot-only parties formed explicitly with `.tb party` (kept until disbanded or a real player joins or leaves). When a real player walks out of an instance, the owned bots still inside follow through the ordinary catch-up; a remotely commanded bot stays with its commander, and a bot in a running dungeon party stays with the run.

## Questing

### `AiPlayerbot.AutoDoQuests`
Free bots quest and travel on their own.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

Off leaves the grind and travel kit in place but no questing, and stops the guild-charter errand that rides the questing strategy.

### `AiPlayerbot.BotQuestLogUpkeep`
Enables quest-log triage for pool bots: drop what a solo pool bot can never finish, keep what it can. An owned alt, a hired companion and a bot with a player master keep the normal rules.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

Failed quests, quests more than three levels over, elite, dungeon, raid and group quests, and quests belonging to another zone are dropped when slots run low. Finished quests are never dropped, grey quests that cannot progress are, and war-effort material turn-ins are refused at accept. A pool bot also hands finished quests in at one instead of five and buys a vendor weapon or shield upgrade when it can afford one; an owned alt, a hire and a bot with a player master do neither.

### `AiPlayerbot.AutoPickReward`
How a bot picks its reward when a quest offers a choice.
**Default:** `yes` · **Values:** `yes` (pick the best item itself), `no` (list the choices and wait), `ask` (take it when only one is useful, otherwise list) · **Restart:** needed

Only your own alts ever ask; a pool bot always picks for itself.

## Spawn

### `AiPlayerbot.RandomBotStartLevelMin` / `.Max`
The start level of a fresh pool bot, rolled uniformly on its first login.
**Default:** `5` / `60` · **Values:** levels 1 to 60 (a maximum below the minimum reads as the minimum) · **Restart:** needed

A bot is raised to the rolled level, never lowered, before its level-bound spells, talents and professions are synced. From then on it levels by playing. A bot that spawns below level 5 keeps the core's starter outfit for good; from level 5 it receives the one-time spawn kit of [`TortoiseBots.Pool.GearOnCreate`](../configuration.md#forevercore-module-keys-tortoisebotsconf) (default on). Every pool bot and hired companion also gets all four bag slots filled (16-slot plain bags as the baseline, a hunter's matching quiver or ammo pouch in one of them) and the level's bag tier, independent of the gear kit.

### `AiPlayerbot.XPRate`
How much more experience a free pool bot earns for a kill than a player would.
**Default:** `3.0` · **Values:** float, `1` (or below) leaves the server rate · **Restart:** needed

Only a free, masterless pool bot gets it: an owned alt (also when it plays on its own), a hired companion, a bot with a player master and a `.tb login` bot gain the server amount. The dashboard shows the value in use.

### `AiPlayerbot.EnableRandomTeleports`
Scatters a fresh pool bot of level 10 or more to a zone that fits its level.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

On its first login, after the start level, the level-bound spells and the spawn kit are applied, a pool bot rolled at `TortoiseBots.Pool.ScatterMinLevel` or above (default 10) is moved once to a random generic role-play destination whose validated zone level is within five levels of its own. Capitals, isolated custom starting zones, enemy home zones, no-levelling zones and points inside a hostile guarded town are skipped; the destination must be on an overworld map with loaded terrain and navmesh and a ground or water height the point sits within. On any miss the bot stays at its race's start position and one log line says why. A relog never scatters it again, and a bot below that floor (custom island starts included), a hired or owned bot, a grouped bot, a dead or ghost bot, a bot already being teleported and a pinned bot stay where they are.

## Gear

### `AiPlayerbot.AutoEquipUpgradeLoot`
Bots equip an upgrade they loot or win.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

### `AiPlayerbot.AutoEquipUpgradeRespectsRequiredLevel`
A pool bot does not equip a looted, quested, bought or traded upgrade above its level.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

Forever item rows often leave the required level empty (or set to the level-1 placeholder) even on high item levels, so the core alone would let a level-10 pool bot wear an item level 62 blue. With this on, the missing requirement is derived from the item level (item level minus 5, at most 60) and treated as real wherever the bot judges an item's use: the equip pass, but also a quest reward's choice, a loot roll and a vendor buy. A bot with a player master, hired and owned bots, and an explicit `.bot equip` order are not affected; `0` restores the old "if the core allows it, wear it" behaviour.

### `AiPlayerbot.EquipUpgradeThreshold`
The margin a new item must beat the worn one by.
**Default:** `1.1` · **Values:** a multiplier of the stat weight · **Restart:** needed

### `AiPlayerbot.PoolGearTopUpOnLevel`
Tops up a pool bot's gear once per level.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

It fills empty slots and replaces clearly outdated grey and white items; green or better gear is never replaced.

### `AiPlayerbot.ClaimedBotSelfEquip`
Lets a claimed guild bot at level 60 equip its own upgrades.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

### `AiPlayerbot.OwnedBotAutogearEnabled`
Allows `.bot autogear <bot>` for bots you own.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

A pool bot is always refused and keeps its own gear progression.

### `AiPlayerbot.OwnedBotAutogearQualityCap`
Highest item quality `.bot autogear` may put on an owned bot.
**Default:** `2` · **Values:** quality 0 to 5 (a larger value is read as 5) · **Restart:** needed

### `AiPlayerbot.OwnedBotAutogearIlvlCap`
Item-level ceiling for `.bot autogear` on an owned bot.
**Default:** `0` · **Values:** item level, `0` = no cap beyond the quality cap · **Restart:** needed

### `AiPlayerbot.RandomBotShowHelmet` / `AiPlayerbot.RandomBotShowCloak`
Whether other players see a pool bot's helmet and cloak on its model.
**Default:** `1` · **Values:** `0` hidden, `1` shown · **Restart:** needed

The item stays equipped; only its display is hidden. The setting is applied when a pool bot logs in, so existing characters follow a change on their next login. Hired companions and claimed guild bots are not changed by it.

### `AiPlayerbot.RandomGearMaxLevel`
Item-level ceiling for generated gear.
**Default:** `100` · **Values:** item level · **Restart:** needed

### `AiPlayerbot.RandomGearMaxItemLevelAboveLevel`
How far above the bot's own level a generated item may sit at level 60.
**Default:** `1` · **Values:** levels · **Restart:** needed

Below level 60 the one-time spawn kit and the level-up top-up target item level `level .. level+5` (on Forever an item's required level is about its item level minus five, so this is gear of the bot's own level and never below its level in item level; at level 60 the band is `60 .. 60+this key`), and a slot with nothing in that band widens four item levels at a time down to its bracket floor. This key therefore governs level 60 only, and `AiPlayerbot.RandomGearMaxLevel` still caps every level.

A slot still empty after that pass takes the best legal piece under the same hard gates (required level, item-level cap, quality band, source gate, no duplicate in the paired ring/trinket slot, a real effect and the core's own equip check), so a re-geared bot is not left with a bare ring, neck, trinket or weapon slot when a legal item exists.

Two pool rules keep the generated kit realistic: a quest-only reward whose quest is more than two levels above the bot is out, and seasonal or holiday quests (and holiday items) are not a source at all.

### `AiPlayerbot.RandomGearBlacklist`
Item ids that never enter a generated outfit.
**Default:** `10,163,19972,58260,21524,21525,7` · **Values:** comma-separated item ids · **Restart:** needed

### `AiPlayerbot.RandomGearWhitelist`
Item ids that skip the stat-weight scoring.
**Default:** empty · **Values:** comma-separated item ids · **Restart:** needed

The other equip rules still apply to them.

### `AiPlayerbot.RandomGearAllowReputation`
Allows reputation-gated items in generated or looted gear.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

### `AiPlayerbot.RandomGearAllowPvP`
Allows PvP rank items in generated or looted gear.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

### `AiPlayerbot.RandomGearMaxSourceTier`
Highest source tier generated gear may come from.
**Default:** `0` · **Values:** `0` base (world drops, vendors, quests, crafts), `1` end-game dungeon, `2` raid · **Restart:** needed

It bounds the spawn kit, the level-up top-up and `.bot autogear`; loot, quest rewards the bot chooses and trades are not filtered by it. An item with no known ordinary source is never generated, and PvP or reputation gear needs `RandomGearAllowPvP` / `RandomGearAllowReputation`.

### `AiPlayerbot.RandomGearProgression`
Whether generated gear is progressive.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

It is the second switch on the milestone table below: with `AiPlayerbot.GearProgressionSystem.Enable = 1` and this on, an eligible bot can be dressed from the table. It does not change the spawn kit, whose quality mix is the module's own fixed one.

### `AiPlayerbot.GearProgressionSystem.Enable`
Dresses a level-60 pool bot from the milestone table.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

Only a level-60 pool bot whose master is a real player, and which is grouped with that player, is touched; a hired companion, a claimed bot and an owned alt keep their gear. The bot's class and spec pick one row set, and its master's average gear score picks one of six item-level bands (`0-50`, `50-65`, `65-72`, `72-77`, `77-83`, `83+`); weapons and trinkets follow that average, other slots follow the master's own piece. The rows are the module's level-60 class/spec sets and name only items that exist on ForeverCore; a row of `0` means the set leaves that slot empty (the off hand of a two-handed set is cleared, a shirt or tabard is never touched). A recorded `.bot autogear ... ilvl=<n>` cap still holds, so no piece above it is worn. The pass runs on the five-minute out-of-combat equipment audit and never in combat. While the table governs the bot, that audit does not equip a bag upgrade over one of its pieces; explicit orders (`.bot equip`, `.bot autogear`) and traded items still apply.

See the [key census](../config-keys.md) for the generated rows.

## Learning, pets & the party

### `AiPlayerbot.PetAutoTrain`
Hunter and warlock pets train themselves on every level-up.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

Applies to every bot the module trains, pool and owned alike; there are no hired companions on this build, and `AiPlayerbot.PetAutoTrainAlts` does nothing.

### `AiPlayerbot.AutoTrainSpells`
What a bot does at a class trainer.
**Default:** `yes` · **Values:** `yes` (pay the trainer), `free` (learn without paying), `no` (visit trainers without buying) · **Restart:** needed

A free bot always trains at a trainer it visits; `free` waives the cost, `no` leaves the spells unbought.

### `AiPlayerbot.AutoLearnDroppedSpells`
The dungeon and raid class books, for pool bots.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

The level-gated book list is always taught when a pool bot reaches the row's level (the early rows are Prayer of Fortitude at 48, Infernal and Gift of the Wild at 50, Arcane Brilliance at 56, and the class book ranks at 60), and the first sync of a server run seeds it for a bot that has none yet. With `1`, every login also scans the list and re-teaches a book spell the bot no longer has, so a respec that drops one is repaired on the next login. With `0`, after that first sync a spell lost at the same level waits for the next level-up or `.tb train <bot>`. Hires and a player's own alts are not affected.

### `AiPlayerbot.RandomBotSpellIds`
Extra spell ids every pool bot should know.
**Default:** *(empty)* · **Values:** comma-separated spell ids · **Restart:** needed

The same spell sync teaches each listed id the core's spell store resolves, on login, level-up and `.tb train <bot>`. An id the store does not know is skipped and logged once per server run. Hires and a player's own alts are not affected.

### `AiPlayerbot.ForceRebuffOnReadyCheck`
Hold a bot's answer to an incoming party ready check until its buff and food top-off settles.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

With `1`, an incoming check that finds the bot out of combat is reported at once (the readiness line still goes out) and answered after the top-off: at least 8 seconds for buffs, food and drink to land, or as soon as the bot is idle and fully buffed, and at most 30 seconds so the answer still beats ForeverCore's 35-second ready check. A bot in combat answers at once, and a manual `ready` order from a player always answers at once and cancels a pending deferred answer. The bot's normal out-of-combat upkeep runs while it waits. With `0` the answer is immediate, as before.

## Immersion settings in `tortoisebots.conf`

These switch the host-side life of free bots. `.reload config` re-reads them.

| Setting | Default | What it does |
| :--- | :---: | :--- |
| `TortoiseBots.AutoLearnOnLevel` | `1` | Bots learn their class and class-line spells free on login and on level-up. |
| `TortoiseBots.AutoTalentsOnLevel` | `1` | Bots spend talent points on login and level-up following a premade build, never resetting points. |
| `TortoiseBots.ClassQuestSpells` | `0` | Bots learn the class-quest spells the running world offers (stances, forms, totems, pets, racials); a quest with no class mask counts when the spell it teaches is on the reviewed list. The class-line autotrain already covers nearly all of them. |
| `TortoiseBots.AutoProfessions` | `1` | Level-5 pool bots learn a class-sensible pair of primary professions plus First Aid and Cooking. A trainer a pool bot passes starts only a profession from that pair, never a third primary; a free bot may learn any profession the trainer offers. |
| `AiPlayerbot.BotProfessionSpecializations` | `2` | Pool bots at the profession's specialization gate learn its branch spells and the recipes they gate. `0` off, `1` one branch per bot (even/odd guid, never flips), `2` every branch. |
| `TortoiseBots.AutoTools` | `1` | Missing profession tools are granted in a free bag slot. |
| `TortoiseBots.AutoFood` | `1` | Level-fitting vendor food and water are granted on login and level-up to pool bots, free bots, hired companions and owned companion bots with a real-player master, and topped up when they run low. |
| `TortoiseBots.AutoHunterPet` | `1` | Level-10 hunters receive their race's starter pet and its spells. |
| `TortoiseBots.World.Professions` | `1` | Bots gather herb and ore nodes they pass: a free bot for itself, a commanded bot for the party as it walks. A bot needs the matching gathering skill and tool and only picks up nodes within reach, never through a hostile pack. Off, no bot picks a node up on its own. |
| `TortoiseBots.World.GatherTrips` | `1` | With it on (and `TortoiseBots.World.Professions` on), a free bot of level 10 or more with Mining or Herbalism that can still skill up (below its rank's maximum) and carries the tool travels to a herb or ore node up to 2500 yards away; it gathers there like any node it passes. Turning it on needs a restart (the node list and every node's area are read at start, about 2.5 s for the two continents); turning it off stops the trips on reload. Each decision is logged as a `[W7] gather-need` line. |
| `TortoiseBots.World.Fishing` | `1` | Free bots fish near where they stand, one session an hour, at most five casts in five minutes. |
| `TortoiseBots.World.GroupQuests` | `1` | Free bots with the same group quest form a party nearby and disband when done. |
| `TortoiseBots.World.PoolShareMobs` | `0` | Pool bots keep out of the camps and quest mobs of real players who are actually working them: no new fight next to a working player, no quest mob he needs, no grind spot he works, and a cap on bots at one quest spot. Off by default (see below). |
| `TortoiseBots.World.PoolShareMobs.NearYd` | `30` | The ring a working real player stands in: inside it a pool bot opens no new fight and leaves a grind spot it holds (5-100 yards). |
| `TortoiseBots.World.PoolShareMobs.FarYd` | `60` | The wider ring: inside it a pool bot leaves the mobs that player's open quests still need, and picks no grind spot he works (never tighter than `NearYd`, at most 150). |
| `TortoiseBots.World.PoolShareMobs.QuestSpotCap` | `3` | How many workers one quest objective site feeds before a pool bot past the cap gives that objective up (1-10). |
| `TortoiseBots.World.PoolShareMobs.GiveUpSeconds` | `600` | How long a pool bot that lost a quest spot to the cap leaves that objective alone (60-3600 seconds). |
| `TortoiseBots.World.QuestGroupOffer` | `0` | A pool bot fighting the same quest mob as a nearby ungrouped player offers him a party (invite plus one whisper); it follows and fights for him, then leaves and returns to the pool. A decline ends the offers for that login session; `.bot offers off` stops them account-wide. Off by default. |
| `TortoiseBots.World.QuestGroupOffer.RangeYd` | `30` | How near the bot must be to offer, in yards (10-60). |
| `TortoiseBots.World.QuestGroupOffer.PlayerCooldownMin` | `30` | After an accepted offer ends, how long before any bot offers that player again (5-240); a declined or expired invite ends the offers for the rest of the login session. Offers are checked every five seconds, so an accept and a leave inside that gap counts as a decline. |
| `TortoiseBots.World.QuestGroupOffer.BotCooldownMin` | `10` | After one bot's offer, how long before that bot offers again (1-120). |
| `TortoiseBots.World.QuestGroupOffer.InviteExpireSec` | `60` | How long an unaccepted invite stands before it is taken down and counts as declined for the rest of the session (20-120). |
| `TortoiseBots.World.QuestGroupOffer.MaxMinutes` | `30` | The longest a quest buddy stays in the player's group (5-120), then it leaves and returns to the pool. |
| `TortoiseBots.World.CapitalErrands` | `1` | Bank, mailbox, trainer and auction errands, and the fallback purchase of riding and a mount at 40/60 when the grant switch is off. |
| `TortoiseBots.World.DuelPercent` | `25` | Percentage of free bots that take part in bot-vs-bot duels anywhere dueling is allowed (global, independent of `CapitalErrands`): both the challenger and the target must be selected (each bot keeps one roll for its session). `0` disables bot-vs-bot duels, `100` lets every eligible bot duel; a real player may still challenge any bot. Clamped to 0-100, applied on reload. |
| `TortoiseBots.World.Guilds` | `1` | Guild invites in both directions, charter signing by every bot that is not the player's own alt, the guild tabard, the `AiPlayerbot.GuildMaxBotLimit` line and the owner's guild whispers. |
| `TortoiseBots.World.GuildAcceptPlayers` | `0` | A guildless player's whisper asks a bot-run guild for an invite; off by default, needs `Guilds = 1`. |
| `TortoiseBots.World.GuildAcceptPlayers.MinLevel` | `10` | Minimum player level required for a bot-run guild invite via `GuildAcceptPlayers` (`1` = no minimum). |
| `TortoiseBots.World.GuildForming` | `0` | Free bots above level 10 found `<Bot> Guild` from their own purse. |
| `TortoiseBots.World.AltGuildAccept` | `0` | A player's own alt bots accept the owner's guild invite and sign the owner's charter; other invites are declined quietly. Off by default. |
| `TortoiseBots.World.GuildMail` | `1` | Bot guilds mail surplus gold and unused materials among their members. |
| `TortoiseBots.World.GuildMail.AllowMixedGuild` | `0` | Allows that mail in a guild that also holds real players. |
| `TortoiseBots.World.Pickpocket` | `1` | Rogues pick the pockets of nearby humanoids. |
| `TortoiseBots.World.Lockboxes` | `1` | Rogues open lockboxes they carry (keeping Thieves' Tools for the classic Pick Lock requirement), and a locked box in an open trade window's Do Not Trade slot. |
| `TortoiseBots.World.LockboxMail` | `1` | A lockbox a bot cannot open is mailed to a rogue in its own guild. |
| `TortoiseBots.World.Disenchant` | `1` | Enchanters break down disenchantable gear they carry. |
| `TortoiseBots.World.EnchantGear` | `1` | Enchanters apply their best permanent enchant to their own gear. |
| `TortoiseBots.World.Auction` | `1` | Free bots use the auction house (orders and, with `AiPlayerbot.AhMarketEnabled`, their own postings). |
| `TortoiseBots.Slice.EngineByDefault` | `0` | A bot that logs in runs the real bot engine instead of the follow/assist spike. |
| `TortoiseBots.Slice.RestHealthPct` / `RestManaPct` | `90` / `80` | The bars at which `.tb state` reports a bot as rested. |

### `AiPlayerbot.BotProfessionSpecializations`

Pool bots never run the exclusive quest chains that players use to pick a specialization, so the profession pass grants the branch spells directly once the skill reaches the quest gate: Goblin or Gnomish Engineering and Armorsmith or Weaponsmith at skill 200, the Swordsmith/Hammersmith/Axesmith masters under Weaponsmith at 200, and Dragonscale, Elemental or Tribal Leatherworking at 225. The spec-gated schematics, plans and patterns follow through the recipe's own required spell. Jewelcrafting exists as a trainer profession here, but ForeverCore's spell data has no Gemology or Goldsmith specialization spells, and Tailoring, Alchemy and Enchanting have none either, so those professions get no branch. The grant is idempotent and runs on login and level-up, after the skill growth that may have reached the gate.

**Values:** `0` off; `1` one branch per bot, picked by even/odd guid and never changed; `2` every branch (the shipped default). Only pool bots and hired companions are touched; real players and owned alts are not. The key keeps its `AiPlayerbot.` name although it lives in `tortoisebots.conf` with the other host-run keys.

### Free-bot party and guild switches in `aiplayerbot.conf`

A free bot runs a small social kit of its own: it can invite a nearby player, invite a guildmate, leave a dead party, and buy its guild tabard. These keys in `aiplayerbot.conf` decide the invites; `.reload config` re-reads them.

| Setting | Default | What it does |
| :--- | :---: | :--- |
| `AiPlayerbot.RandomBotInvitePlayer` | `0` | A free bot may invite a nearby real player into its party: once per five-second `often` step, within spell range, within two levels, when it leads and the party has room. The player must be ungrouped, not invited, not DND and on the same map. Off by default. |
| `AiPlayerbot.RandomBotGroupNearby` | `0` | The engine's bot-to-bot grouping switch. This build forms its own bot parties through `TortoiseBots.World.GroupQuests`, so the nearby row invites real players; the switch still decides how readily a free bot leaves a bot-led party it is only near (on, it stays; off, the `seldom` and AFK-leader rows may take it out). |
| `AiPlayerbot.RandomBotGuildNearby` | `1` | A free guild bot invites a guildmate into its party once per 20-second `random` step, and an unguilded real player it passes into its guild (when its rank holds the invite right and the guild is below `GuildMaxBotLimit`). |

### Pool bots and the real players' camps

`TortoiseBots.World.PoolShareMobs` keeps the pool from competing with the people playing in the world. It is off by default, and a running world that already has both a pool and real players in one zone turns it on with `1` and a config reload.

While it is on, a pool bot — a scheduled pool character with no owner, no master and no open guild order, never an owned alt, a hire or a bot grouped with a player — looks at the real players around it once a second:

- a player counts as working a camp only when he is really there for it: he has the mob tagged, he has been fighting at that spot for at least three seconds (the clock keeps running through up to ten seconds without a blow, so drinking between pulls still counts, and he may walk to the next mob while he drinks: a pull within `NearYd` of the last one is the same camp), or his open quests need the mob. Standing nearby, riding through, a fight shorter than that, and a fresh fight that moves along with him (more than 15 yards from where it began: a mob dragged down a road, a mounted pull) are not work and move no bot on the camps he passes. Once he has worked a camp for three seconds he may kite or chase inside it (up to `NearYd`);
- it opens no new fight on a mob within `NearYd` (30 yards) of a working player it is not grouped with, whatever that mob's faction;
- between `NearYd` and `FarYd` (60 yards) it also leaves a mob that player's open quests still need — a creature an incomplete kill objective names, or one whose loot holds a quest item he still needs — even while he is not fighting yet;
- it picks no grind spot within `FarYd` of such a working player, and leaves a spot it already holds once the player comes within `NearYd`; a bot that leaves a spot waits 30 seconds before it can be moved again, and it only leaves when another spawn point of that grind destination is free — otherwise it stays rather than idling;
- at a quest objective site the first `QuestSpotCap` (3) workers keep going — real players first, then companions (a bot with a real master, or an owner's alt), then pool bots, each by character id — and a pool bot that comes past the cap gives that objective up for `GiveUpSeconds` (600) and travels elsewhere.

The work is bounded per server tick: at most 512 online players have their row refreshed and at most 64 pool bots are asked about a held target each second, with the rest carried over, and every lookup reads a small map grid around the camp instead of the whole player list. A server with more than 512 players online, or more than 64 pool bots, takes a few seconds to go round the whole list: a position or a held target can be a few seconds old, and with 2000 pool bots each is asked about once every half minute or so. Real players are kept in a grid of their own, apart from the bots, and a pick looks at no more than 1024 grind points.

This is never self-defence: a mob already fighting the bot or its group is answered as before. Dungeons, raids, battlegrounds and arenas are never affected, and neither are quest givers, turn-ins, gathering nodes or a bot walking through a camp (it still fights what attacks it).

## Keys the Forever build does not act on

The generated [key census](../config-keys.md) lists every advertised key and whether a compiled part of the build reads it. The keys below are shipped in the Forever template or were carried over from the Turtle version, but nothing acts on them here, so setting one changes nothing. The table names what to use instead.

| Key | Why it does nothing / what to use instead |
| :--- | :--- |
| `AiPlayerbot.MinRandomBots` / `MaxRandomBots` | Population is the pool: `TortoiseBots.Pool.TargetOnline` and `TortoiseBots.Pool.MaxCharacters` above. |
| `AiPlayerbot.RandomBotAutologin` | The pool scheduler logs bots in; start it with `.tb pool start`. |
| `AiPlayerbot.RandomBotLoginAtStartup` | The pool schedule owns logins. |
| `AiPlayerbot.RandomBotAutoCreate` | Pool characters are made by `.tb pool create` and the pool's refill. |
| `AiPlayerbot.RandomBotPoolReset` | The reset is `TortoiseBots.Pool.Reset`, read only at world startup. |
| `AiPlayerbot.RandomBotAccountPrefix` | The pool creates its own accounts (the `TBPOOL<nnnn>` pattern). |
| `AiPlayerbot.RandomBotTimedLogout` | Nothing acts on it; the pool's session lengths decide logouts. |
| `AiPlayerbot.MaxRandomBotInWorldTime` | See `RandomBotTimedLogout`. |
| `AiPlayerbot.RandomBotMaxLevel` | The gear tables are capped by `RandomGearMaxLevel`. |
| `AiPlayerbot.minEnchantingBotLevel` | Gear enchanting comes from the profession upkeep (`TortoiseBots.World.EnchantGear`), not from a seed roll. |
| `AiPlayerbot.RandomBotEvenStartZones` | The pool's character composition decides race and start zone. |
| `AiPlayerbot.RandomBotStartZoneWeights` | See `RandomBotEvenStartZones`. |
| `AiPlayerbot.RandomBotFactionRatio` | Pool composition balances the factions. |
| `AiPlayerbot.AmmoStacksNonHunter` | There is no ammo kit on this build. |
| `AiPlayerbot.RandomBotFormGuild` | Founding guilds is `TortoiseBots.World.GuildForming`. |
| `AiPlayerbot.ProfessionsGrowWithLevel` | `TortoiseBots.AutoProfessions` grants the professions. |
| `AiPlayerbot.TradeActionExcludedPrefixes` | No chat line opens a trade window on this build: add-on language chat is dropped before it reaches a bot, and the only word-driven trade window stays owner tier. The list has nothing to filter, so `AiPlayerbot.PoolBotTradeMode` above is the switch that matters. |
| `AiPlayerbot.BotInstantFlight` | The instant-arrival shortcut it switched on is not implemented; a bot flies the real route. |
| `AiPlayerbot.AutoLearnQuestSpells` | Class-quest spells are `TortoiseBots.ClassQuestSpells`. |
| `AiPlayerbot.AutoLearnQuestSpellsAlts` | See `AutoLearnQuestSpells`. |
| `AiPlayerbot.AutoLearnTrainerSpells` | Class spells are `TortoiseBots.AutoLearnOnLevel`. |
| `AiPlayerbot.PetAutoTrainAlts` | See `PetAutoTrain`: pet training covers every bot the module trains. |
| `AiPlayerbot.RandomGearUpgradeEnabled` | Replaced: the spawn kit is `TortoiseBots.Pool.GearOnCreate`; level-up gear is `PoolGearTopUpOnLevel`. |
| `AiPlayerbot.RandomGearSeedEpicChance` | Replaced: the spawn kit uses the module's own quality mix and never includes epics. |
| `AiPlayerbot.RandomGearTabards` / `RandomGearTabardsChance` / `RandomGearTabardsReplaceGuild` | Replaced: the spawn kit never seeds a tabard. |
| `AiPlayerbot.RandomGearLoweringChance` | Replaced: the spawn kit's quality follows the level band and is never lowered by a roll. |
| `AiPlayerbot.AutoPickTalents` | Talents are `TortoiseBots.AutoTalentsOnLevel`. |
| `AiPlayerbot.CampEnabled` | Nothing acts on it: the camp action is not part of the build. The "stay at an inn hub" leisure trip still exists. |
| `AiPlayerbot.CampChancePct` | See `CampEnabled`. |
| `AiPlayerbot.CampNightChancePct` | See `CampEnabled`. |
| `AiPlayerbot.CampMinLevel` | See `CampEnabled`. |
| `AiPlayerbot.CampSitDurationSec` | See `CampEnabled`. |
| `AiPlayerbot.CampKeepRestedXp` | See `CampEnabled`. |
| `AiPlayerbot.CampJoinChancePct` | See `CampEnabled`. |
| `AiPlayerbot.CampJoinMinSec` | See `CampEnabled`. |
| `AiPlayerbot.CampJoinMaxSec` | See `CampEnabled`. |
| `AiPlayerbot.CampGreetChancePct` | See `CampEnabled`. |
| `AiPlayerbot.CampGreetCooldownSec` | See `CampEnabled`. |
| `AiPlayerbot.AllowIsolatedCustomStartingZones` | Lets bots use the zones listed in `IsolatedStartZones`. The default list is empty, so it changes nothing here. |
| `AiPlayerbot.IsolatedStartZones` | Comma-separated zone or area ids treated as isolated starting zones: the pool scatter and travel destination selection skip them unless `AllowIsolatedCustomStartingZones` is on, and a bot found standing in one triggers the death-relocation rule. That rule's own recovery destinations (the racial start, the home bind, and the validated level-fitting spot an older bot is moved to) are checked against the same list, by the destination's own zone and area ids where it has them and by the terrain of an already-loaded grid: a listed one is skipped, a destination nothing can place is skipped too, and the bot is not moved when none is usable, so a rescue never lands it back in the zone it is leaving. Character creation still uses the race's core start position. Empty by default. |
