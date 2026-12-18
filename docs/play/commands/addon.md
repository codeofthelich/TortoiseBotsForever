---
id: play-commands-addon
title: TortoiseBotsForeverManager Addon
category: play
summary: Installing the Forever addon, what its tabs do, and the TBM messages the server answers.
tags: [addon, tbm, gui, player-controls]
relates_to:
  - play-commands
  - play-getting-started
  - play-commands-bot-panel
---

# TortoiseBotsForeverManager Addon

**TortoiseBotsForeverManager** is the addon for the Forever build. It gives the bots' orders and state a graphical face: party orders, the roster, inventory, behaviour toggles, loot history, guild orders and the run status.

## Installation

1. Download the addon from <https://gitlab.com/tortoisebots/TortoiseBotsForeverManager>.
2. Extract it so the file lands at:
   ```text
   World of Warcraft/Interface/AddOns/TortoiseBotsForeverManager/TortoiseBotsForeverManager.toc
   ```
   (not inside a second folder of the same name).
3. Log in and type `/tbfm` in chat to open or close it. `/tb`, `/tbot` and `/tortoise` work too.

Playing without it works too. When the server enables the hint (`TortoiseBots.Player.AddonHint = 1`; it is off by default), a client that has sent no add-on message by about 45 seconds after entering the world gets one system line saying that the bots have a control panel and where to get it. The line is shown once per character and does not come back on a later login; a GameMaster can clear that with `.tb addonhint reset <character>`. GameMasters and higher security levels never get the line themselves. The delay is `TortoiseBots.Player.AddonHintDelay` (45 seconds by default, kept between 10 and 300).

It is a different addon from the Turtle build's TortoiseBotsManager. The two share a protocol dialect, not a UI.

## Tabs

The window groups the work the way a party does it. Fight, Camp, Party, Guild, Roster and Log are always shown; Raid appears while you are in a raid, and Dungeon and Loot appear only when the server advertises `dungeon-run` or `loot-log`.

| Tab | What it is for |
| :--- | :--- |
| **Fight** | The party in a pull: attack, pull, crowd control and the combat toggles. |
| **Camp** | Between pulls: rest, loot, repair, sell, the camp and ready orders. |
| **Party** | Who does what: roles, follow and stay, formation, buffs and blessings. |
| **Roster** | Who is logged in: your owned characters, their state and the login, logout, invite and summon actions. |
| **Armory** | Gear readiness: the spec and role each of your bots plays, hit and tank defense against an opponent three levels up, and a strip of equipped slots marking empty slots and missing permanent enchants. Lists claimed guild bots, your own alts in the guild and your party bots, online or offline; the equipment strip appears only for an online bot. Shown when the server advertises `armory`. |
| **Guild** | The claimed guild bots, their professions and gear lock, and their guild orders. |
| **Raid** | The raid layout and raid-only orders; shown only while you are in a raid. |
| **Dungeon** | The dungeon run status and plans; shown only when the server advertises the `dungeon-run` capability. |
| **Loot** | Loot and roll history; shown when the server advertises `loot-log`. New loot and roll rows arrive live as the bots find them, without re-requesting a page. |
| **Log** | The protocol log: every `TBM:` line the server sent, for support and checking a panel. |

## What the server answers

The addon sends short verbs over the addon channel, not chat text. The Forever server registers these verbs:

