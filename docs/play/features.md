---
id: play-features
title: What Bots Can Do
category: play
summary: Catalog of what the ForeverCore build does, with its player commands, bot engine, pool, guild orders, auction market, queues, switches and defaults.
tags: [features, capabilities, settings, defaults]
relates_to:
  - play-getting-started
  - play-commands
  - play-known-limitations
  - server-configuration
---

# What Bots Can Do

This page describes the TortoiseBots module as it runs on **ForeverCore**. Features of the Turtle WoW version that are not built here are listed at the end: [Not on ForeverCore yet](#not-on-forevercore-yet).

How to read the tables:

- **On?** — the shipped default. "Always" means there is no switch.
- **Where** — the line in `tortoisebots.conf` (`TortoiseBots.*`, installed in `worldserver.conf.d/tortoisebots.conf`) or `aiplayerbot.conf` (`AiPlayerbot.*`) that changes it. Only the server admin can change it.
- **More** — where it is explained.

Two things must be true before any row below works:

1. The server is built with the bot engine (`TORTOISEBOTS_SLICE1=ON`) and the module is enabled (`TortoiseBots.Enable = 1`, the shipped default). Without the engine there are no bots and `.bot` is unknown; without the switch the module loads but does nothing.
2. The pool ships on and starts itself (`TortoiseBots.Pool.Enable = 1`, `TargetOnline = 20`), so a fresh install has free bots; your own alts are logged in by you with `.bot add`.

New here? Read [Getting Started](getting-started.md) first.

## Your Own Characters

| Feature | On? | Where | More |
| :--- | :---: | :--- | :--- |
| Log one of your own characters in as a bot; it joins your party | Yes | `TortoiseBots.Player.Commands = 1` | [`.bot add`](commands/roster-and-hiring.md#logging-in-and-out) |
| Four of your characters online as bots at once by default (up to 39 configured) | Yes | `TortoiseBots.Player.MaxBots = 4` | [Roster](commands/roster-and-hiring.md) |
| `.bot logout` logs one out | Always | — | [Roster](commands/roster-and-hiring.md) |
| `.bot who` lists the bots you may order; a GM may add `all` | Always | — | [Inspecting](commands/bot-panel.md) |
| `.bot stats [bot]` gives one line about the fleet or one bot | Always | — | [Inspecting](commands/bot-panel.md) |
| `.bot summon <bot>` brings a bot to your side | Yes | `AiPlayerbot.OwnedBotSummonCooldown = 300` (seconds between summons of the same bot) | [Summon](commands/roster-and-hiring.md#summon) |
| Invite a bot from your client and it joins your party | Yes | — | [Summon](commands/roster-and-hiring.md#being-invited-and-summoned-by-the-game) |
| A bot summoned to you when it accepts your invite (owned bots and hires) | No | `AiPlayerbot.OwnedBotSummonWhenGroup = 0` and the five `OwnedBotSummon*` switches | [Summon](commands/roster-and-hiring.md#being-invited-and-summoned-by-the-game) |
| A meeting stone or innkeeper you use moves your bot to you, or you to a bot at one | Yes | `AiPlayerbot.SummonAtInnkeepersEnabled = 1`; `AiPlayerbot.NonGmFreeSummon = 0` for the stoneless instant summon | [Summon](commands/roster-and-hiring.md#being-invited-and-summoned-by-the-game) |
| `.bot revive <bot\|all> [here]` raises a dead bot, or all your dead bots, with full health and mana | Yes | `TortoiseBots.Player.Revive = 1` (and the same per-bot wait) | [Revive](commands/roster-and-hiring.md#revive) |
| `.bot goto <bot>` takes you to one of your own bots | No | `AiPlayerbot.PlayerGotoOwnBot = 0`, `PlayerGotoOwnBotCooldown = 0`, `PlayerGotoOwnBotCostCopper = 0` | [Go to](commands/roster-and-hiring.md#go-to) |
| `.bot follow`, `stay`, `attack`, `flee` give a bot one order | Always | — | [Whisper commands](commands/whispers.md) |
| A quest you share with your party is taken by your own bots; a hired companion turns it down, so the next share reaches it | Always | — | — |
| `.bot maintenance <bot>` refills the kit and repairs | No | `AiPlayerbot.OwnedBotMaintenanceEnabled = 0` | [Maintenance](commands/roster-and-hiring.md#maintenance) |
| `.bot autogear <bot>` dresses an owned bot in fitting gear | No | `AiPlayerbot.OwnedBotAutogearEnabled = 0` | [Autogear](commands/roster-and-hiring.md#gearing) |
| `.autogear` for your own player character | GM only | `AiPlayerbot.PlayerAutogearForAll = 0` | [Autogear](commands/roster-and-hiring.md#autogear) |
| A player whose client never sent an add-on message is told once where to get the add-on | No | `TortoiseBots.Player.AddonHint = 0` | [Addon](commands/addon.md#installation) |
| Module bot whispers in your client's language (`.bot language auto\|en\|status`) | No | `TortoiseBots.Texts.Localize = 0` | `forever/docs/TB-COMMANDS.md` |
| Bot reply lines (quest accepted/removed, equip, loot and use replies, stay, travel waits) from the shipped text table | No | `TortoiseBots.BotTexts.Enable = 0` | `forever/docs/TB-COMMANDS.md` |
| A whispered `help` answers a help topic; a word after it searches the topics the server ships | Always | — (topic rows in `ai_playerbot_help_texts`) | [Whisper commands](commands/whispers.md#help-topics) |
| Chat filters: `@warrior follow`, `@heal stay`, `@60 attack` and the rest reach only the bots they name | Always | — | [Whisper commands](commands/whispers.md#chat-filters-choosing-which-bots-obey-a-line) |
| Bots call out raid mechanics in party/raid chat (bomb, charm, crowd control, boss, wipe) | No | `TortoiseBots.RaidChat.Enable = 0` | [Party settings](../server/settings/party.md#raid-and-party-chat-calls) |
| Bots call out low health, low mana, a crowd of attackers or low ammo in `/say` | No | `TortoiseBots.Chat.Say = 0` | [Social](../world/social.md#battle-calls) |
| Pool bots suggest a dungeon, quest, help or trade stack in `/say` when a player is near | No | `TortoiseBots.Chat.Suggest = 0` | [Social](../world/social.md#idle-suggestions) |
| A bot at its rpg target says a short role-play line in `/say` when a player is near | No | `TortoiseBots.Chat.Rpg = 0` | [Social](../world/social.md#role-play-chatter) |

The bot answers `TortoiseBots: <verb>: ...` on the channel you typed on. A refused order names a short code (`refused too-many: ...`), never an account.

## Hired Companions

| Feature | On? | Where | More |
| :--- | :---: | :--- | :--- |
| Hire a temporary companion at a `<Mercenary Hire>` recruiter | Yes | `AiPlayerbot.HireEnabled = 1` | [Hiring](commands/roster-and-hiring.md#hiring-a-companion) |
| `.bot hire <class> ...` anywhere, not only at a recruiter | No | `AiPlayerbot.HireAnywhere = 0` | [Hiring](commands/roster-and-hiring.md#hiring-a-companion) |
| Up to four live companions | Yes | `AiPlayerbot.HireMaxBotsPerPlayer = 4` | [Hiring settings](../server/settings/hiring.md) |
| A fee scaled by level and party size, waived for staff | Yes | `AiPlayerbot.HireBaseCostCopper`, `HireFreeMinSecurity` | [Hiring settings](../server/settings/hiring.md) |
| Companions stay out of battlegrounds | Yes | `AiPlayerbot.HireAllowPvP = 0` | [Hiring settings](../server/settings/hiring.md) |
| Dismissing a companion deletes its character | Always | — | [Roster](commands/roster-and-hiring.md#hiring-a-companion) |
| Companions of one class and spec get different but equally strong gear; `.bot regear` re-rolls it | No | `AiPlayerbot.VariedCompanionGear = 0` | [Gearing](commands/roster-and-hiring.md#gearing) |
| A companion arrives with its class reagents, one potion stack, food, drink, bandages and (rogues and warriors) a thrown weapon; the kit is topped up hourly | Yes | — | [Hiring settings](../server/settings/hiring.md) |
| Gear-tier contracts; `HireGearAllQuestsAvailable` offers every tier contract at once | Yes | `AiPlayerbot.HireGearTiersEnabled = 1`, `AiPlayerbot.HireGearAllQuestsAvailable = 0` | [Hiring settings](../server/settings/hiring.md) |

## Party Controls

| Feature | On? | Where | More |
| :--- | :---: | :--- | :--- |
| `attack`, `stop`, `follow`, `stay`, `flee`, `guard`, `come`, `hold` orders | Always | — | [Party actions](commands/party-actions.md) |
| `pull`, `pullback`, `end pull` with seconds or `ranged`/`body` | Always | — | [Addon actions](commands/party-actions.md#addon-action-buttons) |
| `interrupt` picks a party member who can interrupt | Always | — | [Addon actions](commands/party-actions.md#addon-action-buttons) |
| `focus skull` marks your target and sends the party at it | Always | — | [Addon actions](commands/party-actions.md#addon-action-buttons) |
| `cc clear` clears a crowd-control mark | Always | — | [Crowd control](commands/party-actions.md#crowd-control) |
| Assigning a party CC mark (`cc <mark>`) | No | — | [Known limitations](known-limitations.md) |
| Behaviour toggles: `loot`, `aoe`, `autocc`, `savemana`, `boost`, `threat`, `potions`, `mimic`, `spread`, `hold`, `noblink`, `offheal`, `offdps` | Always | — | [`.bot behavior`](commands/bot-panel.md) |
| A shaman's totem set, a paladin's blessing, an aura/aspect/poison/sting/pet choice | Always | — | [`.bot choice`](commands/bot-panel.md) |
| `rest`, `drink`, `eat`, `repair`, `sell`, `learn`, `release` orders | Always | — | [Whisper commands](commands/whispers.md) |
| Bots follow you onto a boat, zeppelin, tram or city lift, ride with you, and step off with you once you land | Always | — | [Movement](../developers/bot-mechanics.md#3-movement) |

These are the party orders both the `.tb order` command and the addon's `action` verb accept. Chat users get the four movement/combat orders (`.bot follow`, `stay`, `attack`, `flee`), and a player may also use `.tb order` for the bots of their own party or the bots they master or command; GameMaster-only `.tb` words answer a clear GM-only line.

## Combat & Classes

| Feature | On? | Where | More |
| :--- | :---: | :--- | :--- |
| Class rotations for all nine classes, role and spec from talents | Always | — | [Class overview](../classes/overview.md) |
| Party bots help each other against the same attackers | Yes | `AiPlayerbot.ShareTargets = 1` | [Shared behaviour](../classes/overview.md#shared-bot-behaviors) |
| Tank opens a pull with a ranged weapon | Yes | `AiPlayerbot.RangedPull = 1` | [Addon actions](commands/party-actions.md#addon-action-buttons) |
| Bots step out of harmful ground effects | Yes | `AiPlayerbot.HazardEvasionDistance = 12` | [Raid reactions](dungeons-and-raids.md#hazards) |
| Hunter: Aspect of the Viper when low on mana | Yes | `AiPlayerbot.HunterViperOnLowMana` | [Hunter](../classes/hunter.md) (spell must be GM-granted) |
| Paladin: keeps Judgements up | Yes | `AiPlayerbot.PaladinJudgementUpkeep` | [Paladin](../classes/paladin.md) |
| Rogue: Feint and Vanish to drop threat in dungeons | Yes | `AiPlayerbot.RogueDungeonThreatDrops` | [Rogue](../classes/rogue.md) |
| Warlock: demon picked by spec | Yes | `AiPlayerbot.WarlockPetBySpec` | [Warlock](../classes/warlock.md) |
| Named combat items: a rogue's Thistle Tea, an engineer's Sapper Charge, a tank's Stoneshield Potion, and a Free Action Potion | Always (the field kit stocks small counts) | — | [Field kits](../world/living-world.md#field-kits--equipment-upkeep) |

## Dungeons & Raids

| Feature | On? | Where | More |
| :--- | :---: | :--- | :--- |
| Bots fight, interrupt, crowd-control and loot in an instance | Always | — | [Dungeons & raids](dungeons-and-raids.md) |
| Party bots roll on group loot | Always | — | [Loot rules](dungeons-and-raids.md#loot) |
| A commanded bot's body in a dungeon releases and returns after the backstop | Yes | `TortoiseBots.Slice.DeadBackstopSeconds = 180` | [Wipes](dungeons-and-raids.md#dead-bots) |
| A bot far behind holds before a skipped pack | No | `AiPlayerbot.DungeonFollowHoldBeforePacks = 0` | [Following](dungeons-and-raids.md#following) |
| Run leader walks a stored dungeon plan (a server-admin command) | Yes | `AiPlayerbot.DungeonSelfClear = 1` | [Run leader](dungeon-run-leader.md) |
| Raid consumables: raid bots keep up their role's flask or elixirs, a food buff and a weapon stone or oil from their bags, or as a free cast; a levelling bot eats Well Fed food in the open world too | No | `TortoiseBots.RaidConsumables = 0` | [Configuration](../server/configuration.md) |
| Boss-specific raid tactics (Molten Core to Naxxramas) | No | — | [Not on ForeverCore yet](#not-on-forevercore-yet) |
| Bots join the multi-user objects you use (the Uldaman altars, the UBRS Blackrock Altar, a summoning ritual) | No | `TortoiseBots.RitualFill.Enable = 0` | [Whispers](commands/whispers.md#multi-user-objects-and-summons) |
| A warlock bot summons a group member (`ritual <name>`) or stones one (`soulstone [name]`); `use <object>` sends one bot | No | `TortoiseBots.ObjectUse.Commands = 0` | [Whispers](commands/whispers.md#multi-user-objects-and-summons) |
| Resistance gear swapped before a raid boss's school | No | `TortoiseBots.RaidResistGear.Enable = 0` | [Resist gear](resist-gear.md) |
| Turtle custom raids (Emerald Sanctum, Karazhan) | No | — | [Not on ForeverCore yet](#not-on-forevercore-yet) |

## The Living World

| Feature | On? | Where | More |
| :--- | :---: | :--- | :--- |
| A pool of bots that log in and out on a schedule | Yes | `TortoiseBots.Pool.Enable = 1`, `TargetOnline = 20` (the automatic start); turn it off with `Pool.Enable = 0` | [Bot pool](../server/bot-pool.md) |
| New pool characters follow the live game's class, race, gender and spec shares | Yes | `TortoiseBots.Pool.CensusComposition = 1`, `TortoiseBots.Pool.CensusSpec = 1` | [Bot pool](../server/bot-pool.md#what-a-new-character-looks-like) |
| A level 60 pool bot rolls a level 1 successor of a class its line lacks | Yes | `AiPlayerbot.RandomBotLineage = 1` (+ `LineageLowBandReserve`, `LineagePerHour`, `LineagePoolCeiling`) | [Population settings](../server/settings/world-population.md) |
| Free bots quest, grind, loot, vendor, repair and train | Always | — | [Living world](../world/living-world.md) |
| Free bots run capital errands (mail, bank, trainer, auctioneer) and duel at the gates | Yes | `TortoiseBots.World.CapitalErrands = 1` | [Living world](../world/living-world.md) |
| Free bots fish at a nearby hole | Yes | `TortoiseBots.World.Fishing = 1` | [Professions](../world/living-world.md) |
| Free bots disenchant junk and enchant their own gear; at level 60 the enchant follows the common Forever choice for their spec and slot | Yes | `TortoiseBots.World.Disenchant = 1`, `TortoiseBots.World.EnchantGear = 1` | [Professions](../world/living-world.md) |
| Free bots and commanded bots gather the herbs and ore they pass | Yes | `TortoiseBots.World.Professions = 1` | [Professions](../world/living-world.md) |
| Free bots of level 10 or more with Mining or Herbalism that can still skill up travel to a herb or ore node up to 2500 yards away | Yes | `TortoiseBots.World.GatherTrips = 1` (needs `TortoiseBots.World.Professions = 1` and a restart) | [Professions](../world/living-world.md) |
| Free rogue bots pick pockets and open lockboxes | Yes | `TortoiseBots.World.Pickpocket = 1`, `TortoiseBots.World.Lockboxes = 1` | [Rogue](../classes/rogue.md) |
| A rogue bot picks the locked box you park in an open trade window's Do Not Trade slot | Yes | `TortoiseBots.World.Lockboxes = 1` | [Trading with a bot you own](../world/social.md#trading-with-pool-bots) |
| Free bots mail lockboxes to a guild rogue and get the contents back | Yes | `TortoiseBots.World.LockboxMail = 1` | [Social](../world/social.md) |
| Nearby free bots form a party for a shared group quest | Yes | `TortoiseBots.World.GroupQuests = 1` | [Social](../world/social.md) |
| A free bot invites a nearby real player into its party | No | `AiPlayerbot.RandomBotInvitePlayer = 0` | [Social](../world/social.md#grouping--party-invites) |
| A free guild bot invites a guildmate into its party and an unguilded player into its guild | Yes | `AiPlayerbot.RandomBotGuildNearby = 1` | [Social](../world/social.md#grouping--party-invites) |
| A free bot leaves a party whose leader is AFK or far away (hires, commanded bots and dungeon-run bots stay) | Always | — | [Social](../world/social.md#grouping--party-invites) |
| A player leaving the party takes his own bots with him | Always | — | [Social](../world/social.md#grouping--party-invites) |
| A free bot in a guild buys and wears the guild tabard, and leaves a guild past `AiPlayerbot.GuildMaxBotLimit` | Yes | — (`GuildMaxBotLimit = 1000`) | [Social](../world/social.md#guilds) |
| Pool bots leave a real player's camps, quest mobs and grind spots to him while he is actually working them, and cap themselves at one quest spot | No | `TortoiseBots.World.PoolShareMobs = 0` | [Settings](../server/settings/world-population.md) |
| A pool bot on the player's quest mob offers him a group | No | `TortoiseBots.World.QuestGroupOffer = 0` (`.bot offers off` silences them) | [Social](../world/social.md#grouping--party-invites) |
| Free bots take part in guilds (accept an invite, sign a charter handed to them, answer guild whispers) | Yes | `TortoiseBots.World.Guilds = 1` | [Social](../world/social.md) |
| Your own alt bot joins your guild and signs your charter when you invite it | No | `TortoiseBots.World.AltGuildAccept = 0` | [Social](../world/social.md) |
| A player asks a bot-run guild for an invite by whisper | No | `TortoiseBots.World.GuildAcceptPlayers = 0` (needs `TortoiseBots.World.Guilds = 1`) | [Social](../world/social.md) |
| Free bots found their own guilds | No | `TortoiseBots.World.GuildForming = 0` | [Social](../world/social.md) |
| Free bots who are in a guild mail surplus gold and materials to guildmates | Yes | `TortoiseBots.World.GuildMail = 1` | [Social](../world/social.md) |
| Free bots seek world PvP | Yes | `AiPlayerbot.WorldPvpSeek = 2`, `AiPlayerbot.WorldPvpSeekBotPercent = 25` | [PvP](../world/queues.md) |
| Free bots chase rare spawns | Yes | `AiPlayerbot.HuntRares = 1` | [Living world](../world/living-world.md) |
| Free bots pick a destination and travel there by foot, flight path from any flight master they reach (every path of their faction is known), boat, zeppelin, tram or lift, a known class teleport, a hearthstone trip home or a spellcaster portal | Always | — (`AiPlayerbot.GenerateTravelNodes = 1` builds and saves the graph; `TortoiseBots.World.AllFlightPaths = 1` knows the paths) | [Travel](../world/living-world.md) |
| Travel for quests, grind spots, towns, vendors, repairs, auction houses, mailboxes, bosses and leaving an outgrown zone | Yes | `TortoiseBots.World.Auction = 1` gates auction-house trips | [Living world](../world/living-world.md) |
| Free bots travel to the class, mount, trade or pet trainer that teaches them a rank they can learn and pay for | Yes | — | [Living world](../world/living-world.md) |
| Free bots travel to a guild meeting announced in the guild message of the day | Yes | — | [Living world](../world/living-world.md) |
| Free bots travel to their own race's mount vendor when they want a mount | Yes | — (arises with `AiPlayerbot.LevelUpMounts = 0`) | [Living world](../world/living-world.md) |
| Autonomous alt-bots (your alt keeps playing after it leaves your group) | No | `AiPlayerbot.AltBots = 0`; `TortoiseBots.AltBots.LevelZone = 1` starts it in a zone that fits its level | [Settings](../server/settings/party.md#alt-bots) |
| Camp spots and Traveler's Tents | No | — | [Not on ForeverCore yet](#not-on-forevercore-yet) |

## Levelling, Spells and Gear

| Feature | On? | Where | More |
| :--- | :---: | :--- | :--- |
| Bots learn their class trainer spells for free on login and level-up | Yes | `TortoiseBots.AutoLearnOnLevel = 1` | [Class spells](../world/living-world.md#class-spells) |
| Bots spend free talent points on a premade build (the level-60 picks of Forever players for their spec) | Yes | `TortoiseBots.AutoTalentsOnLevel = 1` | [Talents](getting-started.md#levelling-spells-and-gear) |
| A fresh pool bot rolls a start level (5-60) on its first login and gets one spawn kit at level 5 or above | Yes | `AiPlayerbot.RandomBotStartLevelMin` / `.Max`, `TortoiseBots.Pool.GearOnCreate = 1` | [Bot pool](../server/bot-pool.md#spawning-a-bot-start-level-and-gear) |
| Generated gear (spawn kit, level-up top-up, `.bot autogear`) comes only from ordinary sources: no raid, PvP, reputation or unobtainable items | Yes | `AiPlayerbot.RandomGearMaxSourceTier = 0`, `AiPlayerbot.RandomGearAllowReputation = 0`, `AiPlayerbot.RandomGearAllowPvP = 0` | [Gear](../world/living-world.md#gear-evaluation--upgrades) |
| Pool bots learn two professions, First Aid and Cooking at level 5 | Yes | `TortoiseBots.AutoProfessions = 1` | [Professions](../world/living-world.md) |
| Pool and free bots get the gathering and crafting tools they need | Yes | `TortoiseBots.AutoTools = 1` | [Professions](../world/living-world.md) |
| Hunter bots get a starter pet and its control spells | Yes | `TortoiseBots.AutoHunterPet = 1` | [Hunter](../classes/hunter.md) |
| Pool bots, free bots, hired companions and owned companion bots with a real-player master get level-fitting food and water, and dungeon-run party members when the run rests them | Yes | `TortoiseBots.AutoFood = 1` | [Living world](../world/living-world.md) |
| Bots learn the class-quest spells a player would earn (the class-line autotrain already teaches all but the family-0 rows such as the paladin's *Sense Undead*) | No | `TortoiseBots.ClassQuestSpells = 0` | [Class spells](../world/living-world.md#class-spells) |
| Bots equip better gear they loot | Yes | `AiPlayerbot.AutoEquipUpgradeLoot = 1` | [Gear](../world/living-world.md#gear-evaluation--upgrades) |
| Pool bots fill empty or badly outdated gear slots at level-up | No | `AiPlayerbot.PoolGearTopUpOnLevel = 0` | [Gear](../world/living-world.md#gear-evaluation--upgrades) |
| Pool bots are given riding and a mount from their own race at 40 (an epic at 60); with the switch off they buy both from the capital vendors | Yes | `AiPlayerbot.LevelUpMounts = 1` | [Mounts](../world/living-world.md#mount-rules) |
| Shop and other-race mounts | No | `AiPlayerbot.RandomBotShopMounts = 0` | [Mounts](../world/living-world.md#mount-rules) |

## Guild Orders

| Feature | On? | Where | More |
| :--- | :---: | :--- | :--- |
| Send a bot in your guild to farm, buy or craft an item for the guild bank | Yes | `.tb guildorder create <bot> <item> <amount> [farm\|craft\|buy]` | [Guild orders](guild-orders.md) |
| A dedicated crafting order with a status board | Yes | `.tb craftorder create <bot> <item> <amount>` | [Guild orders](guild-orders.md) |
| Mail an item to a guild enchanter with the subject `disenchant` and get the materials back | Yes | `TortoiseBots.World.GuildMail = 1` | [Guild orders](guild-orders.md) |
| Give the guild's bots one shared rank so they can open a bank tab | Yes | `TortoiseBots.World.GuildOrderBotRank = 1` | [Guild orders](guild-orders.md) |
| Invite a wandering pool bot into your guild to make it a guild bot: you and your guild's officers command, invite, trade and equip it, it keeps its gear and the pool logs it in first and never resets it | Always | — | [Guild bots](commands/roster-and-hiring.md#guild-bots) |

## Economy (Auction House)

| Feature | On? | Where | More |
| :--- | :---: | :--- | :--- |
| Bots sell junk and repair at vendors | Always | — | [Economy](../world/economy.md) |
| Free bots post their own loot at a nearby auctioneer | Yes | `TortoiseBots.World.Auction = 1` (default; also needs `AiPlayerbot.AhMarketEnabled = 1`) | [Auction house](../world/economy.md#living-auction-house) |
| Free bots buy upgrades on the auction house | Yes | `TortoiseBots.World.Auction = 1` (default; also needs `AiPlayerbot.AhMarketBuyer = 1`) | [Auction house](../world/economy.md#living-auction-house) |
| A bot already heading to or standing near an auctioneer is lifted onto it and posts | Yes | `TortoiseBots.World.Auction = 1` (default) | [Auction house](../world/economy.md#living-auction-house) |
| A standalone offline auction-house seller that stocks the houses on its own | Yes | `AiPlayerbot.AhBot.Enabled = 1` (default; 300 listings per house) | [Economy settings](../server/settings/economy.md#aiplayerbotahbotenabled) |
| The seller also buys players' listings out at a fair price | No | `AiPlayerbot.AhBot.Buyer.Enabled = 0` | [Economy settings](../server/settings/economy.md#aiplayerbotahbotbuyerenabled) |

## Dungeon Fill & Battlegrounds

| Feature | On? | Where | More |
| :--- | :---: | :--- | :--- |
| Group Finder listings are filled with free bots, and searches show bot-led groups | Yes | `AiPlayerbot.RandomBotLftEnabled = 1` | [Group Finder](../world/queues.md) |
| `.bot lfg join <dungeon id> <tank\|healer\|dps>` runs the same fill manually | Yes | `AiPlayerbot.RandomBotLftEnabled = 1` | [Group Finder](../world/queues.md) |
| Bot crews advertise in LookingForGroup and take you into their open role | No | `AiPlayerbot.BotLfgGroups = 1` (with `AiPlayerbot.DungeonSelfClear = 1`) | [Bot crews](../world/queues.md#bot-formed-lfg-crews) |
| Bots keep the role they have; no borrowing a role | Yes | `AiPlayerbot.RandomBotLftAllowRoleBorrow = 0` | [Group Finder](../world/queues.md) |
| Battleground fill for human WSG, AB and (opt-in) AV queues | Yes | `TortoiseBots.Bg.Enable = 1`; turn it off with `0` | [Battlegrounds](../world/queues.md) |
| Bot-only battleground matches | No | `TortoiseBots.Bg.Autonomous = 0` | [Battlegrounds](../world/queues.md) |
| Alterac Valley fill | No | `TortoiseBots.Bg.Maps = "wsg,ab"` (add `av`) | [Battlegrounds](../world/queues.md) |
| Warsong Gulch objectives: carriers run the flag home, defenders return a dropped flag, midfield escorts its carrier | Yes | `TortoiseBots.Bg.Enable = 1` (on with the round) | [Battlegrounds](../world/queues.md) |
| Arathi Basin objectives: bots assault their side's nodes in order, defend assaulted ones and use the banners | Yes | `TortoiseBots.Bg.Enable = 1` (on with the round) | [Battlegrounds](../world/queues.md) |
| Alterac Valley tactics: bots take and hold towers and graveyards, then the general | Yes (with `av`) | `TortoiseBots.Bg.Av.Tactics = 1` | [Queue settings](../server/settings/queues.md#tortoisebotsbgavtactics) |
| Random battleground queue fill | No | `TortoiseBots.Bg.Maps = "wsg,ab"` (add `random`, and every map of the core's list) | [Battlegrounds](../world/queues.md) |
| Arenas | No | `TortoiseBots.Bg.Maps` | [Battlegrounds](../world/queues.md) |

## Server & Monitoring

| Feature | On? | Where | More |
| :--- | :---: | :--- | :--- |
| Web dashboard feed (roster, map, activity, issues) | Yes | `TortoiseBots.Dashboard.Enable = 1` | [Dashboard](../server/dashboard.md) |
| Run trace of a party, started by a server admin | No | `AiPlayerbot.RunTrace.Enabled = 0` | [Run trace](../server/run-trace.md) |
| Decision capture of a run leader | No | `AiPlayerbot.DecisionCapture.Enabled = 0` | [Decision capture](../server/decision-capture.md) |
| Module log lines in their own category | Yes | `Logger.tortoisebots = 3,Console Server` | [Logging](../server/settings/logging.md) |
| GameMaster `.tb` commands for the pool, queues and diagnostics | Always | — | [Admin commands](../server/admin-commands.md) |

## Not on ForeverCore yet

These are part of the Turtle WoW build that this page used to describe, or of old TortoiseBots releases. None of them is built into the Forever module; none has a setting here.

- **Raid hiring.** `.bot hire raid` and whole-composition hires are not built; ordinary companion hiring, the gear-tier contracts and the capital recruiters' world buffs are.
- **Boss and raid tactics.** No per-boss interrupt, positioning or add rules, and the boss-tactic tables are not loaded. The universal reactions (bomb runout, dragon flank, raid spread, Four Horsemen rotation, hazard step-out) work behind `AiPlayerbot.RaidReactions`, which is off by default.
- **Turtle custom raids and dungeons.**
- **Camp spots.**
- **Adopting old bot accounts.** The Forever pool creates and resets its own characters; it does not take over accounts or characters it did not make. Level 60s do roll level-1 lineage alts (see [Population settings](../server/settings/world-population.md)).
- **Battleground leader following.** WSG, AB and (opt-in) AV bots now play their flags, nodes, towers and graveyards, but a bot does not follow a player-designated battleground leader.
- **Channel posts and model-driven chat.** Bots do not post suggestions in trade, general or city channels and do not hold language-model conversations: the broadcast suggestion engine, its text tables and the language-model bridge are not built. Local `/say` versions of the suggestion and role-play rows are opt-in (`TortoiseBots.Chat.Suggest`, `TortoiseBots.Chat.Rpg`), as are their short battle calls (`TortoiseBots.Chat.Say`).

For the full technical reason and the exact list of `not ported yet` features, see [Known limitations](known-limitations.md).
