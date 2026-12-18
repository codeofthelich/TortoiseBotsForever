---
id: server-dashboard
title: Observability Dashboard & Telemetry
category: server
summary: How the ForeverCore build feeds the optional web dashboard over UDP, the module settings that control it, and what each tab and API answers.
tags: [server, observability, telemetry, dashboard, metrics, prometheus]
relates_to:
  - server-settings-logging
  - server-bot-pool
  - server-admin-commands
---

# Observability Dashboard & Telemetry

The observability service is an optional standalone program that shows what the bot population is doing: a web dashboard with a live map, plus a Prometheus metrics endpoint. The game server sends it status updates as non-blocking UDP datagrams.

For the module's logging settings, see [Logging & diagnostic settings](settings/logging.md).

## Architecture

The module's dashboard sender (`TortoiseBots.Dashboard.*`) builds the datagrams on the world thread and sends them over UDP (default `127.0.0.1:9195`). The Go daemon in `tools/observability` serves the dashboard and metrics:

```text
Game server (TortoiseBots module)
    │  UDP: HEARTBEAT + BOT_BATCH, SERVER_INFO, BOT_EVENTS, anomalies
    ▼
Go daemon (tools/observability)
    ├──► Web dashboard (:8095/dashboard)
    ├──► Prometheus metrics (:8095/metrics)
    ├──► REST API (/api/v1/status, /api/v1/bots, /api/v1/issues, ...)
    └──► Live stream (/api/v1/live)
```

While `TortoiseBots.Dashboard.Enable = 0` nothing is built or sent.

## Module settings

All keys live in `worldserver.conf.d/tortoisebots.conf`:

| Key | Default | Meaning |
| :--- | :---: | :--- |
| `TortoiseBots.Dashboard.Enable` | 1 | Send the roster to the dashboard. Only while `TortoiseBots.Enable = 1`. |
| `TortoiseBots.Dashboard.Host` | `127.0.0.1` | Where the daemon listens. A host name is resolved at config load. |
| `TortoiseBots.Dashboard.Port` | 9195 | The daemon's `-udp-port`. |
| `TortoiseBots.Dashboard.AutoStart` | 1 | Start the dashboard program with the server. Only while `TortoiseBots.Enable = 1` and `TortoiseBots.Dashboard.Enable = 1`. |
| `TortoiseBots.Dashboard.HttpPort` | 8095 | The dashboard's `-http-port`. A busy port moves it to the next free one (up to nine later), never to one of the server's own ports. |
| `TortoiseBots.Dashboard.HttpHost` | empty | The dashboard's `-http-host`. Empty = `127.0.0.1`, or `0.0.0.0` inside a container. A busy-port check probes this address. |
| `TortoiseBots.Dashboard.Bin` | empty | The dashboard program to start. Empty = look next to `worldserver`. |
| `TortoiseBots.Dashboard.DataDir` | empty | The dashboard's `-data-dir`: where it reads the remaining tables and writes `dashboard.log` and its counters. Empty = the folder of `ItemsFile` (normally `LogsDir`). |
| `TortoiseBots.Dashboard.ArtDir` | empty | The dashboard's `-art-dir`: the ForeverCore art folder (`maps/`, `icons/` and the lookup tables) from `gen_forever_art.py`. Empty = `forever-art` next to `worldserver` when the build installed it there; with neither, no client art. |
| `TortoiseBots.Dashboard.Ui3D` | 1 | The dashboard's `-ui-3d` 3D model viewer. It loads model data from Wowhead. |
| `TortoiseBots.Dashboard.IntervalMs` | 2000 | How often the roster is sent (at least 500). |
| `TortoiseBots.Dashboard.ItemsFile`, `UiMapsFile`, `SpellsFile`, `TalentsFile`, `NamesFile` | empty | Where the module writes the data tables the daemon reads. Empty = `<LogsDir>/tortoisebots-*.json`. The auto-start passes `ItemsFile` and `UiMapsFile` as the daemon's `-items-file` and `-uimaps-file`; a hand-started daemon needs those flags (or a `-data-dir` holding files with the default names). |
| `TortoiseBots.Dashboard.Runs` | 1 | Send dungeon runs to the Commanders tab. Engine build only, and only while the dashboard is enabled. |
| `TortoiseBots.Dashboard.LiveHits` | 1 | Send aggregated damage and healing hit events on the live fight stream (`COMBAT_EVENTS`). Engine build only. 0 turns them off. |
| `TortoiseBots.Dashboard.RunSummaryDir` | empty | Folder for `<run>.summary.json` files (Dungeon runs tab). Empty = no summary files. |
| `TortoiseBots.Dashboard.Behaviour` | 1 | Count bot deaths, trips and item uses next to the players' published shares for the Server tab. Engine build only. In memory, no database; lost on restart. 0 stops counting and hides the panels. |
| `TortoiseBots.Dashboard.TraceDir` | empty | Folder for a summary of every dungeon or raid run with bots. Empty = `<LogsDir>/runs`. |

