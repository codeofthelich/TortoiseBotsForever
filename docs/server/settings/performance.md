---
id: server-settings-performance
title: Performance & tick budget settings
category: server
summary: Configuration settings for AI time budgets, activity throttling, the world tick target, and core server tuning for large bot populations.
tags: [config, performance, tick, budget, optimization]
relates_to:
  - server-settings-world-population
  - server-dashboard
---

# Performance & Tick Budget Settings

These settings control how the bot engine schedules its work, how much CPU time bots may use per server tick, and a few core server settings that matter on a bot-heavy realm.

- Engine settings go in `aiplayerbot.conf`. The engine reads that file once, when it first starts a bot, so changing them needs a server restart.
- Core settings go in `worldserver.conf`. Those are the core's own settings; see its comments for the full description.

> **Which bots these settings apply to.** They shape the bot engine. Every bot the pool logs in, and every character a player adds with `.bot add`, runs the engine. A bot a GameMaster logs in with `.tb login <character> <master>` runs it only with `TortoiseBots.Slice.EngineByDefault = 1` in `tortoisebots.conf`, or after `.tb engine <character> on`.

The bot population is the main driver of CPU and memory use. When hosting hundreds or thousands of bots, the per-tick budgets below keep the world tick smooth.

## Summary

| Setting | Default | What it does |
| :--- | :---: | :--- |
| [`AiPlayerbot.Enabled`](#aiplayerbotenabled) | `1` | Master switch for the bot engine. |
| [`AiPlayerbot.DisableActivityPriorities`](#aiplayerbotdisableactivitypriorities) | `1` | Turns activity throttling off: every bot runs its AI fully. |
| [`AiPlayerbot.botActiveAlone`](#aiplayerbotbotactivealone) | `10` | Percentage of lone bots kept fully active when throttling is on. |
| [`AiPlayerbot.ForceActiveWhenNearPlayer`](#aiplayerbotforceactivewhennearplayer) | `0` | Keeps bots a human can see at full reaction rate. |
| [`AiPlayerbot.PoolTickBudgetUs`](#aiplayerbotpooltickbudgetus) | `22000` | Microseconds per world tick for pool bots. |
| [`AiPlayerbot.CombatTickBudgetUs`](#aiplayerbotcombattickbudgetus) | `15000` | Microseconds per world tick added to the pool budget. |
| [`AiPlayerbot.PoolBudgetWhenTickOverMs`](#aiplayerbotpoolbudgetwhentickoverms) | `0` | Only use the budgets when the previous tick was slower than this. |
| [`AiPlayerbot.TargetWorldTickMs`](#aiplayerbottargetworldtickms) | `100` | The tick length the self-tuning budget aims for. |
| [`AiPlayerbot.ValueRefreshAtInterval`](#aiplayerbotvaluerefreshatinterval) | `0` | Refreshes cached values at their full interval to save CPU. |
| [`AiPlayerbot.TravelPickBudgetUs`](#aiplayerbottravelpickbudgetus) | `4000` | Microseconds one bot may spend picking a travel destination per pass. |
| [`AiPlayerbot.AsyncTravelPartitions`](#aiplayerbotasynctravelpartitions) | `0` | Spreads travel destination searches over background work. |
| [`AiPlayerbot.GenerateTravelNodes`](#aiplayerbotgeneratetravelnodes) | `1` | Builds the bot travel network once, when its tables are empty. |
| [`AiPlayerbot.TravelGraphBuildPause`](#aiplayerbottravelgraphbuildpause) | `5` | Milliseconds slept every 50 nodes of that one-time build. |
| [`AiPlayerbot.IterationsPerTick`](#aiplayerbotiterationspertick) | `100` | Action evaluations a bot may do per tick, per queued action. |
| [`AiPlayerbot.MaxWaitForMove`](#aiplayerbotmaxwaitformove) | `3000` | Milliseconds a move may take before it is given up. |
| [`AiPlayerbot.FailedActionRetryBase`](#aiplayerbotfailedactionretrybase) | `250` | First retry delay after an action fails, in milliseconds. |
| [`AiPlayerbot.FailedActionRetryMax`](#aiplayerbotfailedactionretrymax) | `2000` | Longest retry delay after repeated failures. |
| [`AiPlayerbot.FailedActionCacheTtl`](#aiplayerbotfailedactioncachettl) | `30000` | Milliseconds a failed-action record is kept. |
| [`AiPlayerbot.FailedActionCacheMaxEntries`](#aiplayerbotfailedactioncachemaxentries) | `64` | Failed actions remembered per bot. |
| [`AiPlayerbot.LogInGroupOnly`](#aiplayerbotlogingrouponly) | `1` | Restricts detailed per-action logging to grouped bots. |
| [`AiPlayerbot.PerfSlowStepMs`](#aiplayerbotperfslowstepms) | `250` | Writes one line when a single bot's update step takes longer than this. |
| [`AiPlayerbot.PerfWatchdogMs`](#aiplayerbotperfwatchdogms) | `5000` | Names the work a stalled module pass is in, every 5 s while it lasts. |
| [`AiPlayerbot.FarTeleportAcksPerPass`](#aiplayerbotfarteleportacksperpass) | `0` | Bot far-teleport acknowledgements one pass may run (`0` = all); a diagnostic stagger lever. |

### Core settings (`worldserver.conf`)

| Setting | Default | What it does |
| :--- | :---: | :--- |
| [`PlayerSaveInterval`](#playersaveinterval) | `90000` | How often characters are saved, in milliseconds. |
| [`GridUnload`](#gridunload--basemaploadallgrids) | `1` | Unload unused grids to save memory. |
| [`BaseMapLoadAllGrids`](#gridunload--basemaploadallgrids) | `0` | Load every grid of the base maps at startup. |
| [`Respawn.DynamicMode`](#respawn-dynamicmode) | `1` | Scale respawn timers with the number of players in the zone. |

## Bot scheduling and budgets

### `AiPlayerbot.Enabled`
Master switch for the bot engine.
**Default:** `1` · **Values:** `0` the engine does not start, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With `0` the engine never starts. Bots still log in, but with no engine a bot that has a master only follows it on the module's simple follow/assist behaviour, and a masterless bot stands where it is. None of the AI settings on this page or in the other bot settings pages applies. The server log says the engine configuration was not loaded and why.

This is not the module's on/off switch; that is `TortoiseBots.Enable` in `tortoisebots.conf`.

</details>

### `AiPlayerbot.DisableActivityPriorities`
Turns activity throttling off.
**Default:** `1` · **Values:** `0` throttling on, `1` every bot fully active · **Restart:** needed

<details>
<summary>How it works in detail</summary>

- `1`: every bot's AI runs at full speed whether or not a human is nearby. Bots level, gather and fight on their own schedule.
- `0`: bots far from humans and not in combat run their AI less often. Bots with a real player master, in combat, in an instance, in a battleground, or visible to a player always run fully.

Every bot stays logged in either way; only the AI update rate changes. The project's default is full activity.

</details>

### `AiPlayerbot.botActiveAlone`
Percentage of lone bots kept fully active when throttling is on.
**Default:** `10` · **Values:** `0` to `100` percent · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Only used with `DisableActivityPriorities = 0`. It sets the share of bots that are alone (no player nearby, empty zone) allowed to run a full update; that subset rotates slowly, about 1 % per minute, so the work spreads across the pool over time.

</details>

### `AiPlayerbot.ForceActiveWhenNearPlayer`
Keeps bots a human can see at the full reaction rate.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A bot a player can see already runs its main AI at full rate. This flag additionally lets its reaction engine run fully while visible with throttling on. It does nothing while `DisableActivityPriorities = 1` (the default).

</details>

### `AiPlayerbot.PoolTickBudgetUs`
Microseconds of each world tick reserved for pool bots.
**Default:** `22000` · **Values:** microseconds (`1000` to `100000`, or `0`) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Bots with a real player master and owned bots run first, every tick, and never count against this budget. Masterless pool bots share the rest of the pass under the combined budget (`PoolTickBudgetUs + CombatTickBudgetUs`, 37 ms at the defaults). The budget is checked before each bot, so a pass can overshoot by at most one bot; the bot the budget cut becomes the first of the next pass, so no bot waits two rounds. A due bot whose own AI delay has not run out yet is a poll: it takes no slot from this budget and keeps its next due time, so it is served on the first pass after the delay expires. A poll still runs the engine update (wake-ups, facing, reactions) at its situation's cadence, without the host's per-visit work.

Setting this to `0` switches the whole budget off. See also `TargetWorldTickMs` for the self-tuning controller that may lower the effective budget.

</details>

### `AiPlayerbot.CombatTickBudgetUs`
Microseconds added to the shared pool budget per world tick.
**Default:** `15000` · **Values:** microseconds (`1000` to `100000`, or `0`) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The second half of the combined pool budget. The two values are added; there is one budget, and the turn queue already serves bots in combat first (400 ms tolerance against 3 s for the rest), so this setting only makes the pool's share larger, not a separate combat queue. `0` switches the whole budget off, like `PoolTickBudgetUs = 0`.

</details>

### `AiPlayerbot.PoolBudgetWhenTickOverMs`
Only apply the budgets when the previous world tick was slower than this.
**Default:** `0` · **Values:** milliseconds (`0` = every tick) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

- `0`: the budgets apply on every tick; the self-tuning controller gives unused budget back on healthy ticks.
- `> 0`: the budgets only engage when the previous tick took longer than this (for example `150`).

</details>

### `AiPlayerbot.TargetWorldTickMs`
The world tick length the self-tuning budget aims for.
**Default:** `100` · **Values:** milliseconds (`0` disables the controller) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The controller smooths the measured world tick over about eight ticks and moves the effective budgets:

- Over `TargetWorldTickMs + 10 ms`, and only when the pool's own turns are what keep the tick over the line, both budgets shrink to 70 % per tick. If the core and the other services alone keep the tick over, the budgets hold instead of starving bots.
- At or under the target, both budgets grow back by 1 ms per tick, up to the configured ceilings.
- Neither budget goes below 2 ms.

Setting this to `0` locks the budgets to their configured ceilings.

</details>

### `AiPlayerbot.ValueRefreshAtInterval`
Refreshes cached AI values at their full interval instead of half.
**Default:** `0` · **Values:** `0` half interval, `1` full interval · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Bots read the world through cached values. By default a value with a 2-second interval is refreshed every second. With this on, it refreshes every 2 seconds, which cuts recalculation work.

Values that sense the fight (attackers, aggro, possible targets, hazards, boss target, AoE heal, enemy players), the free-move values and the grind target keep the faster refresh whatever this says, because the bot's reactions depend on them.

</details>

### `AiPlayerbot.TravelPickBudgetUs`
Microseconds one bot may spend picking a travel destination per AI pass.
**Default:** `4000` · **Values:** microseconds (`0` = no limit) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Long-distance travel is chosen by scoring candidate destinations. When the search has used this much time, it pauses and resumes on the bot's next pass, so one expensive pick cannot stall the world tick. `0` runs the whole search in one go.

</details>

### `AiPlayerbot.AsyncTravelPartitions`
Runs travel destination searches as background work.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With this on, the search over map partitions runs asynchronously instead of on the world thread. Off by default; the search is bounded by `TravelPickBudgetUs` either way.

</details>

### `AiPlayerbot.GenerateTravelNodes`
Builds the bot travel network once, when the travel tables are empty.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

On a fresh database the travel-node tables are empty. With this on, the module builds the network during server startup, before bots log in: nodes at start areas, flight masters, innkeepers, spirit healers, instance entrances, boats, zeppelins, zone centres and portals, linked by pathfinding over the extracted navigation mesh, with unreachable clusters pruned. A race's start node is never pruned: when it sits in a cluster too small to keep, its own node stays and is walk-linked to the nearest node that survived, and a saved graph that lacks a race's start node gets it back the same way on the next start, without a rebuild. The build takes minutes: the server prints a notice not to stop the server while building, logs progress by finished node with the pairs it tried and an estimate of the time left, and once a non-empty graph is saved confirms that later starts just load it (or reports an empty result if nothing survived pruning so the next start will build again).

The one-time build is the heaviest thing the module ever does, and it runs on a single thread on purpose: it reads navigation-mesh and terrain data for every map with a node, which on a small server is minutes of disk work. To keep the box usable meanwhile it runs at idle CPU and disk priority, and it holds only a bounded working set of that data (a map's tiles are released when the map is finished), so the server's memory does not grow with the number of maps. A first run on a 4-core machine with a spinning disk can still take a while; later starts only load the saved graph in seconds. The network itself is not saved until the build ends, so stopping the server midway discards it and the next start builds again.

`0` skips the build: bots use the saved tables if they exist, or move directly when they are empty too.

</details>

### `AiPlayerbot.TravelGraphBuildPause`
Milliseconds slept every 50 finished nodes of the one-time travel-graph build.
**Default:** `5` · **Values:** milliseconds (`0` to `1000`; `0` disables the pause) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Only the first-boot build (`GenerateTravelNodes`, when the travel tables are empty) reads this. It sleeps this long after every 50 finished start nodes, letting a very small or shared server answer other work between chunks of pathfinding. The build already runs at idle CPU and disk priority and releases each map's map data when it moves on, so the pause is a manual extra on top, not the thing that keeps the server alive.

`0` makes the build run without pausing. A larger value (for example `50` on a 2-core VPS with other services) stretches the one-time build but leaves the box responsive. Later starts, which only load the saved graph, ignore it.

</details>

### `AiPlayerbot.IterationsPerTick`
How many candidate actions the engine may evaluate per tick.
**Default:** `100` · **Values:** integer · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The engine multiplies this by the number of queued actions and halves it for minimal moves. It stops a long chain of "action not applicable" evaluations from running away in one tick.

</details>

### `AiPlayerbot.MaxWaitForMove`
Milliseconds a movement may take before the bot gives up on it.
**Default:** `3000` · **Values:** milliseconds · **Restart:** needed

<details>
<summary>How it works in detail</summary>

If a move has not arrived within this time, the move action expires and the bot can pick another target or recalculate its path. It also caps how long the bot waits on a travel move.

</details>

### `AiPlayerbot.FailedActionRetryBase`
First retry delay after an action fails.
**Default:** `250` · **Values:** milliseconds (`0` to `2000`; `0` disables the back-off) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When a low-priority background action fails out of combat (an unreachable node, a vendor out of sight), the bot waits this long before trying again, then doubles the wait on each further failure. Combat, reaction triggers, explicit orders, packets and player-owned bots are never delayed.

</details>

### `AiPlayerbot.FailedActionRetryMax`
The longest such delay.
**Default:** `2000` · **Values:** milliseconds (`0` to `10000`, at least the base) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Caps the doubling so a persistently failing action still gets retried now and then instead of burning CPU on every tick.

</details>

### `AiPlayerbot.FailedActionCacheTtl`
How long one failed-action record is kept.
**Default:** `30000` · **Values:** milliseconds (`1000` to `300000`) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

After this time without a new failure the record is dropped, so the action starts from the base delay again.

</details>

### `AiPlayerbot.FailedActionCacheMaxEntries`
How many failed actions one bot remembers.
**Default:** `64` · **Values:** `1` to `256` (clamped) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Bounds the memory the back-off takes per bot; the oldest entry is dropped when the cache is full.

</details>

### `AiPlayerbot.LogInGroupOnly`
Writes detailed action lines only for bots in a party.
**Default:** `1` · **Values:** `0` all bots, `1` grouped bots only · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With this on, the engine's per-action detail log lines are written only for bots that are in a group; masterless pool bots are left out. This gates the engine's log output, not the per-bot action log files described in [Logging](logging.md).

</details>

### Commanding a bot party

The GameMaster surface needs no setting: a GameMaster binds a party of up to five bots to a commander with `.tb master <bot|party> <commander>` and then gives orders with `.tb cmd` from anywhere: `move`, `walk`, `pull`, `pullback`, `attack`, `interrupt`, `focus`, `stay`, `follow`, `hold`, `loot`, `open`, `use`, `place`, `rally`, `fallback`, `resume`, `flee`, `guard` and the tactical toggles. The orders name their target by GUID or a 3D point, so the commander needs neither the group nor the bots in sight.

A player binds its own characters with `.bot commander bind` (see [Commander](../../play/commands/commander.md#player-commander-bot)). That surface is gated: the Remote shape needs `AiPlayerbot.RemoteCommander = 1` (default `0`), and the in-party shape needs `RemoteCommander` or `AiPlayerbot.DungeonSelfClear = 1`. `.bot commander view on` adds the perception feed: one `TBM:VIEW` frame every `AiPlayerbot.RemoteCommanderViewMs` (250 to 60000, default `1000`), read from the bots' own cached values and sent to that one commander, so it costs nothing while no binding has the view on.

## Core server settings (`worldserver.conf`)

The core's own configuration file. These few settings matter most on a bot-heavy realm; the file's comments describe each one fully.

### `PlayerSaveInterval`
How often characters are saved, in milliseconds.
**Default:** `90000` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Saving hundreds of active bots every 90 seconds can produce write spikes. Raising the interval spreads the writes out; the trade-off is that a crash loses up to that much progress. The core saves a character on logout regardless.

</details>

### `GridUnload` / `BaseMapLoadAllGrids`
Whether unused grids are unloaded, and whether the base maps are loaded whole at startup.
**Defaults:** `GridUnload = 1`, `BaseMapLoadAllGrids = 0` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Roaming bots move between grids all day. With `GridUnload = 1` the core frees a grid no one is in and loads it again on the next visit. On a server with enough RAM, `GridUnload = 0` plus `BaseMapLoadAllGrids = 1` keeps everything loaded: the core's own comment puts the cost at around 5 GB of memory and a longer startup, in exchange for no reload stalls when bots move around.

</details>

### `Respawn.DynamicMode`
Scales creature respawn timers with the number of players in the zone.
**Default:** `1` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

On Forever this covers gathering nodes, quest targets under 30 minutes and the open-world combat creatures of the dynamic spawn groups. With a bot population, starting zones and popular camps are cleared quickly, and the dynamic scaling is what keeps them stocked. `0` turns it off; `Respawn.DynamicRateCreature` sets how many players are "normal" for the scaling.

</details>

## The BOTPERF line

While the module is enabled (`TortoiseBots.Enable = 1` in `tortoisebots.conf`), it writes one performance line to the `tortoisebots` log about every 30 seconds of world tick time:

```text
TortoiseBots: BOTPERF passUs=<us> maxUs=<us> ticks=<n> coreMs=<ms> bots=<n> engines=<n> owned=<n> mastered=<n> free=<n> pool=<n> paths=<n> travel=<n> worst=<phase>/<step>/<detail>:<ms>
```

<details>
<summary>Field reference</summary>

- `passUs`: average cost of the module's world-tick pass, in microseconds.
- `maxUs`: the worst single pass in the window.
- `ticks`: world ticks in the window.
- `coreMs`: average world tick minus the bot pass: the share spent by the core and other services, which cutting bots cannot reduce.
- `bots`: bots in the module's table.
- `engines`: bots running the bot engine.
- `owned`: bots logged in for a player as their own character.
- `mastered`: bots currently following a master.
- `free`: masterless bots (the pool).
- `pool`: bots counted as the pool.
- `paths`, `travel`: the most navigation-mesh (`pathfind`) and travel-graph (`travel`) calls any one completed module pass made in the window. Both are counted only while `AiPlayerbot.PerfSlowStepMs` or `AiPlayerbot.PerfWatchdogMs` is on.
- `worst` shows the slowest completed pass as `<phase>/<step>/<detail>:<ms>`, or `-` before the first pass ends. The milliseconds cover the whole pass. The name identifies its longest uninterrupted stretch of work, including `pass/botmgr/-` for time between bots.

  Nested work gets its own time. If an action spends 25 ms preparing, 40 ms in `pathfind` and another 25 ms finishing, `worst` names `pathfind` when those are the longest stretches in the pass. The two parts of the action count separately.

**Reading it:** a high `passUs` with a lot of `pool` bots means the module is doing a lot of AI work; a high `coreMs` means the bottleneck is elsewhere in the server. If bots feel slow, raise `PoolTickBudgetUs` first, or run fewer bots.

</details>

## Naming the step behind a stall

`BOTPERF` says a window was slow, not what made it slow. One world-thread window of several seconds inside the module pass is usually a few single huge bot steps. Two lines name them:

```text
TortoiseBots: BOTSLOW ms=4210 bot=Karg guid=1234 map=389 phase=engine step=action detail=reach_melee
TortoiseBots: BOTHANG ms=8120 bot=Karg guid=1234 map=389 phase=engine step=pathfind detail=follow
```

- **`BOTSLOW`**: one bot's update step, or one piece of work inside it, took more than `AiPlayerbot.PerfSlowStepMs`. At most one line per bot per 10 seconds, so a bot repeating the same slow step does not flood the log.
- **`BOTHANG`**: the module's whole pass has been running longer than `AiPlayerbot.PerfWatchdogMs`. One line as soon as it is seen, another every 5 seconds while the pass lasts. The watchdog is the module's own thread and reads only the published marker, so it still answers while the world thread is stuck; the core's own freeze detector (60 seconds) is then never the first thing to report the stall.

The fields are the same in both lines:

| Field | Meaning |
| :--- | :--- |
| `ms` | The time the named work took (`BOTSLOW`) or the pass's elapsed time (`BOTHANG`). A `BOTSLOW` line with `step=total` names no work: `phase`, `step` and `detail` are `-` because it is the whole step's time, its pieces each having stayed under the threshold. |
| `bot`, `guid`, `map` | The bot the world thread was in. `-` when the stall is between bots. |
| `phase` | `session`, `login`, `master-away`, `entry`, `think`, `errands`, `engine` or `pass`; `-` on a `step=total` line, which names no work. |
| `step` | What was running: `session`, `ai`, `deliver`, `values`, `triggers`, `check`, `action`, `pathfind`, `travel`, `movement`, `walk`, `tick`, `total`, `worldport`, `teleport-hook`, `teleport-near`, `map-changed`, `brain-build`, `reset`, or `botmgr` and the pass's service names (`hire`, `altbots`, `abandoned`, `pool-reset`, `passing-buffs`, `pool-scheduler`, `pool-create`, `lineage`, `bg`, `ahbot`, `dashboard`, `resistgear` and the services after them) for the parts of the pass outside a bot. |
| `detail` | What the named work was doing: the action the engine ran (spaces become `_`), the bot state at the tick (`combat`, `non_combat`, `dead`, `reaction`), the entry phase, or `tick` for a session's own bookkeeping. |

So `phase=engine step=action detail=follow` is an engine action walking the bot, and `step=pathfind` inside it is the navigation-mesh query that action made. A stall in the login burst of a cold start reads `phase=login`.

Work inside a step is nested, not spliced: a navigation-mesh query made by an action is timed as part of that action, so a slow action with a quick query in the middle is still named with its whole duration. A query that is itself slow is named as `pathfind` when it ends, and the action around it keeps its own time.

**Map entry.** A bot acknowledges a far teleport inside the module pass. That acknowledgment has two halves, and the first arrival on a map makes the core create the map and load its grids, vmaps and mmaps tiles. When either half takes longer than `AiPlayerbot.PerfSlowStepMs`, one line names it and says whether the map object existed before the acknowledgment:

```text
TortoiseBots: BOTSLOW bot=Karg step=worldport map=369 instance=0 created=1 ms=1980
TortoiseBots: BOTSLOW bot=Karg step=teleport-hook map=369 instance=0 created=0 ms=320
```

`created=1` means the core had no map object under that map and instance before the acknowledgment: the world thread paid the core's own map and grid load, not module work. A same-map acknowledgment is marked `step=teleport-near`; `map-changed`, `reset` and `brain-build` name the other work that runs on landing. The line shares the one-per-bot-per-10-seconds rate limit with the other `BOTSLOW` lines.

Both lines go to the `tortoisebots` log category (see [Logging](logging.md)). Keep them while investigating a stall, then set the keys to `0` to stop them. The map-entry lever `AiPlayerbot.FarTeleportAcksPerPass` is below.

### `AiPlayerbot.PerfSlowStepMs`
Milliseconds above which one bot's update step writes a `BOTSLOW` line.
**Default:** `250` · **Values:** milliseconds (`0` off) · **Restart:** not needed (`.reload config` applies it)

<details>
<summary>How it works in detail</summary>

Each bot's update step is timed on the world thread. The threshold applies to that one bot, not to the pass: a pass with sixty lively bots stays quiet while one bot that spent 4 seconds in a path query writes one line. The line names the piece of work that was running while the time went: every change of work closes the previous span, and a span over the threshold writes its line there, so a long action followed by cheap bookkeeping still names the action instead of the bookkeeping. Work done inside a span (a navigation-mesh query inside an action) is timing of that span, so a quick query cannot hide a slow action behind two short halves. A step whose pieces each stayed under the threshold but together went over writes one line at its end with `step=total`: the step's time, not the cheap work it ended in. A bot writes at most one line per 10 seconds.

`0` stops the timing and the line.

</details>

### `AiPlayerbot.PerfWatchdogMs`
Milliseconds the module's pass may run before the watchdog writes a `BOTHANG` line.
**Default:** `5000` · **Values:** milliseconds (`0` off) · **Restart:** not needed (`.reload config` applies it)

<details>
<summary>How it works in detail</summary>

The pass is one world-tick call of the module: the bot updates and the module's other world services. A module-owned thread checks it every half second. Once it has run past this threshold the watchdog writes one line with the published marker (the bot and the work the world thread was in), then one more every 5 seconds until the pass returns. The defaults leave eleven lines before the core's 60-second freeze detector ends the server, which is the point: the log names the stuck step instead of only the hang.

The watchdog reads atomics and the marker (a seqlock) only. It takes no lock, reads no container and touches no world state, so it keeps reporting while the world thread is stuck.

`0` stops the watchdog; the thread is started with the world either way and stays idle.

</details>

### `AiPlayerbot.FarTeleportAcksPerPass`
How many bot far-teleport acknowledgments one module pass may run.
**Default:** `0` (every ack runs at once, today's behaviour) · **Values:** `0` or `1..20` · **Restart:** engine config load

<details>
<summary>How it works in detail</summary>

The first bot into a map makes the core create it and load its grids, vmaps and mmaps tiles; when a whole party is teleported at once, every bot pays that load in one world tick. At `1`, the bots that are waiting acknowledge one per module pass: each waiting bot stays `IsBeingTeleported`, so its engine stays idle, and the acks run in the order they became due. The total time until everyone is in the map is a little longer; the worst single tick is the point. The `step=worldport ... created=1` `BOTSLOW` line (above) shows the cost being spread.

The key is read when the engine config loads (`aiplayerbot.conf`); changing it needs a restart. It is an A/B lever for diagnosing a stall, not a setting to leave on: `0` is the normal server.

</details>
