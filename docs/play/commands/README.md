---
id: play-commands
title: Bot Commands Overview
category: play
summary: The channels that command bots on ForeverCore, the player `.bot` verbs, the addon channel and the GameMaster `.tb` host commands.
tags: [commands, player-controls, cli]
relates_to:
  - play-commands-party-actions
  - play-commands-commander
  - play-commands-roster-and-hiring
  - play-commands-bot-panel
  - play-commands-whispers
  - play-commands-addon
  - play-commands-los-query
  - play-commands-bot-snapshot
  - server-admin-commands
---

# Bot Commands Overview

This page is the index of the command surfaces the Forever build actually has. Everything here is live on the Forever server; Turtle-only words are named where you would look for them.

## Control channels

| Channel | How you use it | What it carries |
| :--- | :--- | :--- |
| **`.bot` chat** | Typed in chat or bound to a macro | Ownership, movement, the party toggles and the panel verbs listed below. Handled by the module's player entry. |
| **Whisper or party chat** | `/w <BotName> <words>`, or the same words in the bot's party | The bot's own command list (loot, vendors, quests, strategies, training), the automatic fill of an object you use, the bank words (`bank`, `gbank`/`gb`), and, on a server that enables them, the multi-user object words (`use <object>`, `ritual <name>`, `soulstone [name]`) and a guildless player's request to join a bot-run guild. See [Whisper Commands](whispers.md). |
| **Addon (TBM channel)** | The TortoiseBotsForeverManager addon | Party-wide orders (`action`), roster, inventory, behaviour, blessing, choice, totem, service, loot history, guild orders and run status. See [Addon](addon.md). |
| **`.tb` console** | A GameMaster in chat, or the server console | Host commands: bot login and group, pool, plans and runs, orders, gear, talents, traces and test helpers. A player may also use `.tb order`, `.tb role`, `.tb lfg`, `.tb party` (read-out), `.tb master` and `.tb pet <bot> order` for their own bots; other `.tb` words answer GameMaster-only. |

When enabled, `say it` in whisper or party chat has a separate 10-second cooldown per bot. Repeats during that cooldown are rejected before selecting a chat reaction. See [Whisper Commands](whispers.md).

### `.bot action` and the addon's `action` verb

`action <intent>` is one executor with two surfaces: the addon channel (the Fight, Camp and Party panels send it) and a typed `.bot action <intent>` in chat. Both answer with the same `TBM:ACTION_ACK|...` / `TBM:ACTION_ERR|...` line, which is what TB prints in chat for the typed form.

The orders the server runs this way are: `attack`, `stop`, `follow`, `stay`, `flee`, `guard`, `stance`, `engage`, `rebuff`, `interrupt`, `pull`, `pullback`, `end pull`, `come`, `hold`, `comestay`, `free`, `focus skull`, `cc clear`, `ready`, `release`, `repair`, `sell`, `learn`, `rest`, `drink`, `eat`, `use`, `trade`, `raid status`, `raid tankface` and `raid douse`. A parseable intent the server does not run answers one `TBM:ACTION_ERR` line with its reason (the `raid custom` intents, party CC picks and behaviour toggles are named there).

## Player commands (`.bot`)

