---
id: play-known-limitations
title: Known Limitations & Quirks
category: play
summary: What the ForeverCore build does not do yet, which Turtle WoW features are absent, and the behaviour you should expect from the switches and timers.
tags: [limitations, non-goals, quirks, engine, port]
relates_to:
  - play-getting-started
  - play-dungeons-and-raids
  - server-bot-pool
---

# Known Limitations & Quirks

TortoiseBots on **ForeverCore** is a port of the Turtle WoW module. The bot engine is large and most of it runs, but some services of the old build are not connected to ForeverCore yet. This page lists what is missing, what is deliberately different, and the timers you will notice.

## The two switches first

- **A fresh install is populated.** `TortoiseBots.Enable`, `TortoiseBots.Pool.Enable` (`TargetOnline = 20`) and `TortoiseBots.Bg.Enable` ship on, and the dungeon-finder fill (`AiPlayerbot.RandomBotLftEnabled`) ships on, so bots appear without configuration. An admin who wants a quiet server turns any service off; `TortoiseBots.Enable = 0` loads the module but makes its commands refuse and nothing tick.
- **The bot engine is a build option.** With `TORTOISEBOTS_SLICE1=OFF` the module has the session, the pool and the `.tb` commands, but no bot brain: `.bot` is unknown to the core and every engine command answers that the engine is not built in.
- **Players can lose `.bot`.** `TortoiseBots.Player.Commands = 0` leaves `.bot` to GameMasters only.

## Features that are not on ForeverCore yet

