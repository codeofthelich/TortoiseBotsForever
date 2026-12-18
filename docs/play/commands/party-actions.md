---
id: play-commands-party-actions
title: Tactical Party Actions
category: play
summary: Party combat orders, toggles and movement on the party chat command, the addon and the GameMaster order commands.
tags: [commands, tactics, party-actions]
relates_to:
  - play-commands
  - play-commands-commander
  - play-commands-addon
  - server-settings-party
---

# Tactical Party Actions

You do not micromanage abilities: you give an order and the bots carry it out with their normal rotations. On ForeverCore there are three order surfaces:

| Surface | Who | What it covers |
| :--- | :--- | :--- |
| `.bot <verb> <bot>` chat | a player who owns, masters or commands the bot, or leads its party as a real player | `follow`, `stay`, `attack`, `flee`, `guard`, `free`, `interrupt`, plus the scope-wide `pullback`, `repair`, `sell`, `rest`, `formation`, `strategy`, `use` and `trade` |
| `.bot action <intent>` chat and the addon buttons (`action <intent>` over the addon channel) | the same players | TB's party orders: the combat and upkeep buttons of the TortoiseBotsForeverManager party and actions panels, and the same intents typed in chat |
| `.tb cmd ...`, `.tb cc ...`, `.tb strategy ...` | GameMaster (chat or console) | every party order, crowd control, strategies, object tasks (`.tb order` is also available to players for their own party or bots they master/command) |

A bot inside a running dungeon run refuses every `.bot` order, GameMasters included; use `.tb run pause` first.

## Single-Bot Chat Orders

```text
.bot follow <bot> [member]
.bot stay <bot>
.bot attack <bot>
.bot flee <bot>
.bot guard <bot>
.bot free <bot>
.bot interrupt <bot>
```

- The bot must be online and a bot; ownership is by Battle.net account, and a bot's master, the commander of a binding, and the real player who leads the bot's party may also order it.
- `follow` with a member name makes the bot follow that party member instead of its master.
- `attack` reads your current selection and refuses with `no-selection` when nothing is selected.
- `flee` sends the bot to the flee behaviour.
- `guard` holds the spot the bot stands on; `free` lets it move on its own again; `interrupt` makes it interrupt your selected caster (`no-target`, `not-casting` when nothing is castable, `no-interrupt` when the bot has no ready interrupt).
- Answers are `TortoiseBots: <verb> <Bot>: ok order <seq>` (`guard`, `free` and `interrupt` answer through the order queue too); refusals name a code (`not-found`, `not-a-bot`, `not-yours`, `in-run`, `no-selection`, `no-engine`, `queue-full`).

## Scope-Wide Chat Orders

These are TB's party verbs; without a bot name they run over the dynamic scope (your selected bot, else the bots of your party you may order, else the bots you master):

```text
.bot pullback
.bot repair
.bot sell
.bot rest            (also: .bot drink, .bot eat)
.bot formation [botName] <default|melee|queue|chaos|circle|line|shield|arrow|near|far>
.bot formation <default|melee|queue|chaos|circle|line|shield|arrow|near|far> [botName]
.bot strategy <+/-/~>name[,name...] [@tank|@heal|@dps|@melee|@ranged|botName]
.bot strategy reset
.bot use [bot]
.bot trade [bot] [money]
.bot downtime [bot]
```