| Verb | What it does |
| :--- | :--- |
| `action <intent>` | The party-wide orders: `attack`, `stop`, `follow`, `stay`, `flee`, `guard`, `stance`, `engage`, `rebuff`, `interrupt`, `pull`, `pullback`, `end pull`, `come`, `hold`, `comestay`, `free`, `focus skull`, `cc <mark> [bot]`, `cc clear [bot]`, `aoe [on\|off\|status]`, `loot [on\|off\|status]`, `auto cc [on\|off\|status]`, `sap [on\|off] [bot]`, `corpse run`, `release`, `repair`, `sell`, `learn`, `rest`, `drink`, `eat`, `use [bot]`, `ready`, `trade`, `raid status`, `raid tankface` and `raid douse`. The `raid custom` intents are refused because that content does not exist on ForeverCore. The **Auto CC** toggle (`auto cc [on\|off\|status]`) is on by default for bots owned by a real player in a party (open world and 5-man dungeons); raids, battlegrounds and a guided dungeon run keep their own crowd-control rules. An explicit off from the addon or `.bot action auto cc off` is saved with the bot's strategies, so it survives a reload and wins over the default. |
| `free` | A bare `free` from an older panel: the same order as `action free`. |
| `formation [botName] <formation>` | The party formation, or that bot's (the formation word may come first). |
| `strategy <+/-/~>name[,name...] [@role|botName]` / `strategy reset` | The scoped bots' strategies. |
| `downtime` | The same town errand as `.bot downtime`: the panel gets the ok line or the refusal code. |
| `roster` / `list` | The roster snapshot, the handshake trailer and the party's movement states. |
| `who`, `stats`, `add`, `logout`, `remove`, `summon`, `revive`, `maintenance`, `autogear`, `hire`, `status`, `lease`, `command`, `cc`, `ready`, `loot`, `focus`, `release`, `corpse`, `corpserun`, `learn` | The same words as the `.bot` commands of those names (`hire` is the fast path and needs `AiPlayerbot.HireAnywhere`). `revive` answers the same `TBM:ACTION_ACK\|revive\|<scope>\|<count>\|<detail>` line: `bot:<Name>` with count 1 for one bot, and `party` with the number raised for `revive all` (its `revive-row` lines are sent as data before it). |
| `role <bot\|self> <tank\|healer\|dps\|clear\|spec>` | The `.bot role` command: the bot's combat role or a class spec, with the kit and gear following. The Party tab's role and spec pickers send it. |
| `talents <bot> [reset]` | The `.bot talents` command: spend the bot's free talent points, or with `reset` wipe and re-spend its build. |
| `armory [<botName>]` | The gear readiness snapshot of the bots you may order (the `.bot armory` command): claimed guild bots, your own alts in the guild and your party bots, online or offline. Offline bots get a row with their cached name, class and level but no equipment strip. Answers `TBM:ARMORY_BEGIN`, one `TBM:ARMORY` per bot and a `TBM:ARMORY_EQ` strip for each online bot, `TBM:ARMORY_END`, then the `TBM:ACTION_ACK\|armory\|roster\|<count>\|-` line. Advertised as the `armory` capability. |
| `alts` | One line per owned bot playing on its own (free mode). |
| `inv` / `inventory` / `item` | The inventory snapshot, and item moves into and out of a bot's bags. |
| `trade` | Drives a trade window with a bot. |
| `behavior`, `totem`, `blessing`, `choice`, `service` | The class and behaviour orders behind those `.bot` verbs. `behavior`, `totem`, `blessing` and `choice` take `bot`, `party` or `raid`, and `raid` resolves every bot in the raid, not only your subgroup; `service` takes `bot` or `party`. |
| `professions` | A bot's profession skills, known recipes and the recipes it could learn. |
| `lootlog` | Paged loot and roll history. Rows for new loot and roll votes are also pushed live as bots find them. |
| `order` | Guild orders: list, search, preview, steps, the guild-bot rank report, and the give (`farm`, `craft`, `buy`, `enchant`), `cancel`, `reassign` and `meet` mutations. |
| `command <bot> bank [query]` | The bank panel's transport: `command <bot> bank` lists the bot's personal bank at a nearby banker, `command <bot> bank <item>` deposits and `command <bot> bank -<item>` withdraws, exactly as the [whisper words](whispers.md#banking) do. The bank words are claimed by the whisper path; any other `command` tail runs as the `.bot command` proxy. |
| `ai` | Saved strategy presets. |
| `features` | The server's player-facing switches; `features all <text>` searches the module's settings. |
| `run` | Run status, the nearest plan (`run here`) and the plan list; `run start [<plan>] ...`, `run pause`, `run resume`, `run stop [reason]` and `run events [since=<seq>]` drive the player commander's run (`.bot run`) and answer its lines plus the one `TBM:ACTION_ACK`/`TBM:ACTION_ERR`. |
| `commander bind party [<LeadBot>]` / `commander bind <LeadBot> [<Bot> ...] [inparty]` / `commander unbind` / `commander status` / `commander view on\|off` | The player's binding of its own bots (`AiPlayerbot.RemoteCommander`/`AiPlayerbot.DungeonSelfClear`): the same handler and the same human lines as `.bot commander`, sent as addon lines plus the one `TBM:ACTION_ACK`/`TBM:ACTION_ERR` with the intent `commander bind`, `commander unbind`, `commander status` or `commander view`. Advertised as `commander`, `commander:bind`, `commander:unbind`, `commander:status`, `commander:view`; with the view on, the server also pushes the `TBM:VIEW` frames described in [Commander Commands](commander.md#perception-feed-bot-commander-view-onoff). |
| `cmd <order> [arguments]` | The player's orders over that binding: the same handler and the same lines as `.bot cmd <order>` (the `.tb cmd` order set), sent as addon lines plus the one `TBM:ACTION_ACK\|cmd <order>\|<scope>\|<n>\|<result>` or `TBM:ACTION_ERR\|cmd <order>\|<code>\|<text>`. Advertised as `cmd`. |

A verb the server cannot run answers one `TBM:ACTION_ERR|<verb>|<code>|<text>` line, so the addon never waits forever. The addon's Free button sends `action free` (older panels sent a bare `free`); both are the free-move order now.

### Update notice

At server start the module asks GitHub once, in the background, for the newest release of the module and of the addon. The answer rides the handshake as `TBM:LATEST|<module>|<addon>`; the addon compares the two tags with what is installed and offers the newer download. The `TBM:CAPS` token `min-addon=1.1.0` names the oldest addon release that never falls back to a GameMaster-only `.tb` chat word for a non-GM player; an older addon must show an update notice instead of using that fallback. An offline server, a failed or rate-limited lookup and `AiPlayerbot.UpdateCheck = 0` all leave both fields as `-`, and the addon shows nothing. Nothing about the lookup blocks startup: it is one `curl` with a short timeout, off the world thread.

### Capabilities

The handshake sends `TBM:CAPS` with the features this server really has. Always: `claimed-roster`, `min-addon=1.1.0`, `inventory`, `professions`, `loot-log`, `behavior`, `service`, `totem`, `blessing`, `blessing-player`, `choice`, `ai`, `pull-seconds`, `flee`, `engage`, `use-object`, `armory`, `guild-orders`, `guild-order-steps`; in the engine build also `dungeon-run` (the `run` verb) and `focus-mark` (the direct `focus` verb). Live-config capabilities are appended only when their switch is enabled: `downtime` (`TortoiseBots.World.Downtime`), `autogear` (`AiPlayerbot.OwnedBotAutogearEnabled`), and `upkeep` (`AiPlayerbot.OwnedBotMaintenanceEnabled`). `guild-order-nobuy` is added while `AiPlayerbot.GuildOrderPlayerBuy` is off, so the addon hides its Buy option; with the switch on the token is absent and Buy is offered. `guild-order-farm` is added while `AiPlayerbot.GuildOrderPlayerFarm` allows any Farm order; without it the addon hides Farm. The token carries no source filter: the addon offers every Farm filter, and the server names the unsupported source when a give is refused. The addon's Farm window offers the Herbs, Ore, Cloth, Leather and Fish filters; a server that refuses a source says so when the player gives it. For a GameMaster: `tb-gm`. When companion hiring is on: `hiring`; when `.bot hire` works away from a recruiter: `hire-anywhere`. The addon only lights a button whose capability is on the line.

## Transport

- The client sends addon messages on the prefix `TBM`. The server accepts them when they arrive as your own self-whisper or on the group addon channel.
- On the roster reply the server names the channel it accepts in `TBM:TRANSPORT|<party|whisper|none>`: `party` while you are in a non-battleground group (or have a pre-battleground group) and the server's addon channel is on; `whisper` when the server's addon channel is on and you are solo or in a battleground group without a pre-battleground group (the addon sends self-whispered `TBM` addon messages and receives self-whispered replies); `none` when the addon channel is off. Older addons that only treat `party` as an addon channel treat `whisper` the same as `none` and fall back to plain `.bot` chat, so this is backward compatible.
- Commands are queued per requester and drained on the world thread; the cap is 128 pending commands per player. Past the cap, the excess is dropped and one error line says how many.
- A line is at most 255 bytes each way. A longer reply part is cut at 255 bytes (the server logs that once); structured lists are sent as counted `BEGIN`/`END` chunks so each row fits.
- Addon-language chat never commands a bot: a `TBM` message is a request to the addon channel, not an order to a bot's AI.

## Message streams

Every structured line starts with `TBM:`. The ones the Forever server sends:

| Stream | Meaning |
| :--- | :--- |
| `VERSION`, `PROTO`, `LATEST`, `VERBS_*`, `CAPS`, `TRANSPORT` | Handshake: module version, protocol level and minimum addon level, update-check result (`-` when unknown), advertised verbs, capabilities and the command channel. |
| `ROSTER_BEGIN`, `ROSTER`, `ROSTER_END` | The roster: one row per owned character (`guid`, name, class id, state, grouped, location, class name). The state is `online`, or `removing` once its session has been asked to log out. A hired companion is not a row (its Logout would delete it); `BOTSTATE` still names it, so the bot panels work. |
| `ALTBOTS` | Comma-separated alts of yours playing on their own (`AiPlayerbot.AltBots`). |
| `ALTSUM`, `ALTSUM_END` | One away-summary line per such alt (level, gold, quests, deaths, equipped upgrades, zone), then the count. |
| `CC_ASSIGN_BEGIN`, `CC_ASSIGN`, `CC_ASSIGN_END` | The party bots holding a crowd-control mark. |
| `CLAIMED_BEGIN`, `CLAIMED`, `CLAIMED_END` | The Guild tab: one row per guild bot you control (`guid`, name, class id, level, state, grouped, location, gear lock, professions, alt flag, class name), then your own alts playing on their own in your guild (alt flag 1). The state reads `starting`, `online`, `removing` or `offline`; professions are `<skillId>:<value>` pairs in ascending skill order (`-` when none); the gear lock is 1 at level 60. |
| `BOTSTATE_BEGIN`, `BOTSTATE`, `BOTSTATE_END` | The party bots' movement and behaviour state (`move=follow\|stay\|guard\|free\|flee\|custom`, `sap=<on|off>`, class toggles and active specs). |
| `ARMORY_BEGIN`, `ARMORY`, `ARMORY_EQ`, `ARMORY_END` | The gear readiness snapshot from `.bot armory`/the `armory` verb: the claimed guild bots, your own alts in the guild and your party bots, online or offline. A row carries spec, role, hit and defense against an opponent three levels up, and stats; an offline row has the cached name, class and level and `-` stats. One `slot:itemId:enchantId:miss:quality` strip follows each online bot only (a strip longer than one message arrives in numbered `part/parts` lines). The shapes are on the [Bot Panel](bot-panel.md#bot-armory) page. |
| `INV_BEGIN`, `INV_EQ`, `INV_ITEM`, `INV_END` | One bot's inventory snapshot: money, equipped items with durability, carried items, free and total slots. |
| `PROF_BEGIN`, `PROF`, `RECIPE`, `RECIPE_MISSING`, `PROF_END` | A bot's professions, known recipes (with their skill steps and order verdict) and learnable recipes. |
| `TOTEM`, `BLESSING`, `CHOICE`, `SERVICE` | The shaman totem loadout, paladin blessings, class choices, and what a bot can conjure or portal. |
| `LOOT_BEGIN`, `LOOT`, `LOOT_END` | One page of loot and roll history with the cursor for the next page. A single `TBM:LOOT` row also arrives live, outside any page, as each bot loots an item or casts a roll vote. |
| `ORDER_BEGIN`, `ORDER`, `ORDER_END` | The guild order list: each row is `TBM:ORDER\|<bot>\|<type>\|<itemId>\|<item>\|<have>\|<want>\|<state>\|<reason>\|<zone>\|<difficulty>\|<hours>\|<keep>\|<parent>\|<goldCap>\|<step>\|<need>\|<carry>\|<bring>`. `<type>` is `farm`, `craft`, `buy` or `enchant`; an enchant row's `<itemId>` is the enchant spell and `<item>` its name. `<reason>` is `-` while nothing needs explaining; a working farm row carries `deaths` after three deaths at one place moved its zone or route, until the bot reaches the zone. `<hours>` is `1`–`24` or `inf` (no time limit); `<keep>` is `keep` or `-`; `<bring>` is the comma-separated materials the player supplies, or `-`; `<carry>` is the count in the bot's bags and mailbox not delivered yet (`0` once the hand-off succeeded). |
| `ORDER_ACCESS` | The guild's bot rank and what it reaches: bank tabs, guild gold and whether you may change the rank. |
| `ORDER_STEPS_BEGIN`, `ORDER_STEP`, `ORDER_STEPS_END` | The on-demand step timeline of one order. |
| `ORDER_ENCHANTS_BEGIN`, `ORDER_ENCHANT`, `ORDER_ENCHANTS_END` | An enchant search result or the enchant catalogue a bot knows: `TBM:ORDER_ENCHANT\|<spellId>\|<name>\|<slot>\|<reqSkill>\|<verdict>\|<reagents>`, where `<reagents>` is `itemId:need:have` joined by `;` (`-` when the cast needs none) and `<verdict>` is `ok` or the reason token. |
| `ORDER_ITEMS_BEGIN`, `ORDER_ITEM`, `ORDER_ITEMS_END` | An item search result. |
| `ORDER_WHO_BEGIN`, `ORDER_WHO`, `ORDER_WHO_END` | A guild-wide craft or enchant search: `TBM:ORDER_WHO\|<kind>\|<id>\|<name>\|<quality>\|<slot>\|<reqSkill>\|<bots>`. An enchant row's `<id>` is the spell, `<slot>` its slot token and `<bots>` is `name:skill:have:need:busy` joined by `;`. |
| `ORDER_PREVIEW` | What an order would do, from the same planner the order uses: `TBM:ORDER_PREVIEW\|<bot>\|<kind>\|<itemId>\|<item>\|<want>\|<missing>\|<difficulty>\|<zone>\|<reagents>\|<minutes>\|<goldCap>\|<bring>`. `<minutes>` is the farm order's rough finish time (travel, work and delivery) or `0` when the order has no estimate. |
| `RUN`, `RUN_HERE` | The party's run status and the nearest plan on your map. |
| `FEATURE`, `CONFIG_BEGIN`, `CONFIG`, `CONFIG_END` | The server's switches, and the result of a settings search. |
| `ACTION_TARGET`, `ACTION_PENDING` | A slow order (the `cmd loot\|open\|use\|gossip` tasks) resolved its target and was accepted: `ACTION_TARGET\|<intent>\|bot:<Name>\|<guid>\|<entry>` and `ACTION_PENDING\|<intent>\|bot:<Name>\|<seconds>\|<guid>`, sent before the result line. `<guid>` is the target's 32-hex server guid, the same text the order's reply `target=` field carries. |
| `ACTION_ACK`, `ACTION_ERR` | One answer to one request: what ran (with the scope and count) or why it did not. An order give's `ACTION_ACK` detail starts with its kind and, for a farm order, carries the same estimate sentence as its preview. |

The Turtle build's perception feed (`VIEW`) and the scout lines are not wired on Forever, so they never arrive.

## See also

- [Bot Commands Overview](README.md) for the `.bot` verbs the panels mirror.
- [Bot Panel](bot-panel.md) for the inspection and gear commands in text form.
