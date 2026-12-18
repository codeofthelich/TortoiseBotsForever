---
id: server-bot-pool
title: Managing & Resetting the Bot Pool
category: server
summary: How the ForeverCore pool creates its own accounts and characters, keeps a target number online, prunes failed rows, and resets at world startup.
tags: [server, pool, reset, admin, database, registry]
relates_to:
  - server-settings-world-population
  - server-admin-commands
  - server-install
---

# Managing & Resetting the Bot Pool

The pool is a set of bot characters the module **creates itself** and logs in as free bots on a schedule. Player characters and your own alts are never part of the pool. This page covers the registry, the scheduler, pruning and the opt-in reset.

The features the bots use while online are in [What bots can do](../play/features.md#the-living-world).

## The pool registry

Three character-database tables hold the pool:

| Table | What it holds |
| :--- | :--- |
| `tb_pool_account` | The accounts the module made (`TBPOOL0001` ...). `username`, a random creation stamp (written as the account's e-mail, the one field the core's account lookup reads back) and a state. |
| `tb_pool_character` | The characters on those accounts: name, guid (empty until the character exists), race, class, gender, state, last login and last logout. |
| `tb_pool_state` | One row: the last completed reset generation and when it finished, and the pause a purge leaves. |

- **Ownership is the row, not the name.** Only a registered row is used. A character on a pool account without a ready row is kept and counted, never deleted. A real player's account has no row, so it can never enter the pool.
- **States.** `creating` is written before the account or character exists; only `ready` rows are used. A row whose account id, name or stamp no longer agree (a restored auth database, a reused id, a manual repair) becomes `stale` and is never acted on. A creation that cannot be finished becomes `failed`; only `.tb pool prune` removes it.
- **The module creates the tables itself** when `TortoiseBots.Pool.Enable = 1` and the database user may create tables. If it may not, apply the files in `forever/sql/characters/` by hand (see [Install](install.md#database)). With a table missing, the pool is off and logs one error line; the server stays up.
- **One character per account.** One session per account is the core's rule, so a second character on a pool account could never be online.

## Enabling and creating

The pool ships on, so a fresh install needs no keys:

```ini
# worldserver.conf.d/tortoisebots.conf (the shipped values)
TortoiseBots.Enable = 1
TortoiseBots.Pool.Enable = 1
TortoiseBots.Pool.TargetOnline = 20
TortoiseBots.Pool.CreatePerMinute = 30
TortoiseBots.Pool.RecoverMissingRegistry = 1
TortoiseBots.Pool.MaxCharacters = 50
TortoiseBots.Pool.GearOnCreate = 1
```

1. The first start creates characters toward `TargetOnline`; [`.tb pool create <n>`](admin-commands.md#the-bot-pool) makes more by hand. Creation is paced: one character per world tick at most, at most `CreatePerMinute` per minute, never past `MaxCharacters`.
2. The schedule starts automatically when the world is up (and after an active startup reset finishes); use [`.tb pool stop`](admin-commands.md#the-bot-pool) to drain and pause it, and [`.tb pool start`](admin-commands.md#the-bot-pool) to start or restart it manually.
3. Turn the pool off with `TortoiseBots.Pool.Enable = 0`. `TargetOnline = 0` keeps the schedule idle while the pool stays enabled.

`CreatePerMinute = 0` means nothing may be created; `MaxCharacters = 0` means the pool cannot grow. `.tb pool create` creates only what still fits under the cap and refuses a full pool. If the core refuses one character (a race the realm's client data cannot create), that composition is skipped, the race is not rolled again for the rest of the job, the refusal is logged once, and creation continues; the job stops only when nothing it rolls can be created.

### What a new character looks like

By default (`TortoiseBots.Pool.CensusComposition = 1`) the pool rolls each new character the way the live game looks (aotc.gg, read 2026-11-24): class by its share of the faction, race within the faction among the pairs the Forever client offers, gender by the class's female share. The faction alternates, so the pool stays half Alliance and half Horde, and both Skyborne races are part of the mix. `0` keeps the old balanced sequence: the vanilla races in turn and a random class of the race.

The face is rolled too: skin, face, hair style, hair colour, facial hair and every other feature the character's race and gender offers gets one random valid option at creation, so two bots of a race and gender rarely look alike. The choice is saved with the character and never rolled again, so a relog, a respec or a reseed keeps the look. A character whose options the server's client data cannot satisfy keeps the default look instead of failing creation. The same roll covers pool characters, hired companions and auction-house sellers, since all three are made by the same creation path.

The pool only creates race/class pairs the Forever client offers at character creation (`forever/data/forever-race-class-pairs.csv`). Existing pool bots with a pair Forever does not offer can be listed and repaired with [`.tb pool pairs fix [dry]`](admin-commands.md#the-bot-pool); player characters, hired/claimed/mastered bots, guilded bots and bots grouped with a real player are left alone. A bot that owns a live auction listing is skipped too (the core deletion would leave the listing behind); run the fix again once its listings have ended.

A pool bot's spec tree follows the live spec shares of its class (`TortoiseBots.Pool.CensusSpec = 1`); `0` keeps the pool's own roll. A commanded bot always gets the spec its role needs.

With `TortoiseBots.Names.Surnames = 1` (the default) and `Classic.CharacterSurnames = 1`, each new pool bot and lineage alt gets a race-flavoured surname (`Name Surname`), and existing pool characters without one are backfilled in a bounded batch at startup. Real players and owned alts are never touched; with either setting at `0`, nothing is written.

## Spawning a bot: start level and gear

Characters are made at level 1. On a bot's **first login** the module spawns it once:

- `AiPlayerbot.RandomBotStartLevelMin` / `.Max` (default `5` / `60`) roll its start level, before its level-bound spells, talents and professions are synced. Bots level up by playing from there. Lineage alts stay at level 1.
- The same spawn seeds a one-time starting purse from the `AiPlayerbot.PoolStartingPurseCurve` curve (default 0 g at level 1, 2 g at 10, 8 g at 20, 25 g at 30, 60 g at 40, 120 g at 50 and 220 g at 60, linearly interpolated), rolled within +/- `AiPlayerbot.PoolStartingPurseSpreadPercent` (default 50%). It is granted only while the bot's purse is empty, so a re-login, a re-gear, a repair bill or a purchase never refills it. Existing pool bots above the curve's upper bound for their level can be clamped once with [`.tb pool purse fix [dry]`](admin-commands.md#the-bot-pool).
- With `TortoiseBots.Pool.GearOnCreate = 1` (the default), a bot of level 5 or above gets a one-time gear kit: level- and spec-fitting white, green and blue items, from the classic table and Forever's own items. The quality follows the level band (white below 20, green from 20), with a rolled number of slots one quality up (0-1 green at 5-9, 1-2 at 10-14, 2-3 at 15-19, 0-2 blue at 20-29, 3-5 at 30-49, 6-9 at 50-60) spread over the slots that really have such a piece; within a slot the kit picks among the best-fitting pieces, so two bots of one level do not look the same. Every piece passes the source check (no raid, PvP, reputation or unobtainable gear), and no piece sits above the bot's own level plus `AiPlayerbot.RandomGearMaxItemLevelAboveLevel`. The source check classifies the item, not the quest that rewards it, so a quest reward's own level is not enforced.
- A bot that spawns at level 1-4 keeps the core's starter outfit for good, and no bot is seeded a second time. Existing bots (played time above zero) are never touched. The record that a spawn happened is a `pool-spawn` row in the characters table `tortoise_bots_player_flag`.
- A spawn of at least `TortoiseBots.Pool.ScatterMinLevel` (default `10`) is also moved once to a zone that fits its level: never a capital, a custom start island, the enemy faction's home or a guarded hostile town. If no such point is found on that login, a later tick retries. A pool bot that still stands in a zone ten or more levels below its own (or on an island start) is moved there once too, unless it is below that floor, has a master, is pinned, is a lineage alt or a guild bot, is grouped, fighting, on a trip or on an unfinished guild order. Below the floor every bot stays at its race's start position, custom island starts included. `AiPlayerbot.EnableRandomTeleports = 0` turns both moves off.

After the spawn a bot upgrades only from what it finds, buys or is given.

## The scheduler

Once a second, the scheduler keeps `TortoiseBots.Pool.TargetOnline` pool bots of both factions online:

| Key | Default | Meaning |
| :--- | :---: | :--- |
| `TortoiseBots.Pool.TargetOnline` | 20 | Bots to keep online. 0 runs the schedule but logs nobody in. Up to 5000. |
| `TortoiseBots.Pool.LoginsPerMinute` | 1800 | At most this many logins in any 60 seconds, and at most 30 per second. 0 = no logins. |
| `TortoiseBots.Pool.SessionMinutes.Min` / `.Max` | 30 / 90 | A session's rolled length in minutes. A living bot in combat keeps its session until the fight ends. |
| `TortoiseBots.Pool.OfflineMinutes.Min` / `.Max` | 5 / 20 | How long a bot stays away after its session. |
| `TortoiseBots.Pool.PopulationLow` / `.PopulationHigh` | 10 / 50 | The presets behind `.tb pool population low\|high`. |
| `AiPlayerbot.RandomBotLoginWithPlayer` | 0 | `aiplayerbot.conf`: with 1, no login is planned while no real player is online, and the bots in the world drain when the last one leaves. |
| `AiPlayerbot.LevelLadder` | 1 | `aiplayerbot.conf`: pick logins by level band instead of longest offline. 0 restores the old order. |
| `AiPlayerbot.LevelLadderBandSize` | 5 | `aiplayerbot.conf`: levels per band, 1-5, 6-10, ... 56-59, and the level cap alone. Clamped to 1..(`MaxPlayerLevel` - 1). |
| `AiPlayerbot.LevelLadderMaxLevelShare` | 10 | `aiplayerbot.conf`: percent of `TargetOnline` the level cap's band may hold, 0 to 100. A hard cap: the rest stay offline as a reserve. |
| `AiPlayerbot.LevelLadderLogMinutes` | 5 | `aiplayerbot.conf`: how often the ladder logs the online/target(pool) count of every band. |

- Logins alternate factions and take the bot that has been offline longest first, and only on an account without a session.
- A bot that gets a master is **bound**: it leaves the online count and the pool never logs it out. Its account is out of reach until the binding ends, so the pool may need more characters than its target to refill that slot. `.tb pool status` says `capped by accounts: N` when the target is above the accounts left.
- A lowered target logs out the newest sessions first, never a dead or fighting bot.
- A bot working or watching an unfinished guild order — working, waiting, delivering, or a stocked keep order still watching the bank — keeps its session: its end leaves it alone, and a lowered target takes another bot instead. It logs out on the first pass after the order finishes or its own hours or timeout end it. `.tb pool stop`, a server shutdown and the empty-realm drain still log it out.
- `.tb pool stop` drains every pool bot at five logouts per second. A bot held in a running battleground is released when the match ends or after `TortoiseBots.Bg.MaxMinutes`.
- No login is planned while the core's shutdown countdown runs. In the countdown's last seconds — as many as the bots in the world need at five logouts per second, plus a small margin — the pool drains at that rate, so a long restart warning keeps the population playing until then and the final teardown normally has only the bots a player holds or a battleground match keeps. A countdown too short (or none at all, as with a signal) hands whatever remains to the teardown.
- With `AiPlayerbot.RandomBotLoginWithPlayer = 1`, no login is planned while no real (non-bot) player is online, and the random pool bots in the world drain at that same five per second when the last one logs out. A claimed guild bot keeps its own login path. The first real login puts the ordinary schedule back; the shipped `0` ignores the player population.

### Pool health

Two sweeps and one small store keep a large pool useful.

- **Stall watchdog.** A free pool bot below level 60 that neither levels nor earns experience for `AiPlayerbot.RandomBotStallRelogMinutes` (default 45) is logged out through the ordinary logout path and comes back through the ordinary requeue. A battleground, a bot bound to a master, a player's guild bot and a bot on an unfinished guild order are busy, not stalled: their clock clears. `0` turns the watchdog off. Each logout shares the five-per-second allowance with a drain.
- **Unseeded-gear backstop.** On a rolled window between `AiPlayerbot.MinRandomBotRandomizeTime` and `.MaxRandomBotRandomizeTime` (default 6 to 24 hours), an online free pool bot is checked once: a level-5+ bot with zero played time, no `seeded` mark and no guild claim gets the same one-time kit as the login spawn, then the mark. A bot with played time has earned its gear and is never touched, and a bot seeded at login or by an earlier check is never seeded again. `0` / `0` turns the sweep off. The first check is armed on the bot's first online pass.
- **Per-bot value store.** The gear mark, the quest-giver stall back-off and quest-stall anchors, the auto hand-in episode counters, the always-online flag, the per-bot buy/sell price multipliers and the repeat-trade discount are small values keyed by character guid, each with an optional expiry. The store is in memory: values reset with the world process unless a table is chosen later. The gear gate survives a restart through the character's own played time.

### Day rhythm

`AiPlayerbot.WorldDayRhythm = 1` makes the online target follow the server's local time, and has a bot leave on foot instead of blinking out. Off (the default), every pass plans exactly what it planned before.

- `TortoiseBots.Pool.TargetOnline` (or `.tb pool population`) is the day's **peak**. `AiPlayerbot.WorldDayRhythm.Curve` holds 24 percentages, one per hour 00..23, interpolated in a straight line between the hours (floored). The goal is that percentage of the peak, floored: a ceiling, never above the configured target, and never below `AiPlayerbot.WorldDayRhythm.MinOnline` (capped at the peak itself). The shipped curve is quiet at night (30 % at 03:00-05:00) and full from 19:00 to 21:00.
- The effective target moves toward the goal at `RampPerMinute` bots a minute, downward and upward; the login rate still paces the fill and the drain still paces the logouts.
- A lowered target gives up the sessions whose end is due soonest, not the newest.
- A walk begun only to lower the population is cancelled, newest first, when the target rises again before it logs out. A walker a fight or an errand interrupts is back in the pool before the cancellation counts the target's room, so its slot is never spent on a walk it no longer fills; a walker that took a master (or left the world) returns no slot at all, because it does not fill the target. Its own logout shares the five-per-second drain with every other pool logout, even when its session clock runs out during the walk. A dead bot (its corpse grace over) logs out where it lies and never starts a walk.
- A bot about to log out for its session's end or a target cut walks away when a real player is within `WatchYards`: to the nearest friendly innkeeper within `InnYards` and logs out there, or, with no inn in reach, to a point 50 yards off that is at least 45 yards from every player and out of their sight. Nobody watching (or already resting in a tavern): it logs out where it stands. A walk that runs out of `WalkSeconds` or cannot move logs out anyway. At most `MaxWalking` departures walk at once and at most two start per second.
- Arrivals are gated: a bot comes back to the point it left unless that point was an inn or no real player is within `WatchYards` of it; otherwise the login waits a minute. It appears where it left — nothing teleports it.
- A **busy** bot is never taken away by the rhythm: grouped (any group), trading, inside an instance, in a battleground queue, on a flight, in the dungeon finder, or in a capital errand, market, mail or guild-order errand. Its session's end waits until it is free.
- When the pool starts, sessions begun in the first ten minutes are shortened to 25-100 % of their rolled length (never under five minutes), so the first sessions do not all end together.
- `.tb pool stop` ends every walk at once and the drain then logs those bots out at five per second. A server shutdown ends each walk at the point it has reached instead of finishing it, and the bot logs out where it stands; the walk keeps the reason it began with, so a walk begun for a target cut still waits for that same five per second — six such walkers leave a few at a time instead of all six in one pass. In the last seconds of a shutdown countdown the rest of the pool drains at five per second too, so the final teardown normally has only bound bots or a match's bots to take. Turning the switch off also ends the walks, but the target returns to the configured peak and the walkers rejoin the plan.

Not in this pass: the "rest at the inn at night" share and the crowd caps around meeting places (14 bots in 45 yards). They are their own follow-up. A login never moves the saved position, so no bot is teleported in front of a player.

### The level ladder

With `AiPlayerbot.LevelLadder = 1` (the default, in `aiplayerbot.conf`) the level decides which bot logs in next, not only the offline time:

- The levels are cut into bands of `LevelLadderBandSize` (1-5, 6-10, ... 56-59), and the server's level cap (`MaxPlayerLevel`, 60 on the shipped data) stands alone in the last band.
- The `TargetOnline` slots are split over the bands: each low band gets an equal share (one level of difference at most, the lower bands taking the remainder first) and the cap's band gets `LevelLadderMaxLevelShare` percent of the target, rounded down. The shares always add up to the target.
- The band with the largest shortfall logs in first; inside a band the highest level goes first, and among equal levels the bot offline longest. A band already at its share yields to one still short, and once every band is covered the overflow goes to the highest levels.
- The cap's share is a **hard cap**: beyond it, no max-level character logs in, however many the pool holds. They stay offline as a reserve for `.tb bot add`, hired bots and players; a lowered target or `MaxCharacters` reset hands them no slot.
- The level comes from the character itself while it is in the world, from the core's character cache while it is not (the cache is kept on level-up). A character with no known level counts as level 1.
- This decides logins only. Session ends, a lowered target and `.tb pool stop` log out exactly as before.
- `LevelLadder = 0` restores the plain order: the faction's bot offline longest logs in first.

Every `LevelLadderLogMinutes` the scheduler logs one line with the online count, the band's target and the pool size per band, plus the offline reserve and the highest level in the pool:

```text
TortoiseBots: level ladder online/target(pool) per band 1-5:1/1(6) 6-10:0/1(5) ... 56-59:0/1(3) 60:1/1(4) | reserve 18, highest level 60
```

While the pool is short of its target it also logs `level ladder pass: online X/Y, added A, offline eligible E` once a minute; with the band line it shows why nothing logs in (nothing due yet, a session on the account, or the cap's band full while no low band needs a bot).

## Pruning failed rows

A creation the reconciliation cannot finish is marked `failed` and kept. It is never used and never deleted automatically:

```text
.tb pool prune            # dry run: what would be removed
.tb pool prune confirm    # remove it (needs the account-delete permission)
```

`confirm` re-verifies the database first. `.tb pool prune` alone changes nothing.

## Resetting the pool

A reset deletes every **ready** pool character, one per world tick, then refills to `TortoiseBots.Pool.MaxCharacters`. It is opt-in and runs **only during world startup**. `.reload config` never starts one, and there is no live reset command.

When both registry tables are empty, startup refill first tries to recover existing pool bots. It checks account identity and the original registration stamp, ignores deleted characters and skips claimed bots or accounts without exactly one active offline character on this realm. The log identifies skipped accounts by ID. An unverified identity, stamp mismatch or database failure stops refill. All recovered pairs are saved in one transaction.

Leave `TortoiseBots.Pool.RecoverMissingRegistry = 1` enabled unless you have checked the surviving accounts. Setting it to `0` bypasses recovery on startup. Normal refill can then create replacements even if bots survived.

A restart in the middle of the refill does not lose it. If the world restarts while the refill is still creating characters, the next start reads the generation as applied (so it runs no reset), finds the pool short of `TortoiseBots.Pool.TargetOnline`, and starts a creation job automatically, once. Its size is the same cap-filling one the reset's rebuild uses (bounded by `TortoiseBots.Pool.MaxCharacters`), so the pool ends where the interrupted reset would have left it. It does nothing when a reset is running or failed, when the pool or creation is off, or when the pool already holds enough characters for the target.

```ini
TortoiseBots.Pool.Reset = "off"              # default: never
TortoiseBots.Pool.Reset = "once:fresh-01"   # once, while the token differs from the last completed one
TortoiseBots.Pool.Reset = "always"           # every startup: development only
```

- A token is 1-128 printable, non-space characters. Leaving the same token in place makes every later start a no-op. `always` never overwrites a stored one-shot token.
- Needs `TortoiseBots.Pool.Enable = 1` and `TortoiseBots.Pool.CreatePerMinute > 0`, otherwise the reset refuses.
- The reset moves through planning, deleting, verifying and rebuilding. It records the generation in `tb_pool_state` only after the characters table proves every target gone; a crash mid-reset leaves it unrecorded, so the next start plans again from the remaining rows.
- A reset can shrink a pool that is larger than `MaxCharacters`.

### What it refuses before deleting anything

- A guild led by a pool character has any member outside the pool (including a member with no character row).
- A target owns an auction listing (the core's character deletion does not remove listings).
- A target account carries a player session.
- A database read does not answer.

Unlike the Turtle build, there is no auction settlement phase: the reset refuses a target with a live listing instead of refunding bidders.

### What a reset deletes

- The pool characters and their progress: levels, equipment, bags, bank, quests, professions. Deletion goes through the core's own character deletion.
- The `tb_pool_character` rows for those targets, then the row's state changes to the new generation.
- The `tortoise_bots_lineage` rows: every lineage alt the pool rolled. A reset is the only thing that clears them; the [population settings](settings/world-population.md) describe the lineages.

Login accounts are **not** deleted by a reset; the refill creates new characters on the accounts the registry already holds (or new pool accounts when it needs more). Player accounts and characters are never touched.

### Safe workflow

1. Back up the character database.
2. Set `TortoiseBots.Pool.Reset = "off"` and restart once.
3. Check the pool with [`.tb pool status`](admin-commands.md#the-bot-pool), and prune failed rows if any.
4. Stop the world cleanly.
5. Set `TortoiseBots.Pool.Reset = "once:<token>"` (and keep `Pool.Enable = 1`, `CreatePerMinute > 0`).
6. Start the world and watch the server log and `.tb pool status`. The status line ends with `reset=<mode> phase=<phase> targets=<n> applied=<generation>`.
7. Leave the token in place; a later start with the same token does nothing.

## Retiring the pool

`.tb pool purge` previews retiring the pool from a live realm; only `.tb pool purge confirm` deletes:

```text
.tb pool purge            # preview: what would be deleted, what is kept, and anything that blocks it
.tb pool purge confirm    # delete it (needs the account-delete permission)
```

It deletes every **ready** pool character through the same path and with the same checks as the startup reset, one per world tick, and keeps the login accounts. Player characters, characters on the pool's accounts that are not pool characters, hired companions and auction-house sellers are never touched. It records no generation and refills nothing.

The pool is paused before the first deletion and stays paused across restarts until an admin runs `.tb pool start`; until then the startup reset, the startup refill, explicit creation and the scheduler do nothing. The pause lives in `tb_pool_state.pool_paused`; an existing install applies `forever/sql/characters/2026_12_10_00_tb_pool_pause.sql` once (a confirm refuses until the column is there), while the module's own `CREATE TABLE` includes it on a fresh install.

Both the preview and the confirm block on anything that cannot be verified, or that belongs to somebody else, and then delete nothing:

- a database read that did not answer (the registry, the accounts, the characters table, auctions, guild gold or guild membership);
- a `.tb pool create` job that is still running: it would resume after `.tb pool start` and refill the pool, so let it finish first;
- a pool character that is a guild bot (`tortoise_bots_claimed`): release the claim first;
- an auction listing a pool character owns;
- guild gold a pool character still holds or owes;
- a player session on a pool account;
- a guild led by a pool character that holds a member outside the pool.