- `pullback` needs a live non-bot target and a tank bot in the scope (see the addon table below for the codes).
- `repair`, `sell` and `rest` run the bot's own repair, junk-sale and meal actions on each scoped bot; `repair` and `sell` use any creature flagged for that service within interaction range (5 yards) as read from the map, so a summoned field repair bot works like a merchant, and a vendor needs no stock to buy junk; `rest` sits them until they are full or the fight starts. A repair order that repairs nothing says why: nothing to repair, no repair npc nearby, no repair npc in reach (the nearest is N yards away), not enough money (with the repair cost), or a repair npc is in reach but cannot be used.
- `formation` sets that formation on every scoped bot (or on the named bot); the accepted words are the engine's public formations listed above (the action's own `reset`, `show` and custom names are not player words). The bot name and the word may be given in either order (`.bot formation near Daric` works as `.bot formation Daric near`). The bots take their formation slots and keep them while you walk, not just where they happen to stand when the order lands; `queue` puts them in single file behind you.
- `strategy` changes the strategies of every scoped bot in all three states and saves them; `@tank`/`@heal`/`@dps`/`@melee`/`@ranged` narrows the scope to that role, and a trailing bot name narrows it to that bot. Every name must be a strategy the scope registers, or nothing changes (`unknown-strategy`).
- `use` takes the nearest usable object to you (door, lever, chest, quest object) and has the best scoped bot walk to and use it; the bot that took it answers `TortoiseBots: use <Bot>: ok <object>`.
- `trade` opens a trade window with the named bot, or with your selected bot, and puts `money` (`10g`) on the bot's side when you give it; a bot that does not carry the amount refuses instead of opening an unfunded window. It is owner tier (a GameMaster may trade with any bot). This word never widens to strangers: a stranger's own client trade request is what [`AiPlayerbot.PoolBotTradeMode`](../../server/settings/world-population.md#aiplayerbotpoolbottrademode) governs.
- `downtime` sends each scoped owned alt on its town errand: its class trainer first, then its grey junk to a vendor, then a gear repair, then it comes back to you. Only your own alt may go, only where the two of you stand together on the same map (never a pool bot, a hire or an alt playing on its own); any accepted order (`use` included), formation change or strategy change on it ends the errand at once and runs (such an order first gives the bot one chance to come back to you; if that cannot start, it runs where it stands and you are told it could not get back), and combat holds it until the fight ends. An errand never crosses maps: your leaving its map, entering a dungeon or the bot being teleported elsewhere ends it there, and an alt that gave up is put back on the spot where it started or with you, never left outside your instance. If you are inside a dungeon, the bot is teleported to you; if you are still loading into the dungeon it waits for you to land and then comes, and the hand-back only counts once the bot has actually arrived. A teleport that combat (yours or the bot's) or a running teleport blocks is retried for up to five minutes; if the dungeon refuses the bot on arrival (it can fill while the bot is on its way) it is sent home and you are told, and if the retries cannot start it waits where it stopped and you are told. Off by default (`TortoiseBots.World.Downtime`); a refusal answers `disabled`, `no-bot`, `not-own-alt`, `autonomous`, `already-out`, `not-together`, `nothing-needed` or `nothing-in-range`.

## Addon Action Buttons

The party and actions panels send `action <intent>` to the server over the addon channel. The intent grammar is the Turtle one; these intents are carried out:

| Intent | What happens |
| :--- | :--- |
| `attack` | Sends the scoped bots at your target. |
| `interrupt` | The first scoped bot with a ready interrupt casts it at your target. |
| `stop` | Stops attacks; movement is kept. |
| `flee` | Breaks combat and runs the flee behaviour. |
| `guard` | Each bot guards the spot it stands on. |
| `stance <near\|tank\|turnback\|behind>` | Sets the combat stance. |
| `engage [seconds 0-60]` | Holds the bots until your first hit, then joins after the delay (default 4). |
| `rebuff` | Opens the force-rebuff window out of combat. |
| `pull [seconds] [ranged\|body]` | Orders a pull by the tank; a bot that cannot pull refuses. The party holds and then joins. |
| `pullback [seconds] [ranged\|body]` | Orders the tank to open from range and return to you. |
| `end pull` | Aborts the running pull. |
| `come` / `hold` / `comestay` | Walks the bots to your spot and sets them to stay. |
| `follow` / `stay` | Formation follow, or stay in place. |
| `focus skull` | Marks your target (or the existing Skull) and orders focused damage. |
| `cc <mark> [bot]` | Puts a crowd-control mark on your target (or on the unit the same raid icon already holds): the named bot, your selected bot, or the party bot whose crowd control fits the target takes it. |
| `cc clear [bot]` | Clears a bot's crowd-control mark. |
| `aoe [on\|off\|status]` | The area-spell toggle (`off` sets the "no aoe" veto). A bare word flips it. |
| `loot [on\|off\|status]` | The corpse-looting toggle. A bare word flips it. |
| `auto cc [on\|off\|status]` | The smart auto-CC toggle: on by default for a bot owned by a real player in a party (open world and 5-man dungeons; raids, battlegrounds and a guided dungeon run keep their own rules). A bare word flips it; an explicit off is remembered, saved with the bot's strategies, and wins over the default. |
| `sap [on\|off] [bot]` | A rogue's pre-pull Sap toggle (on by default; `off` sets "no sap"). Rogue bots only. |
| `corpse run` | Sends the dead scoped bots' spirits back to their corpses. |
| `release` | Releases dead bots' spirits. |
| `repair` / `sell` | Repairs, or sells grey junk, at a nearby repair npc or vendor (a summoned field repair bot counts). |
| `learn` | Trains at a nearby trainer. |
| `rest` / `drink` / `eat` | Sits, eats and drinks. |
| `free` | Ends the bot's holds (stay, guard, an engage window) and switches it to the free movement mode. |
| `use [bot]` | The nearest usable object to you is used by the best scoped bot; answers with the object's name. |
| `trade` | Opens a trade window with your selected bot. |
| `ready` | Each scoped bot whispers you its readiness line (health potions, food, mana potions and water stocks, TB's colours) and answers the ready check running in its party: the party list marks it not ready when its health, mana, distance, a hunter's pet or a stock is low (TB's checkers and thresholds). With `AiPlayerbot.ForceRebuffOnReadyCheck = 1`, a check that arrives while the bot is out of combat is reported at once and the answer waits 8 to 30 seconds while the bot tops up buffs, food and drink; a bot in combat, or one answering your explicit `ready` order, answers at once and cancels a pending answer. A check that has already closed, that a newer check replaced, or that started while the bot was out of the party is not answered late, and your order replaces the bot's own answer to the same check instead of voting twice. A player's own check gets the same answer, with the report whispered to the player who started it. |
| `raid status` | One ACK line per scoped bot: the raid work it runs (`boss tactics`, `raid reactions`, `raid consumables`, `resist gear`), else `instance map N, no raid strategy` or `outdoor`. Read-only. |
| `raid tankface` | The tank the boss is attacking steps one pull straight away from the raid's centre, so the boss's front turns off the raid. One ACK with the acting bots. |
| `raid douse` | A bot standing within 5 yards of a rune uses the Eternal (then Aqual) Quintessence from its bags on it. One ACK with the acting bots. |

`follow`, `come` and the other movement orders act at once, also on a bot that is eating, drinking or waiting out a pause: `follow` and `come` stand a seated bot up (its meal ends), `stay` and `hold` let a meal go on.

The scope is your selected bot when it is a live bot you may order, otherwise the bots of your party you may order, or, when you are ungrouped, the bots you master. Refusals come back as `TBM:ACTION_ERR|<intent>|<code>|<message>`; success as `TBM:ACTION_ACK|<intent>|<scope>|<count>|<detail>`.

The server advertises one token per intent in its list (`action:<intent>`), plus the `pull-seconds`, `flee` and `engage` capabilities. An intent the build refuses answers `TBM:ACTION_ERR`.

## Raid Tactics

`.bot raid status|tankface|douse` and the addon's `action raid ...` are one executor: the same intents, the same answers, no new tier.

**Who may use them.** Exactly the players `.bot action` serves (the bot's owner, its master, the commander of its binding, the real player leading its party, and any bot for a GameMaster). The scope is your selected bot when it is a live bot you may order, otherwise the party (raid groups included, up to 40), otherwise the bots you master. A bot inside a running dungeon run refuses `in-run`.

**The three orders.**

- `raid status` is read-only and always answers. Each scoped bot gets one `TBM:ACTION_ACK` line with its scope `bot:<Name>`, saying what raid work it runs: `boss tactics` (the fight table has this map), `raid reactions` (with `AiPlayerbot.RaidReactions` on), `raid consumables`, `resist gear`. With none of them the line is `instance map N, no raid strategy` in an instance (raid maps included) or `outdoor`. In chat at most 10 bots are listed, then one line `more bots: select one to see it`; the addon shows all 40. It changes nothing.
- `raid tankface` is the manual boss turn. Only the tank the boss is attacking moves: it steps one pull straight away from the raid's centroid (the mean position of the live group members within 60 yards of it), 6 yards past its distance to the boss and never more than 20; the landing must be on a floor within 4 yards of the tank's own and reachable on a real walkable route (at most 1.5x the straight line, and built by the navmesh: a straight-line fallback across a gap or a partial route is refused). The tank walks exactly that checked route, and an interrupted step ends instead of being re-pathed. A tank that is feared, confused, stunned, charmed, possessed or rooted is not moved: the step would take the movement the boss's own control effect holds, so that bot is skipped and the answer names the state that stopped it. The boss follows its victim, which is what turns its front off the raid. It targets nothing, changes no strategy and touches no threat; the bot's own rotation resumes when the step ends.
- `raid douse` uses an item on a rune game object within 5 yards of the bot, from where it already stands (no walking). The table is the Eternal Quintessence first, then the Aqual Quintessence, on any of the seven rune objects. It does not walk to the rune: the bot must already be close enough. A rune the instance already records as doused is skipped, and a bot counts only when the instance's record for that rune turns to done: a spent item, a started cast or a rune button that re-armed is not success.

`raid status` answers even when `TortoiseBots.Orders.Tactical = 0`. The two orders answer `disabled` then, and both answer `cooldown` to a second call from the same player within 2 seconds.

**Refusals.** When no bot acted, the answer is the furthest refusal reached, and the text names up to three bots with their reasons:

| Code | Meaning |
| :--- | :--- |
| `no-tank` | No scoped bot is a tank that can step now (dead, feared, charmed, confused, stunned, possessed, rooted or casting); the bot lines name the state. |
| `no-target` | No live boss the tank is holding: the selected unit (or the bot's victim) is missing, dead, not a creature, friendly, or attacking somebody else. |
| `no-anchor` | Nobody else of the group is alive within 60 yards of the tank, or the tank stands on the raid's centre. |
| `no-path` | No floor within 4 yards, no line of sight, or no real walkable route within the detour limit (a straight-line fallback does not count). |
| `no-item` | Neither quintessence is in the bot's bags. |
| `no-rune` | The bot stands more than 5 yards from every rune of the table, or the only rune in reach is already recorded as doused. |
| `cast-failed` | The core refused the item's use (the `SpellCastResult` number is in the text), the bot is busy, or the instance did not record the rune as doused. |
| `unsupported` | The table has no rune this server's data knows, or this map's instance does not track the table's runes, so nothing can be doused. |

The other codes (`no-bots`, `not-allowed`, `in-run`, `requester`, `disabled`, `cooldown`) are the shared `.bot action` refusals.

**Turtle custom raids.** `raid custom status|on|off` is parsed (so the usage line stays TB's) and refused `unsupported`: `Turtle custom raids do not exist on ForeverCore`. Those strategies are not advertised to the addon.

## Crowd Control

```text
.tb cc <bot> <mark> <unit guid|target> [family]
.tb cc <bot> clear [<mark> <unit guid>]
.tb cc <bot|party [leader]> [class] allow|deny|list [kinds]
```

- Marks are `star`, `circle`, `diamond`, `triangle`, `moon`, `square` and `cross`. Skull is the party's kill mark, never a crowd-control mark.
- Giving a mark makes that bot the mark's owner, takes it from any other bot that held it, and moves damage bots that focused it back to Skull.
- `clear` resets the bot's own crowd-control mark; with a mark and a unit it also removes that icon while it still sits on that unit.
- The `family` word pins the spell family (`polymorph`, `seduce`, `fear` and so on); without it the bot keeps its usual choice.
- `allow`/`deny`/`list` store per-class permissions for the bot.
- With `auto cc` on (the default for a real player's party in the open world and 5-man dungeons), each bot takes a loose add on its own: an unmarked enemy in a group fight that hits any non-tank group member or that member's pet, that the tank is not attacking or targeting, that is above 80% health (a mob the damage dealers are already killing is not crowd-controlled), that has no periodic damage, that is not the last enemy, and that no crowd control holds yet. Another member targeting or hitting the add does not block it: once the crowd control lands the damage dealers leave that mob and go back to the tank's target or the next valid one. The nearest fitting spell is used, one bot holds one mob, and a healer only takes the add when no other party bot (not a healer, not a tank — the tank is holding the pack) has a fitting crowd control that would be cast automatically for that creature. Assigned marks always win; skull and other raid marks are never auto-controlled. Fear, Scare Beast, Turn Undead and Seduction stay on assigned marks, and Sap needs the rogue out of combat, so the automatic pick does not use it. Raids and a guided dungeon run keep their own rules; the addon's **Auto CC** toggle and `.bot action auto cc off` turn it off.

A player assigns a party mark with the addon's `action cc <mark> [bot]`, `.bot cc <mark> [bot]` or `.tb cmd cc <mark> <guid> [bot] [family]` from the commander surface: the bot must be in your party, because the mark is the party's raid icon. Without a named or selected bot the best-suited party bot is picked from the run's crowd-control table, and its family is pinned. A bot with no party refuses `no-party`; there is no mark without a unit.

## Direct Bot Verbs

These are the player words that name one bot where TortoiseBots does, and otherwise act on the current scope (your selected bot, else the party bots you may order, else the bots you master). Each runs the same `action` intent as the party-wide form, so the two surfaces answer the same and share its codes.

```text
.bot cc <mark> [bot] | .bot cc clear [bot]
.bot ready <bot>
.bot loot [on|off]
.bot focus <bot|party> <mark|clear|status>
.bot release [bot]
.bot corpse run [bot]         (also .bot corpserun [bot])
.bot learn [bot]
```

- `cc` puts a crowd-control mark on your target, or on the unit that raid icon already holds; `clear` removes the bot's mark. Without a named or selected bot the best-suited party bot takes it, as in the action table.
- `ready` makes that one bot run its readiness check, whisper its stock report and answer the check in its party list; only the named bot answers.
- `loot` sets (`on`/`off`) or flips the corpse-looting toggle on each scoped bot.
- `focus` sets the raid mark a damage dealer or tank attacks first (`clear` restores Skull, `status` reads it back; `.bot status <bot>` shows it too). Healers have no focus mark, and a mark a party bot holds as its crowd-control mark is refused `cc-mark`.
- `release` releases the spirits of dead scoped bots; `corpse run` sends a dead bot's ghost back to its body; `learn` trains at a nearby trainer. With a bot name only that bot is asked.
- The named-bot forms need the order tier on that bot (owner, master, commander or party leader); the scope forms refuse `not-allowed` when a candidate exists but you may not order it, and `no-bots` when none does.

## Combat and Movement Orders for a Commander

A GameMaster with a standing binding gives the party-wide versions through `.tb cmd`:

| Order | Notes |
| :--- | :--- |
| `.tb cmd attack <guid> [bot]` | Healers keep healing and a tank stays on a mob it holds unless named. |
| `.tb cmd pull <guid> [seconds] [ranged\|body]` | Join delay 0–60, default `AiPlayerbot.PullDpsJoinDelay` (10 s); `ranged` needs a working shot, `body` always walks in. |
| `.tb cmd pullback <guid> [seconds] [ranged\|body]` | Join delay defaults to `AiPlayerbot.PullBackDpsJoinDelay` (5 s); the return is capped by `AiPlayerbot.PullBackMaxReturnTime` (15 s). |
| `.tb cmd focus <guid>` | Skull plus focused damage. |
| `.tb cmd interrupt <guid> [bot]` | One bot with a ready interrupt. |
| `.tb cmd stop [bot]` / `flee` / `guard` | Break off, run, or hold the current spot. |
| `.tb cmd stance <near\|tank\|turnback\|behind> [bot]` | Combat stance. |
| `.tb cmd engage [seconds]` | Player-pull hold. |
| `.tb cmd rebuff` | Force a buff pass out of combat. |
| `.tb cmd rest` / `revive party` | Sit and recover, or release all dead bots. |
| `.tb cmd corpserun [bot]` | Send a ghost back to its corpse. |
| `.tb cmd move <x> <y> <z> [direct]` | Walk the lead bot; followers follow. |
| `.tb cmd place <shape> ...`, `rally ...`, `fallback ...`, `resume` | Arrange the party, store a rally point, fall back to it, or end the fall back. |

## Toggles

```text
.tb cmd aoe [on|off|status] [bot]
.tb cmd autocc [on|off|status] [bot]
.tb cmd sap [on|off|status] [bot]
.tb order <bot|party> loot [on|off|status]
```

- `aoe` and `sap` are the combat toggles; their values live in memory for the server session. `autocc` (auto CC) is saved with the bot's strategies, so an explicit on or off survives a reload and wins over the party default. An explicit off is remembered across server restarts too.
- `loot` is the corpse-looting toggle through `.tb order`; `.tb cmd loot` is the object-loot task (below), so the toggle word does not work there.
- The same switches are available per bot in chat as `.bot behavior <bot|party|raid> <aoe|autocc|loot|...> <on|off>`; `raid` resolves every bot in the raid, not only your subgroup.

## Object Orders

```text
.tb cmd loot <my|guid|entry:<id>> [bot] [itemId]
.tb cmd open <my|guid|entry:<id>> [bot]
.tb cmd use <my|guid|entry:<id>> [bot]
.tb cmd gossip <my|guid|entry:<id>> [bot] [option]
.tb cmd lootmethod <ffa|group|rr|master|nbg> [threshold]
.tb cmd state [bot]
```

`loot`, `open`, `use` (on a game object) and `gossip` walk the bot to the target and act through the bot's own interaction rules. Using an item (`.tb cmd use <itemId>` or `item:<id>`) is refused as `unsupported` at the console; a dungeon run's own `use_item` plan steps are carried out (the carrier uses the item where it stands), and `.tb use <character> <item id>` casts one directly. `lootmethod` sets the lead bot's group's method through its leader: the lead bot when it leads, the player who gave the order when the player leads (an `inparty` binding); a party led by someone else answers `lead-unavailable`. `state` reads each bot's current task.

## Strategies

```text
.tb strategy <bot> co|nc <+name,-name,~name ...>
.tb strategy <bot> reset
.tb strategy role:<tank|healer|dps> co|nc <changes ...>
```

Changes the bot's combat (`co`) or non-combat (`nc`) strategy set; `reset` restores the kit. This is the GameMaster equivalent of the Turtle `.bot strategy` command.

## Other Order Verbs

`.tb order <bot|party [leader]> <verb>` gives the same engine actions to one bot or a bot party without a commander binding: `follow`, `stay`, `come`, `attack`, `pull`, `pullback`, `focus`, `endpull`, `hold`, `assist`, `release`, `stop`, `flee`, `guard`, `stance`, `engage`, `rebuff`, `interrupt`, `aoe`, `autocc`, `sap`, `loot`, `corpserun`, `co`/`nc`, and upkeep orders such as `repair`, `sell`, `train` and `rest`. See [Commander Commands](commander.md#single-bot-orders).

## Not on ForeverCore Yet

Remaining Turtle actions absent here: the `raid custom status/on/off` strategies (Emerald Sanctum, Lower Karazhan and Karazhan Crypt do not exist on ForeverCore, so they are refused `unsupported`, while `raid status`, `raid tankface` and `raid douse` are player orders here). The automatic per-boss strategies and the automatic rune walk and douse triggers are still absent: the two raid orders are player calls, not automation. Object use also works through `.tb cmd open`; the player's `.bot use` and the addon's `action use` run the same task engine on the nearest object.
