---
id: server-settings-queues
title: Queue settings (dungeon fill & battlegrounds)
category: server
summary: Settings for the module's Classic Group Finder fill, the server-formed bot LFG crews and the Warsong Gulch, Arathi Basin and Alterac Valley bot round.
tags: [config, queues, dungeon, battlegrounds, pvp]
relates_to:
  - world-queues
  - server-settings-performance
  - server-configuration
---

# Queue Settings (Group Finder & Battlegrounds)

These settings configure the bot fill for the Classic Group Finder (a player's listing and the bot-led listings a search shows), the server-formed bot LFG crews that advertise in LookingForGroup, and the battleground round that queues bots into Warsong Gulch, Arathi Basin and (when an operator lists it) Alterac Valley. The dungeon-fill keys live in `aiplayerbot.conf`, the battleground keys in `tortoisebots.conf`; see [How configuration works](../configuration.md).

For what the bots do, see [Dungeon & battleground queues](../../world/queues.md).

## Summary

| Setting | File | Default | What it does |
| :--- | :--- | :---: | :--- |
| [`AiPlayerbot.RandomBotLftEnabled`](#aiplayerbotrandombotlftenabled) | `aiplayerbot.conf` | `1` | Enables the Group Finder fill. |
| [`AiPlayerbot.RandomBotLftUpdateInterval`](#aiplayerbotrandombotlftupdateinterval) | `aiplayerbot.conf` | `15000` | The listing fill timer and the interval between fill passes. |
| [`AiPlayerbot.RandomBotLftMaxFillsPerInterval`](#aiplayerbotrandombotlftmaxfillsperinterval) | `aiplayerbot.conf` | `1` | Most bots grouped into a party per pass. |
| [`AiPlayerbot.RandomBotLftAllowRoleBorrow`](#aiplayerbotrandombotlftallowroleborrow) | `aiplayerbot.conf` | `0` | Lets the fill pull a bot into a role its own spec does not cover. |
| [`AiPlayerbot.GroupFinderMaxBotListings`](#aiplayerbotgroupfindermaxbotlistings) | `aiplayerbot.conf` | `2` | Most bot-led listings per faction on the Group Finder board. |
| [`AiPlayerbot.BotLfgGroups`](#aiplayerbotbotlfggroups) | `aiplayerbot.conf` | `0` | Turns the server-formed bot LFG crews on. |
| [`AiPlayerbot.BotLfgFillAfterMinutes`](#aiplayerbotbotlfgfillafterminutes) | `aiplayerbot.conf` | `10` | How long a crew waits for a player before a bot takes the open slot. |
| [`AiPlayerbot.BotLfgGroupsPer100Bots`](#aiplayerbotbotlfggroupsper100bots) | `aiplayerbot.conf` | `1` | Crews at once per hundred bots online. |
| [`AiPlayerbot.BotLfgMaxGroups`](#aiplayerbotbotlfgmaxgroups) | `aiplayerbot.conf` | `5` | The most crews at once. |
| [`AiPlayerbot.BotLfgOnlyWithPlayersOnline`](#aiplayerbotbotlfggroupsonlywithplayersonline) | `aiplayerbot.conf` | `1` | Only form crews while a real player is online. |
| [`AiPlayerbot.BotLfgChat`](#aiplayerbotbotlfgchat) | `aiplayerbot.conf` | `1` | Post a waiting crew in LookingForGroup and answer whispers. |
| [`TortoiseBots.Bg.Enable`](#tortoisebotsbgenable) | `tortoisebots.conf` | `1` | Turns the battleground round on. |
| [`TortoiseBots.Bg.Maps`](#tortoisebotsbgmaps) | `tortoisebots.conf` | `"wsg,ab"` | Which maps and queues the round plays (`wsg`, `ab`, `av`, `random`). |
| [`TortoiseBots.Bg.FillHumanQueues`](#tortoisebotsbgfillhumanqueues) | `tortoisebots.conf` | `1` | Queues bots into a real player's WSG/AB queue. |
| [`TortoiseBots.Bg.MinPlayersPerTeam`](#tortoisebotsbgminplayersperteam) | `tortoisebots.conf` | `5` | The fill's target per side for WSG and AB (it queues one more). |
| [`TortoiseBots.Bg.Av.MinPlayersPerTeam`](#tortoisebotsbgavminplayersperteam) | `tortoisebots.conf` | `10` | The same for Alterac Valley. |
| [`TortoiseBots.Bg.Av.Tactics`](#tortoisebotsbgavtactics) | `tortoisebots.conf` | `1` | Alterac Valley battle tactics (towers, graveyards, the general). |
| [`TortoiseBots.Bg.MaxInstancesWithBots`](#tortoisebotsbgmaxinstanceswithbots) | `tortoisebots.conf` | `2` | Instances that may hold bots at once. |
| [`TortoiseBots.Bg.MaxBots`](#tortoisebotsbgmaxbots) | `tortoisebots.conf` | `50` | Bots held for battlegrounds server-wide. |
| [`TortoiseBots.Bg.MaxMinutes`](#tortoisebotsbgmaxminutes) | `tortoisebots.conf` | `45` | Longest stay of one bot in one instance. |
| [`TortoiseBots.Bg.Autonomous`](#tortoisebotsbgautonomous) | `tortoisebots.conf` | `0` | Seeds bot-only matches when nobody is waiting. |
| [`TortoiseBots.Bg.AutonomousMaxInstances`](#tortoisebotsbgautonomousmaxinstances) | `tortoisebots.conf` | `1` | Bot-only instances the seeder runs at once. |
| [`TortoiseBots.Bg.MakeRoomForPlayers`](#tortoisebotsbgmakeroomforplayers) | `tortoisebots.conf` | `1` | Frees bot-held seats in a full battleground when real players queue. |

## Group Finder fill

### `AiPlayerbot.RandomBotLftEnabled`
Enables the Group Finder fill.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

The fill answers a player's Group Finder listing and the manual `.bot lfg join` shortcut; it never queues a bot on its own. A search also does not list bot-led groups while it is off. With the key at `0` the fill refuses joins and no bot is grouped or listed.

### `AiPlayerbot.RandomBotLftUpdateInterval`
The listing fill timer, and the milliseconds between fill passes.
**Default:** `15000` · **Values:** 5000 to 60000 (a value outside is clamped) · **Restart:** needed

A posted listing waits this long before bots fill its missing places, so real players who apply first take the seat. Each pass then tops up every waiting player by at most the per-pass budget below.

### `AiPlayerbot.RandomBotLftMaxFillsPerInterval`
Most bots the fill groups per pass.
**Default:** `1` · **Values:** 0 to 5 (a larger value is read as 5) · **Restart:** needed

`0` keeps the fill running but groups nobody.

### `AiPlayerbot.RandomBotLftAllowRoleBorrow`
Lets the fill pull a bot into a role its own spec does not cover.
**Default:** `0` · **Values:** `0` strict, `1` allow borrowing · **Restart:** needed

At `0` a bot fills only a slot its spec covers. At `1` a missing tank may be a warrior, protection paladin or druid, and a missing healer a paladin, priest, shaman or druid; the bot is rebuilt into that role's kit and gets its own kit back when the party ends. Only the bot's own spec is a natural fit either way.

### `AiPlayerbot.GroupFinderMaxBotListings`
Most bot-led groups one faction may have listed on the Group Finder board.
**Default:** `2` · **Values:** 0 to 10 (a larger value is read as 10) · **Restart:** needed

A search tops the board up to this bound with four-bot groups in the searched player's level band, so a player has a group to apply to. `0` turns bot-led listings off while a player's own listing is still filled.

## Bot LFG crews in LookingForGroup

These form the server's own crews when a player does not post a Group Finder listing. They need
`AiPlayerbot.DungeonSelfClear = 1`; with that off the crews stay dormant.

### `AiPlayerbot.BotLfgGroups`
Turns the server-formed bot LFG crews on.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

A crew is four free bots of one faction in a proven plan's level band (`ai_bot_lfg_plan`), with one role left open for a
player. It posts in LookingForGroup when [`AiPlayerbot.BotLfgChat`](#aiplayerbotbotlfgchat) is on and takes a player who
whispers the leader `inv`. With the key at `0` no crew forms, and crews already formed are released on the next pass.

### `AiPlayerbot.BotLfgFillAfterMinutes`
How long a crew waits for a player before a bot takes the open slot.
**Default:** `10` · **Values:** 1 to 60 (a value outside is clamped) · **Restart:** needed

When no player has joined by then, a free bot of the open role joins and the now bot-only group is released after two
minutes. Only read while [`AiPlayerbot.BotLfgGroups`](#aiplayerbotbotlfggroups) is on.

### `AiPlayerbot.BotLfgGroupsPer100Bots`
How many crews exist at once per hundred bots online.
**Default:** `1` · **Values:** 0 to 20 (a value outside is clamped) · **Restart:** needed

`0` forms no crew by itself. A new crew forms at most once a minute while the count is below both this target and the
maximum below. Only read while [`AiPlayerbot.BotLfgGroups`](#aiplayerbotbotlfggroups) is on.

### `AiPlayerbot.BotLfgMaxGroups`
The most crews at once.
**Default:** `5` · **Values:** 0 to 20 (a value outside is clamped) · **Restart:** needed

`0` forms no crew. Only read while [`AiPlayerbot.BotLfgGroups`](#aiplayerbotbotlfggroups) is on.

### `AiPlayerbot.BotLfgOnlyWithPlayersOnline`
Whether crews form only while at least one real player is online.
**Default:** `1` · **Values:** `0` also on an empty server, `1` only with a player online · **Restart:** needed

Only read while [`AiPlayerbot.BotLfgGroups`](#aiplayerbotbotlfggroups) is on. A waiting crew still posts only while a
player of its faction is online.

### `AiPlayerbot.BotLfgChat`
Whether a waiting crew posts in LookingForGroup and answers a player's whisper.
**Default:** `1` · **Values:** `0` no post and no whisper answer, `1` on · **Restart:** needed

The post names the dungeon, the open role and the level band, and asks for a whisper (`inv`, `invite` or `join`). A post
is at most once per group per three minutes and one per faction per 30 seconds. With the key off the crew still forms and
can still be filled by a bot; it just has no chat entry point. Only read while
[`AiPlayerbot.BotLfgGroups`](#aiplayerbotbotlfggroups) is on.

## Battlegrounds

### `TortoiseBots.Bg.Enable`
Turns the battleground round on.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

With it off no bot queues for a battleground, no invitation is answered, nothing is cleaned out of a queue and no bot inside plays an objective. Your own party bots still queue and enter with you through the battlemaster's Join as Group, because the core queues them for you.

### `TortoiseBots.Bg.Maps`
Which battlegrounds the round plays.
**Default:** `"wsg,ab"` · **Values:** a comma-separated list of `wsg`, `ab`, `av`, `random` · **Restart:** needed

Warsong Gulch, Arathi Basin and Alterac Valley are the supported maps; any other word is refused with a warning. Alterac Valley stays off until you add `av`: it needs ten players a side, so it is the most expensive map for the pool. `random` adds the core's random battleground queue (list 32); it is played only while every map the core's random list can pick is also listed here, because the core picks the map of the match, not this round: `Bg.Maps = "wsg,ab,random"` with AV in the core's list keeps random off and `.tb bg status` says `random off: av not in Bg.Maps`. A map whose start data is missing at boot is turned off with one error line, and random names the map that turns it off when one of its maps is not managed or is off. A map is filled only while both sides can reach its own minimum from the pool the server has; a pool too small for it keeps its bots free for the other maps. A random queue's target is the largest minimum of its maps, capped at the smallest full side. Removing a map and reloading the config empties that map's bot queues, also for a bot queued for several maps at once (its other queues stay), and a match already running finishes.

With the round on, a bot inside Warsong Gulch plays the flag round and one inside Arathi Basin plays the node round; neither has a key of its own. Alterac Valley's tactics have the key below.

If the server also runs Karrz's Playerbot module, leave this fill off there (`TortoiseBots.Bg.Enable = 0`) and let that module run its own Alterac Valley fill. Two fills queue the same pool bots against each other, and the core's AV minimum key belongs to that other module.

### `TortoiseBots.Bg.FillHumanQueues`
Queues bots into a real player's battleground queue.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

While a player waits in a queue of one of the maps the round plays, both sides are filled toward the per-side target, at most five bots per side per five-second check. With it off the round only tracks and cleans up queue entries it already made.

### `TortoiseBots.Bg.MinPlayersPerTeam`
The fill's own minimum per side for Warsong Gulch and Arathi Basin.
**Default:** `5` · **Values:** 0 to 40 · **Restart:** needed

The fill aims for this number plus one bot per side, and never more than the map's team size. The extra bot covers one that drops out between checks. At `0` the target is the core's own minimum for the map, which is 1 per side on the shipped data. Alterac Valley uses [`TortoiseBots.Bg.Av.MinPlayersPerTeam`](#tortoisebotsbgavminplayersperteam) instead.

### `TortoiseBots.Bg.Av.MinPlayersPerTeam`
The fill's own minimum per side for Alterac Valley.
**Default:** `10` · **Values:** 0 to 40 · **Restart:** needed

Used only when `av` is in [`TortoiseBots.Bg.Maps`](#tortoisebotsbgmaps). Alterac Valley's own row asks for ten players a side, so the fill never goes below ten however low this is set: the target is this number plus one, clamped to the map's forty, and at least the core's ten. Ten a side is one full match for a normal pool; raise it only when the server has room for more.

### `TortoiseBots.Bg.Av.Tactics`
Alterac Valley battle tactics for the bots inside the match.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config` re-reads it)

Needs `av` in [`TortoiseBots.Bg.Maps`](#tortoisebotsbgmaps). On by default, so adding `av` gives an AV match with tactics; set it to `0` for plain fights, where the fill, the death and the leave are all the round does. At `1` one bot in five defends (the node of its own side an enemy has assaulted, otherwise the nearest tower of its side still standing), the rest attack in their side's order: the Horde takes Stonehearth Bunker, Stonehearth Graveyard, Icewing Bunker, Stormpike Graveyard, both Dun Baldar bunkers and the Stormpike Aid Station; the Alliance takes Iceblood Tower, Iceblood Graveyard, Tower Point, Frostwolf Graveyard, both Frostwolf towers and then Frostwolf Relief Hut. An attacker that assaulted a node waits beside it until it flips or five minutes pass, an attacker with an even guid counter takes Snowfall first while it is neutral or the enemy's, and once every enemy tower the side must take is its own the attackers go for the enemy general. The bots read the match's own world states, so a tower or graveyard an enemy is taking sends one of its defenders to use the banner. Each step is announced in [`.tb bg events`](../admin-commands.md) (`bg node`, `bg objective`, `bg general`). Turning the key off during a match clears the objective walk the bots had.

### `TortoiseBots.Bg.MaxInstancesWithBots`
How many battleground instances may hold bots at once.
**Default:** `2` · **Values:** 0 to 50 · **Restart:** needed

A bot is not queued while the cap is reached. `0` turns the fill off.

### `TortoiseBots.Bg.MaxBots`
How many bots the module holds for battlegrounds server-wide.
**Default:** `50` · **Values:** 0 to 2000 · **Restart:** needed

Queued, invited and inside bots all count. `0` turns the fill off.

A queue is filled only when both sides' shortfall to the map's own minimum fits under this cap: a cap below a map's minimum per side (ten a side for Alterac Valley) never holds bots for a match that cannot start, and leaves them for a queue that can. Lowering the cap while bots already wait (`.reload config`) hands back what the smaller cap cannot pay for: the extra bots above each side's minimum first (`max-bots` in `.tb bg events`), and the whole queue when even the minimum pair no longer fits. Bots already invited keep their invitation, which the accept check declines only when the module holds more than the cap.

### `TortoiseBots.Bg.MaxMinutes`
Longest stay of one bot in one instance.
**Default:** `45` · **Values:** 1 to 240 · **Restart:** needed

At the limit the bot leaves without the Deserter debuff. A bot that entered with its own player leaves with that player instead.

### `TortoiseBots.Bg.Autonomous`
Whether the module seeds bot-only matches when nobody is waiting.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config` re-reads it)

At `1`, once no real player waits in a battleground queue, the module seeds bot-only matches on its own. For each battleground map in [`TortoiseBots.Bg.Maps`](#tortoisebotsbgmaps) (Warsong Gulch, Arathi Basin, and Alterac Valley when `av` is added; the random queue is not seeded) it picks one level bracket (the one already holding the module's bots, otherwise the most populated one that can field the map's per-side minimum on **both** teams) and queues free, ungrouped pool bots on both teams up to the same per-side target the human fill uses (the module minimum plus one; five a side per five-second check).

A match that is running is topped up when a bot leaves, but only into the seats that match physically has on the affected faction: everyone inside it and every outstanding invitation counts, a real player included, so a full side never gets a bot queued behind it. A new bot-only match is seeded only when both teams' share of the minimum fits what [`TortoiseBots.Bg.MaxBots`](#tortoisebotsbgmaxbots) still allows, and each side's minimum is paid before the one-bot margin; waiting bots that can no longer reach the minimum are returned to the pool instead of holding the cap. The seeder runs at most [`TortoiseBots.Bg.AutonomousMaxInstances`](#tortoisebotsbgautonomousmaxinstances) bot-only matches at once, always one below [`TortoiseBots.Bg.MaxInstancesWithBots`](#tortoisebotsbgmaxinstanceswithbots). A bot this seeder queued accepts its invitation without a human in the instance; it is not dropped as an orphan. The moment a real player waits in any battleground queue, seeded entries that have no invitation yet leave the queue and return to the pool, so the seeder cannot hold an instance slot a human's fill needs; a seeded bot already invited or inside keeps its place.

At `0`, only a real player's waiting queue is filled, and a bracket holding nothing but the module's bots never starts an instance.

This costs pool bots that would otherwise be out in the world: one WSG match at the default minimum is twelve bots, and with the default single bot-only instance that is the whole cost (AV is twenty-two for its one match). Leave it `0` unless you want the server to have a match running with nobody online.

### `TortoiseBots.Bg.AutonomousMaxInstances`
How many bot-only battleground instances the seeder keeps at once.
**Default:** `1` · **Values:** 0 to 50 · **Restart:** not needed (`.reload config` re-reads it)

Always kept strictly below [`TortoiseBots.Bg.MaxInstancesWithBots`](#tortoisebotsbgmaxinstanceswithbots): the last instance slot belongs to a real player's queue, so with the default caps the seeder runs one bot-only match and a human who queues in another bracket still gets a filled second match. A value at or above the instance cap is clamped to one below it, and one warning line says so. `0` turns the seeder's matches off; an instance cap below two does the same, because no slot is spare.

### `TortoiseBots.Bg.MakeRoomForPlayers`
Whether free bots leave a full battleground to make room for waiting real players.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config` re-reads it)

When a real player (or a player-led group) waits uninvited in a battleground queue and a running or waiting instance of that map and bracket has no physical room left on their faction while free bots hold seats there, enough free bots leave without the Deserter debuff so the waiting players get invited into that instance instead of waiting for a new one. Pending invitations not yet inside leave first, then the lowest score (honorable kills plus objectives), then the most recent joiner; flag carriers, bots in combat, and bots bound to or grouped with a player are never removed. A group frees all of its seats or none. At `0`, bots already in or invited to an instance never leave for a waiting player.

## Keys that do nothing on the Forever build

<a id="aiplayerbotrandombotbgenabled"></a>
<a id="aiplayerbotrandombotbgautonomous"></a>
<a id="aiplayerbotwsgflagroles"></a>
These keys appear in the Turtle version's config, and the Forever template does not ship them because no part of the build reads their values. Setting one changes nothing; the rounds above use the module keys instead. The generated [key census](../config-keys.md) lists each one with where it is read.

| Key | What it was for |
| :--- | :--- |
| `AiPlayerbot.RandomBotBgEnabled` | The old battleground service switch. Use `TortoiseBots.Bg.Enable`. |
| `AiPlayerbot.RandomBotBgAutonomous` | The old bot-only seeding switch. Use `TortoiseBots.Bg.Autonomous`. |
| `AiPlayerbot.RandomBotBgAutonomousMaxInstances` | The old seeder's instance cap. Use `TortoiseBots.Bg.MaxInstancesWithBots`. |
| `AiPlayerbot.RandomBotBgQueueInterval` | The old seeder's cadence. The seeder here runs on the human fill's five-second pass. |
| `AiPlayerbot.RandomBotBgMaxQueuePerInterval` | The old seeder's per-pass budget. The seeder here queues five bots a side per pass. |
| `AiPlayerbot.WsgFlagRoles` | The old split of a Warsong Gulch team into attackers, defenders and midfielders. No battleground objective rows exist here. |
| `AiPlayerbot.HireAllowPvP` | Controls whether hired companions may enter battlegrounds (see [hiring settings](hiring.md)). |
