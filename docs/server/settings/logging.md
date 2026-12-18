---
id: server-settings-logging
title: Logging & telemetry settings
category: server
summary: Configuration settings for the module's log category, bot log file, CSV event logs, per-bot action logs, action counts, healer and boss diagnostics, and run traces.
tags: [config, logging, telemetry, diagnostics]
relates_to:
  - server-dashboard
  - server-settings-performance
  - server-run-trace
---

# Logging & Telemetry Settings

These settings configure the module's own log output, the bot engine's CSV event files, per-bot action traces, action counters and run traces.

Two configuration files are involved:

- `tortoisebots.conf` holds the server-side switches (the module's log category, the dashboard). A `.reload config` applies changes here.
- `aiplayerbot.conf` holds the bot engine's settings. The engine reads it once, when it first starts a bot, so a change needs a server restart.

The live dashboard in this build uses the Go observability daemon (`tools/observability`; see [Dashboard](../dashboard.md)). The module feeds it with the `TortoiseBots.Dashboard.*` keys in `worldserver.conf.d/tortoisebots.conf`. The legacy `AiPlayerbot.Observability*` keys in `aiplayerbot.conf` change nothing: the engine-side emitter is switched off on this build.

> **Which bots these settings apply to.** Most of the files below are written by the bot engine. Every bot the pool logs in, and every character a player adds with `.bot add`, runs the engine. A bot a GameMaster logs in with `.tb login <character> <master>` runs it only with `TortoiseBots.Slice.EngineByDefault = 1` in `tortoisebots.conf`, or after `.tb engine <character> on`.

## Summary

| Setting | Default | What it does |
| :--- | :---: | :--- |
| [`Logger.tortoisebots`](#loggertortoisebots) | `3,Console Server` | The core log category for module lines (login/logout, the engine). |
| [`AiPlayerbot.BotLogFile`](#aiplayerbotbotlogfile) | empty | Sends the engine's own log lines to a separate file instead of the server log. |
| [`AiPlayerbot.AllowedLogFiles`](#aiplayerbotallowedlogfiles) | `bot_events.csv,deaths.csv` | Which CSV event logs the engine may write. |
| [`AiPlayerbot.LogRetentionDays`](#aiplayerbotlogretentiondays) | `3` | Days to keep packed CSV history. |
| [`AiPlayerbot.EnableActionLog`](#aiplayerbotenableactionlog) | `1` | Turns per-bot action log files on or off. |
| [`AiPlayerbot.ActionLogScope`](#aiplayerbotactionlogscope) | `commanded` | Which bots get an action log file. |
| [`AiPlayerbot.ActionLogMaxFileMB`](#aiplayerbotactionlogmaxfilemb) | `100` | Size at which one bot's log file is rotated. |
| [`AiPlayerbot.ActionLogMaxAgeDays`](#aiplayerbotactionlogmaxagedays) | `3` | Age at which old action log files are removed at server start. |
| [`AiPlayerbot.ActionCountsLog`](#aiplayerbotactioncountslog) | `0` | Writes cumulative action success/failure counts to CSV. |
| [`AiPlayerbot.MovementReasonLog`](#aiplayerbotmovementreasonlog) | `0` | Logs each point move of an out-of-combat grouped bot, rate-limited. |
| [`AiPlayerbot.HealerDiagnostics`](#aiplayerbothealerdiagnostics) | `0` | Writes healer snapshots and failed heal checks to `bot_events.csv`. |
| [`AiPlayerbot.RaidBossDiagnostics`](#aiplayerbotraidbossdiagnostics) | `0` | Writes boss threat samples, boss spell hits and cast cancels to `bot_events.csv`. |
| [`AiPlayerbot.CastEvents`](#aiplayerbotcastevents) | `0` | Writes how often each bot cast each spell, per window, to `bot_events.csv`. |
| [`AiPlayerbot.CastEventWindowSeconds`](#aiplayerbotcasteventwindowseconds) | `60` | Length of the window one `Cast` row counts. |
| [`AiPlayerbot.ReactionMetrics`](#aiplayerbotreactionmetrics) | `0` | Logs per-role GCD reaction latency buckets once a minute. |
| [`AiPlayerbot.RunTrace.Enabled`](#aiplayerbotruntraceenabled) | `0` | Allows a GM to record a party's run as a trace file. |
| [`AiPlayerbot.RunTrace.IntervalMs`](#aiplayerbotruntraceintervalms) | `500` | Milliseconds between two frames of a trace. |
| [`AiPlayerbot.RunTrace.Dir`](#aiplayerbotruntracedir) | `traces` | Folder for trace files, relative to `LogsDir`. |
| [`AiPlayerbot.RunTrace.MaxFileMb`](#aiplayerbotruntracemaxfilemb) | `64` | Size cap of one trace file. |

## Log destinations

### `Logger.tortoisebots`
The core log category that carries the module's own lines.
**Default:** `3,Console Server` · **Values:** `1` trace, `2` debug, `3` info, `4` warn, `5` error, plus the appenders · **Restart:** not needed (`.reload config` applies it)

<details>
<summary>How it works in detail</summary>

This setting lives in `tortoisebots.conf` and names the logger for everything the module writes through the core log: bot logins and logouts, the engine's messages, and the `slice: missing ...` warnings. Without a logger of its own the category would fall to the root logger, which only prints errors, so the module's information lines would not appear at all.

At `3` (info) the server log shows module warnings, module information, the periodic `BOTPERF` line, the `BOTSLOW` line of a slow bot step and the watchdog's `BOTHANG` line (see [Performance](performance.md#naming-the-step-behind-a-stall)). Set `4` to keep the watchdog's warnings without the informational `BOTSLOW` lines, or `5` to keep only errors (and hide both). The appenders are the usual ones from `worldserver.conf` (`Console`, `Server`).

</details>

### `AiPlayerbot.BotLogFile`
Sends the bot engine's own log lines to a separate file.
**Default:** empty (the core `tortoisebots` log) · **Values:** a file name · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When set, engine lines go to this file in the server's `LogsDir` (for example `bots.log`) instead of the server log, which keeps the server log readable on a busy realm. Empty keeps them in the module category.

`AiPlayerbot.BotLogDebug` (default `0`) additionally lets the engine's debug-level lines through to that file.

</details>

## CSV event logs

### `AiPlayerbot.AllowedLogFiles`
The CSV event logs the engine is allowed to write.
**Default:** `bot_events.csv,deaths.csv` · **Values:** comma-separated file names · **Restart:** needed

<details>
<summary>How it works in detail</summary>

- `bot_events.csv` holds behavioural rows: vendor, trainer, repair, mail and auction activity, revives, the breath watch (`BreathWatchSeen` while a bot is under water, `BreathWatchDue` and `BreathWatchSurface` when a surfacing happens), and the healer and boss diagnostic rows below.
- `deaths.csv` holds one row per bot death: position, killer and level, other attackers, and where the bot was travelling.
- `pvp_seek.csv` holds the open-world PvP seek-role grants and engagements (bot, target, level, map, zone).

Other diagnostic streams exist and are written only when their name is on the list, for example `travel_route_gate.csv` and `ghost_moves.csv`. The healer and boss diagnostic rows below need `bot_events.csv`. An empty value (`""`) turns off every CSV log; leaving the key out uses the two defaults.

Each file rotates once an hour and packs the previous piece into a `.csv.gz` (see `LogRetentionDays`). If a file cannot be opened, the server logs an error and retries after five minutes.

</details>

### `AiPlayerbot.LogRetentionDays`
How many days packed CSV history is kept.
**Default:** `3` · **Values:** days (`0` keeps everything) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A live CSV file holds one hour; when the hour changes it is packed into `<name>_<date>_<time>.csv.gz`. At server start, a log opened fresh also packs the previous run's file. Pieces older than this many days are deleted during packing. `0` disables the deletion.

</details>

## Per-bot action logs

### `AiPlayerbot.EnableActionLog`
Turns the per-bot action logs on or off.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With this on, eligible bots write a file named `<botname>_acc<account>_<timestamp>.log` with their decision, target and ability-evaluation lines. Which bots are eligible is set by `ActionLogScope`; `ActionLogMaxFileMB` rotates one file when it grows past the cap.

The files go to the server's `bots` folder: `<LogsDir>/bots` when `worldserver.conf` sets `LogsDir`, and `logs/bots` (next to the server binary, or one level up when it runs from `bin/`) when `LogsDir` is empty. The folder is created if it is missing, together with a missing `LogsDir`. If that folder cannot be created or a file in it cannot be opened (a file wearing the folder's name, a permission error, no space), the server log names the path and the reason once, and action logging pauses for five minutes before it tries again; a successful open ends the pause at once.

When the server shuts down, every bot is saved first and the action log stops writing before that save pass starts. The log never waits for the disk at shutdown: it does not flush or close its open files, and the operating system reclaims them when the process exits. A stalled or full disk therefore cannot delay a bot save or the shutdown, at the cost of the last few lines (including the end-of-log line) in files that were still open.

Old files are removed once per server start, not while the world runs: before any bot logs in, one pass deletes at most 500 files last written more than `ActionLogMaxAgeDays` days ago. There is no cleanup thread and no timer, and nothing is deleted after the world starts or during shutdown, so a slow or stalled log volume can delay that startup pass but never a bot save, the world tick or the exit. Only files named like the ones this log writes (`<botname>_acc<account>_<date>-<time>[-<n>].log`) are deleted; a folder, a link or any other file in `bots` is left alone. On Windows the pass deletes nothing (a path-based delete cannot be anchored to the folder it listed), so clean the folder with a scheduled task there. An external scheduled task (Linux `cron`, Windows Task Scheduler) is also the alternative when you want the folder cleaned while the server runs:

```
# daily: remove bot action logs untouched for 3 days
find /srv/wow/logs/bots -maxdepth 1 -type f -name '*_acc*_*-*.log' -mtime +3 -delete
```

The cleanup log line names how many files matched, how many were removed and how much space that freed.

Logging every bot at once produces gigabytes per day, so keep the scope narrow.

</details>

### `AiPlayerbot.ActionLogScope`
Which bots get an action log file.
**Default:** `commanded` · **Values:** `commanded`, `all`, `none` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

- `commanded` writes files only for bots in a group bound to a commander (`.tb master <bot|party> <commander>`). Masterless pool bots are skipped.
- `all` writes a file for every bot.
- `none` writes none.

An unknown word logs an error and uses `commanded`. The answer is re-checked every 15 seconds, so a bot that becomes commanded starts logging within that time and one that leaves closes its file.

</details>

### `AiPlayerbot.ActionLogMaxFileMB`
Size at which one bot's log file is rotated.
**Default:** `100` · **Values:** megabytes (`0` unlimited) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When a file reaches this size it is closed cleanly and logging continues in a new numbered file for the same character.

</details>

### `AiPlayerbot.ActionLogMaxAgeDays`
Age at which old action log files are removed at server start.
**Default:** `3` · **Values:** days (`0` keeps every file) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

One bounded pass runs while the world starts, before any bot logs in: it deletes files in the action log folder whose last write is older than this many days, oldest first, up to 500 files per start. A folder that is further behind drains over the next starts. The pass only deletes regular files named like the ones this log writes, opened through the folder's own handle (a symlinked folder is refused), and it is not scheduled again during the run: there is no thread, no timer, and no deletion at shutdown. Files a bot has open are not special-cased because no bot has logged in yet.

On Windows nothing is deleted; use Task Scheduler. An external cron job works on both platforms and can also clean while the server is running; see the `EnableActionLog` section for an example.

`0` disables the cleanup and keeps every file. The value is read at startup, so a change takes effect at the next server start.

</details>

## Counters and diagnostics

### `AiPlayerbot.ActionCountsLog`
Records how often each bot action runs and how often it succeeds.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With this on, every executed action is counted per class, and every five minutes a cumulative snapshot is appended to `logs/action_counts.csv` with the columns `utc_time,class,action,ok_count,fail_count`. The first snapshot of a run starts the file fresh.

To compare two windows, copy the file at the start and the end of a measurement and diff the counts:

```bash
cp logs/action_counts.csv /tmp/actions_early.csv
# wait 30+ minutes of active play
cp logs/action_counts.csv /tmp/actions_late.csv
python3 tools/action_counts_report.py /tmp/actions_early.csv /tmp/actions_late.csv --top 10
```

</details>

### `AiPlayerbot.MovementReasonLog`
Logs why an out-of-combat grouped bot moves.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With this on, each `MoveTo`/`MovePoint` an out-of-combat grouped bot issues writes one line to the bot log: bot name, action name, target map and point, distance from the bot, and how many moves were folded into the previous rate-limit window. At most one line per bot per second is written. This is a diagnosis switch and changes no movement decision.

</details>

### `AiPlayerbot.HealerDiagnostics`
Writes healer snapshots and failed heal attempts to `bot_events.csv`.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Only acts when `bot_events.csv` is allowed, and only for a grouped bot that is alive and has healing spells. At most every 10 seconds it writes one `HealState` row (mana, movement, casting, target health and range) and one `HealSkip` row when a heal was refused (out of range, no line of sight, no mana, moving, bad target). It reads the group only, never the world, and changes no decision.

</details>

### `AiPlayerbot.RaidBossDiagnostics`
Writes boss-fight diagnostics to `bot_events.csv`.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Only acts when `bot_events.csv` is allowed. The rows:
- `BossThreat`: the current victim and the top threat entries of an engaged raid boss, at most once every two seconds per boss.
- `BossSpellHit`: a supported spell-damage hit on a boss, with the health it was hit at.
- `CastCancel`: a module-side cast cancel, with the bot, the spell, how far the cast had got, the site, the target, and how far the bot had moved.

It is observation only; no cast, move or decision changes. Turn it off after collecting the capture you need.

</details>

### `AiPlayerbot.CastEvents`
Writes one `Cast` row per bot, spell, rank, target kind and combat state for each window to `bot_events.csv`, so the casts of a spec can be counted.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Only acts when `bot_events.csv` is allowed. A cast is counted when the core accepts it, so a cast that is cut short afterwards still counts. Self casts, casts on another unit, casts at a game object and casts on a spot on the ground are counted; pet abilities, opening locks and skinning are not. A stance or form the bot already wears when its engine starts is counted once, and a stance or form the core casts for the bot (a triggered cast, such as a Cast-When-Learned stance) is counted when it lands, so the form a warrior or druid runs in appears even though `PlayerbotAI::CastSpell` never made that cast; removing a form (caster form, remove shadowform) is an aura removal, not a cast, and is not counted. Casts of the same spell, rank, target kind and combat state fold into one count, and the row is written when the window ends (or at the bot's next update after the window ended, for a bot that stopped casting). A bot's open window is dropped when it logs out. All rows of one window are written in a single file write. Each bot's window is a little longer than the setting (up to a quarter, fixed per bot), so bots that begin casting together do not all write in the same moment. The role and the talent tree are read when a window opens (a changed forced role, or a rebuild of the bot's strategies such as a respec order or a new master, closes the window at once), so a respec shows from the next window on, and the level column is the level at the moment the row is written.

The row, after the usual columns (time, bot, event, position, race, class, level):

| Column | Content |
| :--- | :--- |
| `info1` | the spell name |
| `info2` | the spell id |
| `info3` | `rank=<n> target=<self\|ally\|enemy\|ground> combat=<0\|1>`; `rank=0` means the spell has no rank chain |
| `info4` | `role=<tank\|healer\|dps> spec=<talent tree>`, the tree the bot's kit plays (a forced tab or a forced role first, else the tree with the most spent points, else the class default), so a Retribution paladin ordered to heal reads `holy`; `spec=?` when the read fails |
| `info5` | `count=<casts in the window>` |

Example: `2026-12-08 21:04:11+00,Bot,Cast,"POINT(...)",1,8,34.00,"Frostbolt","116","rank=3 target=enemy combat=1","role=dps spec=frost","count=14"`.

Cost: a cast does one table lookup and one counter increment, and no file write. Rows come at most once per window for each distinct (spell, rank, target kind, combat) key a bot used, so a fighting caster writes about 4 to 8 rows a minute with the default window and a bot that is not fighting writes none. With 100 bots fighting all the time that is 400 to 800 rows (about 100 to 200 KB) a minute, many times what `bot_events.csv` holds without this key, which is why it ships off. Turn it on for a test box that measures spell use, and off again afterwards. `python3 tools/cast_coverage.py bot_events.csv` counts the rows per class and spec; with `--known-spells forever/data/spell-audit/class-spells.csv` (the spell audit's list, when it is in the tree) it also lists the learnable spells that never fired.

</details>

### `AiPlayerbot.CastEventWindowSeconds`
Length of the window that one `Cast` row counts. Each bot's window runs from this length to a quarter longer.
**Default:** `60` · **Values:** `10` to `3600` seconds (a value of `0` or less means `60`) · **Restart:** needed

A longer window gives fewer rows and a coarser time resolution.

### `AiPlayerbot.ReactionMetrics`
Logs per-role GCD gap latency buckets (`[REACTION] gcd`) once a minute to the `tortoisebots` server log.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Measures the elapsed time from when a bot's GCD (or longer cast/channel bar) finishes in combat until its next on-GCD cast is accepted by the core. Out-of-combat transitions, combat AI turns where nothing on-GCD was castable after the GCD ended, and stale gaps past 5000 ms are excluded from the latency stats and counted separately (`nocast`, `ooc`, `long`).

Once a minute, each active role (`tank`, `healer`, `dps`) with at least one measured sample writes one line:

`[REACTION] gcd role=<role> n=<samples> mean=<ms> max=<ms> b50=<n> b100=<n> b150=<n> b250=<n> b500=<n> gt500=<n> nocast=<n> ooc=<n> long=<n>`

Cost: when off (`0`), adds a single boolean check on accepted casts and AI turn ends with no aggregation or logging.

</details>

## Run traces

### `AiPlayerbot.RunTrace.Enabled`
Allows a GameMaster to record a party's run for offline scoring.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A run trace records a party's run as a `bt-trace` v1 JSONL file plus a `<run_id>.summary.json`. Start and stop it from the console or as a GameMaster:

```text
.tb trace start <run_id> [party [<leader>] | bot <Name>] [driver=<model>:<effort>:<run>]
.tb trace stop [<run_id>]
.tb trace status
```

With `0` the command answers that tracing is off, and a run in progress ends at the next tick. While no run is active the recorder costs almost nothing. Score a trace with `tools/trace_score.py`; the format is described in [Run trace](../run-trace.md).

</details>

### `AiPlayerbot.RunTrace.IntervalMs`
Milliseconds between two frames of a run trace.
**Default:** `500` · **Values:** `250` to `10000` (clamped) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A smaller interval gives a smoother trace and a bigger file.

</details>

### `AiPlayerbot.RunTrace.Dir`
Folder for run traces and their summaries.
**Default:** `traces` · **Values:** a path · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A relative path is under the server's `LogsDir`; an absolute path is used as given.

</details>

### `AiPlayerbot.RunTrace.MaxFileMb`
Size cap of one run trace file.
**Default:** `64` · **Values:** `1` to `1024` (clamped) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When the file reaches the cap the run ends with reason `size_cap`, and its end record and summary are still written.

</details>
