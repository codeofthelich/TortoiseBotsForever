---
id: play-commands-commander
title: Commander Commands
category: play
summary: The commands that bind bots to a commander, issue party orders, and report a binding, for GameMasters and for players.
tags: [commands, commander, party-orders]
relates_to:
  - play-commands
  - play-commands-party-actions
  - play-commands-roster-and-hiring
  - play-dungeon-run-leader
---

# Commander Commands

On ForeverCore, the full commander machinery is a GameMaster command surface: `.tb` typed in chat by a GameMaster, or `tb` on the worldserver console. A player also commands its own characters through `.bot commander` (binding only, below), the single-bot chat orders (`.bot follow`, `.bot stay`, `.bot attack`, `.bot flee`), the player `.tb` subset (`.tb order`, `.tb role`, `.tb lfg` self, `.tb party` read-out, `.tb master` for their own bots and `.tb pet <bot> order`) and the addon's party action buttons; `.tb cmd` and `.tb run` stay the GameMaster's.

The commander commands bind a group of bots to one commander. The commander usually stands outside the bot party and can give orders from anywhere on their map. The bots' own combat AI still fights; the orders say what to fight, where to stand, and where to walk.

## Summary

| Command | What it does |
| :--- | :--- |
| [`.tb master`](#binding-a-party) | Binds bots (or a bot party) to a commander, or releases them. |
| [`.tb commander status`](#reading-a-binding) | Reports every standing binding and its members. |
| [`.bot commander`](#player-commander-bot) | A player binds, releases or reads the binding of its own bots. |
| [`.tb cmd`](#party-orders) | Gives a party order to your bound group. |
| [`.tb order`](#single-bot-orders) | Gives one order to one bot, or to a bot party. |
| [`.tb run`](#bot-led-dungeon-runs) | Starts, pauses, resumes, stops and reports a dungeon run of a bot party. |
| [`.bot run`](#player-runs-bot-run) | A player starts, pauses, resumes, stops or reads a run of its bound group. |

## Binding a Party

```text
.tb master <bot|party [leader]> <commander|none>
```

- The commander must be a logged-in bot or your own character. A bot cannot command itself.
- Addresses: one bot by name; `party <leader>` for every host bot in that character's party, with that character as the binding's lead; `party` alone for the bots already bound to you, else the one commander's bots, else the one bot-led party.
- `none` releases the bots; they go back to following their own masters.
- Binding does not move anyone and does not change the group.
- While a bot-led [dungeon run](../dungeon-run-leader.md) is live the commander may issue the run's commands, but it is not the crew's movement target: the party follows the run's lead, and the lead itself never follows (or is teleported to) the commander. When a member cannot see the lead (the lead is on another map, a ghost out of the world, or logged out) it follows the group master if that is someone else, else it stands still; it never falls back to the commander.
- A binding ends by itself when the party it was made on stops being that party: the lead leaves the world or the party, the group leadership changes, another player joins a binding whose commander is outside the party, the party becomes a raid or grows past five, the lead lies dead past the dead grace, the commander leaves an in-party binding, or the commander is away past the master grace. Inside a battleground the binding is that match's own: it ends when either side leaves the instance (or logs out) or the two are no longer on one team, and orders are refused from the moment that happens, not one maintenance pass later.
- Bindings are kept in memory only unless `TortoiseBots.Commander.KeepBindings = 1` (default `0`), so a restart drops them.

## Reading a Binding

```text
.tb commander status [<Commander>]
```

Reports every binding, or the one commander's. There is no separate bind or unbind verb: `.tb master` does that, and this command only reads. For each binding you get the commander, its lead bot, the member list with class, role, level, health, power, position and raid subgroup, the last orders, and the run record when the group runs a plan.

## Party Orders

```text
.tb cmd <verb> [arguments]
```

The orders go to the party your binding commands; `.tb cmd` needs a player character as the sender and a standing binding (`not-bound` otherwise). Combat, movement and placement orders are logged on the binding card; object tasks are not.

| Verb | Use |
| :--- | :--- |
| `move <x> <y> <z> [direct]` | The lead bot walks to the point; followers follow. `direct` walks a straight line instead of a navmesh path. |
| `walk <bot> <x> <y> <z>` | One named bot walks to the point. |
| `attack <guid> [bot]` | The party attacks the unit; naming a bot sends only that bot. Healers keep healing, and a tank on a mob it holds stays on it. |
| `pull <guid> [seconds] [ranged\|body]` | The lead tank pulls. The rest hold at the lead until the pull lands, then join after the delay. |
| `pullback <guid> [seconds] [ranged\|body]` | The tank opens from range and returns to the lead anchor; the rest join after it is back. `pullback <guid> stand` is run-internal (the walker shot). A player's own use is checked against the run's walker rules, else it is refused as `invalid-target`: the target is a living hostile creature, out of combat, not fleeing or evading, on the bot's map and in line of sight; it stands within 30 yd of the tank, inside the tank's shot less 5 yd, and past the shot's dead zone plus 5 yd; it is within 8 yd of the tank's height; its grid is loaded; and no other living hostile creature is within 15 yd of it. |
| `focus <guid>` | Sets Skull on the target and orders focused damage. |
| `cc <mark> <guid> [bot\|family] [family]` | Gives a crowd-control mark to a capable bot. |
| `cc clear [bot] [mark guid]` | Clears a bot's crowd-control mark; with a mark and a unit, clears that icon too. |
| `stay` / `follow` / `hold` / `rest` | Party-wide movement or rest. `rest` sits, eats and drinks. |
| `revive party` | Releases every dead bound bot's spirit. A single bot's revive is not carried out. |
| `stop [bot]` | Stops attacks and clears the movement generator. The bot still defends itself when hit. |
| `flee` | Breaks combat and runs the flee behaviour. |
| `guard` | Each bot guards the spot it stands on. |
| `stance <near\|tank\|turnback\|turn\|behind> [bot]` | Sets the combat stance; `turn` reads back as `turnback`. |
| `engage [seconds 0-60]` | Holds the party until your first hit, then joins after the delay (default 4). |
| `rebuff` | Opens the force-rebuff window (out of combat only). |
| `interrupt <guid> [bot]` | Interrupts the target's cast with a bot that has a ready interrupt. |
| `aoe [on\|off\|status] [bot]` | Area-of-effect switch. |
| `autocc [on\|off\|status] [bot]` | Automatic crowd control on loose adds. On by default for a bot owned by a real player in a party (open world and 5-man dungeons); raids and a guided dungeon run keep their own rules. An explicit choice is saved with the bot's strategies. |
| `sap [on\|off\|status] [bot]` | Rogue pre-pull Sap switch. |
| `corpserun [bot]` | Sends a dead bot's ghost back to its corpse. |
| `loot <my\|guid\|entry:<id>> [bot] [itemId]` | A bot loots a corpse or container. |
| `open <my\|guid\|entry:<id>> [bot]` | A bot walks to and opens a door, lever, chest or goober. |
| `use <my\|guid\|entry:<id>> [bot]` | A bot walks to and uses a game object (same path as `open`). Passing an item id (`<itemId>` or `item:<id>`) is refused as `unsupported`. |
| `gossip <my\|guid\|entry:<id>> [bot] [option]` | A bot picks one gossip option of an allowlisted NPC. |
| `lootmethod <ffa\|group\|rr\|master\|nbg> [threshold]` | Sets the party's loot method. |
| `state [bot]` | Reads each bound bot's current task. |
| `place ...`, `rally ...`, `fallback ...`, `resume` | Positions the party in a shape, stores a fall-back point, runs the fall back, or ends it. A placed bot keeps walking back to its slot while it still answers to the hold. The hold ends whenever the bot loses its stay, whoever caused it: a whispered movement order to that bot (`follow`, `free`, …) or any newer order ends it instead of being pulled back against, and so does a rebuild of its tank kit (a respec or role change resets its strategies). A fall back's emergency passivity always ends at its 10 s cap, whether or not its walk-back order runs; a walk-back order that runs after the cap moves the bot and does not make it passive again. |

A unit order's target is the unit's 32-hex client GUID or the opaque `0x` id the [perception feed](#perception-feed-bot-commander-view-onoff) prints for it; object tasks (`loot`, `open`, `use`, `gossip`) also take `my` for your selection, or an object entry as `entry:<id>[@x,y,z]`. Accepted orders carry `status=accepted`; refusals answer one `error` line with a stable code (`not-bound`, `invalid`, `no-target`, `dead-target`, `no-bot`, `unsupported`, and the order's own codes).

## Bot-Led Dungeon Runs

```text
.tb run start <leader> <plan> [from step <N> | from leg <number|name>] [lead=player]
.tb run replan <leader> [from step <N> | from leg <number|name>]
.tb run prekill <leader> <plan> before <N>   (test setup, administrator only, dungeons and raids)
.tb run stop <leader> [reason]
.tb run pause <leader>
.tb run resume <leader>
.tb run status <leader|all>
.tb run events <leader> [since=<seq>]
.tb run replan <leader> [from step <N> | from leg <number|name>] [until boss|step <N>|leg <number|name>] [<token>]
```

The leader is a tank bot that leads its party: a warrior tank, a bear druid or a protection paladin with the `pull` strategy. `start` binds the other members to the tank and the run clears the plan by itself. `lead=player` is the opt-in player-led mode: you lead and walk, and the tank bot pulls for you. A player-led start with `Classic.DungeonCarryXpBlock` on also warns, once per member, when a member is more than 12 levels above the plan map's lowest five-player mobs: those mobs give the party no kill XP, and the start still runs; with the rule off there is nothing to warn about. `replan <leader>` changes the plan of a bot-led run without a restart: it stops the run, reloads the plan rows (the same all-or-nothing check as `.tb plan reload`) and starts it again at the step the party stands on, or at `from step <N>`; the party is never teleported, it refuses while the party fights (a follower's own fight counts), on a player-led run, and while another live run uses the same plan or would read changed unit rows. Plans, steps and safety rules: [Dungeon Run Leader](../dungeon-run-leader.md).

`.tb run prekill <leader> <plan> before <N>` is test setup for a live check that starts mid-dungeon or mid-raid: in the leader's instance it kills the packs and bosses of every pull (a stand pull included) and boss row before the step the start resolves to (a start inside a scripted event resolves to the step that starts it, and that step's own units are never killed), so `.tb run start <leader> <plan> from step <N>` does not walk into them. Before it decides, it loads the grids of the rows it reads (the rows before the start and the rows after it that protect them), so a pack the instance has not loaded yet is decided as the run will meet it (the reply counts the grids as `grids loaded G`). A row bound to a pool alternate kills the pool member standing at its spot, else counts it `pooled out`. It also opens the doors and objects the rows before `N` open — a `gossip` row's `door`, a `quest` row's `door` (to the state its own `object_state` names), an `open` or `use_on` row's object — to the state the plan's own `wait_object` row expects (`1` active, `2` the alternative open) at the point that row names through the core's GM state, on the leader's own instance (a gossip or quest row's point is the NPC, which can stand far from the door it opens); an object a row at or after `N` still uses is never touched, and a door whose lock row asks for a key item or a lock skill is left to the run and named. It is the one run verb above GameMaster level: only the console or an administrator account may use it, everyone else is refused with `prekill: admin only`. It kills only the units those rows list (a pack member without a row of its own stays alive), never a unit a row at or after `N` lists, and leaves a creature that is in combat alone; a boss encounter is killed whole or not at all: the plan boss step's own creature and its entries are one encounter (the Twin Emperors), an encounter a row at or after `N` lists is skipped with every creature of it (`encounter later`), and a killed one dies whole, linked deaths included, so the instance's boss state and its doors follow as in a real kill. In a raid the creature decides instead: no boss is killed before `N` (a plan boss row, a rank boss or the dungeon-boss flag, counted as `raid boss`), because a raid's linked bosses sit in different rows, so in raids earlier bosses are left alive; kill them by hand if a check needs it, and only the trash before `N` is killed. It kills as `.die` (no loot, XP, reputation or honor). It answers `prekill: plan <plan> before step <N>: killed K of M (skipped: in combat A, encounter later B, raid boss C, not loaded L, grids loaded G, pool stand-ins P, pooled out O, already dead D, kept for the run R), doors opened Q, door rows skipped S` (a skipped door row is named after it: its label, object and step, and why) and refuses while a run owns the instance it would kill (a paused run keeps the instance it started in, and a run whose leader left the world blocks): the leader's own live run answers `prekill: refused, <leader> has an active run`, and another group's run live in the same instance copy answers `prekill: refused, <leader> is running in this instance`. Other groups' runs in other instance copies do not block it (a shared test server runs several groups at once), since each run reads and kills only its own instance.

## Single-Bot Orders

`.tb order <bot|party [leader]> <verb> [argument]` queues one order for one bot or a bot party. It uses the same engine actions as the commander orders: `follow`, `stay`, `come`, `attack`, `pull`, `pullback`, `focus`, `endpull` (`end`), `hold`, `assist`, `release`, `stop`, `flee`, `guard`, `stance`, `engage`, `rebuff`, `interrupt`, `aoe`, `autocc`, `sap`, `loot`, `corpserun`, `co`/`nc` for strategy changes, and upkeep orders such as `repair`, `sell`, `train` and `rest`. It has no commander binding requirement.

One difference from `.tb cmd`: `.tb order party loot on|off|status` is the loot toggle, because `.tb cmd loot` is the object-loot task.

A player with no GameMaster account has the single-bot `.bot` orders in chat (`.bot follow`, `stay`, `attack`, `flee` and the rest of the `.bot` verbs), `.tb order` for the bots of their own party or bots they master or command, `.tb role` for those bots, `.tb party`/`.tb master` for their own parties and binding, and `.tb pet <bot> order` for a controlled bot's pet. Another player's bot or an unowned pool bot is refused with a clear code, and any other `.tb` word answers GameMaster-only. See [Tactical Party Actions](party-actions.md).

## Player Commander (`.bot`)

A player binds its **own** characters, and the companions it hired, without a GameMaster: no group is changed, nothing is invited, promoted or moved, and the bots keep the player as their master (only `.tb master none` clears that).

```text
.bot commander bind party [<LeadBot>]
.bot commander bind <LeadBot> [<Bot> ...] [inparty]
.bot commander unbind
.bot commander status
.bot commander view on|off
```

`bind` prints `TortoiseBots: commander bind <Lead>: ok you command <n> bots: A, B, C; orders: .bot cmd <order>`, `status` prints `TortoiseBots: commander status: you command <Lead>'s group: A, B (dead), C`, and each answer ends with one wire line, `TBM:ACTION_ACK|commander bind|party|<n>|<Lead>` or `TBM:ACTION_ERR|commander bind|<code>|<text>`. The addon's `commander` verb sends the same lines.

`unbind` ends the whole binding the command saved, not only the bots that still stand in the lead's party: a member that was kicked, left the party or is logged out is released too, and its binding entry is cleared even while it is out of the world, so logging it back in under the same master does not put it back under your command. The stored binding (with `TortoiseBots.Commander.KeepBindings`) is deleted, so nothing comes back after a restart; when that delete fails or the database does not confirm it, the answer is not a success: it ends `release-incomplete` and says the saved row's delete is unconfirmed, which the server retries while a restart before it lands can still restore the binding. The bots keep you as their master and no group is changed, and the count in the answer is the bots that were really released. The lead is told to hold where it stands; when its engine refuses that order the answer says so and names `.bot stay <Lead>` to hold it by hand, and when the lead answers another commander by now no hold order is given at all (that binding is theirs). A bind is refused `already-bound` while a release of an earlier binding is still on its way through the next upkeep tick.

### Shapes

| Shape | Who is where | Switch |
| :--- | :--- | :--- |
| **Remote** (no `inparty`) | The lead bot leads its own party of two to five bots; you stand outside it. | `AiPlayerbot.RemoteCommander = 1` |
| **InParty** (`inparty`) | You and the lead bot are in the same non-raid party of at most five, you lead it, and every other bot of it is named. Other players may be in it (the parties of their bots are refused `not-yours`). | `AiPlayerbot.RemoteCommander = 1` or `AiPlayerbot.DungeonSelfClear = 1` |

**Party** (`bind party [<LeadBot>]`) is the InParty shape without the names: every bot of your party is bound, and the lead is the bot you name or, with no name, the one bot of the party that can tank a run (a class that can lead a run, which the AI counts as a tank: what `.bot run start` makes its tank). With none the bind answers `party-no-tank`, with two or more `party-tanks` naming them all; both say to name the lead. A named bot outside your party answers `not-in-party`, a named bot of your party that is not in the world `party-lead-offline`, and a party with no bot in the world `no-bots`; a party bot out of the world is never bound. You or the chosen lead bot may lead the party. Every other InParty rule applies as it is (a bot you may not command is refused, never skipped). A `.bot run start` of this binding is bot-led and you may keep the party's lead (see [Dungeon Run Leader](../dungeon-run-leader.md)).

To make a Remote party with the client, because the command never changes a group: invite the bots (`/invite <Bot>`), promote the lead bot (`/promote <LeadBot>`), then leave (`/leave`). Each bot must be one of your own characters (`.bot add`), which is also what makes it a host bot.

A companion you hired (`.bot hire`) is accepted by the rule like an owned character: the hire ledger records you as its hirer. Bind it in the `inparty` shape and stay in the party. Making a Remote party means leaving it, and leaving the party of a hire ends the hire (its character is logged off and deleted), so a hired companion cannot be commanded from outside the party yet; that waits for the hire bind transitions. A Remote bind that would take a companion you hired answers `hire-in-party`, naming it, instead of binding it. A bot the Group Finder fill placed in your party (`.bot lfg` or a Group Finder listing) is accepted the same way in the `inparty` shape and for orders: the fill's live claim on it for your entry makes it yours, and leaving the party ends the fill and releases its bots, so a Remote bind that would take a fill bot answers `fill-in-party`, naming it. A fill bot the fill already released, or one filling another player's party, is still refused `not-yours`. A companion that is still in the party while its dismissal is queued (you removed it and invited it back before the dismissal ran) answers `hire-ending` in either shape, naming it: its deletion follows whatever party it stands in then, so nothing binds it. The end of a binding never takes your own hires out of the party or away from you: they keep you as their master, and the hire still ends on your logout grace or when you dismiss it.

With `TortoiseBots.Commander.KeepBindings`, a saved binding is restored after a restart only while the characters it names are still there. A saved lead that is gone expires the binding (it is deleted, so the next bind is not refused `already-bound`): a character you deleted is one, and a companion whose hire the ledger already recorded as ended is the other, even when its deletion is still waiting or was abandoned. Every hire is deleted with the restart it was hired in, so a binding whose lead was a companion never comes back. A gone member is dropped from the row; a member that is only offline stays, and the binding restores when it logs back in.

Named bots in the Remote shape are optional: each must be in the lead's party (`not-in-party`), and party bots you do not name are bound too.

### Refusals

The first that applies, in this order:

| Code | When |
| :--- | :--- |
| `usage` | no lead bot named, or more than five names |
| `unsupported` | `raid` (a GameMaster uses `.tb master` and `.tb layout`) |
| `disabled` | the shape's switch is off (the text names the key) |
| `battleground` | you or the lead bot stand in a battleground or arena |
| `already-bound` | you already command a group (`.bot commander unbind` first) |
| `not-found`, `not-a-bot` | the lead bot is not in the world, or is not a host bot |
| `not-grouped` | the lead bot is in no party (or leads a party of one) |
| `raid` | the party is a raid, or holds more than five characters |
| `in-party` | Remote, but you are in the lead bot's party: add `inparty`, or leave first |
| `not-in-party` | `inparty` and you are not in that party, or a named bot is not in it |
| `not-leader` | Remote: the lead bot does not lead its party; `inparty`: you do not lead it |
| `player-in-party` | the Remote party holds another real player |
| `unnamed-bot` | `inparty` and a bot of the party was not named |
| `not-yours`, `in-run`, `not-a-bot` | the first member the ownership rule refuses, named in the text: another account's bot or another player's hire, a bot inside a running run, or a character that is not a host bot |
| `hire-ending` | a member (the lead included) is a companion you hired whose dismissal is already queued: its deletion follows whatever party it stands in, so it cannot be bound in either shape |
| `hire-in-party` | Remote, and a member (the lead included) is a companion you hired: a hire is bound only in the `inparty` shape, because leaving its party ends it |
| `fill-in-party` | Remote, and a member (the lead included) is a Group Finder fill bot of your party: a fill bot is bound only in the `inparty` shape, because leaving the party lets the fill release it |
| `foreign-bot`, `foreign-lead` | the first member another commander already binds |

A bot inside a running dungeon run refuses the bind (`in-run`); `unbind` with no binding answers `not-bound`, and an `unbind` whose saved row's delete is not confirmed answers `release-incomplete`. A GameMaster's GM pass covers the ownership rows, but `.tb master` remains the way to bind other players' bots and pool bots.

### Perception Feed (`.bot commander view on|off`)

```text
.bot commander view on|off
```

`view on` starts the binding's perception feed; `view off` stops it. The answer is `TortoiseBots: commander view <Lead>: on` (or `off`) and one wire line, `TBM:ACTION_ACK|commander view|party|<n>|on` (or `off`), or `TBM:ACTION_ERR|commander view|<code>|<text>`. The addon's `commander view` verb sends the same lines; the advertised capability is `commander:view`.

A new binding starts with the feed off. The switch belongs to the binding and goes with it (unbind, a release the lifecycle makes, a logout that ends it), and it is never saved. The feed needs `AiPlayerbot.RemoteCommander = 1`: an in-party binding that only `AiPlayerbot.DungeonSelfClear` switched on can be commanded, but not watched. The first refusal that applies:

| Code | When |
| :--- | :--- |
| `usage` | not `on` or `off` |
| `not-bound` | you command no group |
| `disabled` | `AiPlayerbot.RemoteCommander = 0` |

While it is on, every `AiPlayerbot.RemoteCommanderViewMs` (250 to 60000, default 1000) the commander gets one frame of what the bound bots perceive, read from what they already hold (no new world scan): each bot's health, power, position, target, cast, AI state and newest action verdict, the hostiles they see (at most 24, deduplicated across the party, with reaction and unit kind), and the top three threat holders of each engaged hostile. The frame is version `v1`, at most 250 bytes per line and eight lines per world tick; every line of one frame shares its `<seq>`:

```text
TBM:VIEW|v1|<seq>|B|<lead>,<party>,<hostiles>,<threats>,<truncated>
TBM:VIEW|v1|<seq>|P|<party record>[;<party record>...]
TBM:VIEW|v1|<seq>|H|<hostile record>[;<hostile record>...]
TBM:VIEW|v1|<seq>|T|<threat record>[;<threat record>...]
TBM:VIEW|v1|<seq>|E|<lines>
```

A `party record` is `guid,name,hp,maxhp,power,maxpower,powertype,x,y,z,o,map,instance,target,spell,dead,state,action,result,reason`; a `hostile record` is `guid,entry,x,y,z,hp%,target,spell,flags,reaction,kind`; a `threat record` is `hostile,guid:pct[,guid:pct...]`. Fields never contain `|`, `;`, `,` or `:`; a guid is `0x` plus the module's opaque 64-bit unit id (`0` for none), not the 128-bit character guid. A unit order takes that id as printed (`cmd attack 0x800000000E6`), resolved to the unit of the binding's map and instance; the 32-hex client GUID works too, and the `entry` field is for reading the record, not for ordering it. `B` comes first and `E` last, and the count on `E` is every line of the frame; `truncated` is `1` when a cap left a record out. The frame's source is [`runtime/RemoteCommanderView.h`](../../../runtime/RemoteCommanderView.h), and the addon decodes the same grammar as the GameMaster server's TBM.

### Orders (`.bot cmd`)

```text
.bot cmd <order> [arguments]
```

The order set is the GameMaster's `.tb cmd` set, nothing more: `move`, `walk`, `attack`, `pull`, `pullback`, `focus`, `cc`, `rest`, `revive`, `stay`, `follow`, `hold`, `stop`, `flee`, `guard`, `stance`, `engage`, `rebuff`, `interrupt`, `aoe`, `autocc`, `sap`, `corpserun`, `loot`, `open`, `use`, `gossip`, `lootmethod`, `state`, `place`, `rally`, `fallback`, `back` and `resume`, with the arguments the [command list](../../../forever/docs/TB-COMMANDS.md) gives (sections 14, 20 and 23): `move <x> <y> <z>`, `attack <guid>`, `stance behind`, `place line here`, `rally clear`, ... A `<guid>` is the 32-hex client GUID or the perception feed's `0x` id. The two-word forms `auto cc`, `corpse run` and `fall back` are accepted. `.bot help` prints the same list.

The order runs on the same binding the bind made. The bots execute it on their next engine tick; the bot-side result (queued, done, refused) arrives in the bot's own state (`.tb state`, `.tb cmd state`), not in the order's reply: the reply says how many bots took the order — the executor's own count, so a bot that refused is not counted and the line names how many did (`ok 1 bot (2 refused)`). A refused bot row is printed as a line (`TortoiseBots: cmd <order>: cmd bot=<Name> status=refused code=<code> msg=<text>`), at most twelve then a count.

| Refusal | When |
| :--- | :--- |
| `usage` | no order word, or a `#` token (tokens are the GameMaster `.tb` surface's) |
| `unknown-verb` | a word outside the list above that is not a `.tb` word either: nothing answers it but the refusal |
| `unsupported` | a `.tb` word that is not a player order (`tele`, `summon`, `enter`, `ritual`, `scout`, `master`, `layout`, `plan`, `run`): the word exists, this surface does not run it. Also `place` with the `cursor` anchor: it is not part of `.bot cmd`. Place with `here`, `target`, `tank` or `at:<x>,<y>[,<z>]` |
| `disabled` | the player commander is off (`AiPlayerbot.RemoteCommander = 0` and `AiPlayerbot.DungeonSelfClear = 0`), or the card's own shape is off — an InParty card with `AiPlayerbot.RemoteCommander = 0` takes no orders (the run leader's own words are then the only orders) |
| `not-bound` | you command no group (`.bot commander bind ...` first) |
| `battleground` | you stand in a battleground or arena |
| `rate-limited`, `busy` | you sent too many `.bot cmd` orders at once (shared between chat and addon; a refused word never counts), or the server's per-tick commander budget is full |
| `not-yours`, `in-run`, `not-a-bot` | the first member the ownership rule refuses, named in the text: another account's bot, a bot inside a running run, or a character that is not a host bot. A hire you hired or a Group Finder fill bot of your party passes like an owned character. A running run refuses every order to everyone (pause it with `.bot run pause`), unless `AiPlayerbot.DungeonRunBotKeysForPlayers = 1`: then a tactical order is obeyed and the run pauses itself. |

`.tb cmd`'s own codes pass through unchanged (`no-target`, `unreachable`, `invalid-target`, `no-bot`, ...). The answer is `TortoiseBots: cmd <order>: ok <n> bots - <result>` (`ok <n> bots (<m> refused)` when bots refused), then any bot rows, then one wire line: `TBM:ACTION_ACK|cmd <order>|<scope>|<n>|<result>` or `TBM:ACTION_ERR|cmd <order>|<code>|<text>`; the `<n>` of the line and of the wire is the same confirmed count. When zero bots take the order and at least one refuses, the refused bot rows are still printed and the wire line is `TBM:ACTION_ERR`. The addon's `cmd` verb sends the same lines.

`lootmethod` sets the group's rule through whichever character leads it: the lead bot in a Remote binding, you in an `inparty` one (the client's own loot-method request, sent for you). A party led by someone else answers `lead-unavailable`.

### Player Runs (`.bot run`)

```text
.bot run start [<plan>] [from step <N> | from leg <leg>] [until boss|step <N>|leg <leg>] [lead=player] [tank <Bot>]
.bot run stop [reason]
.bot run pause
.bot run resume
.bot run skip
.bot run status
.bot run events [since=<seq>]
.bot run list
.bot run mode
.bot run here
```

The run is the GameMaster's run engine over the group your binding commands, without the `<leader>` word: the binding's lead bot is the run's leader. A **Remote** binding starts a bot-led run (the lead bot leads its own party). An **InParty** binding starts a bot-led run too, with real players carried along: the lead bot leads the run and you may stay the party's leader (no promote); with `lead=player` it is a player-led run instead: you lead and walk, and the lead bot (or the named `tank`) pulls (the same carry-XP warning as the `.tb` start). An InParty binding whose lead bot leads the party (promote it) starts a bot-led run with you in it: the bots lead and pull, and the run waits for you ([Players in a bot-led run](../dungeon-run-leader.md#players-in-a-bot-led-run)). The two are otherwise the same plan, steps and safety rules as [`.tb run`](#bot-led-dungeon-runs), with plans, steps and safety in [Dungeon Run Leader](../dungeon-run-leader.md).

Without a plan the one plan loaded for the map is used (the lead bot's map for a bot-led run, yours for a player-led one); several plans on the map, or none, answer `no-plan` naming them. `from step <N>` and `from leg <leg>` are bot-led only, and start partway only when the party already stands in the instance. `tank <Bot>` is player-led only and defaults to the binding's lead, except on a start that binds the party itself (below).

**A start with no binding binds your party first.** When you command no group and stand in a party, `.bot run start` makes the `.bot commander bind party` binding (its line is said first) with the bot `tank <Bot>` names as the lead, or the one bot that can tank; `party-no-tank` and `party-tanks` answer as the bind does and say to add `tank <Bot>`. It binds only when the start could run at all: with the run leader off (`AiPlayerbot.DungeonSelfClear = 0`) the start answers `disabled` and binds nothing, and the start's own words are checked first (a modifier, a plan you name, `from step|leg` against it), so a typo answers with nothing bound. When the start is then refused, that binding is released again with no order to any bot (no stay: each bot goes back to what it did before the start), so a refused start leaves nothing bound. The other verbs never bind. A plain `.bot run start` on an InParty binding you already had is bot-led too (before it answered `not-leader`: add `lead=player`); add `lead=player` to lead it yourself. `until boss|step <N>|leg <leg>` stops the run before that step and is bot-led only (see [Dungeon Run Leader](../dungeon-run-leader.md#controls-while-the-run-goes-on)); the start also checks the party's bags against the plan's item needs, refuses a bot-only party that carries none, and warns instead for a player-led run. A bot short of the run's 12 free slots for ordinary loot (the backpack and plain bags) first has the junk it can spare thrown out (grey items and unused white trade goods or vendor trash, never soulbound items, white or better gear, or anything an autonomous alt owns), and between runs a bot standing next to a vendor with fewer than 12 free slots sells grey and non-soulbound unneeded items; when junk is not enough it also throws out spare green or blue gear the bot cannot use, then duplicates of what it wears (never soulbound or worn items, and only on bots of a pool or `TortoiseBots.Create.TestAccounts` account, never a real player's own alt), each named in the run's `bag-clear` events; only a party whose junk and spare gear cannot make the whole room is refused `bags`, and such a refusal destroys nothing.

`skip` leaves the current step out and goes on (a player-led run leaves out the open pack or boss nearest you when no step is picked); what the skipped step still had queued is dropped, and a fight the run still counts (a boss or event phase holds it with no victim) or one a member or the player leading a player-led run is actually in (it has a target or is being attacked) ends first (it answers `in-fight` until then; a stale combat flag that nothing fights does not hold it). A run paused on a back-off takes it at once, also while the party is still in the fight that paused it. `list` prints the loaded plans, `mode` the run's mode (`bot`, `player` or `no run`) and `here` the plan whose route passes nearest you. `list` and `here` need no run and no binding.

The answer is one human line, `TortoiseBots: run <Lead>: <plan> <state>, step <N>/<steps> (<kind> <leg>)`, with the pause note or the stop reason; `events` prints `#<seq> +<s>s <kind> step=<N> leg=<N> unit=<entry> <why>` rows (at most the event ring). Each answer ends with one wire line, `TBM:ACTION_ACK|run <verb>|party|<n>|<detail>` or `TBM:ACTION_ERR|run <verb>|<code>|<text>`. The addon's `run` verb sends the same lines for `start`, `pause`, `resume`, `stop` and `events`; `status` also reads a Remote binding's run (the caller is outside its party), and `here` and `list` are unchanged.

The first refusal that applies:

| Code | When |
| :--- | :--- |
| `usage` | no verb, or a `#` token (tokens are the GameMaster `.tb` surface's) |
| `unknown-verb` | a word outside the run verbs that is not a `.tb run` word either |
| `unsupported` | a GameMaster-only `.tb run` word (`decisions`, `system`, `lfg`, `for`, `reloadplans`), `until` on a player-led run, or `from`/`tank` where the chosen mode does not take it |
| `disabled` | the run leader is off (`AiPlayerbot.DungeonSelfClear = 0`), the card's own shape cannot run (`AiPlayerbot.RemoteCommander = 0` on an outside binding), or `lead=player` is asked with the player-led mode off (`AiPlayerbot.DungeonRunPlayerLed = 0`) |
| `not-bound` | you command no group (`.bot commander bind ...` first) |
| `lead-unavailable`, `no-bot` | the binding's lead, or the named tank, is not in the world |
| `not-loaded`, `no-plan` | the plans are not loaded, the name is no plan, or the map has none or several |
| `unexpected-argument` | a placed-start word the plan does not parse, or junk after `events` |
| `not-leader`, `not-grouped`, `raid`, `group-raid`, `player-in-group`, `player-away`, `wrong-map`, `too-far`, `already-running`, `bags`, `loot-method`, `requirement`, `not-commanded`, `not-tank`, `tank-not-in-party`, `tank-not-bot`, `no-tank` | the run's own start refusals, passed through unchanged (a bot-led start answers `not-leader` when neither the lead bot nor you lead the party); `requirement` names the plan item nobody in the bot-only party carries; `too-far` names the distance from the lead bot to the step the run starts at (teleport the party there first) |
| `no-run` | `stop`, `pause`, `resume`, `skip`, `status` or `events` with no run of the binding |
| `not-running`, `not-paused`, `stopping`, `player-in-group`, `refused` | the run's own state refusals, passed through unchanged (`player-in-group`: a `resume` while another player is in the party) |
| `in-fight` | a `skip` while the run still counts a fight (a boss or event phase included) or a member (or the player leading a player-led run) is fighting (it has a target or is being attacked): the skipped step's fight ends first. A combat flag with neither, a pet's alone included, does not refuse it |

A running run refuses every bot order (`in-run`), GameMasters included; `pause` makes them reachable again, and `resume` goes on. With `AiPlayerbot.DungeonRunBotKeysForPlayers = 1` (the player bot-key switch, which also lets the bots carry the plan's door keys) a player's tactical order (`.bot follow`, `stay`, `attack`, `flee` and the place verbs) reaches the bot anyway: it is obeyed and the run pauses itself with the outside-order note, as a chat order does. Owner verbs (`summon`, `logout`, `revive`) stay refused while a run goes on. A player-led run keeps the bots following you; a bot-led run ends with the party held where it stands. The binding itself is not changed by any run verb.

## Not on ForeverCore Yet

Raid binds (`.bot commander bind <LeadBot> raid`) answer `unsupported`, and the GameMaster `.bot scout` path tool is not implemented.