Point the daemon's `-trace-dir` (`TBDASH_TRACE_DIR`) at the same folder when you start it by hand.

The live fight stream (`COMBAT_EVENTS`) carries a `hit` event for floating combat numbers when `TortoiseBots.Dashboard.LiveHits = 1`: sources are the group's bots, the commander binding's real player, and hostile units hitting a member; `h` separates healing from damage, `c` flags any merged crit, `s`/`sid`/`sc` name the biggest single hit's spell and school, and `hn` counts the hits merged per source, target and heal flag during the 100 ms drain. At most 48 hit events go out per group per drain (the biggest totals stay), and hits are live-only: they are never written into the finished `COMBAT_FIGHT` record.

ForeverCore's shipped `LogsDir` is empty, which means its working folder. The module's files follow it: `dashboard.log`, `tortoisebots-*.json` and `runs/` land beside `worldserver` then, and a non-empty `LogsDir` puts them in that folder.

## Quick setup

What you need:

- The server running (database and worldserver), with the module enabled.
- A game account with GM rank 2 or higher. You sign in to the dashboard with the same name and password you use in the game.
- The daemon binary and the database login the server uses. The build installs the binary and the generated art set; see below.

### Automatic start with `worldserver`

The server starts the dashboard by itself. A normal build (the `TORTOISEBOTS_DASHBOARD_DOWNLOAD` option, on by default) downloads this module's release dashboard for the platform into the build folder, checks it against the release's `tortoise-observability-sha256.txt`, and installs it next to `worldserver`, with the generated art set in `forever-art/` beside it. A server started from the build folder finds the downloaded program too. See [Install](install.md#dashboard-program-and-map-art) for the build side.

Then start the server as usual. With `TortoiseBots.Enable = 1`, `TortoiseBots.Dashboard.Enable = 1` and `TortoiseBots.Dashboard.AutoStart = 1` (all default), the server:

- passes its own database login from `worldserver.conf` and the ForeverCore flavor, so sign-in uses the realm's Battle.net accounts and GM rank; a sixth `;ssl` value in a database setting is not part of the database name, though the dashboard connects without TLS;
- reads the module's tables from the exact `TortoiseBots.Dashboard.ItemsFile` and `UiMapsFile` files (wherever they are) and the rest from `TortoiseBots.Dashboard.DataDir`, and the client art from `TortoiseBots.Dashboard.ArtDir` or the installed `forever-art` folder beside `worldserver`, so items show icons and the map shows pictures;
- runs in the server's working folder, so a relative `LogsDir` or catalog setting names the same folder the module wrote to;
- listens on `TortoiseBots.Dashboard.HttpPort` and the address in `TortoiseBots.Dashboard.HttpHost`. It checks that address for an existing listener: another program holding the port moves the dashboard to the next free one (up to nine later), and a dashboard already answering there is reused instead of starting a second copy. It never takes a port the server opens itself (`WorldServerPort`, `Ra.Port`, `SOAP.Port`, `StatusServer.Port`, whether those services are on or not; an out-of-range value counts where the core really listens: the world port is clamped to 1-65535, and `Ra.Port` and `SOAP.Port` wrap as 16-bit numbers), even when `HttpPort` names one: the dashboard starts before the world opens its port, so it could not see the clash;
- starts the dashboard on exactly the chosen port (`-http-port-exact`). If another program takes that port before the dashboard binds it, the dashboard exits and the server runs without it; it never moves up on its own, where it could take a port the server opens a moment later;
- writes its output to `dashboard.log` in the data folder, and a GM sees the address in chat after logging in;
- stops the dashboard when the server shuts down, giving it up to 20 seconds to take the request and save queued fights (the dashboard's own shutdown spends at most 15 of them): on Linux with a stop signal, and on Windows by closing the input pipe the server gave it, which the dashboard reads as a stop request (a dashboard program from before this change does not read it, and is ended as before). A dashboard that was already running when the server started is left alone.

Inside a container the dashboard binds all interfaces (`0.0.0.0`) so a published port is reachable; `TortoiseBots.Dashboard.HttpHost` overrides that. The auto-started dashboard listens for telemetry on loopback: when `TortoiseBots.Dashboard.Host` names another machine (a dashboard container, for example), start that dashboard yourself instead.

If the program is somewhere else, set `TortoiseBots.Dashboard.Bin` (an absolute path, or a path relative to the `worldserver` folder). Without the program the server logs one line and runs without a dashboard.

#### Manual build (fallback)

Turn the download off with `-DTORTOISEBOTS_DASHBOARD_DOWNLOAD=OFF` at configure time, or use this path when the configure had no network. Build the program and put it next to `worldserver`:

```bash
cd tools/observability
go build -o tortoise-observability ./cmd/server                     # Windows: -o tortoise-observability.exe
cp tortoise-observability /path/to/the/folder/holding/worldserver/
```

The configure warns once when the download fails and finishes the rest of the build; the server then runs without a dashboard until the program is in place. Generate the art set into `<parent of the core>/data/forever-art` as described under [Map artwork](#map-artwork), then rebuild and install, or copy it into `forever-art/` beside the program yourself.

### The Forever start script (by hand)

`tools/observability/run-dashboard-forever.sh` starts the binary with ForeverCore's defaults and accepts extra flags:

```bash
./tools/observability/run-dashboard-forever.sh
```

It expects `tools/observability/tortoise-observability`. Its environment variables and defaults:

| Variable | Default |
| :--- | :--- |
| `DB_HOST`, `DB_PORT` | `127.0.0.1`, `3310` |
| `DB_USER`, `DB_PASSWORD` | `trinity`, `trinity` |
| `DB_LOGIN`, `DB_CHAR`, `DB_WORLD` | `auth`, `characters`, `world` |
| `HTTP_HOST`, `HTTP_PORT` | `127.0.0.1`, `8095` |
| `UDP_HOST`, `UDP_PORT` | `127.0.0.1`, `9195` |
| `MIN_GM_LEVEL` | `2` |

Set the variables for your server, then open `http://localhost:8095` and sign in. If port 8095 is taken, the daemon says so; pass `-http-port` (or set `HTTP_PORT`) to move it.

### Manual start

```bash
./tortoise-observability \
  -db-host 127.0.0.1 -db-port 3310 -db-user USER -db-pass PASSWORD \
  -db-name auth -db-char characters -db-world world \
  -http-host 127.0.0.1 -http-port 8095 -udp-host 127.0.0.1 -udp-port 9195 -min-gm-level 2
```

### Sign-in problems

| Symptom | Check |
| :--- | :--- |
| "invalid username or password" | The dashboard shows this for every sign-in problem. Check the database login first, then the GM rank, then that the account belongs to this realm. |
| Blocked after 5 attempts | Wait 5 minutes or restart the daemon. |
| Page opens but stays empty | `TortoiseBots.Enable = 1`, `TortoiseBots.Dashboard.Enable = 1`, and the host/port match the daemon. |
| Page does not open | The daemon is not running. A hand-started daemon prints to its terminal; when the server starts it, read `dashboard.log` in the module's data folder, and the server log says why it could not start. |

## What the dashboard shows

| Tab | Key questions | What it reads |
| :--- | :--- | :--- |
| **Overview** | Is the server healthy? | Population, world tick rate, population graphs, state census. |
| **Bots** | Who is online and what are they doing? | Roster with level, class, role, gold, gear and guild; real players are shown too. |
| **Map** | Where is the fleet? | 2D world and zone map with player and bot markers and trails. |
| **World map** | Where is everyone on Azeroth? | Both continents on one pan/zoom canvas from the optional `--map-art-dir` folder, with zone names, the zone under the cursor and the live markers; without the folder, zones and bots on a plain grid. |
| **Commanders** | Who leads a bot party? | Bound commanders, party health, orders, live fight view and map layers. |
| **Dungeon runs** | How did the traced runs go? | Run summaries from `-trace-dir`: success rate, clear times, boss kills, wipes, deaths. |
| **Dungeons** | What is running now? | Instance copies with bots, member health, player badges. |
| **Raids** | What raid copies hold bots? | Raid copies by group; a bound group links to its Commanders card, an unbound one carries its live fight window with `AiPlayerbot.ObservabilityRaids` on. |
| **Progress** | Are bots levelling? | XP per hour, level-up timeline, average gear item level. |
| **Activity** | What happened? | Quests, rare loot, gathered nodes, kills. |
| **Guild orders** | What are guild bots doing? | Orders, progress and destinations. |
| **Auction House** | What is on the market? | Listings by bots and players. |
| **Issues** | Which bots are stuck? | Navigation stalls, long deaths, unreachable targets. |
| **Server** | What settings are live? | Rates and the engine's live configuration flags. |

**What the Forever sender does not send:** per-bot AI visit counters. That panel reads empty or says so; everything else in the roster is filled from the live engine and the core. The pool's level-band health and lineages are sent in `SERVER_INFO.pool` (below).

The Server tab draws the module's live bot settings from `SERVER_INFO.bots` beside the slice rows: the pool block (`SERVER_INFO.pool`: characters against the ceiling and each level band's target), the alone-time share, the tick budget and the dashboard interval; the tuning flags (XP rate, loot rates, the auction market, the three auto-learn keys, level-up mounts and the turtle mount level); group and raid behaviour; the world flags (LFT, battlegrounds, auction buyer, level ladder, activity priorities, camps); and the diagnostics log switches. All are read from the loaded engine config, so they match what the server runs.

### Pool health and lineages (Server tab)

The Forever sender also builds a `pool` block into `SERVER_INFO` once a minute, from the pool registry and the character cache in memory (no character-table read): `total` and `ceiling` with `ceiling_reached`, `low_pool`/`low_wanted` (the stock the lineages keep below the level cap), `per_hour`, `sixty`, the alt counters (`alts`, `alts_24h`, `alts_alliance`, `alts_horde`), `oldest_sixty_unseen_sec` against `sixty_cycle_sec` (a level 60's expected turn through the ladder), `character_db_bytes` (one `information_schema` read every ten minutes) and `bands` (`name`, `pool`, `online`, `target` per level-ladder band). It is absent while the pool is off. The Server tab draws it as POOL · LINEAGES; each character's profile page shows its line from the `tortoise_bots_lineage` rows.

### Pool vs census (Server tab)
The Forever sender also builds a `pool_census` block into `SERVER_INFO` once a minute, from the pool registry in memory — its class, race, gender and rolled spec counts, plus the live shares the pool picker uses. The Server tab draws it as three panels: class, race, and gender with the per-class spec mix. Each row shows the pool count and share next to the census share, so the pool can be checked against the live game. The level row is a reference only: a fresh pool bot rolls a start level between 1 and 60 and then levels by playing, so its levels are not expected to match the census's. Nothing here reads the characters table.

### Bot behaviour vs players (Server tab)

The module counts what the bots do and shows each share next to the players' published behaviour ([the behaviour statistics data set](../../forever/data/aotc/behaviour-stats.csv)). The player numbers are used exactly as published and never renormalised, so the shares add to 99-101% where the site itself rounds. The counts live in memory: nothing here reads or writes the database. The tally runs only in the engine build (every event hook is engine-only); with the engine off the key is ignored and no block is sent. The tally starts at world start (the first time the switch is on), is not reset by a config reload, by a bot logging out or by turning the dashboard feed off, and is lost on a server restart. Turning `TortoiseBots.Dashboard.Behaviour` back on resumes the old tally. The daemon keeps the newest configuration packet of a server session and ignores an older one that arrives late, so a delayed block cannot reappear after the switch was turned off.

The Server tab draws the three groups plus the far-off note from the `behaviour` block of `SERVER_INFO` (sent once a minute, so no extra request), and `GET /api/v1/behaviour` returns the same block.

**What is counted**, one call at each event site, for bots without an active player master and not in a battleground (the engine's own rule for its death count):

| Group | Kinds | Counted where |
| :--- | :--- | :--- |
| Deaths by cause | Monsters · Dungeons and raids · Other players · Environment | The bot's death handling, once per death, from the killer it already recorded |
| Trips | Flight paths taken · Times hearthed | A taxi path that activated · a hearthstone whose cast started |
| Items used | Beverages · Food · Health potions · Bandages · Mana potions · Elixirs · Healthstones | Every successful item use, plus a "free meal" the item cheat gives a bot without taking it from a bag |

**How to read the numbers**

- **Deaths:** the environment (a fall, drowning, fatigue) wins first; a killing blow the core reports with no attacker (a damage-over-time tick whose caster has left the map) is credited to the last unit that damaged the bot in the previous 30 seconds, unless that damage was environmental; then a player killer, which stays "other players" even inside a dungeon; then a creature inside a dungeon or raid, which reads as "dungeons and raids" because the published category means "died in a dungeon or raid"; every other creature is a monster. A death with no known killer is counted apart (`unknown_deaths`) and is not in the group's total. A player's pet or guardian that lands the killing blow has a creature entry, so it counts as a monster or an instance kill.
- **Trips:** a hearth counts when the cast starts; a fight that interrupts it is not subtracted. Summons and mage portals are listed with their player share but never counted: both are taken only by a bot its player master leads, and the counted-bot rule excludes those. The page lists them as "not possible on this build", which for these two means "not measured": a summon is accepted and a portal is followed, but neither is counted. They stay out of the shares and out of the far-off note. A bot following its master's flight is not counted either, for the same reason.
- **Items:** a use counts when the item's on-use spell started. Flasks, scrolls and protection potions are consumables too, but they are not one of the published kinds and are not counted. A free meal (item cheat) counts as the meal kind it replaces and is also reported as `cheat_meals`.
- **Use check:** from one hour of counting on the switch the block names any of bandages, health potions and mana potions that are still at zero. It answers "do bots use these at all", not how the share compares; a zero there is the finding. The clock starts when counting starts, so a key turned on after hours of uptime is not warned about at once.

**Shares and the far-off note.** A bot share is its count over the group's wired kinds, in per mille, rounded half up. A kind is judged only once its group has 50 events; before that it reads "collecting". A kind is far below when the players use it at 5% or more and the bots reach less than a third of that, or when it is 10 points behind whatever the player share; far above is the same with triple and leading. The far-off block lists the kinds that trip those rules, and the diagnostic report repeats them.

**The log.** Once an hour the module logs one line per group and the far-off list under the `tortoisebots` logger at INFO, and at WARN when the use check still misses a kind, for example `behaviour use check: bandage=0 health_potion=12 mana_potion=4 MISSING bandage`.

### State census

| State | Meaning |
| :--- | :--- |
| **Combat** | In combat. |
| **Moving** | A movement generator owns the bot. |
| **Busy** | Standing still but doing real work: looting, casting, sitting to eat/drink, movement within 45 s, or a fight/XP gain within 60 s. |
| **Stalled** | Standing still for 45+ s with only churn: an active travel target or a changing action name, no movement, loot, cast, sit, fight or XP gain. |
| **Resting** | The rest flag is set. |
| **Idle** | No movement, action, cast, loot or target for 45+ s. |
| **Dead** | A corpse. |

### Bot profile

Clicking a bot opens a profile read from the character database: vitals, location, strategies, gear and item level, talents, spells, professions, skills, bags, and recent kills, quests and loot.

### 3D map positions

`GET /api/v1/map/positions` is the bounded, read-only feed a 3D viewer (the agent repository's reusable scene component) draws. It is served from the roster the module already publishes on the world thread every `TortoiseBots.Dashboard.IntervalMs` (at least 500 ms), so a request adds no world-thread work, no database read and no new datagram: it is a projection of the last complete snapshot, filtered and capped in memory.

Query parameters:

| Parameter | Meaning |
| :--- | :--- |
| `map` (required) | The map id (`0` Eastern Kingdoms, `1` Kalimdor, `34` Deadmines, ...). A missing or non-numeric value is a 400. |
| `instance` (optional) | One instance copy (`GET /api/v1/dungeons` shows them); absent means every copy of the map. A module older than the instance field is read as the open world (`0`). |
| `limit` (optional) | Fewer rows (1 to 500). A larger value is capped at 500; a non-positive one is a 400. |

The answer carries `map`, `instance` (when asked), the roster `seq`, `updated_at`, `age_ms`, `refresh_ms` (the observed gap between the last two cycles), `stale` (older than the roster's 8 s TTL), `total` (matching units before the cap), `limit`, `truncated` and `rows`. One row holds `guid`, `name`, `player`, `kind`, `class`, `role`, `level`, `group`, `hp`, `max_hp`, `x`, `y`, `z`, `o` (facing in radians, 0 = +x north), `target`, `state`, `subgroup` and `instance`.

The cap keeps the lowest guids, so the same units stay in the scene between polls instead of reshuffling; `total`/`truncated` say what did not fit. Poll no faster than `refresh_ms` once it is known, and skip a cycle whose `seq` did not change. The dashboard's own 3D fight view (below) reads a richer feed; this one stays the light contract other viewers embed against.

```bash
# log in with a GM game account (rank 2 or higher), then read one map
curl -s -c /tmp/tbdash.cookies -H 'Content-Type: application/json' \
  -d '{"username":"GMNAME","password":"PASSWORD"}' \
  http://127.0.0.1:8095/api/v1/auth/login
curl -s -b /tmp/tbdash.cookies \
  'http://127.0.0.1:8095/api/v1/map/positions?map=0&limit=20' | python3 -m json.tool
```

The module serves no scene geometry yet. The server has the navigation-mesh files, but they are binary triangle tiles meant for pathfinding, and turning them into a walkable surface is not a cheap read of the roster; the viewer builds its own scene from the agent's mesh instead. Real walls and textures stay the optional client-file stage.

### 3D fight view

The header's **3D fight view** button opens `/static/view3d/index.html` (same GM login): a live 3D view of one party in a dungeon, built for following a fight from the browser. It draws the party, the creatures near it and the ground, and over them:

- a party frame (health, mana, role, the spell being cast with its bar, buffs and debuffs), a boss or target card with its cast bar and its target, a fight timer, a boss timeline of the casts of bosses and elites;
- floating numbers of damage and healing on the units, a combat log with filters (damage, heals, casts, deaths), and a damage meter in the style of the game's meter add-ons: damage, DPS, healing, damage taken and deaths over the whole fight or the last 10 s, with each member's spells on a click;
- the run of a `.bot run` party: a card with the plan, the step and what it does, and a dashed route to the current step in gold and the next two steps. Numbered pins stand on small rings. A skull marks the next boss even when it is farther ahead;
- the real shape of the place when the agent dashboard reads the server's vmaps (`GET /api/view3d/vmap`, forwarded like the ground): walls, floors, columns and stairs of the dungeon as an untextured model, cut above the party's floor; without them the navmesh is drawn;
- two looks (Blueprint: the walkable ground as glass plates with outlines, levels and their connectors; Stone: shaded ground and walls) and four cameras (auto-frame, third person, free, top-down). The manual of the agent repository's component lists the keys.

Each pin starts at its plan step’s world height (`z`, including zero). When ground loads, the view snaps the pin to the nearest walkable floor around that height. If no floor is found, the pin keeps its planned height. Older senders omit `z`, so the view estimates those steps from the party’s floor.

Units are simple figures (base in the role colour, body in the class colour); no game client is needed.

**What it needs.** The fight data comes from the bound group of a commander (`.bot commander bind ...`), so a party is shown with its combat data only while a player commands it:

| Setting | Why |
| :--- | :--- |
| `AiPlayerbot.CombatMonitor = 1` (in `aiplayerbot.conf`) | The live fight stream (`COMBAT_EVENTS`): start, engage, casts of bosses and elites, deaths and the meters' window. Off by default. |
| `TortoiseBots.Dashboard.LiveHits = 1` (default) | Adds `hit` rows to that stream: the damage and the healing of the bound group and of the creatures on it, merged per source, target and 100 ms (at most 48 per drain, the biggest kept). They feed the floating numbers, the log and the meters; they are never written to the finished fight. |
| `-view3d-agent-url` / `TBDASH_VIEW3D_AGENT_URL` | The URL of a forever-agent dashboard started with the server's navmesh (`forever-agent dashboard --mmaps-dir <server>/data/mmaps --mmaps-format forever`). The ground (`/api/view3d/scene`) and the scene files are forwarded there: this dashboard reads no navmesh itself. Without it the units stand on an empty grid. |

**Feed.** `GET /api/view3d/live?id=<agent>` answers one frame: `state`, `map`, `focus`, `units` (id, name, kind `agent`/`party`/`hostile`/`neutral`/`pet`, position, facing, health, the cast with `cast_info` {`id`, `name`, `left_ms`, `total_ms`, `target`, `cend_ms`, `channel`} (party bots carry the same cast fields from `cid`/`cleft`/`ctot`/`ctgt`), `role` (`tank`/`heal`/`dps`, or explicitly `""` when unknown: a real-player commander has no role), `rank`, `auras` (duplicates merged per spell id with summed stacks and the longest time left), `dps`/`hps`, and `z_approx` for a creature whose height the feed does not know: the view puts it on the ground (a mob with the module's `z` carries its real height and no `z_approx`; a hostile mob with `mhp`/`chp` carries its real `hp`/`max_hp`, else `hp` percent and `max_hp` 100); the fight name follows the current pull's engaged boss or trash pack lead from the fight header's `boss_name` (the plan leg is only a fallback when the header names none), and whole-fight and 10 s fallback meters include every bound member with zero rows; an owned pet, totem or guardian has kind `pet`, `owner` (the owner's frame id, guid counter as a string), `summon` (`pet`/`totem`/`guardian`), its owner's class for colour, its real height (no `z_approx`) and `hp` percent with `max_hp` 100, with positions kept fresh by `COMMANDER_POS` between reports; hit rows name a pet by the low 32 bits of its key and resolve to the pet, its damage shows on the pet in the log while the meter counts it on the owner), `events` (the newest 120 of the live fight: `t`, `kind` `damage`/`heal`/`start`/`engage`/`cast`/`death`/..., `src`, `dst`, `spell`, `amount`, `crit`, `school`, `hits`, `text`), `meters` (`window_s` and per member `dps`/`hps`; the module's window, or the sum of the frame's hit events of the last 10 s between two of its reports; and `fight`: per member `damage`, `healing`, `taken`, `deaths`, `dps`/`hps` over the fight and the biggest spells `dmg_spells`/`heal_spells` [{`spell`, `school`, `amount`, `hits`, `crits`}], summed from every hit row as it arrives, so a fight longer than the event log is still whole), `fight` (`name`, `started_ms`, `fight_ms`, `state`) and `run` (`plan`, `state`, `step`, `steps`, `kind`, `phase`, `note` and `plan_steps` [{`i`, `k`, `x`, `y`, `z`, `r`, `e`, `n`}]). The ids in `events` and in a creature's `target` are the frame's unit ids: a creature is named by its whole key, a player by its guid. The agent list `GET /api/state` names the frames (`m<map>i<instance>g<guid>` follows one character). The full format is the component's data-format page in the agent repository.

### Dungeons and raids

- **Dungeons** groups live copies by instance id, so two runs of the same dungeon stay apart. Selecting one shows the map, the party and the first living tank as the anchor.
- **Raids** groups copies by raid and group. A bound group links to its Commanders card and its run line. An unbound group shows its roster and, with `AiPlayerbot.ObservabilityRaids` on, its live fight window and its finished fights; with `AiPlayerbot.ObservabilityRaidsDetail` on it also shows the ready check and boss-debuff rows, refreshed at most every 5 s. Both keys default off, and `AiPlayerbot.ObservabilityRaids` turns on the shared fight book the Commanders cards use, so `AiPlayerbot.CombatMonitor` is not needed for the raid window. The rows are sent every 2 s; past 40 raid groups they take turns.

### Commanders and maps

Each Commanders card draws a live map of its party with a **Map layers** panel (map picture, party, enemies, route, threat, events, objects). The choice is kept in the browser.

With a folder of client map pictures the maps draw the game's map under the party; without one the markers still work and the map says the picture is missing.

### World map

The **World map** tab draws both continents on one pan/zoom canvas. The view is the client's own drawing plane: `x = -worldY` and `y = -worldX`, so a point lands where the game's world map puts it. Drag to pan, wheel, double-click or the `+`/`−`/`Whole world` buttons to zoom, and hover a zone for its name. Bots and players on maps 0 and 1 are drawn where they stand, in their class colour, players as rings; instances, battlegrounds and every other map are not on this canvas, and the note under the map says how many were left out.

The art is optional. Start the daemon with `--map-art-dir DIR` (or `TBDASH_MAP_ART_DIR=DIR`) pointing at a folder built from your own game client with forever-agent's exporter:

```bash
python tools/mapart/export_mapart.py --map-dir <extract> --out <folder>
```

The exporter writes one `<map id>.json` manifest per map with the PNGs it names, `world.json` with both continents' UiMap frames and their land crops, and copies the two zone files. The folder is never committed: it is client-derived data, it stays on your machine, and the daemon only reads it. A daemon the server starts itself inherits `TBDASH_MAP_ART_DIR` from the server's environment. `Terrain` draws each continent's terrain crop (and the detail tiles the zoom allows); `Atlas` draws the hand-drawn world map; the choice is kept in that browser.

Without the folder every route answers 404 with a one-line `reason` and the tab explains how to make one. With the zone files but no pictures it still draws the zones and the bots on a plain grid.

The routes are read-only and behind the same GM login as the rest of the API:

| Route | Answers |
| :--- | :--- |
| `GET /api/v1/mapart` | The maps the folder has art for: `{"maps":[{"map","name"}]}`, lowest 64 valid ids. |
| `GET /api/v1/mapart/<map id>` | One manifest: `{"map","name","layers":[{"id","label","style","max_ypp","tiles":[{"url","x","y","w","h"}]}]}`. |
| `GET /api/v1/mapdata/zones`, `zone-shapes`, `world` | The zone list, the zone shapes and the world frame, passed through untouched. |
| `GET /mapart/<map id>/<file>.png` | One picture the map's manifest or `world.json` names. |

Every name a request can influence is checked before the file is opened: the path is relative, each segment starts with a letter or a digit and ends in `.png` for a picture, the file is regular (a symbolic link only when it resolves inside the folder), the request is GET or HEAD, and a manifest is capped at 1 MiB, a map data file at 8 MiB. A manifest is read on each request, so a re-export needs no restart.

### Dungeon runs tab

The **Dungeon runs** tab reads the run summaries the server writes to `TortoiseBots.Dashboard.RunSummaryDir` or `TraceDir` (see [Run trace](run-trace.md)). It shows per dungeon: runs, success rate, best and median clear time, boss kill times, wipes and deaths. Build and driver filters narrow every number. This is not the live **Dungeons** tab: that one shows the instance copies right now, this one the finished and running traced runs.

## Issue tracking

The daemon turns persistent problems into episodes:

- **Stuck navigation (`STUCK`)**: a moving bot whose position stays frozen for 60+ seconds.
- **Prolonged death (`DEAD_LONG`)**: a dead bot that neither releases nor revives for more than 2 minutes.
- **Unreachable target (`UNREACHABLE_TARGET`)**: a bot keeps a hostile target more than 45 yards away or out of line of sight for 10 seconds.
- **Action loop (`ACTION_LOOP`)**: the same action fails five times within 2 seconds (a counter only, not an episode).

Episodes pass an age gate before alerting (5 minutes by default; `UNREACHABLE_TARGET` after 2 minutes), so transient pathing pauses do not alert.

## Telemetry APIs and metrics

Prometheus metrics at `http://localhost:8095/metrics` include:

- `tortoisebots_active_count{class,role}`
- `tortoisebots_state_ratio{state}`
- `tortoisebots_grinding_xp_per_hour_total`
- `tortoisebots_issues_active{type}`
- `tortoisebots_anomalies_total{type}`
- `tortoisebots_snapshots_total`

Selected REST endpoints (login required, same GM rank):

- `GET /api/v1/status`, `/api/v1/bots`, `/api/v1/issues`
- `GET /api/v1/map/positions` (one map's units, capped; see below)
- `GET /api/v1/armory/bots`, `/api/v1/armory/bot/{guid}`
- `GET /api/v1/behaviour`
- `GET /api/v1/commanders`, `/api/v1/dungeons`, `/api/v1/raids`
- `GET /api/v1/dungeon-runs`, `/api/v1/dungeon-runs/<map>/runs`
- `GET /api/v1/activity`, `/api/v1/activity/loot`, `/api/v1/activity/quests`
- `GET /api/v1/auctions`
- `WS /api/v1/stream`

For the fight debugger, map layers, agent maps and per-endpoint fields, see [`tools/observability/README.md`](../../tools/observability/README.md).

## Pool KPI report

For offline analysis of a long run:

```bash
python3 tools/pool_kpi_report.py \
  --bots-json path/to/bots.json \
  --logs /path/to/logs \
  --reset "2026-10-02 12:54" \
  --baseline tools/pool_kpi_baseline_2026-10-02.json
```

It reports level progression and XP rate, deaths per minute and prolonged ghosts, and whether bots move to level-appropriate zones. Other flags: `--db-cmd`, `--save-baseline`, `--out`, `--anomaly-totals-json`.

## Map artwork

Map images and item icons are client assets and are not bundled. Generate them once from your own client with `gen_forever_art.py` (it needs Pillow and a CASCLib build; see its header):

```bash
python3 tools/observability/scripts/gen_forever_art.py \
  --client "/path/to/World of Warcraft" \
  --dbc-dir "/path/to/extracted/db2/enUS" \
  --items-file "/path/to/logs/tortoisebots-items.json" \
  --out "/path/to/forever-local/data/forever-art"
```

The build installs that folder as `forever-art` next to `worldserver`, where the auto-started dashboard looks when `TortoiseBots.Dashboard.ArtDir` is empty, so a normal install needs no art setting. The default source is `<parent of the core>/data/forever-art`; a folder elsewhere is named with `-DTORTOISEBOTS_DASHBOARD_ART_DIR=<folder>` (it must contain `maps/`), then rebuild and reinstall.

A dashboard started by hand takes the folder as `-art-dir` (or `TBDASH_ART_DIR`); `TortoiseBots.Dashboard.ArtDir` overrides the installed folder for the auto-started one. Without the folder the map markers still work and the page says the picture is missing.
