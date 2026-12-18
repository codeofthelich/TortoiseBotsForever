---
id: play-getting-started
title: Getting Started with TortoiseBots
category: play
summary: How to set up your client, log your own characters in as bots, order them around, and meet the free bots that live on a ForeverCore server.
tags: [getting-started, quickstart, roster, party, alts, addon]
relates_to:
  - play-commands-roster-and-hiring
  - play-commands-party-actions
  - play-commands-addon
  - play-dungeons-and-raids
  - server-settings-party
---

# Getting Started with TortoiseBots

TortoiseBots fills a **ForeverCore** realm with bots and lets you take some of them along: your own characters, or bots that live in the world and may join your party. This page gets your first party going.

## What you need

- A character to play, and one to four more characters on your own account that you want as bots.
- A server that runs TortoiseBots **with the bot engine** and the module switched on (`TortoiseBots.Enable = 1`, on by default).
- The [TortoiseBotsForeverManager](commands/addon.md) addon (`/tbfm`, also `/tb`, `/tbot` and `/tortoise`) in your client's `Interface/AddOns/` folder. Optional, but easier than typing commands. A server that enables the add-on hint sends one system line with the download link about 45 seconds after you log in without it; you are told once per character.

The `.bot` command is for players only while `TortoiseBots.Player.Commands = 1` (the default). A server admin can turn it off; then only GameMasters may use `.bot`.

## The kinds of bots

| Kind | What it is | How you get one | When you are done with it |
| :--- | :--- | :--- | :--- |
| **Free bot** (pool bot) | A bot that lives in the world: quests, grinds, loots, sells, trains. Pool bots are free bots that the server's pool logs in and out on a schedule. | You don't. One may join your group for a shared quest or fill your dungeon-fill request. | It carries on with its own life. |
| **Own alt** | A character on your own account, played by the server. | `.bot add <Name>` or the addon's roster. | `.bot logout <Name>` logs it out. |
| **Hired companion** | A temporary character on a hire account, levelled and geared to your request. | `.bot hire <class> ...` at a recruiter, or anywhere with `AiPlayerbot.HireAnywhere = 1`. | `.bot logout <Name>` ends the hire and deletes it; no fee is returned. |

A pool bot you invite into your guild becomes a **guild bot**: you and your guild's officers control it like your own. See [Guild bots](commands/roster-and-hiring.md#guild-bots).

## Your first party

| Step | With the addon | With chat commands |
| :--- | :--- | :--- |
| 1. Log in your alt | `/tbfm` → roster → **Login** (the addon sends the same `.bot add`) | `.bot add <Name>` |
| 2. See it | roster list | `.bot who` |
| 3. Bring it to you | **Summon** | `.bot summon <Name>` |
| 4. Give an order | party action buttons | `.bot follow <Name>`, `.bot stay <Name>`, `.bot attack <Name>`, `.bot flee <Name>` |
| 5. Log it out later | **Logout** | `.bot logout <Name>` |