| Command | What it does | Documented in |
| :--- | :--- | :--- |
| `.bot help` | Prints this command list in chat. | [Bot Panel](bot-panel.md) |
| `.bot version` (also `v`, `about`, `credits`) | Module version and credits. | [Bot Panel](bot-panel.md) |
| `.bot features` | Lists the server's player-facing switches (the addon's Info window). | [Bot Panel](bot-panel.md) |
| `.bot offers on\|off\|status` | Stops or restores the pool bots' quest-group offers for your Battle.net account (RAM, until the server restarts). | [Bot Panel](bot-panel.md) |
| `.bot language auto\|en\|status` | Switches module bot whispers for your Battle.net account between your client's language (`auto`) and English (`en`) until restart. | `forever/docs/TB-COMMANDS.md` |
| `.bot raidchat off\|on\|status` | Stops or restores the bots' party and raid mechanic calls (bomb, charm, crowd control, boss, wipe) for your Battle.net account, until restart. | [Bot Panel](bot-panel.md) |
| `.bot who [all]` (also `roster`, `list`) | Lists the bots you may order, one line each; a GM may add `all`. | [Roster and Hiring](roster-and-hiring.md) |
| `.bot add <name>` | Logs in one of your own characters as a bot; it joins your party. | [Roster and Hiring](roster-and-hiring.md) |
| `.bot logout <bot>` (also `remove`) | Logs your bot out; on a hired companion it dismisses the hire and deletes its character. | [Roster and Hiring](roster-and-hiring.md) |
| `.bot alts` | What your alts did while they played on their own (`AiPlayerbot.AltBots`). | [Roster and Hiring](roster-and-hiring.md) |
| `.bot hire <class> [race] [male/female] [tank/healer/dps\|spec] [tier] [level=<n>]` | Hires a companion at the recruiter; works anywhere only with `AiPlayerbot.HireAnywhere`. | [Roster and Hiring](roster-and-hiring.md) |
| `.bot summon <bot>` | Brings your own bot, or the companion you hired, to your side (no party needed), with a per-bot wait, and not in a battleground. | [Roster and Hiring](roster-and-hiring.md) |
| `.bot invite <bot>` | Your own bot, or a guild bot you control, joins your party (a sixth member makes a raid when raids are on). | [Roster and Hiring](roster-and-hiring.md#guild-bots) |
| `.bot revive <bot\|all> [here]` | Raises a dead bot of yours, or every dead bot you may raise, with full health and mana; `here` brings it to you too. | [Roster and Hiring](roster-and-hiring.md#revive) |
| `.bot goto <bot>` | Takes you to one of your own bots (available only when the server turns the switch on, with its wait and fee). | [Roster and Hiring](roster-and-hiring.md#go-to) |
| `.bot follow <bot> [member]` | The bot follows you, the named member or your target. | [Party Actions](party-actions.md) |
| `.bot stay <bot>` | The bot stands where it is. | [Party Actions](party-actions.md) |
| `.bot attack <bot>` | The bot attacks your selected target. | [Party Actions](party-actions.md) |
| `.bot flee <bot>` | The bot runs from the fight. | [Party Actions](party-actions.md) |
| `.bot action <intent>` | TB's party orders in chat: `attack`, `pull [seconds] [ranged\|body]`, `pullback`, `stance`, `engage`, `repair`, `sell`, `rest`, `use [bot]`, `trade`, `raid [status\|tankface\|douse]`, and the rest of the intent list above. Answers in the `TBM:ACTION_ACK`/`ACTION_ERR` line. | [Party Actions](party-actions.md) |
| `.bot raid status\|tankface\|douse` | The raid tactics: what raid work each scoped bot runs, one step that turns a held boss's front away from the raid, or one rune doused with the quintessence in the bot's bags. | [Party Actions](party-actions.md) |
| `.bot guard <bot>` / `.bot free <bot>` | The bot holds the spot it stands on, or moves on its own again. | [Party Actions](party-actions.md) |
| `.bot interrupt <bot>` | That bot interrupts your selected caster. | [Party Actions](party-actions.md) |
| `.bot place <shape> [tight\|normal\|wide\|<yd>] [here\|target\|cursor\|tank\|at:<x>,<y>] [face:<deg>] [who...]` / `.bot place follow` | Puts your commanded bots in a shape and keeps them there after every fight; `cursor` waits for your minimap ping. `guard`, `stay` or `free` on a placed bot replaces its place. | `forever/docs/TB-COMMANDS.md` section 20 |
| `.bot rally [here\|clear\|at:<x>,<y>]` / `.bot fallback [rally\|last\|here\|at:<x>,<y>]` | Sets the rally point; every bot drops its target and forms up there. | `forever/docs/TB-COMMANDS.md` section 20 |
| `.bot resume` | Ends a fall back or a placement: the bots follow again. | `forever/docs/TB-COMMANDS.md` section 20 |
| `.bot pullback` | The party tank opens from range and returns to you. | [Party Actions](party-actions.md) |
| `.bot repair` / `.bot sell` / `.bot rest` (also `drink`, `eat`) | The camp chores on the scoped bots: repair or sell the junk at any repair npc or vendor in reach (a summoned field repair bot counts), sit and eat and drink. | [Party Actions](party-actions.md) |
| `.bot formation [botName] <default\|melee\|queue\|chaos\|circle\|line\|shield\|arrow\|near\|far>` | Sets the party formation, or that one bot's. | [Party Actions](party-actions.md) |
| `.bot strategy <+/-/~>name[,name...] [@tank\|@heal\|@dps\|@melee\|@ranged\|botName]` / `.bot strategy reset` | Changes the scoped bots' strategies (all states), or restores their kit. | [Party Actions](party-actions.md) |
| `.bot use [bot]` | The nearest usable object to you (a door, lever, chest, quest object) is used by the best scoped bot, which walks to it. | [Party Actions](party-actions.md) |
| `.bot trade [bot] [money]` | Opens a trade window with that bot, or with your selected bot, and puts `money` on its side when given. | [Party Actions](party-actions.md) |
| `.bot downtime [bot]` | Sends the scoped owned alt on its town errand: class trainer, grey junk at a vendor, gear repair, then back to you. Off by default (`TortoiseBots.World.Downtime`). | [Party Actions](party-actions.md) |
| `.bot stats [<bot>]` | One line about your fleet, or about one bot. | [Bot Panel](bot-panel.md) |
| `.bot status <bot>` | Its lifecycle stage, whether an AI is attached, the movement word, its focus mark and its master. | [Bot Panel](bot-panel.md#bot-status) |
| `.bot lease [status]` | The activity lease each online bot holds (Idle, Dungeon or PlayerMaster), counted for the world and listed for the bots you may see. | [Bot Panel](bot-panel.md#bot-lease) |
| `.bot command <bot> <words>` | Hands the words to that bot through the same path as a whisper, so a macro can route an order without addressing the bot. | [Whisper Commands](whispers.md#the-bot-command-proxy) |
| `.bot cc <mark> [bot]` / `.bot cc clear [bot]` | Puts a crowd-control mark on your target, through the named bot, your selected bot or the best-suited party bot; `clear` removes it. | [Party Actions](party-actions.md#direct-bot-verbs) |
| `.bot ready <bot>` | That one bot runs its readiness check and answers it. | [Party Actions](party-actions.md#direct-bot-verbs) |
| `.bot loot [on\|off]` | The corpse-looting toggle over the scope; a bare word flips it. | [Party Actions](party-actions.md#direct-bot-verbs) |
| `.bot focus <bot\|party> <mark\|clear\|status>` | The raid mark that bot attacks first (`clear` restores Skull), or the mark it holds now. | [Party Actions](party-actions.md#direct-bot-verbs) |
| `.bot release [bot]` / `.bot corpse run [bot]` (also `.bot corpserun [bot]`) / `.bot learn [bot]` | Releases a dead bot's spirit, sends it back to its corpse, or trains it at a nearby trainer; no name keeps the current scope. | [Party Actions](party-actions.md#direct-bot-verbs) |
| `.bot armory [<bot>]` | The gear readiness of the bots you may order (claimed guild bots, your own alts in the guild, party bots), online or offline: spec and role, hit and defense against an opponent three levels up, the stats sheet and, for an online bot, the equipped slots with their missing enchants. | [Bot Panel](bot-panel.md) |
| `.bot ah <status\|reload\|empty\|update>` (also `.bot ahbot`) | GameMasters: the offline auction-house seller and buyer's status, config/item-pool reload, empty or forced cycle. | [Admin commands](../../server/admin-commands.md#the-auction-house-seller) |
| `.bot maintenance <bot>` | Restocks the bot's reagents, potions, food and water, class consumable, bandages, ammo and thrown weapon, then repairs and saves it, when upkeep is enabled. | [Roster and Hiring](roster-and-hiring.md) |
| `.bot role <self\|bot> <tank\|healer\|dps\|clear\|spec>` | Sets the combat role or a class spec; the combat kit, gear scoring and autogear follow at once. A spec word is refused while a dungeon run, a group fill or the dungeon finder holds the bot's role. | [Roster and Hiring](roster-and-hiring.md#roles-and-specs) |
| `.bot talents <bot> [reset]` | Spends the bot's free talent points along its build, or with `reset` wipes the build and re-spends it (a respec). | [Roster and Hiring](roster-and-hiring.md#roles-and-specs) |
| `.bot autogear <bot> [quality\|ilvl]` | Gears your own bot in level-appropriate items. | [Roster and Hiring](roster-and-hiring.md) |
| `.bot regear <bot\|all>` | Re-rolls a companion's gear within the same strength (with `AiPlayerbot.VariedCompanionGear`). | [Roster and Hiring](roster-and-hiring.md) |
| `.bot behavior <bot\|party\|raid> <toggle> <on\|off>` (also `behaviour`) | Turns a persistent behaviour on or off (loot, AoE, auto CC, mana saving, potions, and more). | [Bot Panel](bot-panel.md) |
| `.bot totem <bot\|party\|raid> ...` | Pins a shaman's totems per element, sets them as a set, or shows them. | [Bot Panel](bot-panel.md) |
| `.bot blessing <bot\|party\|raid> ...` | Orders a paladin's blessing per class, or for one player. | [Bot Panel](bot-panel.md) |
| `.bot choice <bot\|party\|raid> ...` | Orders a paladin aura, hunter aspect, warlock curse, rogue poison or pet. | [Bot Panel](bot-panel.md) |
| `.bot service <bot\|party> [portal <spellId>\|conjure <food\|water\|healthstone>]` | Lists what the bot can conjure or portal, or casts one: `portal` casts a learned mage portal (the rune is granted), `conjure` casts the best rank of the line and the items land in the bot's bags. | [Bot Panel](bot-panel.md) |
| `.bot lfg join <dungeon id> <tank\|healer\|dps>` / `.bot lfg status` / `.bot lfg leave` | The manual Group Finder fill for your own character: starts the fill for that dungeon, shows the open slots and the bots it added, and releases them. Posting a Group Finder listing fills it the same way after the timer. With `AiPlayerbot.BotLfgGroups = 1`, bot crews also advertise in LookingForGroup and invite you when you whisper the leader `inv`. | [Queues](../../world/queues.md) |
| `.bot commander bind party [<LeadBot>]` / `.bot commander bind <LeadBot> [<Bot> ...] [inparty]` / `.bot commander unbind` / `.bot commander status` | Commands your own bots from outside their party (or from inside it with `inparty`, or every bot of your party with `party`, led by the one that can tank or the one you name); a companion you hired can be bound from inside it with `inparty` only. It releases them, or lists the group you command. Owner-only, no group change, gated by `AiPlayerbot.RemoteCommander`/`AiPlayerbot.DungeonSelfClear`. | [Commander Commands](commander.md#player-commander-bot) |
| `.bot cmd <order> [arguments]` | Orders the group you command: the GameMaster `.tb cmd` order set (`move`, `attack`, `stay`, `follow`, `place`, `rally`, `fallback`, `state`, ...), with every member checked as yours when the order is given. A running dungeon run refuses the order; pause it first. | [Commander Commands](commander.md#orders-bot-cmd) |
| `.bot run start [<plan>] ...` / `.bot run stop\|pause\|resume\|skip\|status\|events\|list\|mode\|here` | Starts, controls or reads a dungeon run over the group you command (a start with no binding binds your party first, the lead being `tank <Bot>` or the one bot that can tank): the binding's lead bot leads a bot-led plan, or `lead=player` makes you lead and the tank pull. `until boss\|step N\|leg L` stops before a step; `skip` leaves the current step out and goes on. A running run refuses `.bot cmd` orders; pause it first (or set `AiPlayerbot.DungeonRunBotKeysForPlayers = 1` to have an order obeyed and the run pause itself). | [Commander Commands](commander.md#player-runs-bot-run) |

A refused `.bot` line answers `TortoiseBots: <verb>: refused <code>: <text>`.

### Ownership and tiers

- **Your bots** are the characters on your Battle.net account; a GameMaster may name any bot. Ownership is read fresh on every command, so a moved game account stops being yours at once.
- **Tactical verbs** (`follow`, `stay`, `attack`, `flee`, `action`, `guard`, `free`, `interrupt`, `pullback`, `repair`, `sell`, `rest`/`drink`/`eat`, `formation`, `strategy`, `use`, `who`, `roster`/`list`, `stats`, `status`, `command`, `cc`, `ready`, `loot`, `focus`, `release`, `corpse run`/`corpserun`, `learn`) also accept the bot's master, the player whose binding commands it, and the leader of a group the bot is in. Everything else (`add`, `logout`/`remove`, `summon`, `revive`, `goto`, `maintenance`, `autogear`, `role`, `talents`, `trade`, ...) needs the owner, a guild bot the player may control, or a GM; `summon`, `revive`, `role` and `talents` also accept the recorded hirer of a hired companion, and a hire's recorded master may also use `goto` on that hire. `role` and `talents` do not accept the bot's master or a group leader who is not the owner.
- **Place verbs** (`place`, `rally`, `fallback`, `resume`) address the bots you command (your `.tb master` binding), with the same check as the whisper and party-chat form: a player who commands no bots, even a member of the same group, is refused `not-bound`. During a dungeon run they still move the bots and the run pauses itself (`outside-order`), as in chat.
- **A running dungeon run refuses every bot verb, GMs included.** Pause or stop the run instead, or set `AiPlayerbot.DungeonRunBotKeysForPlayers = 1` (default `0`, the player bot-key switch, which also makes the bots carry the plan's door keys): then a tactical order is obeyed and the run pauses itself with the outside-order note.
- The switch `TortoiseBots.Player.Commands` (default `1`) turns the player `.bot` verbs off; `TortoiseBots.Player.MaxBots` (default `4`, `0` to `39`, a higher value clamped to `39`) caps how many owned bots one account logs in.
- `.bot revive` is on (`TortoiseBots.Player.Revive = 1`) and the per-bot wait is `AiPlayerbot.OwnedBotSummonCooldown` (default 300 s); `TortoiseBots.Player.ReviveTestMode = 1` is for test servers and lifts the alive, combat and wait rules for a non-GM caller.

## GameMaster commands (`.tb`)

`.tb` is the module's host command table, and every row needs the GameMaster permission (some rows ask for more, such as `.tb create` or `.tb pool create`, which ask what `.account create` asks). A non-GM player's `.tb` line is claimed before the table: `.tb order`, `.tb role`, `.tb lfg` (self), `.tb party` (read-out), `.tb master` and `.tb pet <bot> order` work for bots in their party or bots they master/command (pool bots nobody owns and other players' bots are refused with a clear code), and any other `.tb` word answers one GameMaster-only line instead of a self-whisper. The GameMaster rows and groups:

| Group | Examples |
| :--- | :--- |
| Bots and groups | `.tb login <character> [master\|free]`, `.tb logout`, `.tb group` / `.tb ungroup`, `.tb layout <leader>`, `.tb free <bot> on\|off`, `.tb status`, `.tb where <bot>` |
| Pool and population | `.tb pool create\|start\|stop\|status\|population\|prune\|purge\|purse` |
| Auction house seller | `.tb ahbot status\|reload\|empty\|update` |
| Dungeon plans and runs | `.tb plan list`, `.tb plan <plan> info`, `.tb plan <plan> check <character>`, `.tb plan reload`, `.tb run start\|replan\|stop\|pause\|resume\|skip\|status\|events\|list\|mode\|here` |
| Commander bonds | `.tb commander status [<commander>]`, `.tb cmd ...`, `.tb master ...`, `.tb party ...` |
| Orders, gear and talents | `.tb order`, `.tb craftorder`, `.tb guildorder`, `.tb gear`, `.tb equip`, `.tb spec`, `.tb talents` |
| Diagnostics | `.tb perf`, `.tb state`, `.tb snapshot`, `.tb threat`, `.tb trace`, `.tb why`, `.tb los <a> <b>`, `.tb unported`, `.tb onyxia` |
| Test helpers | `.tb level`, `.tb train`, `.tb mount`, `.tb cast`, `.tb additem`, `.tb gearup`, `.tb arena`, `.tb removeitem <bot> <item id> [count]`, `.tb removeitem <bot> guid <guid>`, `.tb bags <bot>`, `.tb unequip`, `.tb setskill`, `.tb knock`, `.tb speed` |

The full row-by-row list, with every argument and refusal, is `forever/docs/TB-COMMANDS.md`. `.tb plan` and `.tb run` are documented on the [Dungeon Run Leader](../dungeon-run-leader.md) page; `.tb los` (the server line-of-sight query) is on the [Line of Sight Query](los-query.md) page; `.tb snapshot` (talents, worn items, enchants and item source as data) is on the [Bot Snapshot](bot-snapshot.md) page.

Forever raid groups: with `TortoiseBots.Raid.Enable = 1` the host's party commands (`.tb login` with a master, `.tb group`, `.tb party`) and `.bot add` with a `TortoiseBots.Player.MaxBots` above 4 form raids up to 40 bots, and `.tb layout <leader>` puts a raid into subgroups with a main tank, off-tanks and tank healers. See `forever/docs/RAID-GROUPS.md`.

A bot-only party formed with `.tb party` stays together without `.tb master`: the orphaned-party sweep skips it until the group disbands or a real player joins or leaves, and a free bot leader keeps leading the party on its travels.

Automatic gear upgrades, including `.tb gear <bot> upgrade`, do not replace a worn item with a broken copy. A healthy duplicate in the bags can still replace broken gear. Explicit item equip commands remain available.

`.tb equip` wears the copy the bot already owns — the piece it wears, or the copy in its bags — and creates the item only when the bot owns none. A ring or trinket already on still takes a second copy while the other slot of its pair is empty (a unique item does not). `.tb additem` followed by `.tb equip` therefore leaves no second copy in the bags.

## Addon channel (TBM)

The addon talks to the server as addon messages prefixed `TBM`, and the server answers on the TBM lines listed in the [Addon](addon.md) page. The verbs the server registers are `action`, `add`, `ai`, `alts`, `armory`, `autogear`, `behavior`, `blessing`, `cc`, `choice`, `command`, `corpse`, `corpserun`, `downtime`, `features`, `focus`, `formation`, `free`, `inv`, `inventory`, `item`, `learn`, `lease`, `list`, `logout`, `loot`, `lootlog`, `maintenance`, `order`, `professions`, `ready`, `release`, `remove`, `role`, `roster`, `run`, `service`, `stats`, `status`, `strategy`, `summon`, `talents`, `totem`, `trade` and `who`. Anything else answers `TBM:ACTION_ERR|<verb>|unsupported|not available on this server yet`.

## Whispers

The words a bot obeys by whisper or party chat, their tiers and their parameters are on the [Whisper Commands](whispers.md) page. On a server that turns on `TortoiseBots.World.GuildAcceptPlayers`, a guildless player can also ask a bot of a bot-run guild for an invite by whispering it `ginv`, `can i join` or `invite me`; that request is answered before the command list and has no tier. The `.bot command <BotName> <words>` proxy hands the words to that bot through the same path as a whisper, so a macro can route an order without addressing the bot ([Whisper Commands](whispers.md#the-bot-command-proxy)).

## Party-wide commands elsewhere

The party action, commander and hiring pages describe the full design. Where a page describes a command you cannot find in this index, this page is the current list for the ForeverCore build.

Placement order lifetime: any newer per-bot movement order ends that bot's claim before it runs (`guard`, `stay`, `free`, `follow`; a new `stay` is kept, the row's old one is not). A successful `guard` cancels queued automatic walk-backs and replaces the hold; a failed guard keeps it. A refused slot or a failed order leaves that bot's previous hold exactly as it was: it keeps walking back to the slot it already had. A fall back holds its bots passive until they reach their slots, and that hold never delays the walk itself. `resume` waits for its own follow result; once that follow ran the row is cleared on the next tick even when another order is queued. A failed follow keeps the placement and tells the connected commander. Automatic walk-backs and row-release follows do not supersede a pending minimap ping; explicit commands still do. A slot is 3D: a bot knocked onto a ledge or balcony is walked back even while its X/Y still match. A minimap ping from another map or instance answers `other-map` and moves nothing.