| Missing | What to do instead |
| :--- | :--- |
| Hired companions, recruiters, contracts and recruiter world buffs | Use your own characters (`.bot add`) or the free bots the pool logs in. |
| Claiming a pool bot into your guild as your own companion | A free bot can accept a guild invite, but it keeps its own life and is not yours to order with `.bot`. |
| Boss and raid tactics (per-boss interrupts, positioning, add rules, Fankriss/Patchwerk roles) | Fight the encounter with your own calls; the boss-tactic tables are not loaded. Universal reactions (bomb runout, dragon flank, spread, Four Horsemen rotation, hazard step-out) exist behind `AiPlayerbot.RaidReactions`, off by default. `.bot raid tankface` and `.bot raid douse` work as player orders (see [Party Actions](commands/party-actions.md#raid-tactics)). |
| Turtle custom raids, dungeons, spells and races | None of that content exists on the Forever client. |
| An unattended boss trip | Solo free bots never pick a boss destination: it needs a party that can fight a boss. Bots do travel for grind spots, towns, vendors, repairs, a class trainer, the auction house when there is business there and a mailbox with mail worth collecting, and to a herb or ore node when `TortoiseBots.World.Professions = 1`. |
| Camp spots and Traveler's Tents | None. The camp tables are not loaded. |
| The offline auction-house buyer (`AiPlayerbot.AhBot.Buyer.*`) | Off by default. When on, the seller buys players' listings out below TB's fair price (never bids, and never pool bots' listings unless `Buyer.IncludeBotListings = 1`). A listing is only taken while its poster and any bidder are offline, and the scan reaches a few hundred listings a cycle, so a busy house is worked through over several cycles. The organic bot buyer still runs when `TortoiseBots.World.Auction = 1` and `AiPlayerbot.AhMarketBuyer = 1`. |
| Adopting old bot accounts | The Forever pool creates and resets its own characters; it does not take over accounts or characters it did not make. (Its level 60s do roll level-1 lineage alts.) |
| Arenas | Battleground fill covers Warsong Gulch and Arathi Basin, Alterac Valley when `av` is added to `TortoiseBots.Bg.Maps`, and the random battleground queue when `random` is added and every map of the core's list is listed too; it all runs only when `TortoiseBots.Bg.Enable = 1`. Arenas are not filled. |
| General chat and language-model conversation | Bots do not speak in trade, general or city channels and do not hold model-driven conversations; the broadcast suggestion engine, its text tables and the language-model bridge are not built. A waiting bot LFG crew is the one exception: its leader posts in LookingForGroup and answers a whisper when `AiPlayerbot.BotLfgChat = 1` (see [Dungeon & battleground queues](../world/queues.md#bot-formed-lfg-crews)). Local `/say` suggestions and role-play lines are opt-in with `TortoiseBots.Chat.Suggest` and `TortoiseBots.Chat.Rpg`, and short battle calls with `TortoiseBots.Chat.Say` (all off by default). |
| Engines that use game objects through the old use packet, item casts without an owned item, and the old taxi/transport model | The host provides its own flight, ride, fishing, lockbox, profession errands, multi-user object use and the follow through a party mage's portal where it needs them. |

The `not ported yet` list also covers internals with no player-visible switch: the 1.12 packet tables (plain-emote packets among them), random item properties, keyring/bank slot assumptions, creature/game-object loot as a public member, talent-spec tables, and the old pool, hire, claim and guild-order stores. A server admin can see which ones the engine actually reached with `.tb unported`; the first reach also writes one `TortoiseBots: not ported yet: ...` line to the server log. Bot reply lines are not in that list: their table ships with the module and is read when `TortoiseBots.BotTexts.Enable = 1`.

## Timers and behaviour you will notice

| Situation | What happens | What to do |
| :--- | :--- | :--- |
| Your master character logs out | A bot waits `TortoiseBots.Slice.MasterGraceSeconds` (300 s) for you to come back, then logs out. `0` logs it out at once. | Log back in within the grace, or use `.bot logout`. |
| A pool or autonomous bot is left alone in a dungeon or raid | After `AiPlayerbot.AbandonedInstanceGraceSec` (90 s; `0` disables) it leaves its bot-only party, is revived if dead, and returns to its home bind. A party with no real player is disbanded over the same grace, except bot-only parties formed explicitly with `.tb party` (kept until disbanded or a real player joins or leaves). | Nothing; the instance copy is freed. |
| You walk out of a dungeon with bots still inside | Your owned bots follow you out on their own. A bot you command remotely stays with your commander, and a run's party stays with the run. | `.bot summon <bot>` remains the manual fallback. |
| A commanded bot dies in a dungeon | Its body waits `TortoiseBots.Slice.DeadBackstopSeconds` (180 s); if nothing raises it, it releases and returns at the entrance. | Raise it with `.bot revive <bot>` while you are alive and out of combat. |
| You summon the same bot twice | The second summon waits out `AiPlayerbot.OwnedBotSummonCooldown` (300 s). A GameMaster is not held by the wait. | Wait, or walk to the bot. |
| You summon a bot that is dead, in combat, or in another instance | The summon service refuses; the reason comes back as a code in the `.bot summon` reply (`bot-dead`, `in-combat`, `not-in-group`, ...) and the same switches that open it for an invite open it here. | Raise a dead bot with `.bot revive`, wait until it is out of combat, turn on the matching `OwnedBotSummon*` switch, or enter its instance. |
| A bot does not answer your meeting stone or ritual | It answers only when it is yours (for an owned bot or a hire), you have it selected, or (nothing selected) it is in your party; and only when a meeting stone, innkeeper or `AiPlayerbot.NonGmFreeSummon` route applies. A dead or fighting bot refuses. | Select the bot before using the object, stand at a meeting stone, or turn on `AiPlayerbot.NonGmFreeSummon`. |
| You revive a bot | Revive is out of combat on both sides and needs you alive; the same bot has the same wait as a summon (`AiPlayerbot.OwnedBotSummonCooldown`, 300 s); a battleground and a hardcore realm refuse it for everybody. | Leave combat, wait out the reply's seconds, or use `.bot revive <bot> here` to raise and bring it in one step. |
| A bot ignores a training dummy | A free bot never picks a training dummy (a creature named Training, Target or Boss Dummy that cannot move, or Forever's dummy entries 176443, 177469, 5652, 4952 and 16211) as an attacker, a target or a grind target: dummies do not die, and a bot that latched onto one stood there for good. | An explicit attack order (a commander's `attack`, the bench's dummy trial) or a `pull` order still attacks one. |
| A bound (commanded) pool bot | The pool stops counting it and never logs it out; the account stays in use until the binding ends. | End the binding to return the bot to the pool. |
| A waiting bot LFG crew | With `AiPlayerbot.BotLfgGroups = 1` it waits `AiPlayerbot.BotLfgFillAfterMinutes` (10 by default) for a player; then a bot takes the open slot and that bot-only group is released two minutes later. A crew a player joined stays until the player leaves. | Whisper the leader `inv`, or form your own group with `.bot lfg join`. |
| A bot passes a herb or ore node | On by default (`TortoiseBots.World.Professions = 1`): a free bot and a commanded bot both put a node within reach on their loot list and harvest it with their own gathering skill and tool, while a bot without either leaves it alone. A chest, a quest object and an ordered loot stay the player's. | `TortoiseBots.World.Professions = 0` stops the sweep; an ordered gather still works. |
| The pool is reset | Only at world startup, and only with `TortoiseBots.Pool.Reset`. `.reload config` never starts one and there is no live reset command. | Restart the world. |
| A bot leaves your party | With `AiPlayerbot.AltBots = 1` your own alt starts playing on its own, and with `TortoiseBots.AltBots.LevelZone = 1` (the default) it is moved once to a fitting zone's graveyard when it stands outside its level band; otherwise your alt keeps following you, and a free bot goes back to its own life. | `.bot logout` an alt you no longer want. |
| The engine is not built in | `.tb engine <bot> on` refuses with `the engine is not built in`; every engine command answers the same. | Rebuild with `TORTOISEBOTS_SLICE1=ON`. |

## What bots cannot do

- Turn the character **you are playing** into a bot. Bots are separate sessions on your account or free bots the server runs.
- Chat with players on their own. They answer orders and the questions the engine knows; there is no conversation model.
- Hold a raid together without a player or a GameMaster: the run leader is a GameMaster command, and the boss rules it would need are not ported.
- Play on the opposite faction's side of a battleground queue. Warsong Gulch's flags, Arathi Basin's nodes and (when `av` is enabled) Alterac Valley's towers and graveyards are played; Alterac Valley's tactics can be turned off with `TortoiseBots.Bg.Av.Tactics = 0`.
