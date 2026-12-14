---
id: world-social
title: Social interaction & guilds
category: world
summary: How pool bots greet players and answer their emotes, whisper why a purchase or equip failed, buff them, group for shared quests, join and run guilds, answer a whisper asking a bot-run guild for an invite, and trade with players under the configured pool mode.
tags: [world, social, guilds, trading, greetings, emotes, buffs]
relates_to:
  - world-living-world
  - play-commands-roster-and-hiring
  - server-settings-world-population
---

# Social interaction & guilds

This page describes how free pool bots greet players, buff them on the road, group up and take part in guilds, and how trading with a bot works. Social settings live in `aiplayerbot.conf` and `tortoisebots.conf`; see [World population & immersion settings](../server/settings/world-population.md).

## Greetings & emotes

Bots greet a passing player with the `hello` text emote, and a bot answers an emote aimed at it.

- **Replies:** a player who targets a bot and uses a text emote — `/wave`, `/hello`, `/salute`, `/bow`, `/dance` and the rest — gets a matching emote back, out of combat and in it. The answer is the bot's own text emote (a `/wave` gets a wave or a hello), so it reaches the players around the bot as any player's emote would. Only the bot the emote is aimed at answers, only while the player is within text-emote range, and one reply is at least 5 to 25 seconds after the previous one, so a wave cannot start a loop.
- **Who greets:** a bot with a real player as its master greets without a setting. A masterless pool bot greets only when [`AiPlayerbot.RandomBotGreet`](../server/settings/world-population.md#aiplayerbotrandombotgreet) is on, because hundreds of pool bots in one starting zone would otherwise answer a visitor with a wall of waves.
- **Never bot to bot:** a bot never greets or answers another bot. Only real players count as a face to react to.
- **Once per meeting:** a player already in sight is not greeted again. Leaving and coming back counts as a new meeting, and [`AiPlayerbot.GreetCooldown`](../server/settings/world-population.md#aiplayerbotgreetcooldown) (600 s by default) spaces repeat greetings to the same player.
- **Switch:** the greet row is enabled by [`AiPlayerbot.EnableGreet`](../server/settings/world-population.md#aiplayerbotenablegreet).
- Bots also emote on their own now and then while idle, unless a real player is their master.

<a id="failure-whispers"></a>
## Failure whispers

When a bot's own purchase or equipment change fails, it whispers its master the reason instead of silently going without: `Not enough money`, `Not enough reputation`, `My bags are full` or `My inventory is full`, `My level is too low`, `I don't have necessary skill`, and a line for most of the core's other equipment results. This covers the bot's automatic vendor buys and its auto-equip, including a bag it cannot empty to make room. One failure sends one whisper; repeats of the same line are spaced by [`AiPlayerbot.ErrorRepeatDelay`](../server/config-keys.md) (30 s by default), so a bot retrying every few seconds does not flood the chat. A free pool bot has no master and whispers nobody.

<a id="target-announcements"></a>
## Target announcements

Off by default. `.bot strategy +tell target` makes each scoped bot whisper `Attacking <mob>` whenever its combat target changes; `.bot strategy -tell target` stops it. The bot reports changes of its own combat target only, so it does not talk about a mob it merely sees. See [Party actions](../play/commands/party-actions.md).


<a id="battle-calls"></a>
## Battle calls

With [`TortoiseBots.Chat.Say`](../server/configuration.md) on (off by default), a bot calls out a combat condition in `/say`, so the players around it can answer:

- **When:** critically low health, low health, low mana, three or more attackers on the bot, or (for a hunter in a party) fewer than 100 rounds carried. The line is the bot's own remark, not a command.
- **How often:** at most one line per bot per 30 seconds; each condition has three English lines and the bot picks one.
- **Who hears it:** `/say` reaches the players near the bot, as a player's own `/say` would; it is not sent to party or raid chat. A bot that has a real player as its master keeps following that player's orders while it talks.
- **On request:** with the switch on, the `say it` chat command makes your bots say the old line "wth this is bs" in `/say`, all at once from party chat ([Whisper Commands](../play/commands/whispers.md#recovery-and-chat)). It is a command, so it skips the 30-second window and does not count toward it; each bot says it at most once every 10 seconds, and a dead bot stays silent.
- **Why off:** bots used to chatter constantly, so the default is quiet; this switch brings back only the short calls listed above. Suggestions and role-play lines have their own switches (below); channel posts and model-driven conversations are not part of it.

<a id="idle-suggestions"></a>
## Idle suggestions

With [`TortoiseBots.Chat.Suggest`](../server/configuration.md) on (off by default), a free pool bot that is not grouped and not inside an instance says one short suggestion in `/say` when a real player is close enough to hear it:

- **What:** a dungeon its level can enter, an unfinished quest from its log, a general offer of help, or a stack of trade goods it carries with a price.
- **How often:** the two rows (`suggest what to do` and `suggest trade`) share one 5-minute timer per bot, so a bot says at most one suggestion per five minutes. A bot with nothing to sell keeps quiet instead of repeating the offer.
- **Who hears it:** `/say` reaches the players near the bot; bots do not speak in trade, general or city channels here. A commanded bot, a grouped bot and a bot whose activity is off say nothing.

<a id="role-play-chatter"></a>
## Role-play chatter

With [`TortoiseBots.Chat.Rpg`](../server/configuration.md) on (off by default), a free bot paused at its rpg target (an innkeeper, vendor, trainer or quest giver) says one short role-play line in `/say` when a real player is close enough to hear it, at most once per five minutes.

The Turtle build generated both sides of that exchange with a language model. This build uses a handful of checked-in lines and the NPC never answers, so it is one-sided flavour, not a conversation.

## Passing buffs

A pool bot passing a real player casts a class buff on them and keeps going, like a friendly player running past. Only instant casts: the bot never stops, turns around or leaves its travel.

- **Who buffs:** masterless pool bots only (no group with the player, no master, out of combat, alive, not on a taxi, standing up, enough mana left). Targets are real players only, same faction, alive, not grouped with the bot, in line of sight and within about 30 yards. Invisible and hidden GameMaster players are skipped.
- **Which buff:** the class buff the bot hands out — priest Power Word: Fortitude, druid Mark of the Wild, mage Arcane Intellect (mana users only), paladin a Blessing that fits the player's class (Kings for tanks, Wisdom for healers and hunters, Might for melee). Highest rank the bot knows that is allowed on the player's level, and only when the player lacks it.
- **Chance and cooldown:** 1 in 5 per meeting, then ten minutes before the same bot may buff the same player again.
- **Passing heal:** a player below 35% health gets Renew (priest) or Rejuvenation (druid) when they lack it. Chance 1 in 2, 60-second cooldown per bot and player. A passing bot never resurrects anyone.
- **Setting:** [`AiPlayerbot.PassingBuffs`](../server/settings/world-population.md#aiplayerbotpassingbuffs), on by default.

<a id="grouping--party-invites"></a>
## Grouping

Bots form no roaming parties of their own beyond the quest parties below, and a bot is never pulled into a group silently. What they do:

| What happens | Details | Setting |
| :--- | :--- | :--- |
| **Quest parties** | Free bots standing near each other (within 120 yards, levels within five) that hold the same group or elite quest form a party of up to five, and disband it when the quest is done or after 15 minutes. Only bots join these parties. | `TortoiseBots.World.GroupQuests` (on) |
| **Inviting a nearby player** | A free bot that leads its own party (or has none) invites a nearby real player on its `often` step while it has a free seat. The player must be within spell range and two levels, ungrouped, not already invited, not DND, not teleporting, on the same map, and not a bot: this build's own bot parties are the quest-group host's. The bot never invites while it is in a battleground or queue, in a dungeon run, claimed by a guild, or has a real player master. | `AiPlayerbot.RandomBotInvitePlayer` (off) |
| **Inviting a guildmate** | A free guild bot invites an online guildmate into its party on its `random` step, within sight and five levels, under the same party, battleground, claim and master gates. | `AiPlayerbot.RandomBotGuildNearby` (on) |
| **Leaving a dead party** | On its `seldom` step and when its party leader goes AFK, a free bot leaves a party it cannot contribute to: another map, or more than twice `AiPlayerbot.RpgDistance` away (the AFK rule reads the leader's flag). Hires, commanded bots and dungeon-run bots never leave on their own. In a bot-only party led by a bot, members stay to follow and catch up on the same map (even if the leader travels or goes AFK), keep their group on an unstuck repop, and only leave via the far-away rule if left on a different map for five minutes. | `AiPlayerbot.RandomBotGroupNearby` (off) |
| **A master leaving** | When a player who was a bot's master leaves the party, the bot leaves with him instead of staying with the rest. A pool bot that was a free bot before the party takes its free life back at once: grind, loot, questing and the other pool behaviour, without `.tb free on`. A hire, a commanded bot and a dungeon-run bot stay as they were. | Always |
| **An offer on your quest mob** | A pool bot fighting the same creature your open quest still needs sends you a party invite and one whisper: `We're both after <creature>. Want to group up? (.bot offers off stops these)` The bot must be of your faction, within 30 yards and within five levels; you must be ungrouped, alive, not on a taxi, not DND, not in GM mode and not ignoring it, and on a non-instance map. If you accept, the bot follows you and fights your targets. It leaves with `Got what I needed, thanks!` and returns to the pool when it no longer needs the creature or after 30 minutes; it leaves silently when you leave the group, change map or enter an instance, or after you have been over 200 yards away for two minutes. A declined or ignored invite ends every bot's offer to you for the rest of that login session (an accepted one only waits the player cooldown). Offers are checked every five seconds, and a group you accept and leave before the next check counts as a decline. `.bot offers off` stops all offers to your Battle.net account until the server restarts; `.bot offers on` restores them. | `TortoiseBots.World.QuestGroupOffer` (off) |
| **Food and water** | A mage in your party conjures food and water for members who have none (water only to mana users) and hands it to a bot directly into its bags, when its mana is above the low-mana line. For you, open a trade with the mage and its empty side fills with food and, when you use mana, water (see [Trading with a bot you own](#trading-with-pool-bots)). | Always on with the mage's buff kit; the trade fill follows `AiPlayerbot.AutoShareConjuredOnTrade` (on) |
| **Your group orders** | In your party a bot follows and fights for you; see [Party actions](../play/commands/party-actions.md). | — |

## Guilds

Bots take part in guild life when `TortoiseBots.World.Guilds` is on (it is on by default):

- **Accepting invites:** a free bot accepts a guild invite from its own faction, and declines one from the other side or one whose guild already holds 1000 members. An unreadable invitation is cleared rather than left hanging.
- **A pool bot or a hire that plays for you:** a pool bot that joined your party, or a hire, is no longer free, so it answers a guild invite by who sent it, at once (also while you are away), and never leaves one standing. It accepts only your own invite: a pool bot its master's (party or not), a hire only its hirer's, and a hire joins no guild but its hirer's. You must be in the guild the invite names, the guild on its side (or the server allows two-side guilds) and below the 1000-member line. Every other invite is declined without a word: one from anyone else (a member of your party included), from another bot, into a full or other-side guild, or one whose sender the bot did not see. A pool bot left with no master (after `.tb ungroup`) declines every invite. In a battleground the bot's party is its real party, not the battleground raid. Your own alts keep their own rule (`TortoiseBots.World.AltGuildAccept`).
- **Signing a charter:** any bot answers a guild charter handed to it (there is no command: offer the charter to the bot). The bot's own security check chooses the inviter, so the owner, a group member and — for a bot with no master — a stranger the check allows can all collect a signature. The bot declines when it is already in a guild, holds a pending guild invite, or is a hired companion; a player it does not allow is refused. This runs while `TortoiseBots.World.Guilds` is on (it is on by default), so a player can fill a charter from the bot population.
- **Your own alts:** off by default (`TortoiseBots.World.AltGuildAccept = 0`). With it on, an alt accepts a guild invite sent from the Battle.net account that owns the alt's character — the one you play it on, not the account that ran `.bot add`, so a GameMaster who added another player's alt does not authorise it — and signs a guild charter that account offers it *itself*: the signature list alone authorises nothing, and a request from anybody else neither signs nor cancels the owner's own offer. It then whispers you one line (`Joined <guild>.` or `Signed your charter.`). An invite from anybody else is declined quietly, so it does not block your own invite later, and a charter from anybody else is ignored. The alt must be unguilded and on the guild's side (or the server allows two-side guilds), and the guild must be below the 1000-member line. An alt whose invite arrived while this was off has it cleared on the next tick once it is on, so your new invite is not refused as "already invited".
- **Asking for an invite:** with `TortoiseBots.World.GuildAcceptPlayers` on (off by default), a guildless player whispers a bot of a bot-run guild (a guild whose leader is a pool bot) `ginv`, `ginvite`, `guild inv`, `can i join`, `can i join your guild`, `can i join the guild`, `invite me`, `invite me to your guild`, `invite me to the guild` or `inv me to guild`, and gets the core's normal guild invite. The whispered bot sends it when it is a free bot whose rank may invite; otherwise the online free bot of the lowest rank in the guild sends it (an owned alt in the guild is never used). The bot answers with one whisper: the invite, or the reason it was not sent (you are already in a guild, below `TortoiseBots.World.GuildAcceptPlayers.MinLevel`, recently declined that guild, the guild is full or sent too many invites recently, other faction, no officer online, the bot is in no guild, the guild is led by a player's own character). If the core still refuses the invite, the bot says why (you ignore it, you already have an invite pending, or no one can invite right now). It needs `TortoiseBots.World.Guilds` on; minimum level defaults to `10` (`1` = no minimum), declining (or logging out with the invite open) starts a 10-minute cooldown for that guild, each guild sends at most 5 invites per 10 minutes, and one request per player per 20 seconds is answered (a repeat is answered silently). See [Guild invite requests](../play/commands/whispers.md#guild-invite-requests).
- **The member line:** at `AiPlayerbot.GuildMaxBotLimit` members (`1000` by default, `0` turns the check off) a free bot leaves the guild, so bots never fill the last seats a real player could use.
- **The guild tabard:** a free bot in a guild buys the guild tabard from a tabard designer when it is in a capital with a gold in its purse and owns none, then wears it. It keeps that one tabard; the pool gear passes leave the tabard slot alone.
- **Founding their own guilds:** off by default (`TortoiseBots.World.GuildForming`). When it is on, a free bot above level 10 with the charter price in its own purse, no guild and no pending invite buys a charter at a nearby petitioner, gathers signatures from nearby free bots of its own faction and turns it in, founding `<Bot> Guild`.
- **Guild whispers:** the bot's master (or a GameMaster) can whisper it `guild invite <name>`, `guild join`, `guild leave`, `guild promote <name>`, `guild demote <name>`, `guild leader <name>` and `guild remove <name>`. Inviting, promoting, demoting and removing need the bot to hold the matching rank right; passing leadership needs the bot to be the guild leader. Anybody else is told to ask the owner. In a guild that also has a real player member the bots share one bot rank and refuse those four roster words with `My guild has a real player, so the bots do not change its members.`; joining, leaving and handing over leadership still work, and a guild made only of bots keeps every word. See [Whisper commands](../play/commands/whispers.md#guild-management).
- **Guild mail:** with `TortoiseBots.World.GuildMail` on (default), free bots in a bot guild mail surplus gold to the poorest online bot member and unused crafting materials to the bot crafters who use them. Real players' mail is never read or touched, and a guild that also holds real players is skipped unless `TortoiseBots.World.GuildMail.AllowMixedGuild` is turned on.
- **Pool resets keep player guilds:** a pool reset stops when a guild led by a pool bot has even one member outside the pool, for example a player who joined it by asking. See [Pool reset safety](../server/bot-pool.md#safety-guarantees--multi-phase-execution).

<a id="trading-with-pool-bots"></a>
## Trading with bots

You drive a trade with a bot you own through the TortoiseBotsForeverManager addon's trade action: select the bot (or name it) and the bot opens the window and accepts when you accept. A masterless pool bot can also answer a stranger's own trade request from the client game, under the mode below.

- **Who may trade:** the bot's owner (any GameMaster too) always. A stranger may trade a masterless pool bot only when [`AiPlayerbot.PoolBotTradeMode`](../server/settings/world-population.md#aiplayerbotpoolbottrademode) admits them: `0` off (the default, a stranger's window is cancelled at once), `1` trusted (its master, party members or hire master only; a stranger is refused), `2` buy-only (the bot takes items or gold and never gives), `3` sell-only (the bot gives and never takes), `4` on (both directions).
- **Open and complete:** the mode gates the window and the settlement. A direction it forbids cancels the window, and the bot whispers `I can't complete that trade.` A window with nothing on either side completes under an open mode.
- **Conjured goods:** when you open the window, a mage bot puts its best conjured food for your level in its side, and water when you use mana; a warlock bot puts its best healthstone there (Improved Healthstone decides which). Only with a real player, only while its side is empty, once per window, never over an item you or it already placed, and a player who already carries a healthstone gets no second one. A mode that forbids the bot from giving (buy-only) offers a stranger none. Off with `AiPlayerbot.AutoShareConjuredOnTrade = 0`; on by default.
- **Your own party bots:** alts, hires and claimed bots keep the owner rule. Alts trade with their owner, and with nobody else.
- **No text opens a window:** add-on language chat is dropped before it reaches a bot, and the addon's trade action (like `.bot trade`) stays owner tier, so an add-on message cannot open a trade window a caller could not open by hand. Only a player's own trade request from the client reaches the pool mode, and no other chat line opens a window.
- **Locked boxes:** put a locked box in your own Do Not Trade slot while the window is open and a rogue bot that can open it records the pick on the window at once (no cast bar of its own); accept after placing it, and when the window completes the box (never traded) stays with you, unlocked. The bot keeps a set of Thieves' Tools for this (the classic requirement of Pick Lock; it fetches one if its bags hold none). If you accept in the same instant the box arrives, the window steps back once and you accept again. A bot that is not a rogue, or is short of Lockpicking for that box, leaves it alone, and an already open box is simply yours to take. If the box cannot be picked after all (no bag room for the tools, or the window drops the pick three times) the bot stops holding its accept and the trade finishes with the box still locked, so a trade with a box never hangs. `TortoiseBots.World.Lockboxes` (on by default) turns this off with the rest of the rogue lockbox work.
- **During a dungeon run** the bot belongs to the run and the addon's trade action is refused for every caller, GameMasters included.