- The bot joins your party when it logs in.
- Up to four of your own characters can be online as bots at once by default (`TortoiseBots.Player.MaxBots`; a server may raise it to 39). An account can hold only one session, so a character already logged in by a person cannot become a bot.
- Want to play the alt yourself? Log into it from the character screen; the bot session ends by itself.
- `.bot stats` shows the fleet in one line; `.bot stats <Name>` shows one bot's level, class, health, mana, money, zone and whether it follows, stays or is free.
- A summoned bot arrives beside you (on the ground the core finds in your sight) only when the summons allow it: by default the bot must be alive and neither of you in combat, on a taxi or being teleported, and neither of you in a battleground; the same bot has a short wait between summons (`AiPlayerbot.OwnedBotSummonCooldown`, 300 seconds by default). The five `AiPlayerbot.OwnedBotSummon*` switches (combat, dead master, dead bot, revive, repair) open the refusals; all are off by default.
- Invite a bot in your party from the game client: it accepts and follows you. With `AiPlayerbot.OwnedBotSummonWhenGroup = 1` it is summoned to you on the accept when it stands farther than sight range on your map. A warlock's Ritual of Summoning, or a meeting stone or innkeeper used with a bot of yours selected, also brings the bot to you (or you to a bot standing at a stone); see [Summon](commands/roster-and-hiring.md#being-invited-and-summoned-by-the-game).
- A dead bot is raised where it fell with `.bot revive <Name>` (or `.bot revive all`); with the word `here` it is raised and brought to you. You must be alive and out of combat, both of you, and the same short wait applies.
- To travel the other way, `.bot goto <Name>` takes you to one of your own bots when the server enables `AiPlayerbot.PlayerGotoOwnBot` (off by default), with its own wait and fee and the same instance rules. See [Go to](commands/roster-and-hiring.md#go-to).

`.bot help` prints the commands your server allows. The player `.bot` verbs are: `add`, `logout`, `who`, `stats`, `summon`, `revive`, `goto`, `follow`, `stay`, `attack`, `flee`, `maintenance`, `autogear`, `totem`, `behavior`, `blessing`, `choice`, `service`, `lfg`, `version`, `features`.

## Ordering bots in the field

The addon's `action` command sends the same party orders `.tb order` gives (players may use `.tb order` for their own party or bots they master/command; GameMaster-only `.tb` words answer a clear line). These intents work on ForeverCore:

| What you want | Intent | What the bot does |
| :--- | :--- | :--- |
| Attack your target | `attack` | Attacks the unit you have selected. |
| Pull a pack | `pull` (optionally seconds, `ranged` or `body`) | The tank pulls and brings the pack to the group. |
| Pull around a corner | `pullback` | The tank pulls from range and runs back to your spot. |
| Stop a pull | `end pull` | Gives up the pull and returns. |
| Stop moving | `stay` | Holds position. |
| Follow again | `follow` | Follows you in formation. |
| Come here | `come`, `hold`, `comestay` | Walks to your spot. |
| Flee | `flee` | Runs from the fight. |
| Guard | `guard` | Guards the spot. |
| Interrupt | `interrupt` | Picks a party member who can interrupt and sends it. |
| Focus a target | `focus skull` | Marks the target Skull and sends the party at it. |
| Clear a CC mark | `cc clear` | Clears the bot's crowd-control mark. |
| Train / rest / repair / sell | `learn`, `rest`, `drink`, `eat`, `repair`, `sell` | Runs the errand at a nearby NPC. |
| Release | `release` | Releases the bot's spirit. |

Other actions of the Turtle build — `cc <mark>`, `aoe`, `auto cc`, `sap`, `loot`, `corpse run`, `trade`, `use`, `ready`, `raid ...` — answer `unsupported` on ForeverCore. The technical reason is in [Known limitations](known-limitations.md).

## Free bots and the pool

A fresh install is populated: the module (`TortoiseBots.Enable = 1`), the pool (`TortoiseBots.Pool.Enable = 1`, `TargetOnline = 20`), the dungeon-finder fill (`AiPlayerbot.RandomBotLftEnabled = 1`) and the battleground fill (`TortoiseBots.Bg.Enable = 1`) ship on, so pool bots are created and logged in on the first start. To tune or quiet it:

1. `.tb pool create <n>` makes pool characters ahead of time (the pool also fills itself to `TargetOnline` at startup, up to `TortoiseBots.Pool.MaxCharacters`, 50 by default).
2. `.tb pool start` keeps `TortoiseBots.Pool.TargetOnline` bots online (20 by default; `.tb pool population low|high` uses the 10/50 presets).
3. Turn any service off: `TortoiseBots.Pool.Enable = 0` stops the pool, `TortoiseBots.Bg.Enable = 0` stops the battleground fill, and `TortoiseBots.Enable = 0` stops the module.

Free bots quest, grind, loot, vendor, repair, train, run capital errands, fish, disenchant and may take a guild invite. The full list is in [What bots can do](features.md) and [Bot pool](../server/bot-pool.md).

## Guilds

A free bot may accept `/ginvite` from your guild when it has no guild (`TortoiseBots.World.Guilds = 1`, on by default). A pool bot in your party, or your hire, accepts `/ginvite` only from you (a hire only into your own guild), when you are in that guild, on its side and the guild is below 1000 members. Anyone else's invite, a party member's included, is declined at once. It keeps living its own life. A server admin gives it [guild orders](guild-orders.md) with `.tb` (a guild leader who has no GM rights cannot): farm, buy or craft an item for the guild bank, or mail it an item to disenchant.

A server that turns on `TortoiseBots.World.GuildAcceptPlayers` (off by default) gets the other direction too: whisper a bot of a bot-run guild (its leader is a pool bot) `ginv`, `invite me`, `can i join` or another of the phrases on the [Whisper Commands](commands/whispers.md#guild-invite-requests) page, and it sends the normal guild invite (with `TortoiseBots.World.Guilds` on).

A guild invite does **not** make the bot your companion: you cannot order it with `.bot` commands unless it is one of your own characters or the server has bound it to you as a commander.

## Levelling, spells and gear

| | Own alt | Free bot / pool bot |
| :--- | :--- | :--- |
| **Class spells** | Learned free on login and every level-up (`TortoiseBots.AutoLearnOnLevel`) | Learned free on login and every level-up |
| **Talents** | Spent automatically on a premade build (`TortoiseBots.AutoTalentsOnLevel`) | Spent automatically on a premade build; the builds are the level-60 picks of Forever players for each spec |
| **Professions** | Not granted automatically | Two professions, First Aid and Cooking at level 5 (`TortoiseBots.AutoProfessions`) |
| **Tools and food** | Not granted automatically | Gathering/crafting tools and level-fitting food and water (`TortoiseBots.AutoTools`, `TortoiseBots.AutoFood`) |
| **Gear** | What you give it; it also equips upgrades it loots | Loot, quest rewards, one spawn kit at the rolled start level (level 5+) and generated upgrades (`AiPlayerbot.AutoEquipUpgradeLoot`) |
| **Mounts** | Yours to buy | Given riding 75 and a slow mount at 40, riding 150 and an epic at 60 (`AiPlayerbot.LevelUpMounts`); with the switch off it buys both from its race's capital vendors |
| **Loot rolls** | Rolls with the group | Rolls with the group |

A free bot's first login rolls its start level between 5 and 60 (`AiPlayerbot.RandomBotStartLevelMin` / `.Max`), so a new free bot does not always begin at level 1; from there it levels by playing.

The bot engine does not use Turtle-only custom spells, races or content.

## Building a balanced 5-man party

One tank, one healer, one melee damage dealer and two ranged damage dealers:

| Role | Good picks | What they bring |
| :--- | :--- | :--- |
| **Tank** | Protection Warrior, Bear Druid, Protection Paladin | Holds threat and interrupts (a protection paladin has no taunt on ForeverCore) |
| **Healer** | Holy Priest, Restoration Shaman, Holy Paladin, Restoration Druid | Healing and dispels |
| **Melee DPS** | Combat or Assassination Rogue, Fury Warrior, Cat Druid | Burst, interrupts |
| **Ranged DPS** (2) | Frost or Fire Mage, Marksmanship Hunter, Affliction Warlock | Polymorph, Freezing Trap, Banish, conjured food and water |

## Where next

- [Dungeon & Raid Tactics](dungeons-and-raids.md): pulling, crowd control, wipes, loot.
- [What Bots Can Do](features.md): every feature and whether it is on.
- [Party Action Commands](commands/party-actions.md) and [Whisper Commands](commands/whispers.md): every order.
- [Known Limitations](known-limitations.md): what does not work yet.
