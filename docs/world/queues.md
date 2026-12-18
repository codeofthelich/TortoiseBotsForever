---
id: world-queues
title: Dungeon & battleground queues
category: world
summary: How pool bots take part in the Classic Group Finder, fill a player's dungeon party, form crews in LookingForGroup, and play Warsong Gulch, Arathi Basin and Alterac Valley.
tags: [world, queues, dungeons, battlegrounds, pvp]
relates_to:
  - world-living-world
  - play-dungeons-and-raids
  - server-settings-queues
---

# Dungeon & battleground queues

This page explains how free pool bots take part in the Classic Group Finder, fill a player's dungeon party, form their own crews in LookingForGroup, and take part in battlegrounds. Their settings live in `aiplayerbot.conf` and `tortoisebots.conf`; see [Queue settings](../server/settings/queues.md).

<a id="group-finder-and-dungeon-fill"></a>
## Group Finder and the dungeon fill

ForeverCore's Classic **Group Finder** is the listing board: post a group for an activity, other players search it and
apply, and joining is a normal group invite. There is no queue, role check or teleport. The module takes part in it.

### Post a listing and wait
- Post a listing for a dungeon activity. The module starts a fill timer for your group
  ([`AiPlayerbot.RandomBotLftUpdateInterval`](../server/settings/queues.md#aiplayerbotrandombotlftupdateinterval), 15 s by
  default). **Real players first:** anyone who applies and joins before the timer runs out takes the place, and the bots
  only fill what is still missing afterwards.
- When the timer runs out, the missing tank, healer and damage places are filled from the free pool of your faction. The
  bots come from the same pool, with the same eligibility and role rules as the manual fill below. Your own bots already
  in the party count toward the composition; a free bot of yours that is not grouped is used before a pool bot.
- Delist and the timer stops. Bots already grouped stay with you until you leave the party or the world.
- Only five-player dungeons are filled. A raid listing is shown on the board but gets no bots.

### Bot-led groups in a search
- When you search the Group Finder, the module tops up your faction's bot-led listings up to
  [`AiPlayerbot.GroupFinderMaxBotListings`](../server/settings/queues.md#aiplayerbotgroupfindermaxbotlistings) (2 by
  default). A listing holds four free bots of your faction in the activity's level band, one tank, one healer and two
  damage bots, with the fifth seat for you.
- Search a dungeon activity of your level and the matching bot group appears. Apply to it, or invite one of its members,
  and you join it: you become the leader and the bots follow and fight for you into the instance. A bot you remove from that
  group is released at once: its listing role ends, so its spec can be changed again. The rest of your party stays together,
  even when the bot you removed is the one that listed it; the listing ends when you leave the group or log out, not when
  you teleport, change map, enter an instance or a battleground. A bot you remove while
  it is in a battleground or battlefield raid stays in that match and is handed back to the free pool when it ends.
- While bots still lead it, a bot-led listing disappears when the group fills, the group enters the instance, a member is
  lost, the group breaks up, or the fill is switched off. The number listed per faction never exceeds the bound above.

### Manual shortcut: `.bot lfg`
The chat command starts the same fill without posting a board listing. Use it when you know the group you want and do
not need other players to find it.

| Command | What it does |
| :--- | :--- |
| `.bot lfg join <dungeon id> <tank\|healer\|dps>` | Starts the fill for that dungeon on **your** character. You must lead your party (or be alone); a raid and a full party of five are refused. |
| `.bot lfg status` | Shows your entry: dungeon, role, the slots still missing and the bots already with you. |
| `.bot lfg leave` | Leaves the fill and sends every bot it grouped with you back to its free life. |

Players have the same three verbs as `.tb lfg join|status|leave` for their own character (`.tb lfg status` shows only their own entry for a non-GM; a GameMaster sees every waiting player).

Filling is demand-driven: with no listing and nobody waiting, no bot is grouped. The service is on by default
([`AiPlayerbot.RandomBotLftEnabled`](../server/settings/queues.md#aiplayerbotrandombotlftenabled)) and takes at most one
bot per pass ([`AiPlayerbot.RandomBotLftMaxFillsPerInterval`](../server/settings/queues.md#aiplayerbotrandombotlftmaxfillsperinterval)).

### What the fill builds
- A party is one tank, one healer and three damage dealers. Your own role takes its slot, so a solo damage dealer gets a tank, a healer and two other damage bots.
- Your role is the one you picked in the Group Finder or the party role icon, then the role remembered from a solo role pick, then your specialization. Other human members use the same fallback, so two humans filling two roles leave only the missing seats for bots.
- Bots come from the free pool of **your faction**: masterless, ungrouped, alive, level 10 or more, standing in the world, not in a battleground or its queue, not teleporting, not on a flight and not in combat. A bot of yours needs none of the masterless rules.
- A bot answers a party role poll with its ordered role when it has one, otherwise its natural role; it avoids a human's tank or healer seat when its class can play another role, and its chosen role goes into the party's finder roles.
- A bot fills a role its own spec covers: a tanking spec for the tank slot, a healing spec for the healer slot, anything for damage. With [`AiPlayerbot.RandomBotLftAllowRoleBorrow`](../server/settings/queues.md#aiplayerbotrandombotlftallowroleborrow) on, any class that has the kit may be pulled into a missing role instead.
- The bot joins through the core's own invite and accept, wears the group's role bit, and is rebuilt into the role's kit (the same rebuild `.tb role` runs). When the party breaks up or you leave, its role and group are cleared again. Your own bots keep their master and are not sent back to the pool.

The fill never teleports anyone: the party walks to the instance portal. To bring a straggler, use [`.bot summon`](../play/commands/roster-and-hiring.md#bot-summon).

<a id="bot-formed-lfg-crews"></a>
## Bot-formed crews in LookingForGroup

With [`AiPlayerbot.BotLfgGroups`](../server/settings/queues.md#aiplayerbotbotlfggroups) on (default `0`) and
`AiPlayerbot.DungeonSelfClear = 1`, the server also forms its own crews out of the free pool. A player does not have to
post a listing or run a command first:

- A crew is four free bots of **one faction** in a proven plan's level band (`ai_bot_lfg_plan`), with one role left open
  for a player. The role rotates between damage, tank, damage and healer as crews form, and the pool must be able to
  staff the other four slots.
- The leader posts in that faction's **LookingForGroup** channel every three minutes (at most one post per faction per
  30 seconds) and answers whispers. Whisper the leader `inv`, `invite` or `join` to take the open slot. The invite is
  immediate, lasts 60 seconds, and only one player is invited at a time.
- The reply checks the faction, the level band and the open role: damage fits every class; a tank or healer slot needs a
  class with that kit and, once you have spent ten talent points, talents leaned that way. Refusals say which rule stopped
  it (`in-group`, `wrong-level`, `wrong-role`, `busy`).
- If no player takes the slot within [`AiPlayerbot.BotLfgFillAfterMinutes`](../server/settings/queues.md#aiplayerbotbotlfgfillafterminutes)
  (default `10`), a free bot of the open role fills it. That bot-only group is released after two minutes: the module
  holds the crew for a player, it does not walk it to the dungeon.
- A crew a player joined stays together: the bots follow and fight for him, and the group's finder role bits and the
  kits they play are set. The crew lets the bots go when the player leaves, a member is lost and no free bot can replace
  it, the leader leaves, the switch is turned off, or the server shuts down. The bots then return to the free pool.
- How many crews exist scales with the bots online
  ([`AiPlayerbot.BotLfgGroupsPer100Bots`](../server/settings/queues.md#aiplayerbotbotlfggroupsper100bots), default `1`
  per hundred) and is capped by [`AiPlayerbot.BotLfgMaxGroups`](../server/settings/queues.md#aiplayerbotbotlfgmaxgroups)
  (default `5`). A new crew forms at most once a minute. With
  [`AiPlayerbot.BotLfgOnlyWithPlayersOnline`](../server/settings/queues.md#aiplayerbotbotlfggroupsonlywithplayersonline)
  on (default), no new crew forms while no real player is online. With
  [`AiPlayerbot.BotLfgChat`](../server/settings/queues.md#aiplayerbotbotlfgchat) off, a crew still forms but never posts
  or answers a whisper.

The chat crews are a separate entry point from the **Group Finder** board above. A player who posts a listing still gets
the automatic listing fill, and a search still shows bot-led groups; a player who would rather not post can instead meet
a crew in LookingForGroup and whisper it. Both take free pool bots, so they never use the same bot at once, but they are
otherwise independent. `.bot lfg join` remains the way to ask for your own group to be filled.

<a id="battleground-auto-queue-human-demand"></a>
## Battlegrounds: Warsong Gulch, Arathi Basin, Alterac Valley and the random queue

Bot battlegrounds are a separate round, **on by default** like the pool ([`TortoiseBots.Bg.Enable`](../server/settings/queues.md#tortoisebotsbgenable)). With it on:

- **Four queues, AV and random opt-in:** Warsong Gulch and Arathi Basin by default, Alterac Valley when an operator adds `av` (it needs ten players a side), and the core's random battleground queue when they add `random` ([`TortoiseBots.Bg.Maps`](../server/settings/queues.md#tortoisebotsbgmaps)). The core picks a random match's map from its own list, so `random` is played only while every map of that list is listed too; one unlisted map keeps random off, and `.tb bg status` names it (`random off: av not in Bg.Maps`). The fill's target for a random queue is the largest minimum of its maps, never above the smallest full side. Arenas are not filled.
- **Human demand first:** while a real player waits in one of those queues, pool bots of that bracket and faction queue on **both** sides until each side holds the module minimum plus one (five plus one by default; ten plus one for AV, never below the map's own minimum). At most five bots per side enter the queue per five-second check.
- **Real players first in running matches:** with [`TortoiseBots.Bg.MakeRoomForPlayers`](../server/settings/queues.md#tortoisebotsbgmakeroomforplayers) on (default `1`), when a real player or group queues for a bracket whose running or waiting match has no physical room left on their faction while free bots hold seats there, enough free bots leave without the Deserter debuff so the players enter that match instead of waiting for a new one. Pending invitations leave first, then the lowest score (honorable kills plus objectives), then the most recent joiner; flag carriers, bots in combat and bots bound to or grouped with a player are never removed.
- **Bot-only matches (opt-in):** with [`TortoiseBots.Bg.Autonomous`](../server/settings/queues.md#tortoisebotsbgautonomous) on and no real player waiting, the module seeds one match per battleground map on its own (Warsong Gulch, Arathi Basin, and Alterac Valley when `av` is added; the random queue is not seeded). It picks one bracket (the one already holding the module's bots, otherwise the most populated one that can field the map's minimum on both teams) and queues free, ungrouped pool bots on both teams up to the same target, five a side per check. A running match is topped up when a bot leaves, only into seats it physically has room for on that faction (players and invitations count). A new bot-only match starts only when both teams' minimum fits what the bot cap still allows; waiting bots that can no longer reach it go back to the pool. The seeder runs at most one bot-only match at a time by default (never the last instance slot, which stays free for a player's fill). A bot it queued accepts its invitation without waiting for a human. Off by default: one WSG match costs twelve bots, AB another twelve, AV twenty-two.
- **No half match:** while a real player waits, the core is not allowed to start an instance before both sides reach that target, so a fill does not open a 1v1 and leave the rest waiting. A side that stays short for three minutes gets one system line to the waiting players, naming the side and its count.
- **Short pool or a small bot cap:** if the pool cannot bring a map to the players it needs per side on **both** sides, or both sides' shortfall does not fit under [`TortoiseBots.Bg.MaxBots`](../server/settings/queues.md#tortoisebotsbgmaxbots), the fill queues none of them and returns the ones it had waiting. AV needs ten a side, so a smaller pool — or a cap too small for one AV — stays free for a WSG or AB queue in the same level range instead of waiting behind an AV that cannot start. Lowering the cap while bots already wait hands back what the smaller cap cannot pay for, starting with the extra bots above each side's minimum.
- **Removing a map:** taking a map out of [`TortoiseBots.Bg.Maps`](../server/settings/queues.md#tortoisebotsbgmaps) and reloading the config empties that map's bot queues (a waiting bot leaves; an invited one declines), also for a bot queued for several maps at once: its other queues stay. That includes a bot waiting for one map while playing another match: the waiting entry goes, the match it is playing finishes.
- **Invitations:** a queued bot accepts after a short delay. A bot whose human leaves the queue or the world leaves with them, and a queue entry nobody wants is dropped. A bot the bot-only seeder queued is its own demand: it accepts into its match and is not dropped as an orphan, but an entry still waiting for an invitation gives its slot back the moment a real player queues.
- **Caps:** at most two instances hold bots, and at most fifty bots are held for battlegrounds server-wide, counting queued, invited and inside.
- **Leaving:** bots leave a finished match instead of waiting for the instance to shut down, and a bot still inside after 45 minutes leaves without the Deserter debuff.
- **After a death:** the bot releases at once and walks to an area spirit healer of its **own side** (the core's wave never revives a ghost of the other team), waits in that healer's queue, and is brought back at worst one wave (30 seconds) after it joined: if the core's wave does not land for it — its guide was replaced or despawned, its old queue names another healer, or its graveyard has no usable guide — the module performs that wave itself at the graveyard, with the same full-health revival a player gets. `.tb bg events` shows the step as `kind=healer why=queue`, `why=revive`, or `why=no-healer`.
- **Alterac Valley:** the module loads the map's fifteen banner nodes and both generals at boot from the core's own spawn data, and turns the map off with one error line if one is missing. The fill itself is the same as for the other maps. With [`TortoiseBots.Bg.Av.Tactics`](../server/settings/queues.md#tortoisebotsbgavtactics) on (the default; set it to `0` for plain fights), the bots also play the map: one in five defends its side's assaulted nodes and towers, the rest take the graveyards and towers of their side's order and use each banner when they reach it, an attacker with an even guid counter takes Snowfall first, and a side that has taken every enemy tower it needs goes for the enemy general. A bot that assaulted a node waits beside it until it flips or the core's five-minute capture window passes. The steps show up as `bg node`, `bg objective` and `bg general` in [`.tb bg events`](../server/admin-commands.md).

- **Warsong Gulch:** a bot's role comes from its team's roster: about four bots in ten carry, three in ten defend, the rest play midfield, and a team of one still has a carrier. A role belongs to a bot for its whole stay in the match: it keeps it through death and resurrection, a bot that enters takes the role still short, and a role that falls short is refilled from a role over its quota when a holder leaves (the bot carrying the flag keeps its role). A carrier takes the enemy flag and runs it to its own stand, where the core captures it while its own flag is home; it keeps running home while enemies attack it and fights only what comes into reach. A carrier under a stun, root, fear, confusion or charm stands where it is and fights until the control ends: it does not run home through it. A defender returns its own flag when it lies on the ground, hunts the enemy carrying it, and otherwise holds the flag room. A midfielder escorts its own carrier, chases the enemy carrier, and fights in the middle otherwise. Each change of step shows up in `.tb bg events` as `bg ws` with the step's word (`start`, `enemy-flag`, `enemy-flag-dropped`, `carry-home`, `escort`, `chase-carrier`, `return-flag`, `flag-room`, `push`, `midfield`).
- **Arathi Basin:** when a match starts each team's bots are ranked by guid, and the first fifth of them (at least one) defend; the rest attack in their side's order (the Alliance takes Stables, Blacksmith, Lumber Mill, Gold Mine and Farm; the Horde takes Farm, Blacksmith, Gold Mine, Stables and Lumber Mill). The attackers split in two: every second one by rank walks to the second open node of the order, the others to the first, so a side works two nodes at once instead of piling onto one. A role belongs to a bot for its whole stay in the match, through death too: a bot that joins later defends only while its side has fewer than a fifth (at least one) defending, otherwise it attacks and is ranked after the attackers already there; a bot that leaves the match frees its slot for the next joiner at once, and no other bot's role or rank changes; a bot the match's list does not show for a second keeps its place only while the server cannot find it at all (for up to a minute unseen), not when it is found in the world on another map (a bot still loading, or with no battleground for a moment, is carried like an unseen one), and a side that has been short of a defender for 30 seconds (its defenders left) promotes its lowest-ranked attacker that is not answering a call. An attacker uses the banner, stays beside the node until it flips, and keeps that node as its target until its side holds it or it is given up: a node changing hands elsewhere does not walk it back. A node is open to an attacker unless its side holds it, its banner or walk is blocked, or it has stayed contested for 90 seconds (both teams keep clicking it, so the core's one-minute capture never finishes: it is given up, whichever team's column shows, until it is taken or goes neutral). The 90 seconds keep counting through the seconds the node reads held again after one team's click, and start over after the node has stayed settled for ten seconds or at once when the node is captured by the other team (so the enemy's click right after a capture is a new fight); the give-up then also ends a call answering it and the stand on it, so a node both teams click back forever frees both sides. A node the enemy is taking that its side held before is the defenders' to save while one guards it (a live defender of that side within 60 yd of it that was not seen dead in the last ten seconds, that is, one that rose more than ten seconds ago, so one just risen at its graveyard does not count), and attackers pass it by. A node nobody guards is answered by the side's two lowest-ranked live attackers only (the home node first, then the side's order; a bot dead or risen at its graveyard in the last ten seconds is not counted), while every other attacker keeps its target; a bot that already answers keeps answering when the responders change after a death, a bot seen dead drops its call (so once risen at its graveyard it does not walk back to a call a stand-in already answers), and the cap holds for new ones: at most two bots answer at once, counting those already holding a live call first (a bot standing on its node keeps its place, so responders arriving never free one for the next) and filling only the places left with the lowest-ranked live attackers, so two responders that die together and rise, or that arrive at the node, do not bring in more; the cap is on the side, so one node besides home is answered at a time, and when our home node is taken while unguarded and both places are held on another node, home wins: the lowest-ranked holder not standing on its node drops that call and answers home; a responder (and an attacker standing on the node) keeps answering while the node reads contested and for ten seconds after the enemy's last click there, also on the seconds it reads ours again (our own click returns a node we held to us at once), then walks back to its own target. An attacker standing on a node (within 12 yd) always answers the enemy clicking it, guarded or not, instead of walking off to another node. An attacker with nothing open garrisons the nearest node its side holds, and when it holds none it goes to the first node of its order it can still use (a given-up one) instead of back to its start. The module tracks each node's last owner from the node state; a capture and a re-click inside the same one-second sample show up as a contested column that stood for the capture minute, and count as a capture once the column stood for at least 61.5 seconds (the samples are a second or more apart, so a re-click just under the minute could otherwise read as one). When both teams fight on a node an attacker waits as soon as its own column shows (a click on its banner is refused) and otherwise keeps the wait or the click until the enemy's column has stood for four seconds, so its step does not change (and send it walking) once a second. A defender answers the nearest node an enemy is taking that its side held before, or one within 60 yd of its post (the node it last garrisoned, its home node before that), and keeps answering it for ten seconds after the enemy's last attempt there; a node whose banner it cannot use, or one the enemy takes, is given up at once. With nothing to save it garrisons the nearest node its side holds and stays there until that node is attacked (no timer moves it to another fight), and when it holds none it takes its home node back, holding that click or wait the same way. Defenders do not give a node up after the 90 seconds: a node both teams keep contesting stays a defender's fight. A node whose walk a defender cannot reach is skipped for the retry window with the nearest reachable one taken instead, keeping that node until another is 15 yd nearer or it stops answering. Each step shows up in `.tb bg events` as `bg node` (`assault`, `assault-hold`, `defend`) or `bg objective` (`start`, `garrison`).
- **Status:** `.tb bg status` names each WSG/AB bot's role (`carrier`, `defender`, `midfielder`, `attacker`) and its current objective (`enemy-flag`, `carry-home`, `return-flag`, `assault`, `defend`, and so on), including in a WSG or AB match the random queue handed out; the step's own word and its Arathi Basin node follow `move_age` as `why=` and `node=`. A bot your own party commands shows `role=human objective=orders`: the round does not drive it, its human does.

If the server also runs Karrz's Playerbot module, leave this fill off (`TortoiseBots.Bg.Enable = 0`) and let that module run its own Alterac Valley fill: two fills queue the same pool bots against each other.

<a id="battlegrounds-with-your-own-party-bots"></a>
## Joining a battleground with your own bots

Your own bots (alts) queue the normal way through the battlemaster's **Join as Group**: the core queues every member of your party. In a match they follow you and fight alongside you, and they leave with you. The fill never queues these bots itself, but a party bot inside a match counts toward `TortoiseBots.Bg.MaxBots`.

## Not on ForeverCore yet

- Alterac Valley's mines, captains, wing commanders and the map's quest turn-ins; the towers, graveyards, Snowfall and the generals are played.
- Sunnyglade Valley and the Blood Ring arena fills.
