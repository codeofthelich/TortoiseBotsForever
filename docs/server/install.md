---
id: server-install
title: Building, Installing & Updating TortoiseBots
category: server
summary: How to build the module for ForeverCore, install its configuration and database files, enable the bot engine, and check the running build.
tags: [server, install, build, cmake, compile, update, version]
relates_to:
  - server-configuration
  - server-bot-pool
  - server-dashboard
---

# Building, Installing & Updating TortoiseBots

TortoiseBots compiles as an in-tree module for **ForeverCore**, a TrinityCore-based server. Unlike the Turtle WoW build, the module has two layers:

- the session, host services, pool and `.tb` commands, which always build;
- the legacy bot engine, which builds only with `TORTOISEBOTS_SLICE1=ON`. Without it bots have no brain and `.bot` is unknown to the core.

The pinned core commit is in `forever/PINNED_CORE`. The module does not patch the core: it uses the public game API and `ScriptMgr` hooks.

For what the settings mean, see [How configuration works](configuration.md).

## Prerequisites

A working build environment for the pinned ForeverCore checkout (CMake, a C++ compiler, MySQL client libraries). Build the server itself first; the module is one more static library in that build.

## Quick build

From the root of the ForeverCore checkout:

### 1. Put the module in the tree

```bash
git clone https://gitlab.com/tortoisebots/TortoiseBots.git src/modules/TortoiseBots
```

The core discovers it through `trinity_add_module`; no core file is edited.

### 2. Configure

```bash
cmake -S . -B build \
  -DBUILD_TORTOISEBOTS=1 \
  -DTORTOISEBOTS_SLICE1=ON
```

| CMake option | Default | Purpose |
| :--- | :---: | :--- |
| `BUILD_TORTOISEBOTS` | OFF | Builds the module at all. |
| `TORTOISEBOTS_SLICE1` | OFF | Also builds the legacy bot engine, the engine's config and `.bot`. OFF gives the session/host-only module. |
| `BUILD_PLAYERBOT_V2` | OFF | Must stay OFF: the configure stops when both bot systems are asked for. |
| `BUILD_FOREVER_LUA` | OFF | Builds the module's provider for the ForeverLua engine. It needs the `ForeverLua` module beside this one (`src/modules/ForeverLua`), otherwise configure stops with the expected path. |
| `TORTOISEBOTS_DEBUG_INFO` | OFF | Compiles the module with debug info (`-g`) for backtraces. |
| `TORTOISEBOTS_DASHBOARD_DOWNLOAD` | ON | Downloads this module's release dashboard for the platform, checks its published SHA-256 and installs it next to `worldserver` together with the generated zone art. OFF: install the program by hand. |

### 3. Build and install

```bash
cmake --build build -j"$(nproc)"
cmake --install build
```

## Configuration files

The install writes the module's templates and never overwrites a live file:

| File | Installed from | Read by |
| :--- | :--- | :--- |
| `worldserver.conf.d/tortoisebots.conf` (rename the installed `.dist`) | `forever/conf/tortoisebots.conf.dist` | The module itself (`TortoiseBots.*` keys: enable, pool, battleground, dashboard, automation, player commands). |
| `aiplayerbot.conf` | `forever/conf/aiplayerbot.conf.dist`, only in a `TORTOISEBOTS_SLICE1` build | The legacy engine, at engine start, from **the same folder as `worldserver.conf`**. The installed `.dist` is a template; the deployment copies it next to `worldserver.conf` as `aiplayerbot.conf`. |

