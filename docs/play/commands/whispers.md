---
id: play-commands-whispers
title: Whisper Commands
category: play
summary: The words a bot obeys when you whisper it or speak in its party, the permission tiers behind them, the multi-user objects, summons and soulstones, the guild-invite requests a bot-run guild answers, and what Forever does not answer yet.
tags: [commands, whispers, delegation]
relates_to:
  - play-commands
  - play-commands-party-actions
  - play-commands-bot-panel
---

# Whisper Commands

You can command one bot directly by whispering it (`/w <BotName> <words>`). In the bot's party, the same words in party chat (or as party leader) reach it too.

## Who a bot listens to

For the command words below, a bot reads only a whisper, a party line or a party-leader line. The multi-user object words ([below](#multi-user-objects-and-summons)) are also read from a raid line, addressed to the bot by name or with `all`:

- The sender must be a **real player** in the world. A bot, a creature or the console cannot order a bot.
- The sender must be the bot's **master**, the **commander** it is bound to, or a **member of the bot's group**. A stranger's whisper is dropped, except the [guild-join request](#guild-invite-requests) a bot-run guild answers, the occasional `wts` buy offer of a free pool bot (below), and the words of the owner tier below, which a claimed guild bot also takes from the player who claimed it, or from a guild officer whose rank may edit officer notes. The multi-user object words below are narrower: only the bot's master or its commander may ask, and a party member who is neither is answered `not-yours`.
- The bot must be a **host bot running the AI engine**. Bots without an engine do nothing with these chat commands.
- Lines longer than **255 bytes** are dropped, and addon-channel messages never command a bot.
- The bot's `chat` strategy must be on. Every class kit gets it, so an ordinary bot always has it.

## The `.bot command` proxy

```text
.bot command <BotName> <words>
```

Runs `<words>` on that one bot through the same path a whisper takes: you must be able to order the bot, the line passes the admission rule above (real player, master/commander/party member, engine brain, 255 bytes), and the bot answers as if you had whispered it, at its next AI tick. A line the whisper path drops is refused here with its code (`not-authorized`, `no-engine`, `length`, ...), and a line a host answer claims first (a guild join request, a `use`/`ritual`/`soulstone` word) is reported forwarded after that answer. A macro can therefore route an order without knowing the bot's whisper name, and a command separator in `<words>` is split exactly as it would be in a whisper.

## Permission tiers

Commands fall into three tiers, checked before the bot acts:

| Tier | Who may use it | Examples |
| :--- | :--- | :--- |
| **Group member** | The bot's master, its commander, or a member of its group | `follow`, `stay`, `attack`, `flee`, `pull`, `rti`, `position`, `who`, `stats`, `spells`, `c`, `help` |
| **Owner or GM** | The bot's owner (the same Battle.net account as the bot's character), a claimed guild bot's claimer or a guild officer whose rank may edit officer notes, or a GameMaster | Economy and inventory words (`s`, `b`, `bb`, `u`, `e`, `ue`, `keep`, `destroy`, `outfit`, `mail`, `sendmail`, `trade`, `bank`, `gbank`, `gb`, `craft`, `ah`, `repair`), quest and training words (`quests`, `accept`, `quest reward`, `reward`, `r`, `share`, `drop`, `trainer`), strategy edits (`co`, `nc`, `de`, `react`, `all`), `pet`, `speak`, `roll` |
| **GM only** | A GameMaster | `debug`, `cdebug`, `cs`, `log`, `set value`, `reset ai`, `reset strats`, `reset values` |

Ownership is the Battle.net account, read fresh on every line: two game accounts of one Battle.net account own the same bots. An unknown word fails closed to Owner or GM.

A line from someone the bot may not receive is dropped without a reply. An admitted line that fails its tier answers in chat (`Only this bot's owner (or a GameMaster) may do that.`); a GM-only word from a non-GM answers `That command is restricted to GameMasters.` An admitted whisper that matches no word answers `I do not understand that command.` Other chat kinds stay silent.

## Chaining with `\\`

A whisper or party line can carry several commands separated by the configured separator. The default is two backslashes:

```text
/w Tanky follow\\co +focus
```

The bot splits the line and runs the words in order. The separator is `AiPlayerbot.CommandSeparator`; with it empty, nothing is split.

## Chat filters: choosing which bots obey a line

Put a filter in front of the command and only the bots it names run it; every other bot ignores the line. The filter is written with an `@`:

```text
/w <BotName> @warrior follow      (only the warrior bots follow)
/w <BotName> @heal stay           (only the healing bots stay)
/w <BotName> @60 attack           (only the level-60 bots attack)
```

Filters cover class (`@warrior`, `@mage`, ...), role and range (`@tank`, `@heal`, `@dps`, `@melee`, `@ranged`), race, level (`@60`, `@10-20`), gear tier (`@tier2`), combat type, strategy state (`@co=melee`), group and subgroup (`@group2`, `@raid`, `@leader`), guild and rank (`@guild=Raiders`, `@rank=Initiate`), state (`@needrepair`, `@bagfull`, `@outside`), what the bot would do with an item (`@use=<item link>`), talent spec (`@holy`), map or zone (`@dun morogh`), a random share of the bots (`@random=25`), a quest (`@quest=<quest link>`) and the raid mark of the current target (`@skull`).

Filters can be combined (`@warrior @60 follow`). A filter the bot does not match drops the line without a reply, and a bot whose current target is not the marked enemy ignores `@skull`. Whisper a bot `help filters` for the full list of filters, and `help <word>` for any topic.

## Help topics

A bare `help` opens the bot's index. Add a word to search the topics the server ships:

```text
/w Tanky help
/w Tanky help filters
/w Tanky help class
```

A topic answers with chat links: click one (shift-click to copy it) and whisper it back to ask for that topic. The topics come from the server's `ai_playerbot_help_texts` table, so a server may add its own; when the table has no topic for a word, the bot answers with the command and strategy lists as before.

## Words that work

The rest of this page is the Forever word list, grouped the way the bot's own command help groups them.

<a id="inventory--items"></a>
### Inventory and equipment

| Word | Parameters | Tier | What it does |
| :--- | :--- | :--- | :--- |
| `c` / `items` / `inv` / `inventory` | none | Group member | Lists equipped and carried items. |
| `e` / `equip` | `<item link or name>` | Owner or GM | Equips the item from the bags. |
| `ue` | `<slot>` | Owner or GM | Unequips the item in that slot. |
| `u` / `use` | `<item link or name>` | Owner or GM | Uses an item from the bags. |
| `destroy` | `<item link or name>` | Owner or GM | Destroys that item and every stack of it in the bags. Answers `I don't have <item> in my inventory` when the bags hold none. |
| `outfit` | `[?\|list]` | Owner or GM | Lists the saved gear sets. |
| `outfit` | `<name> <item links>` | Owner or GM | Adds the linked items to the named set, or saves a new one. |
| `outfit` | `<name> -<item links>` | Owner or GM | Removes the linked items from the named set. |
| `outfit` | `<name>` or `<name> equip` | Owner or GM | Wears the items of the named set that are in the bags. |
| `outfit` | `<name> replace` | Owner or GM | Takes every worn piece off into the bags, then wears the named set. |
| `outfit` | `<name> update` | Owner or GM | Replaces the set with the items the bot is wearing now. |
| `outfit` | `<name> reset` | Owner or GM | Forgets the named set. |
| `keep` | `[none\|keep\|equip\|bag\|greed\|need\|?] <item link or name>` | Owner or GM | Pins what the bot must do with the item (see [below](#pinning-an-item)); `keep ?` lists the pins. |
| `loot` / `add all loot` | none | Owner or GM | Loots nearby corpses, nodes and chests. |
| `ll` | `[?\|clear\|<item link or name>]` | Owner or GM | `?` shows the loot strategy and the always/skip lists; an item adds it to the always list, `!item` skips it, `-item` clears it, `?item` asks whether the bot would loot it, `clear` empties the lists, and anything else sets the loot strategy. |

<a id="pinning-an-item"></a>
#### Pinning an item

`keep` pins one item so the bot keeps the rule for it everywhere it decides what to do with that item:

```text
/w Tanky keep [Cured Leather Vest]        keep it: never sell or destroy it
/w Tanky keep equip [Cured Leather Vest]  always wear it over another piece
/w Tanky keep bag [Cured Leather Vest]    leave it in the bags, never equip it
/w Tanky keep greed [Cured Leather Vest]  fetch more of it and always roll greed
/w Tanky keep need [Cured Leather Vest]   fetch more of it and always roll need
/w Tanky keep none [Cured Leather Vest]   clear the pin
/w Tanky keep ?                           list every pinned item with its rule
```

The item is a link, a name from the bags or bank, or a bag/bank search; a bare `keep` prints the usage. The pin is saved with the bot's other AI values, so it survives a relog and a server restart. A kept item is not sold by `s`; an `equip` item is worn over another piece and not replaced by auto-equip; a `bag` item is never equipped; `greed`/`need` decide the bot's roll on that item; `keep ?` answers one line per pin.

### Vendors, repairs and money

| Word | Parameters | Tier | What it does |
| :--- | :--- | :--- | :--- |
| `s` | `[gray\|all\|<item>]` | Owner or GM | Sells junk (`s gray`), everything sellable (`s all`) or the named item at an open vendor. |
| `b` | `<item link or name>` | Owner or GM | Buys the item from the open vendor. |
| `bb` | `<item link or name>` | Owner or GM | Buys back an item sold by mistake. |
| `t` / `nt` | `[<item link or name>] [count]` | Owner or GM | Opens a trade with you (or with the player whose link you sent) and hands over the named items and any typed money. |
| `trade` | `<money>` | Owner or GM | Opens a trade with the bot and puts the money on its side; it refuses more than the bot carries. |
| `sendmail` | `<name> <item link\|money>` | Owner or GM | At a mailbox, mails one item or an amount of money to the named character. Soulbound and conjured items and guild-order stock are refused. A pool bot that nobody owns or has claimed into a guild sends an item cash-on-delivery at its sell price and never sends money; an owner's alt and a claimed guild bot mail money freely. |
| `repair` | none | Owner or GM | Repairs at any repair npc in reach, including a summoned field repair bot. |
| `mail` | `[?\|take\|delete\|read <filter>]` | Owner or GM | Reads, takes or deletes mail at a nearby mailbox. |
| `ah` | `[vendor\|itemlink money]` | Owner or GM | Auctions items at a nearby auction house. |
| `ah bid` | `[itemlink money]` | Owner or GM | Bids on an auction within the budget. |
| `ah cancel` | `[itemlink\|all]` | Owner or GM | Cancels the bot's own auctions. |

<a id="banking"></a>
### Banking

The module answers these words itself, before the bot's AI command list, and only the bot's owner or a GameMaster may use them. The bot must already stand beside the right banker; the word never walks it there.

| Word | Parameters | What it does |
| :--- | :--- | :--- |
| `bank` / `bank ?` / `bank list` | none | Lists the personal bank. |
| `bank <item link or name>` | `<item>` | Deposits every matching stack from the bags. |
| `bank -<item link or name>` | `<item>` | Withdraws every matching stack from the bank into the bags. |
| `gbank` / `gb` | none | Runs the order bot's pending guild-bank work at a guild banker: repays held guild gold, finishes a planned guild-gold withdrawal, and delivers the carried order items. |

A bot with no banker in reach answers `no banker nearby` and stays where it is; when a banker is in sight but not at the counter, the answer adds how far it is (`no banker nearby (nearest 47 yd away)`), so a player at the wrong NPC knows to walk closer. `gbank` also answers `no guild` when the bot is guildless and `no pending bank work` when its order has nothing to bank. The core enforces the bot rank's tab and withdrawal rights: a tab the rank may not use answers `guild bank denied`, and the delivery then goes by mail with `bank denied, mailed ...` in the same line. The bank list opens with `=== Bank ===` and one clickable item link per item, with its total count; a deposit answers `put <item link> to bank` and a withdrawal `got <item link> from bank`. `bank: no '<item>' in my bags` and `bank: no '<item>' in my bank` say the item was not found, and `bank: no room` / `bank: bags full` say the bank or the bags are full.

In party chat, prefix the word with the bot's name or `all` (`Tanky bank -12345`, `all gbank`); a bare party `bank` or `gbank` is read by every bot in the party. Give a bank word as the whole line: a line chained with the command separator goes to the bot's own command list instead, so its other commands still run. The personal bank is the character bank: the account bank and guild bank item withdrawals are not available on ForeverCore. ForeverCore starts a character without a bank tab and gives the first one free at the banker; a bot that stands at a banker with no tab buys that same free first tab before it lists, deposits or withdraws, and never buys a paid tab. If that free tab cannot be created the word answers `bank: no tab`.

### Quests

| Word | Parameters | Tier | What it does |
| :--- | :--- | :--- | :--- |
| `quests` | none | Owner or GM | Lists active quests and objective progress. |
| `q` | `<quest id or title>` | Owner or GM | One quest from the bot's log: status and per-objective progress. An item link instead asks what the bot would do with that item and which quest needs it. |
| `talk` | `[<option number>]` | Owner or GM | Greets your selected NPC and lists its gossip options; a number picks that option. |
| `doquest` | `[<quest id>]` or `?` | Owner or GM | Focuses the bot's travel on the named quests (`?` lists them). |
| `accept` | none | Owner or GM | Accepts the quest offered by the target NPC. |
| `share` | none | Owner or GM | Shares eligible quests with the party. |
| `drop` | `<quest link or name>` | Owner or GM | Abandons the quest. |
| `quest reward` | `[auto\|list\|ask\|reset\|?]` | Owner or GM | Sets or shows how the bot picks the reward of a quest it turns in: `auto` picks for it, `list` posts the choices, `ask` waits for the owner's pick, `reset` follows the server setting, `?` shows the current mode. |
| `r` / `reward` | same as `quest reward` | Owner or GM | The Turtle build's short and long names for `quest reward`. |

### Training, spells and strategies

| Word | Parameters | Tier | What it does |
| :--- | :--- | :--- | :--- |
| `trainer` | none | Owner or GM | Learns every class spell and rank it can afford from the selected trainer. |
| `talents` | `[reset]` | Owner or GM | Spends the bot's free talent points along the build of the spec it plays; `reset` wipes the points spent in the active combat configuration and re-spends the whole build (a respec). |
| `spells` | none | Group member | Lists known spells. |
| `spell` | `<spell link or name>` | Owner or GM | Describes one spell. |
| `cast` | `<spell id, link or name>` | Owner or GM | Casts a spell the bot knows for one attempt, on your selected target. When the attempt fails only because a reagent is missing, the bot whispers which reagent it lacks; any other refusal stays silent. |
| `ss` | `[?\|reset\|<spell link or name>]` | Owner or GM | Lists, clears or edits the spells the bot may not cast; `-spell` takes one off the list. |
| `save ai` | `<name>` | GM only | Saves the bot's current strategy setup under that name. |
| `load ai` | `<name>` | GM only | Loads a saved strategy setup. |
| `list ai` | none | GM only | Lists the saved strategy setups. |
| `co` / `nc` / `de` / `react` / `all` | `[+/-/~strategy]` or `?` | Owner or GM | Edits combat, non-combat, dead, reaction or all strategies. |
| `reset ai` | none | GM only | Resets the bot's strategy setup. |
| `reset strats` | none | GM only | Resets strategies to the defaults. |
| `reset values` | none | GM only | Resets the bot's AI values. |
| `reset` | none | Owner or GM | Flushes queues and resets the AI. |
| `cs` | see the bot's `help` | GM only | Edits custom strategies. |

### Movement and combat

| Word | Parameters | Tier | What it does |
| :--- | :--- | :--- | :--- |
| `follow` | `[member]` | Group member | Follows the master or the named member. |
| `stay` | none | Group member | Holds position. |
| `free` | none | Group member | Releases stay and fights on its own. |
| `attack` | none | Group member | Attacks your target. |
| `tank attack` | none | Group member | Sends the tank at your target. |
| `flee` | none | Group member | Runs from the fight. |
| `max dps` | none | Group member | Spends everything on damage for a while. |
| `save mana` | `[on\|off]` | Group member | Trades damage for mana. |
| `pull` | none | Group member | Pulls your target. |
| `end pull` | none | Owner or GM | Aborts a pull; the tank returns to follow. |
| `attack rti` | `<mark>` | Group member | Attacks the enemy with that raid mark. |
| `rti` | `<mark>` | Group member | Sets the raid mark the bot works on. |
| `formation` | `[style]` | Group member | Sets or shows the follow formation. |
| `position` | none | Group member | Reports the bot's coordinates and facing. |
| `los` | none | Group member | Reports line of sight to the current target. |
| `range` | `[distance]` | Owner or GM | Sets or shows the engagement range. |
| `attackers` | none | Group member | Lists what is attacking the bot. |
| `possible attack targets` | none | Group member | Lists hostile targets the bot can reach. |
| `jump` | none | Group member | Jumps. |
| `wait <seconds>` | `<seconds>` | Group member | Pauses the AI for up to 20 seconds. |
| `teleport <city>` | `<city>` | Owner or GM | Whispered to a mage bot that knows that city's Teleport spell, casts it (reusing the portal city names and unique prefixes). |
| `guard` | none | Group member | Guards the spot the bot stands on and fights what comes near. |
| `grind` | none | Owner or GM | Turns on solo grinding: the bot picks mobs and spots of its own. |
| `runaway` | none | Group member | Retreats towards you in passive mode. |
| `warning` | none | Group member | Answers a combat warning the same way: retreats towards you. |
| `pullback` | `[seconds]` | Group member | A tank pulls your target and walks back with it, joining the fight after the optional delay. |
| `pull back` | none | Group member | Pulls your target and returns to the spot. |
| `pull rti` | `<mark>` | Group member | A tank pulls the enemy with that raid mark. |
| `stance` | `[stance]` | Group member | Shows or sets the combat stance (near, tank, turnback, behind). |
| `wait for attack time` | `<seconds>` | Group member | Sets how long the bot holds its attacks for the tank's swing timer (1-99). |
| `buff` | none | Owner or GM | Lists the buff items the bot carries (elixirs, flasks, scrolls, food, enchants). |
| `emote` | `[emote name]` | Group member | Plays an emote at your selected target, or a random one. |
| `chat` | `[channel]` | Owner or GM | Shows or sets the channel the bot chats in. |
| `move style` | `[wait\|noedge]` | Owner or GM | Shows or sets how the bot walks (wait for the group, avoid ledges). |
| `go` | `[x;y[;z]\|<name>\|travel <name>]` | Owner or GM | Walks the bot to a map coordinate or a nearby unit, or sends it travelling to a named destination. |
| `where` | none | Group member | Reports the bot's area, zone-map position and current travel target. |
| `home` | none | Owner or GM | Binds the bot's hearthstone at your selected or a nearby innkeeper. |
| `taxi` | `[?\|<number>]` | Owner or GM | Lists the flight paths at a nearby flight master, or takes the chosen one. |
| `ra` | `<aura>` | Owner or GM | Removes that aura from the bot itself. |
| `self res` | none | Owner or GM | Uses one of the bot's own resurrection spells. |

### Target assignments

| Word | Parameters | Tier | What it does |
| :--- | :--- | :--- | :--- |
| `focus heal` | `[+name\|-name\|?\|none]` | Owner or GM | Adds or removes players the healer heals first; bare `?` lists them, `none` clears them. |
| `buff target` | `[+name\|-name\|?\|none]` | Owner or GM | Adds or removes players the bot buffs first. |
| `boost target` | `[+name\|-name\|?\|none]` | Owner or GM | Adds or removes players the bot's offensive boosts favour. |
| `revive target` | `[+name\|-name\|?\|none]` | Owner or GM | Adds or removes players the bot resurrects first. |

### Pet

| Word | Parameters | Tier | What it does |
| :--- | :--- | :--- | :--- |
| `pet` | `[aggressive\|defensive\|passive]` | Owner or GM | Sets the pet stance. |
| `pet autocast` | `<spell name>` | Owner or GM | Toggles autocast on a pet spell. |

### Reporting and help

| Word | Parameters | Tier | What it does |
| :--- | :--- | :--- | :--- |
| `help` | `[topic or word]` | Group member | Opens the bot's help topics; a word after it searches them, and a word with no topic prints the command and strategy lists. |
| `stats` | none | Group member | Prints money, free bag slots, repair cost, XP to next level and power. |
| `who` | `[skill or item]` | Group member | Prints a short character summary: spec, area and who it plays with; with a word, a skill or trade query. |
| `rep` / `reputation` | none | Owner or GM | Reports reputation standings. |
| `faction` | `[name\|+atwar <name>\|-atwar <name>]` | Owner or GM | Lists the factions the bot knows, or flags one at war / not at war. |
| `skill` | `[name\|unlearn <name>]` | Owner or GM | Lists the bot's skills and their levels, all of them or the named one; `unlearn <name>` drops that profession. |
| `leave` | none | Owner or GM | Leaves the current group. |
| `invite` | `[player]` | Owner or GM | Asks that player into the bot's party (bare, you). |
| `join` | none | Owner or GM | Accepts the bot's standing party invitation. |
| `give leader` | none | Owner or GM | Hands the bot's party leadership to you. |

### Recovery and chat

| Word | Parameters | Tier | What it does |
| :--- | :--- | :--- | :--- |
| `release` | none | Owner or GM | Releases spirit after dying. |
| `revive` | none | Owner or GM | Resurrects at the Spirit Healer. |
| `corpse run` | none | Owner or GM | Runs the ghost back to its corpse. |
| `logout` | none | Owner or GM | Logs the bot out cleanly. |
| `logout cancel` | none | Owner or GM | Cancels a logout in progress. |
| `speak` | `<text>[/channel text]` | Owner or GM | Makes the bot say the text in chat or a channel. |
| `say it` | none | Owner or GM | The bot says "wth this is bs" in `/say`. Typed in party chat, every bot of yours in the party says it at once; whispered, only that bot. Needs `TortoiseBots.Chat.Say = 1` (default 0: the bots stay quiet). `.bot command <bot> say it` works too; `.bot cmd` has no `say it` order. |
| `d` / `do` | `<action name>` | Owner or GM | Runs a registered AI action by name. |
| `roll <need\|greed\|pass\|auto>` | `[item]` | Owner or GM | Votes on open loot rolls. |
| `follow target` | `<name\|none>` | Group member | Makes the bot follow that party member; `none` clears the custom target. |
| `debug` / `cdebug` | see the bot's `help` | GM only | Turns engine debug output on or off. |
| `log` | see the bot's `help` | GM only | Sets the bot's log level. |
| `set value` | `<name> <value>` | GM only | Writes one AI value. |

<a id="guild-management"></a>
### Guild management

The module's guild driver answers these whispers itself, before the AI command list. They work only while `TortoiseBots.World.Guilds` is on (default `1`), and only the bot's master or a GameMaster may use them:

| Word | What it does |
| :--- | :--- |
| `guild invite <player>` | Invites the named character to the bot's guild. |
| `guild join` | Accepts an outstanding guild invite into a guild that would take the bot (its side, below 1000 members). A pool bot or hire that plays for you never has one: it answers every invite at once, so invite it yourself. |
| `guild leave` | Leaves the bot's guild. |
| `guild promote <player>` / `guild demote <player>` | Moves a member one rank up or down. |
| `guild remove <player>` | Kicks the member. |
| `guild leader <player>` | Hands guild leadership to the member. |

A bot refuses any of these with `Only my owner can manage my guild.` when the sender is neither its master nor a GM.

In a guild that also has a real player, the bots share one bot rank (see [Guild bank access](../guild-orders.md#guild-bank-access)), so a bot refuses `guild invite`, `guild promote`, `guild demote` and `guild remove` with `My guild has a real player, so the bots do not change its members.` The bot's rank is not used, so it cannot move a roster the player owns. `guild join`, `guild leave` and `guild leader` still work, and a guild made only of bots keeps all seven words.

<a id="guild-invite-requests"></a>
### Asking a bot-run guild for an invite

On a server that turns `TortoiseBots.World.GuildAcceptPlayers` on, a guildless player can ask a bot of a bot-run guild (a guild whose leader is a pool bot) to join it. Unlike the management words above, any real player may ask; the bot's master is not needed. The guild driver answers the line before the AI engine, so no permission tier applies and the bot needs no chat strategy.

The whole whisper must be one of `ginv`, `ginvite`, `guild inv`, `can i join`, `can i join your guild`, `can i join the guild`, `invite me`, `invite me to your guild`, `invite me to the guild` or `inv me to guild`. Case, extra spaces, and a trailing `?`, `!`, `.`, `please` or `pls` do not matter. The switch is `TortoiseBots.World.GuildAcceptPlayers` (off by default; a server turns it on by setting it to `1`), and it works only while `TortoiseBots.World.Guilds` is on (default `1`).

The bot sends the core's normal guild invite: itself when it is a free bot whose rank may invite, otherwise the online free bot of the lowest rank in the guild (the leader first; a player's owned alt is never used). It answers with exactly one whisper; the answers below are the English lines, and with `TortoiseBots.Texts.Localize` on each follows the player's client language like the other module whispers ([configuration](../../server/configuration.md)).

| Answer | When |
| :--- | :--- |
| `Sent you an invite to <Guild>.` | The whispered bot sent it. |
| `I asked <Officer> to invite you to <Guild>.` | Another online bot of the guild sent it. |
| `You are already in a guild.` | You are in a guild. |
| `We take members from level <N>.` | Your character is below `TortoiseBots.World.GuildAcceptPlayers.MinLevel` (default `10`). |
| `You turned down our invite; ask again in a few minutes.` | You turned down or dropped an invite from that guild inside the last 10 minutes. |
| `Our guild is full.` | The guild holds 1000 members. |
| `We have sent many invites lately; try again in a few minutes.` | That guild has already sent 5 accepted invites in the last 10 minutes. |
| `We only take <Alliance\|Horde> members.` | You are on the other side and two-side guild interaction is off. |
| `No officer of <Guild> is online, try later.` | No online bot of the guild may invite. |
| `I am not in a guild.` | The whispered bot is in no guild. |
| `My guild does not take members this way.` | The guild's leader is a player's own character, not a pool bot. |
| `You are ignoring <name>, so the invite cannot reach you.` / `You already have a guild invite; accept or decline it first.` / `No one in <Guild> can invite you right now, try later.` | The core refused the invite for that reason. |
| `I cannot find you right now.` / `I could not invite you right now.` | The core could not deliver the invite (you left the world, or another refusal). |

One handled request per player per 20 seconds; a repeat inside that window is answered silently. Declining an invite (including logging out with the invite open) starts a 10-minute cooldown before that guild will invite you again, and each guild sends at most 5 accepted invites per 10 minutes. Joining that guild and leaving it again, then asking once more inside those 10 minutes, waits out the same cooldown: the bot only sees an invite that did not end with you in the guild, and reads that as a decline. A handled request never reaches the bot's AI command list. A guild invite does not make the bot your companion; it keeps its own life, as [Getting started](../getting-started.md#guilds) explains.

<a id="crafting-for-hire"></a>
## Crafting for hire

A bot that knows a trade-skill recipe makes one item for its owner on request; the whole service runs before the bot's AI command list, so it needs no chat strategy. Whisper the item link or the item id:

```text
/w Tanky craft [Linen Bag]
/w Tanky craft 2568
```

The bot answers with the reagents it needs and the fee it charges, in copper, silver or gold:

```text
I will craft [Linen Bag] using reagents: [Linen Cloth]x3, [Coarse Thread] (craft fee: 62c).
```

Open a trade with the bot and put **exactly those reagents** in the window; no money yet. The bot accepts the hand-over, casts the craft, and opens a second trade with the finished item on its side. Put the fee in that window and accept. The bot only casts after your hand-over has completed, so it never spends a reagent it already carried or a stack a guild order is waiting for.

`craft ?` lists the recipes the bot can make, as clickable links. `craft reset` drops the plan (`I will not craft anything.`).

| Answer | When |
| :--- | :--- |
| `I cannot craft this.` | The bot has no recipe that creates that item, or the recipe has no reagents. |
| `I cannot do that right now.` | The bot is dead, in combat, or in a running dungeon. |
| `My bags are full.` | It has no free bag slot to put the finished item in. |
| `Just the reagents for now, please.` | The reagent window holds an item the plan does not need, or money. |
| `Just the fee in this window, please.` | The fee window holds an item; only the fee belongs there. |
| `The craft failed.` | The game could not complete the cast after two tries. |
| `The craft offer has expired.` | Fifteen minutes passed without a whisper or a trade action. |

The word is Owner or GM tier: only the bot's owner, a claimed guild bot's claimer, a guild officer whose rank may edit officer notes, or a GameMaster may ask.

<a id="pool-wts"></a>
### Pool bots buying your item (`wts`)

Whisper a free pool bot the word `wts` and an item link or id:

```text
/w SomeBot wts [Linen Cloth]
```

Now and then — about one whisper in five — it answers with a buy offer at its own price: `I'll buy [Linen Cloth] for 1s 20c.` It stays silent for an item the bot has no use for, for an item with no price, and on every other roll. A player's owned alt, a hired companion and a claimed guild bot never answer `wts`; only a free pool bot does.

<a id="multi-user-objects-and-summons"></a>
## Multi-user objects, summons and soulstones

The module answers these words itself, before the bot's AI command list, once a server turns them on with `TortoiseBots.ObjectUse.Commands = 1`. The key is off by default (`0`); while it is `0` the words fall through to the bot's own list (its `use <item>` included), as before. Whisper `use`, `ritual` and `soulstone`; party and raid chat carry `use` and the movement orders only. The sender must be the bot's master or its commander, the same rule `ritual` and `soulstone` state below.

Two settings decide what happens, and they are independent:

| Setting | Default | What it turns on |
| :--- | :--- | :--- |
| `TortoiseBots.ObjectUse.Commands` | `0` | The words themselves, and the holds they start: `use` walks one bot to the object, `ritual` casts and holds the bots that click the portal. These holds are not released because the fill is off. |
| `TortoiseBots.RitualFill.Enable` | `0` | The automatic fill: your bots join any multi-user object you use, without a word. Its holds are released when it is switched off; a hold a word started is not. |

A bot's owner saying `follow`, `stay` or `attack` to it — by whisper or in party chat, and `.bot follow`/`stay`/`attack` too — always frees it, whichever hold it is in and whichever setting is on.

### Filling an object you use

When you use an object that wants several people at once — the Altar of Archaedas and the Altar of the Keepers in Uldaman, a Ritual of Summoning portal, the scripted Blackrock Altar in UBRS — your own bots in your group within 30 yards of the object walk to it, use it once and stand still. Another player's bots are never taken, even in the same party. Only the missing users are sent; damage dealers go first and your tanks and healers last. Each bot whispers `using <object name>` when it is sent.

A filled bot lets go when the object is done, gone or no longer ready, the bot is out of the fill's range, the summoner stops channeling, the bot fights, dies or changes map, you leave the group or the map or log out, you are no longer the bot's owner, or the hold runs out. The scripted Blackrock Altar never counts its users in the game core, so the module counts the real players still standing at it plus the bots it sent. A hold that `use` or `ritual` started ends on the same list, and also when you order the bot `follow`, `stay` or `attack`.

| Setting | Default | What it does |
| :--- | :--- | :--- |
| `TortoiseBots.RitualFill.Enable` | `0` | The fill itself, off by default. `0` records no use and picks no bot for the fill; `Range` is not read, and a hold a word started still reads `HoldSeconds`. |
| `TortoiseBots.RitualFill.Range` | `30` | How far from the object a bot may be picked, in yards (1-100). |
| `TortoiseBots.RitualFill.HoldSeconds` | `120` | The longest any hold lasts, the fill's and `use`'s alike, in seconds (1-600). |

### `use <object>`

`/w <Bot> use altar` sends one bot to the nearest object within 30 yards of the bot whose name contains the word (case does not matter) or whose entry is the number (`use 175706`). In party or raid chat, address the bot (`<BotName> use altar`) or every bot (`all use altar`); a bare party `use altar` stays the bot's own item use, as before.

- `not-yours` is the answer to anyone who is neither the bot's master nor its commander, a party member included.
- `in-run` is the answer while a dungeon run drives the bot: the run owns its next move, so it is not held.
- An object that already has all its users answers `the <object> has all its users`.
- No object within 30 yards answers `no '<word>' within 30 yards of me`, unless the bot carries an item of that name: then the line is the bot's own `use <item>` word.
- The bot walks there, uses it once and stands still until an order frees it — you say `follow`, `stay` or `attack` to it by whisper or in party chat, or send it a `.bot follow`/`stay`/`attack` (the hold ends once the order is queued) — or until the object is done, gone or no longer ready, it drifts more than 30 yards from the object, it fights, dies or changes map, you leave the group or the map or log out, you are no longer its owner, or the hold runs out. `busy` means it is already held for another object or by a commander order.

Only the bot's master or its commander may ask.

### `ritual <name>`

A warlock bot channels Ritual of Summoning on a group member. Only the bot's master or its commander may ask. In order, the bot refuses a line with:

| Answer | When |
| :--- | :--- |
| `not-yours` | You are neither its master nor its commander. |
| `in-run` | A dungeon run drives the bot, so it is not held for the summon. |
| `not-warlock` | The bot is not a warlock. |
| `not-known` | It does not know Ritual of Summoning yet. |
| `in-combat` | It is in combat. |
| `battleground` | It is in a battleground or arena. |
| `no-target` | The name is not in the bot's group, or it is the bot itself. |
| `already-here` | The target is on the bot's map within 40 yards. |
| `cannot-enter` | The game would not let the target into the bot's map. |

On a successful cast the bot answers `summoning <Name>: <n> more needed`. With the fill on, the fill above sends your own bots in the group to click the portal. With the fill off, the word itself does: once the cast has produced the portal, your bots in the group that are alive, out of combat, not held and not in a dungeon run are held there, damage dealers first and tanks and healers last, until the summon is complete. So `ritual` works with either setting, alone; `follow` in party chat still frees a bot it holds. The game still checks the shard, the level and the cast itself; a cast the game refuses answers `failed <number>` with its cast result code.

### `soulstone [name]`

A warlock bot uses its best soulstone on a group member; bare (`soulstone`) it stones your target, or you when you have none. Master or commander only. The bot refuses in this order:

| Answer | When |
| :--- | :--- |
| `not-yours` | You are neither its master nor its commander. |
| `in-run` | A dungeon run drives the bot. |
| `not-warlock` | The bot is not a warlock. |
| `no-stone` | It carries no soulstone. |
| `in-combat` | It is in combat. |
| `no-target` | The name is not a character in the bot's group. |
| `dead` | The target is dead. |
| `not-grouped` | The target is not in the bot's group. |
| `out-of-range` | The target is more than 30 yards away. |
| `on-cooldown` | The stone's own spell is cooling down. |

A success answers `soulstone on <Name>`.

## Not on ForeverCore yet

These words belong to a larger feature of their own and are answered once that feature lands: `unlock traded item`, `castnc`, `portal`, `summon`, `hire`, `lfg`, `bg free`, `flag`, `wander`, `cheat`, `ready` and `rebuff`.

The bot-run guild's join request (`invite me`, `can i join`) is answered above, before the AI command list; the guild management words and `teleport <city>` are answered by the module itself, not the engine.

## See also

- [Party actions](party-actions.md) for the party-wide orders the addon sends.
- [Bot Panel](bot-panel.md) for the inspection and gear words.
