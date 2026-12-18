---
id: play-commands-roster-and-hiring
title: Roster and Character Commands
category: play
summary: Commands for logging your own characters in as bots, listing them, summoning, gearing and maintaining them.
tags: [commands, roster, alts, gear]
relates_to:
  - play-commands
  - play-getting-started
  - server-settings-party
---

# Roster and Character Commands

On ForeverCore you bring your own characters into the world as bots, a GameMaster logs any bot in, or a player hires a temporary companion at a `<Mercenary Hire>` recruiter. With `AiPlayerbot.AltBots` on, an alt of yours that leaves your party keeps playing on its own (see [Alts Playing on Their Own](#alts-playing-on-their-own)).

## Summary

| Command | Who | What it does |
| :--- | :--- | :--- |
| [`.bot who`](#roster) | player | Lists the bots you may order (aliases `roster`, `list`). |
| [`.bot add`](#logging-in-and-out) | player | Logs one of your own characters in as a bot in your party. |
| [`.bot logout`](#logging-in-and-out) | owner | Logs a bot out (alias `remove`); on a hire it dismisses and deletes the companion. |
| [`.bot alts`](#alts-playing-on-their-own) | owner | What your alts did while they played on their own. |
| [`.bot hire`](#hiring-a-companion) | player | Hires a temporary companion at a recruiter (anywhere only with `AiPlayerbot.HireAnywhere`). |
| [`.bot summon`](#summon) | owner, hirer, guild bot controller or GM; a party member for a world bot nobody owns | Brings a bot to your side. |
| [`.bot invite`](#guild-bots) | owner, guild bot controller or GM | Your own bot, or a guild bot you control, joins your party. |
| [`.bot revive`](#revive) | owner, hirer or GM | Raises a dead bot of yours, or all your dead ones; `here` also brings it over. |
| [`.bot goto`](#go-to) | owner, a hire's recorded master, or GM | Takes you to one of your own bots (server switch, wait and fee). |
| [`.bot maintenance`](#maintenance) | owner | Tops up reagents, potions, food and drink, bandages, ammo and thrown weapons, repairs and saves. |
| [`.bot role`](#roles-and-specs) | owner, hirer, guild bot controller or self | Sets the combat role or a class spec; the kit and gear follow. |
| [`.bot talents`](#roles-and-specs) | owner, hirer or guild bot controller | Spends free talent points, or resets and re-spends the build. |
| [`.bot autogear`](#gearing) | owner | Equips better gear up to a quality or item-level cap. |
| [`.bot regear`](#gearing) | owner or GM | Re-rolls a companion's gear within the same strength. |
| [`.autogear`](#gearing-a-player) | GM, or self | Gears a real player for a spec. |
| [`.tb login`](#game-master-roster-commands) | GM | Logs a character in, with a master or as a free bot. |
| [`.tb gear`](#gearing) | GM | Runs an upgrade pass or a generated gear set on bots. |
| [`.tb role`](#roles-and-specs) | GM | Sets `tank`, `healer`, `dps` or `none`. |
| [`.tb spec`](#roles-and-specs) | GM | Chooses the talent spec the bot's kit is built from. |

## Roster

```text
.bot who [all]
.bot roster
.bot list
```

Prints the count, then one line per online bot you may order: name, level, class, map id, movement (`follow`, `stay` or `free`) and brain (`engine` or `spike`). A GameMaster's `.bot who all` lists every bot in the world.

`.bot status <bot>` reads one bot in more detail (lifecycle, AI, movement, focus mark and master), and `.bot lease [status]` shows the activity lease each online bot holds; both are on the [Bot Panel](bot-panel.md#bot-status) page.

The addon's Roster window asks `roster` over the addon channel and gets the same visible bots as structured rows: location, class, grouped flag, the free bots, the crowd-control assignments, and each grouped bot's movement state. It also gets an empty claimed-guild list, because the Forever build has no claimed-bot store.

The addon's `alts` request answers one away-summary line per alt of yours that is playing on its own, plus the `ALTBOTS` name list the Roster window reads.

## Logging In and Out

```text
.bot add <CharacterName>
.bot logout <CharacterName>
.bot remove <CharacterName>
```

- `.bot add` logs one of your own characters (same Battle.net account; a GameMaster may add any character) in as a bot and joins it to your party. You must lead your group if you are grouped, the character must be offline and not already a bot, the group must have room, and `TortoiseBots.Player.MaxBots` (default 4) caps how many of your characters are in the world. A party holds five with you; with `TortoiseBots.Player.MaxBots` above 4 and `TortoiseBots.Raid.Enable = 1`, the bot that would be the sixth member turns the party into a raid, which fills up to 40 (you and 39 bots), as long as nobody in the party is inside a five-player instance (a raid group gets no credit for a five-player instance's quests). With raids off, or inside a five-player instance, that bot is refused (`login-refused`).
- Refusals: `not-found`, `already-online`, `not-leader`, `too-many`, `not-yours`, `login-refused`.
- `.bot add` on an alt that is already playing on its own takes it back into your party without a relog (see below). A stranger's `.bot add` of it is refused with `takeback-refused`.
- `.bot logout` and its alias `.bot remove` log an owned bot out; the character keeps all progress. `not-found` means no such online bot.
- To play the character yourself, log into it from the character screen; the bot session is disconnected and you get the alt's summary in the chat.

## Alts Playing on Their Own

```text
.bot alts
```

With `AiPlayerbot.AltBots = 1`, one of your own characters that you brought in with `.bot add` and that then leaves your party (you kick it, or the party breaks up) does not stand there: it drops your follow order and plays on its own, like a pool bot: it quests, grinds and travels, eats, loots and rolls. Leaving the party by any route counts, including `.tb ungroup` by a GameMaster.

The character stays yours. It keeps your gear and bags, spends gold only on trainer spells, repairs and flight paths, never buys mounts, bags or respecs, never spends talent points, never uses the auction house, mail or the guild bank, and does not touch its guild or PvP flag. It sells only grey items and white items it does not need (never soulbound, equipped or better-than-white, and never trade goods such as cloth, ore or crafted parts), and only stock it may sell counts when it decides to walk to a vendor. An upgrade it finds is equipped only when the piece it replaces fits in the bags (a full-bag warning appears when the session starts). It abandons only quests it took itself, keeping 10 free quest-log slots for you. Strangers may give it combat orders (follow, attack, tank, ...) but only you may change anything else.

- `.bot alts` lists each of your alts that plays on its own with what it did since your last logout: level, gold, quests, deaths, newly equipped items, and where it is now.
- The session ends with a summary when you `.bot logout` it, when you `.bot add` it again, when a `.bot summon` into a dungeon brings it into your party (see [Summon](#summon)), or when you log in on the character yourself. `.bot alts` and the login message show the same progress.
- `AiPlayerbot.AltBotsLogoutWithOwner = 1` logs your alts out when you log out; with the default `0` they keep playing. They do not come back after a server restart.
- While an alt plays, it takes one slot of the random-bot pool (`TortoiseBots.Pool.TargetOnline`).

## Hiring a Companion

```text
.bot hire <class> [race] [male/female] [tank/healer/dps|<spec>] [tier] [level=<n>]
```

- Normal hiring is at a `<Mercenary Hire>` recruiter in an inn. The chat command is the fast path and works anywhere only when the server sets `AiPlayerbot.HireAnywhere = 1` (default 0); otherwise it answers `recruiter-required`.
- Words are in any order: the class; an optional race and `male`/`female` (the hirer's faction's valid Forever races — `human`, `orc`, `dwarf`, `nightelf`/`night`, `undead`/`scourge`, `tauren`, `gnome`, `troll`, `skyborne`, or race id 1-8/95/96; `skyborne` picks your faction's Skyborne — random when omitted; only the Forever race/class pairs are accepted); `tank`/`healer`/`dps` or a spec word such as `frost`, `prot` or `resto` (with a role word and no spec, a class that fills several roles spends its talents on a tree of that role, picked per character among that role's trees: `paladin tank` is Protection, `warrior dps` Arms or Fury, `priest healer` Holy or Discipline. This holds from its first talent point at level 10, however it was hired or levelled; after that its points keep it in that tree. The role word only picks the starting tree: a later role change still changes how the companion fights. Three role words are kept as a spec instead, the same as naming that spec: `druid tank` (the bear), `druid dps` (the cat) and `shaman tank`; a later role change does not move those, `.bot spec` does. With no role word the tree is varied as before. A role word and a spec word that disagree, such as `paladin tank ret` or `druid tank cat`, are refused `bad-choice`); a tier (`t1`..`t7`, or a name such as `mc`); and `level=<n>` (or a bare number 12 or higher as the last word, except 95 and 96 which are the Skyborne race ids). The companion arrives at your level unless you ask otherwise, never more than `AiPlayerbot.HireMaxLevelAboveHirer` above you (default 0).
- Gear tiers are `t0` (Standard) to `t6` (Naxxramas). `t7` is read as tier 6 and the reply says so. Any other tier token (`t8`, `tier10`) is refused before the fee is taken: nothing is charged and the reply names the valid tiers.
- The hire is a new character on a hire account, levelled and geared on the world tick, then logged in and invited to your party. It is temporary: `.bot logout` / `.bot remove` on it ends the hire and deletes the character with no fee returned; leaving your party or entering a battleground also ends it (`AiPlayerbot.HireAllowPvP = 1` lifts the PvP rule), and a server restart ends every hire the same way (a companion never survives one).
- Once it joins your party, the companion introduces itself in party chat once: its spec, class and role with the talent split (for example, `My spec is frost mage (dps), talents 0/7/0.`), then up to ten key spells it actually knows.
- `AiPlayerbot.HireMaxBotsPerPlayer` (default 4) caps your live companions. The fee is `AiPlayerbot.HireBaseCostCopper` escalated by the party multipliers and scaled by level; it is charged only once the character exists, and a hire that fails later is undone with the fee returned. `AiPlayerbot.HireFreeMinSecurity` waives it for staff accounts.
- Refusals name a code: `disabled`, `no-permission`, `recruiter-required`, `bad-choice`, `cap`, `group-full`, `poor`, `tier-locked`, `failed`.
- With `AiPlayerbot.VariedCompanionGear = 1`, companions of one class and spec get different but equally strong pieces: five rogues of one tier no longer wear five identical kits, and their average item levels stay within two item levels of each other. The two rings and the two trinkets always hold two different pieces.

### `.bot hire raid`

```text
.bot hire raid <preset|composition> [tier] [level=<n>]
```

Hires a whole raid in one command. It is a command, not a recruiter page: set `AiPlayerbot.HireAnywhere = 1` (default 0), because a recruiter has no raid page. It also needs `AiPlayerbot.HireMaxBotsPerPlayer` high enough for the companions you ask for (the cap is 39 for a player), and `TortoiseBots.Raid.Enable = 1` when the roster needs a raid.

- **Presets:** `zg` (Zul'Gurub), `aq20`, `onyxia` (`ony`), `mc` (Molten Core), `bwl` (Blackwing Lair), `aq40`, `naxx` (Naxxramas). The written-out names work too (`zul'gurub`, `molten core`, `blackwing lair`, `naxxramas`).
- **Compositions:** counts by role (`3t 12h 24d`, or `3 tanks 12 healers 24 dps`), explicit slots (`3 warrior:tank 12 priest:healer 24 mage`), or a mix. Tanks fill first, then healers, then damage; within a role the configured spread (`AiPlayerbot.HireRaidSpread`) hands classes out round-robin. Each slot is hired as `.bot hire <class> <role>` would be: its talents go into a tree of its role, picked per character (a priest healer is Holy or Discipline, a warrior damage slot Arms or Fury), and a druid tank or damage slot is the bear or the cat and a shaman tank slot the experimental shaman tank, each kept as a spec. A tier word after the composition overrides the preset's own tier.
- **Quote before creation:** the total fee for the whole planned roster is quoted up front. If you cannot pay it, the command refuses `poor` and nothing is created; the refusal names what you have and how many companions it would cover.
- **Rooms and limits:** a raid holds you and 39 companions, so a group with real players leaves fewer hire seats. The request is cut to the smaller of your remaining companion cap and the free seats; asking for more than 39 companions is refused `too-many`, and a raid with no free seat `raid-full`. When the roster outgrows a party the party is converted to a raid; its leader must run the command (`not-leader`) and nobody may be in a five-player instance (`party-in-instance`).
- **Level and tier:** `level=<n>` applies to the whole roster with the same clamp as a single hire, and a tier follows the same rules: it counts only at level 60, only up to your unlocked tier (`tier-locked` otherwise), and is ignored below 60.
- **Batches:** the companions are hired two at a time, about every 250 ms, tanks first, then healers, then damage. A loading screen pauses the sequence, and it stops if you leave the group or go offline. Stopping mid-way reports how many arrived; each hire keeps the usual single-hire rollback.
- **Summary:** the closing line reports how many companions arrived, their role split, the tier and the fee, followed by the addon's `TBM:HIRE_RAID|<ok|partial>|...` line.
- Refusals name a code: `disabled`, `no-permission`, `recruiter-required`, `bad-choice`, `cap`, `raid-full`, `too-many`, `poor`, `tier-locked`, `not-leader`, `raids-off`, `party-in-instance`, `busy`, `failed`.

## GameMaster Roster Commands

```text
.tb login <character> [<master>|free]
.tb logout <character>
.tb group <bot> <master>
.tb ungroup <bot>
.tb tele <character> to <character> [revive]
.tb tele <bot|party [leader]> <map> <x> <y> <z> [o] [revive]
.tb free <bot> on|off
```

- `.tb login` logs any character in. Without a master it follows the typing GameMaster; `free` logs in a masterless bot that runs the free kit; from the console without a master it stands still.
- `.tb group` puts a bot into the party of a bot or your own character and makes that character its master; `.tb ungroup` removes it and clears the master.
- `.tb tele` is the test setup teleport, including into a character's instance; `revive` raises a dead source at the landing point. A character of a dungeon run held in combat only by units the party cannot attack (a scripted NPC) counts as out of combat for the teleport, and a bot refused `in-combat` is named together with the enemy it is fighting (entry and guid). The coordinate form ends any active taxi flight (dismounting, clearing the flight path and resetting movement) before moving so the bot stands still at the target; the `<character> to <character>` form still refuses `in-flight`, shared with `.bot summon`.
- `.tb free <bot> on|off` turns an ungrouped, masterless bot into a free bot; `off` takes the free kit away (without a master it then stands).

## Free Bots

A free bot has no master and runs the free kit: grind, loot, corpse-run, gathering and the world services the `TortoiseBots.World.*` switches allow. `.bot who` shows it as `free`. It is a GameMaster or pool login, not one of your characters: alts that play on their own are [above](#alts-playing-on-their-own) and keep your gear, gold and guild.

## Guild Bots

Invite a wandering pool bot into your guild with the normal guild invite. When it accepts, it is remembered as your guild's bot until it leaves the guild or the guild disbands.

- **Who controls it:** you, and every real player of the guild whose rank may edit officer notes (the rank that gives guild orders). They see it in the addon's Guild tab and command it like their own bot: `.bot` commands, `.bot invite <bot>` (the tab's Invite button), `.bot summon`, trade and equip. Lower ranks and other guilds do not.
- **Protected:** it keeps its gear (no pool gear top-ups, replaced gear goes to its bags), a pool reset never deletes it, and the pool logs it in before other pool bots and never ends its session on the schedule.
- **Release:** remove it from the guild (the Guild tab's Release does this) and it is an ordinary pool bot again.

Your own alts are never guild bots: they stay yours only.

## Summon

```text
.bot summon <CharacterName>
```

- You must own the bot (a character on your Battle.net account), be the player who hired it, or control it as a guild bot; a GameMaster may summon any bot. A bot you own or hired need not be in your party or raid, and it needs no master binding. A world bot nobody owns (not an alt, not a hire, not a guild bot, and not one another player invited into the party) may also be summoned by any member of its party; in a raid, "its party" is your own subgroup, not the whole raid. Another player's alt, hire or invited bot is refused `not-yours`, in your party or not. The bot must be alive, out of combat, not on a taxi and not already teleporting; neither of you may be in a battleground.
- Into a dungeon: a bot in no party joins yours and its master becomes you, as `.bot invite` does (an alt playing on its own is taken back; a GameMaster's summon binds the bot to the GameMaster), and a copy you entered alone is claimed for your party, so the bot is not sent back out. Every check is made first, on the party as the join would leave it: the copy's entry rules for the bot (level and entry conditions, a full copy, an instance lock, a raid map that takes only a raid group) and the join itself. A full party (5, or a raid of 40) is refused `party-full`: a summon never turns your party into a raid. A bot in another party is never pulled out of it: the summon is refused `in-other-group`. A copy another party owns is refused `not-in-group`, and so is a bot that cannot join your party (with the reason). After those checks the join is the last change before the teleport and is never taken back: if the core still refuses the teleport itself (`teleport-refused`), the bot stays in your party, as `.bot invite` would have left it.
- The bot lands a few yards beside you on the ground the core finds, in your line of sight, not on your exact spot; when no such spot is safe it lands where you stand. A live pet comes along: it is handed to the core's temporary pet cache and resummoned beside the bot when the teleport lands, and given back if the teleport is refused.
- On arrival the bot follows its master: you, when it has none or joined your party at the summon. A `stay`, `guard` or `hold` you give **after** the summon is the later order: the bot keeps holding where it landed.
- A dead bot is refused `bot-dead` unless the server sets `AiPlayerbot.OwnedBotSummonAllowBotDead = 1` (raised at once with `OwnedBotSummonRevive = 1`); a fight is refused `in-combat` unless `OwnedBotSummonAllowInCombat = 1`, and `OwnedBotSummonRepair = 1` repairs the bot after it arrives. These are the same six switches that govern a summon on a party invite; all are off by default. They open only for a caller who may also `.bot revive` the bot (owner, hirer, guild bot controller, GameMaster): a party member summoning a world bot is refused `bot-dead` and `in-combat` and gets no repair.
- The wait is `AiPlayerbot.OwnedBotSummonCooldown` (default 300 s, `0` = no wait, capped at 3600). The wait is yours: it counts your own summons of that bot (all characters of your Battle.net account together), so another player's summon never makes you wait. Only a summon whose teleport started counts against it; a GameMaster is not held by it. The same key bounds `.bot revive`, with its own per-bot stamp.
- Refusals name a code: `not-found`, `not-a-bot`, `not-yours`, `in-battleground`, `teleporting`, `in-flight`, `in-combat`, `bot-dead`, `bot-not-revived`, `master-dead`, `busy`, `bot-unavailable`, `master-unavailable`, `already-on-map`, `in-other-group`, `not-in-group`, `party-full`, `level`, `full`, `locked`, `difficulty`, `other`, `map-cap`, `no-spot`, `master-aboard`, `dest-aboard`, `teleport-refused`, `on-cooldown`.

## Being invited and summoned by the game

A bot takes part in a group the way a player does:

- **A party invite from your client.** Invite the bot as you would invite a player. It answers at the next world tick: it accepts when the invite is allowed (its owner, a guild bot's officers, the party it is already in, or a GameMaster; see `TortoiseBots.World.GroupQuests` for how free bots form their own quest parties) and declines otherwise. On joining it takes the inviter as its master and follows.
- **Summon on the invite.** With `AiPlayerbot.OwnedBotSummonWhenGroup = 1`, a bot of your own (or a hire) that is on your map and farther than `AiPlayerbot.SightDistance` is summoned to you on the accept. The five condition switches above apply, plus `AiPlayerbot.OwnedBotSummonCooldown` as its own per-bot wait. Off by default.
- **A summon request.** A warlock's Ritual of Summoning, or any spell that sends a summon request, brings the bot to the summon point: it accepts like a client would, and its live pet comes with it. A bot that is dead or in combat declines.
- **A meeting stone or a summoning ritual you use.** Using a summoning object with a bot of yours selected (or, with nothing selected, a bot of your party) lets that bot answer: it comes to you; a meeting stone beside you also lets it come; a meeting stone beside the bot brings **you** to the bot (`Welcome!`). Both meeting-stone routes need the stone within `AiPlayerbot.SightDistance`. With `AiPlayerbot.SummonAtInnkeepersEnabled = 1` (default) an innkeeper beside one of you does the same, and the character that moves spends its hearthstone cooldown (`You have no hearthstone`, `My hearthstone is not ready`). `AiPlayerbot.NonGmFreeSummon = 1` gives a non-GameMaster the instant summon without a stone. When nothing applies the bot says `Not enough place to summon`.

## Revive

```text
.bot revive <CharacterName>
.bot revive all
.bot revive <CharacterName|all> here
```

- You may raise your own bot (a character on your Battle.net account), a hired companion you hired, or any bot as a GameMaster. It need not be in your party or raid, and it needs no master binding; where it stands is no rule either.
- The bot is raised where its body lies or where its ghost stands, at once: full health, full mana, energy and focus, rage emptied, no resurrection sickness and no corpse. A body inside an instance is raised inside that instance.
- Rules, each with its code: `revive-off` (the switch is off and you are not a GameMaster), `not-dead` (nothing to raise), `hardcore` (death is permanent on a hardcore realm, for everybody), `in-battleground` (the bot stands in a battleground, for GameMasters too; `here` refuses when either of you does), `teleporting`, `requester-dead` (you must be alive), `in-combat` (both of you must be out of combat), `on-cooldown` with the seconds left, `other` (the core left the bot dead), and `in-run` (a bot in a running dungeon run; pause the run).
- The wait is `AiPlayerbot.OwnedBotSummonCooldown` (default 300 s, `0` = no wait, capped at 3600), with its own per-bot stamp: a raise does not spend that bot's summon wait and a summon does not spend its raise wait. A GameMaster is not held by it.
- `all` raises every dead bot you may raise: your own bots and your hires (at most 40; a GameMaster's `all` is the bots bound to it). The first line is `ok <n> raised, <m> refused`, then one `TortoiseBots: revive-row <Name>: ...` line per bot; a refusal is counted, never fatal. With nothing dead it answers `no-dead-bots`; with nothing it could raise, `none-raised`.
- `here` raises the bot and then brings it over through the [summon](#summon) path, after the summon rules (you must own it or have hired it, be alive, out of a battleground, not on a taxi or being teleported, and the summon wait must have run out). If that path refuses after the raise, the bot stays raised and the line says `raised with full health and mana; not brought: <code>: <text>`.
- A raised bot is marked `practice` in `.tb state` until its next combat ends (the same mark `.tb revive` sets), so test scoring knows the raise.
- Test servers may set `TortoiseBots.Player.ReviveTestMode = 1`: a non-GameMaster caller may then raise while dead, in combat and without the per-bot wait. Ownership, the run, hardcore and battleground rules still apply. `TortoiseBots.Player.Revive = 0` leaves revive to GameMasters.
- This is not `.bot cmd revive` (release and run back to the corpse) and not the whisper `revive` (the spirit healer, with resurrection sickness): it is the instant raise.

## Go to

```text
.bot goto <CharacterName>
```

The reverse trip: you are taken to one of your own bots. It uses the same teleport as `.bot summon` and `.tb tele`, with the
source and destination swapped, so the map, instance rules and refusal codes are the same ones (`dead`, `in-combat`, `in-flight`,
`teleporting`, `dest-aboard`, `already-on-map`, `not-in-group`, `teleport-refused`, and the instance's own entry answer). Going into a dungeon or
raid needs the bot to be in your group and the instance's own entry rule to pass; the teleport never bypasses it.

- It is off until the server sets `AiPlayerbot.PlayerGotoOwnBot = 1` (`0` by default), because some servers consider it a free
  teleport.
- You may go only to your own bots (the same ownership `.bot summon` uses), including a hire whose recorded master you are. A bot inside a
  running dungeon run is refused.
- You must be alive, out of combat, not on a taxi and not being teleported; the trip is never into or out of a battleground, and a
  second trip cannot start while the first one is still in the air. Those refusals come first; then the wait and the fee.
- The wait is `AiPlayerbot.PlayerGotoOwnBotCooldown` in seconds (`0` = no wait, capped at 3600), per character, and only a trip that
  lands on its destination counts against it.
- The fee is `AiPlayerbot.PlayerGotoOwnBotCostCopper` in copper (`0` = free, 10000 = one gold), taken when the trip starts, never on
  the landing: the exact amount leaves your purse before the teleport begins, so a landing can never collect less. A landing the
  destination refuses (the instance filled up or its encounter started while you were in transit, so the server puts you at your home
  bind instead) returns exactly that fee; if your purse is too full to take it back, the same amount arrives by mail. A GameMaster pays
  nothing and is not held by the wait.
- A started trip stays recorded until the server knows where you landed (or the character is saved), so a slow map load cannot become
  a free landing. The moment the destination's map takes you in counts as the landing, even if the same logout then moves you on
  (a raid's bind warning sends you to the graveyard as you log out).
- Refusals name a code: `not-found`, `not-a-bot`, `not-yours`, `in-run`, `usage`, `disabled`, `in-combat`, `dead`, `in-flight`,
  `teleporting`, `trip-pending`, `battleground`, `on-cooldown`, `poor`, plus the shared teleport's. A trip that started and then
  failed to land answers `arrival-refused`.
- The addon's "Go to" menu entry is not part of this build yet: type the command in chat.

## Maintenance

```text
.bot maintenance <CharacterName>
```

Set `AiPlayerbot.OwnedBotMaintenanceEnabled = 1` first; it is off by default and answers `disabled` otherwise. An owner or GameMaster may run it on a live owned bot; pool bots are refused.

It tops up the class reagent table, a healing potion (a mana potion and dark rune for mana users), the class consumable — wizard oil for mages, warlocks and shadow priests, mana oil for the other priests, sharpening stones and weightstones for warriors and paladins, and the best poison of each of the four rogue lines — level-fitting food and drink (no drink for warriors and rogues), First Aid bandages, hunter ammo and a thrown weapon for rogues and warriors, repairs all durability for free, and saves the character. A potion already at half a stack or more is left alone, and a thrown weapon is only added to an empty ranged slot, so one the bot was given or won is never replaced. The pass grants items rather than buying them, and removes nothing from the bot's bags.

## Gearing

### `.bot autogear`

```text
.bot autogear <CharacterName> [quality|ilvl]
```

Dresses one of your own bots (or any bot, for a GameMaster) in better gear. Set `AiPlayerbot.OwnedBotAutogearEnabled = 1` first; off by default, and the answer says so. Pool bots, dead bots and bots inside a running dungeon run are refused. The option is a quality word (`poor`/`gray`, `white`, `green`, `blue`, `purple`, `legendary` and their synonyms) or an item-level number; the caps default to `AiPlayerbot.OwnedBotAutogearQualityCap` and `AiPlayerbot.OwnedBotAutogearIlvlCap`. Ranged weapons follow the ammo in the bot's bags; autogear hands out no ammo. A piece the bot already wears is kept unless a candidate scores strictly higher, and anything still worn above the item-level cap goes to the bags, or to the bot's own mailbox when the bags are full (the mail keeps 30 days); nothing it wore is destroyed. Repeating the same command on the same bot changes nothing. On a hired companion the slots its contract kit covers are left to the kit, so autogear never files a kit piece in the bags and equips a duplicate. The run remembers the tier and cap, so a later spec change can refit the same mode.

### `.bot regear`

```text
.bot regear <CharacterName|all>
```

Re-rolls the gear of a companion you hired (or of an owned bot, with `AiPlayerbot.OwnedBotAutogearEnabled = 1`) with a fresh draw from the same-strength pieces. It needs `AiPlayerbot.VariedCompanionGear = 1`; with the switch off the answer says so and nothing changes.

- Who: the hirer of a hire, the owner of an owned bot, or a GameMaster for any bot. Pool bots are refused and keep progressing organically.
- Refused while the bot is dead, in combat, or inside an active dungeon run.
- The wait is `AiPlayerbot.CompanionRegearCooldown` (default 300 s, `0` = no wait, capped at 86400); GameMasters are exempt and only a run that actually checked the kit counts against it.
- A replaced piece is kept: a hire's old contract and levelled pieces and an owned bot's piece go to the bot's bags, or to its own mailbox when the bags are full (the mail keeps 30 days). A piece is only released once the new one is known to fit, so a refused slot keeps its worn piece.
- A worn piece that is better than anything the set offers stays on: only an obsolete piece is swapped. A contract slot wearing its tier item is redrawn from the tier's other pieces, and a slot the contract set does not fill (no row for it, or an item the server's level rules refuse) is redrawn from the levelled pieces; a slot with no other candidate keeps its piece. The average item level moves within one item level of the unvaried kit. Every re-roll draws from a fresh salt, so two regears in the same second still differ.
- The reply names the changed slots and the old and new average item level, for example `Re-geared Alty: 4 slot(s) changed, average item level 61.2 (was 61.0).`

### `.autogear`

```text
.autogear [player name] <spec> [ilvl]
```

Gears a real player (or yourself when no name is given): upgrades only, replaced pieces to the bags (or mailed when the bags are full; the mail keeps 30 days), and nothing destroyed. The target must be online, alive and out of combat; a druid must leave its shapeshift form. With `AiPlayerbot.PlayerAutogearForAll = 0` (default) it is GameMaster-only; with `1` every player may gear only themselves. Challenge-mode characters stay GameMaster-only.

| Class | Spec words (aliases) |
| :--- | :--- |
| Warrior | `arms`, `fury` (`dw`, `dualwield`), `protection` (`prot`, `tank`) |
| Paladin | `holy` (`healer`, `heal`), `protection` (`prot`, `tank`), `retribution` (`ret`, `retri`) |
| Hunter | `beast` (`beast mastery`, `bm`), `marksmanship` (`marks`, `mm`), `survival` (`surv`) |
| Rogue | `assassination` (`assas`, `sin`, `daggers`), `combat` (`swords`), `subtlety` (`subtle`, `sub`) |
| Priest | `discipline` (`disc`), `holy` (`healer`, `heal`), `shadow` |
| Shaman | `elemental` (`elem`, `ele`, `caster`), `enhancement` (`enhance`, `enh`), `enhancement tank` (`enh tank`, `tank`), `restoration` (`resto`, `healer`, `heal`) |
| Mage | `arcane`, `fire`, `frost` |
| Warlock | `affliction` (`afflic`, `affli`), `demonology` (`demo`), `destruction` (`destro`) |
| Druid | `balance` (`moonkin`, `boomkin`), `feral` (`feral dps`, `cat`), `feral tank` (`bear`, `tank`), `restoration` (`resto`, `healer`, `heal`) |

The default ceiling is what a spawned bot of that level gets (rare at most); `ilvl` can only lower it until level 60, where it may raise it, which also opens epic quality.

### `.tb gear`

```text
.tb gear <bot|party [leader]> upgrade
.tb gear <bot|party [leader]> set [<spec>] [level=<n>] [quality=<word>]
.tb gear audit [level]
.tb gear audit online
```

- `upgrade` runs the bot's own equip-upgrades pass and reports the slots it changed. It needs a logged-in host bot with a running engine and no combat. When it equips nothing it says why: no bag item scores as an upgrade for the bot's current spec, or the slot, the bags, the gear cap or the source rule held a candidate back.
- `set` builds a fresh gear set for the level and quality (default: the bot's level and the level's quality cap). The spec word is optional; without one the bot's current spec is used. It also accepts your own character as the target. A worn piece the set replaces goes to the bot's bags, or to its own mailbox when the bags are full (the mail keeps 30 days); a displaced off hand is kept the same way, and only a masterless pool bot's piece is cleared. The pass remembers that the bot was last geared from the pool, and repeating the same command leaves the worn pieces, shirts and tabards alone.
- `audit` reports the generated gear index for the level (defaults: 10, 30 and 60).
- `audit online` (aliases `bots`, `pool`) is read-only: one record per level band (1-9, 10-19, ..., 50-59, 60) for online free pool bots, with `count`, average equipped item level (`avg_ilvl`), the same average leaving PvP items out (`avg_ilvl_nopvp`) and the average empty gear slots (`empty_slots`). PvP uses the gear index's own classification (`TbGearSourceTier`).

Every gear pass (`.tb gear set`, `.bot autogear`, a hire's provisioning) remembers the mode it used: a contracted hire kit at its tier, or the pool under an item-level cap. An explicit `.tb spec`, `.tb talents`, `.bot role <spec>` or `.bot talents` change refits that mode, so a hire respeced away from protection and back comes back in the protection kit with its unique rings and shield, not in a fresh pool draw. A bot with no such record keeps the old behaviour: a random-pool bot re-scores its gear, and every other bot keeps what it wears.

## Roles and Specs

```text
.bot role <self|bot> <tank|healer|dps|clear|spec>
.bot talents <bot> [reset]
.tb role <bot|party [leader]> tank|healer|dps|none
.tb spec <bot|party [leader]> <tab 0|1|2|spec name|none>
.tb talents <bot>
```

`.bot role` sets a bot's combat role or a class spec. `self` (or your own character's name) sets your character's choice instead: your character has no bot kit, so it only stores the role and spec for the sessions that will play it. `tank`, `healer` (alias `heal`), `dps` and `clear` (aliases `none`, `reset`) set the role. A role word drops the talent tab an earlier spec word set, so the role's own tree applies again; `clear` also returns the role to automatic inference, clearing the forced spec tab too and dropping the tank stance (Defensive Stance, or a warrior's shield read below level 10) the ordered tank kit left behind. A class-spec word sets both the role and the talent tab the combat kit and gear scoring are built from, so a retribution paladin moved to `holy` equips intellect upgrades at once without a respec. The words are `arms`, `fury`, `protection`, `holy`, `retribution`, `discipline`, `shadow`, `hybrid`, `restoration`, `balance`, `boomkin`, `cat`, `bear`, `feral`, `bm`, `mm`, `survival`, `assassination`/`assa`, `combat`, `subtlety`, `ele`, `enh`, `frost`, `fire`, `arcane`, `affliction`, `demonology` and `destruction`. A shared word takes the bot's class (`holy` is a healer paladin or priest, `protection` a tank warrior or paladin), and a word the class does not have is refused `no-spec`. `bear` is the tank feral kit; `cat` and `feral` are its damage kit.

The change rebuilds the combat kit at once, so the [`.bot behavior`](bot-panel.md#bot-behavior) switches return to their defaults; [`.bot choice`](bot-panel.md#bot-choice) orders, the focus mark, the formation and crowd-control marks are kept. Item scoring and autogear follow the new role or spec. `tank` needs a class that has a tank kit: a warrior, a bear druid, or a protection paladin; a shaman, priest, mage or rogue is refused `no-tank-kit`. A bot without a running engine keeps the stored role and spec for its first engine tick. A running dungeon run refuses the order, as it does every bot verb.

The role `.bot role` (or `.tb role`) sets is the bot's own role, the one its talents follow. A role a dungeon run, the dungeon finder or a group fill gives for a while changes how the bot fights, never its talents, and its end puts the bot's own role back.

`.bot talents` spends the bot's free talent points along the build of the spec it plays. `reset` (alias `respec`) wipes the points spent in the active combat configuration and re-spends the whole build: in the tree a spec word set, else in the bot's own role's tree (a tank warrior or paladin Protection, a tank druid Feral with the bear build, a healer its healing tree), else in the spec it played, so a companion moved to a new role or spec can be realigned; the old build is kept when a reset could not spend a point. A bot that already spent all its points keeps that build when a preset build changes, so `.bot talents <bot> reset` is how it picks up the new one. The automatic spend on login and level-up (`TortoiseBots.AutoTalentsOnLevel`) is unaffected, and the command works with it off.

Players can use `.tb role` for their own party or commanded bots, and the GameMaster commands do the same from `.tb`: `.tb role` sets the forced role and rebuilds the kit (`none` restores automatic role inference), and `.tb spec` chooses the talent spec the kit is built from (`none` = automatic) and takes precedence over the role's tree. A `none` role order is a full release: it clears the forced role and a spec tab an earlier order pinned, and drops the tank stance the ordered tank kit left (Defensive Stance; a warrior's shield alone counts as tank gear only below level 10), so the bot returns to the spec and talents it had before the order. The two settle each other, so the one written last wins: a protection-tab spec also sets the tank role (a paladin's protection, a warrior's protection), a `dps` or `healer` role order drops a protection tab stored earlier, and a spec order onto another tree (`holy`, `retribution`, `arms`, `fury`) gives the bot that tree's role (healing for holy, damage for the rest), so it stops counting as the party's tank while it plays that kit (a role a dungeon run, the dungeon finder or a group fill holds for a while stays active until that feature ends it, and a spec order or a spec clear on a bot in a dungeon run or held by a group fill or the dungeon finder is refused until it ends). A spec word also re-spends the bot's talents into that tree, as `.bot talents reset` does, when the spec changes or a spent point sits outside it, so a Fury warrior told `protection` is re-spent as a protection build; a bare role word never does. The role decides which spec the bot's gear is scored against; on a class with one tree for that role, the role alone names it (holy paladin, restoration druid or shaman, holy priest from shadow points, retribution or shadow for damage). An explicit `.tb spec` or `.tb talents` change refits the gear mode the bot was last geared in (see [`.tb gear`](#tb-gear)); `.tb talents <bot>` shows and applies the talent build (the spec's preset, built from the level-60 picks of Forever players); see [Configuration](../../server/configuration.md).

## Guild Orders

Guild orders are not a `.bot` chat command on Forever. Use `.tb guildorder create|list|cancel|status|work|meet|search|who|preview|steps|access|rank|reassign ...`, or the addon's Guild tab, which sends `order ...` over the addon channel (no hours given (or `inf`) means no time limit). A player's Buy order needs `AiPlayerbot.GuildOrderPlayerBuy` on; an enchant order is accepted like the other types. The full guide is [Guild Orders](../guild-orders.md).

## Other Character Actions

- Release a dead bot: `.bot release [bot]` acts on the named bot or the current scope (`.tb order <bot> release` still answers `no-entrance` inside an instance without an entrance point), and `.tb cmd revive party` raises bound bots.
- Corpse run: `.bot corpse run [bot]` (or `.bot corpserun [bot]`), `.tb cmd corpserun [bot]`.
- Train at a trainer: `.bot learn [bot]`, or `.tb order <bot> train`.
- Trade: `.bot trade [bot]` or the addon's `trade` verb.

## Not on ForeverCore Yet

Recruiter menus, capital world-buff services, mercenary contracts, `.bot uninvite`, `.bot gear` tier and preset names and role spec ids are not in this build. Their settings stay in `aiplayerbot.conf.dist`, but no gameplay code reads them.