- `TortoiseBots.Enable` ships as `1`, and so do the pool (`TortoiseBots.Pool.Enable = 1`, `TargetOnline = 20`) and the battleground fill (`TortoiseBots.Bg.Enable = 1`): a fresh install of the engine build creates its pool characters and logs them in on the first start. [First start](configuration.md#first-start) lists the switches and how to turn a service off.
- The engine's `aiplayerbot.conf` is read through the engine's own config reader, not the core's. If it is missing, the server logs `TortoiseBots: engine configuration not loaded (...)` and the next engine start tries again.
- `AiPlayerbot.RunTrace.Enabled = 0` is off by default because it writes a file trace; see [Run trace](run-trace.md).

### Dashboard program and map art

With `TORTOISEBOTS_DASHBOARD_DOWNLOAD` on (the default), the configure fetches the platform's dashboard program from this module's latest release into `build/tortoise-observability/`, compares it with the release's `tortoise-observability-sha256.txt`, and the install writes it next to `worldserver`. A `worldserver` started from the build folder finds the downloaded program as well. Without a network the configure warns once and continues: the install then leaves the dashboard out and the server runs without it.

Zone map pictures and item icons come from the ForeverCore art set generated into `<parent of the core>/data/forever-art` (see [Map artwork](dashboard.md#map-artwork); `-DTORTOISEBOTS_DASHBOARD_ART_DIR=<folder>` names another folder). The install writes it as `forever-art` beside the program, where the dashboard looks first, so the Map tab and the item icons need no folder setting. `TortoiseBots.Dashboard.ArtDir` still points the auto-started dashboard at a different folder.

To install the program yourself instead, configure with `-DTORTOISEBOTS_DASHBOARD_DOWNLOAD=OFF` and follow the manual build in [Observability dashboard](dashboard.md#manual-build-fallback). A mirror or pinned release goes through `-DTORTOISEBOTS_DASHBOARD_RELEASE_URL=<base URL>`; that folder must hold the platform's program and `tortoise-observability-sha256.txt`.

## Database

The module ships SQL in two folders, both idempotent and both delivered by the core's updater or by hand:

| Folder | Contents |
| :--- | :--- |
| `forever/sql/world/` | Dungeon plan tables and plan rows, boss rows, spec weight scales, travel-node tables, the zone-level cache, the named-location table with its fishing spots and Alterac Valley points, the bot text table and the help-topic table. |
| `forever/sql/characters/` | Module tables: pool registry and reset state, commander bindings, guild orders and guild bot rank, disenchant queue, AI value store, custom strategies, per-character flags (the add-on hint's "told once" row), resist-gear holds. |

### Delivering it through the core updater

1. Copy `forever/sql/world/` to `<SourceDirectory>/sql/tortoisebots/world/` and `forever/sql/characters/` to `<SourceDirectory>/sql/tortoisebots/characters/`.
2. Once per database, add the include row:
   ```sql
   INSERT INTO updates_include (path, state) VALUES ('$/sql/tortoisebots/world', 'RELEASED');
   INSERT INTO updates_include (path, state) VALUES ('$/sql/tortoisebots/characters', 'RELEASED');
   ```
   The first row goes into the world database, the second into the characters database.
3. Restart the worldserver. The updater applies every file it has not seen (or whose hash changed) in file-name order.

`forever/sql/world/2026_11_30_00_tortoisebots_named_locations.sql` must be applied: it creates `ai_playerbot_named_location` and loads the 52,766 fishing spots and the 17 Alterac Valley points. A bot decides where to fish from those rows. Without the file the travel manager finds no fish rows, logs `No persisted fish locations` and names this migration, and pool bots only fish the water around them.

### Applying a file by hand

On a server without the include rows, run the file against the right database, for example:

```bash
mysql -u USER -p world < forever/sql/world/2026_11_20_00_tortoisebots_plans.sql
mysql -u USER -p characters < forever/sql/characters/2026_11_20_01_tb_pool.sql
```

Most SQL files do not name their database in their statements, so always pipe each file into the right database (`world` or `characters`). Only the travel-node and zone-level files name `world` themselves.

**Self-created tables.** Several character tables are also created by the module itself the first time the feature is enabled, when the database user may create tables: the pool tables, the commander binding, the guild bot rank, the disenchant queue, the AI store and the add-on hint flags. That path is for a server whose user may not. A missing table disables that feature with one logged line (the add-on hint keeps working, once per server run); it never aborts the server.

## Checking the build

| Where | What you should see |
| :--- | :--- |
| Server startup log | `TortoiseBots (ForeverCore port, spike): enabled` (or `disabled` when `TortoiseBots.Enable = 0`). |
| Server log | `TortoiseBots: engine configuration loaded in <n> ms` in a `TORTOISEBOTS_SLICE1` build; a warning naming the reason when it is missing. |
| Server log | `>> Loaded <n> fish locations (<m> with a fishable zone)` after `Loading Fish locations.`; `<m>` must be non-zero. `0` or the `No persisted fish locations` line means the named-location migration above is missing; a `none of the ... fish rows maps to a fishing zone` error means the area data does not match the rows. |
| Server log | The first `not ported yet` line, when the engine reaches one of the unported services. |
| `.tb status` | `TortoiseBots: enabled, <n> bot session(s).` |
| `.bot version` | `TortoiseBots: version: forever-port (core <core version>)`, the addon line `TBM:VERSION|forever-port`, and the author line. |
| `.tb unported` | The closed list of unported features with the number of times the engine reached each. |

There is no release semver in the module itself: the build identifies itself as `forever-port` plus the core revision the module was compiled against.

## Updating

1. Pull the module:
   ```bash
   cd src/modules/TortoiseBots
   git pull
   ```
2. Re-run configure, build and install from the core root:
   ```bash
   cmake -S . -B build -DBUILD_TORTOISEBOTS=1 -DTORTOISEBOTS_SLICE1=ON
   cmake --build build -j"$(nproc)"
   cmake --install build
   ```
3. Copy any new SQL. Your `worldserver.conf.d/tortoisebots.conf` and `aiplayerbot.conf` are kept; merge new keys from the `.dist` templates by hand.
4. Before restarting a running world, check from the core root that it is safe:
   ```bash
   python3 src/modules/TortoiseBots/tools/module_update_preflight.py --world running --db-defaults ~/.my.cnf \
     --source-dir <SourceDirectory> --worldserver-conf <folder of worldserver.conf>/worldserver.conf
   ```
   It only reads the core updater's tables (`updates_include`, `updates`) in the world, characters and hotfixes databases, and applies the updater's own rules to work out which module SQL files it would run at the next start. It never changes a database or stops a service. `ALLOW` (exit 0): the updater would run no module file, so restart. `REFUSE` (exit 1): it names each file the updater would run (not applied yet, changed, or a copy of an applied file that is still there), or the database it could not read (no connection, or no `updates_include` row). Then stop the world and start it as an offline update, so the updater applies the files at start, or apply them by hand and run the check again.
   - `--source-dir` is the worldserver's `SourceDirectory` as a path on this machine. The check then reads the copied files in `sql/tortoisebots/<database>`, which the updater really runs, and the other included folders. A running world requires this path because a stale or empty checkout could hide pending SQL. The old `--sql-dir` checkout override is no longer accepted. A stopped world needs no source path or database credentials.
   - `--worldserver-conf` reads `Updates.Redundancy`, `Updates.AllowRehash` and `Updates.ArchivedRedundancy` from `worldserver.conf` and the `worldserver.conf.d` folder beside it, and no other key. Without it the core defaults (1, 1, 0) are assumed. A `TC_UPDATES_*` environment override set on the worldserver itself is not visible to the check.
   - Each of the three databases needs its `updates_include` row from [Delivering it through the core updater](#delivering-it-through-the-core-updater), including `('$/sql/tortoisebots/hotfixes', 'RELEASED')` in the hotfixes database ([`forever/sql/README.md`](../../forever/sql/README.md)). Without the row the check refuses every time, because the updater never delivers those files; a server that applies the SQL by hand updates with the world stopped.
   - Use a private MySQL option file (owner-only permissions) with the user, password and host in a `[client]` section. For interactive use, `--ask-pass` prompts once without echo. Automation can also supply `UPDATE_PREFLIGHT_DB_PASS`. An explicit password overrides the environment, which overrides the option file. The legacy `--db-pass` still works but warns because process listings can expose it.
   - Use `--db-host` and `--db-user` to override connection settings. The database names default to `world`, `characters` and `hotfixes` (`--world-db` and so on). It needs the `pymysql` package.
5. Check `.tb unported` if you want to know which engine services the new build still lacks.
