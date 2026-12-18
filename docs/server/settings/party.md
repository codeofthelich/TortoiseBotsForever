---
id: server-settings-party
title: Party & Quality-of-Life Settings
category: server
summary: Configuration settings for owned bots, alt level sync, follow behaviour and formations, maintenance, autogear, party loot and quest sync.
tags: [config, party, alts, qol]
relates_to:
  - play-commands-party-actions
  - server-settings-hiring
---

# Party & Quality-of-Life Settings

These settings configure the bots a player logs in as their own characters (`.bot add`), how they follow, the party maintenance and autogear commands, and a few party conveniences. Settings go in `aiplayerbot.conf`; see [How configuration works](../configuration.md).

The bot engine reads `aiplayerbot.conf` once, when it first starts a bot, so a change needs a server restart. One key on this page is the exception: `AiPlayerbot.OwnedBotSummonCooldown` is read from the module config (`worldserver.conf.d/tortoisebots.conf`), and `.reload config` applies it.

> **Which bots these settings apply to.** They shape the bot engine. Every bot the pool logs in, and every character a player adds with `.bot add`, runs the engine. A bot a GameMaster logs in with `.tb login <character> <master>` runs it only with `TortoiseBots.Slice.EngineByDefault = 1` in `tortoisebots.conf`, or after `.tb engine <character> on`.

## Summary

| Setting | Default | What it does |
| :--- | :---: | :--- |
| [`AiPlayerbot.SyncAltLevelToMaster`](#aiplayerbotsyncaltleveltomaster) | `0` | Levels a bot in your group up to your level. |
| [`AiPlayerbot.BoostFollow`](#aiplayerbotboostfollow) | `1` | Lets a bot far behind mount up to catch up. |
| [`AiPlayerbot.DungeonFollowHoldBeforePacks`](#aiplayerbotdungeonfollowholdbeforepacks) | `0` | Stops a follower short of an unpulled pack in a dungeon. |
| [`AiPlayerbot.DefaultFormation`](#aiplayerbotdefaultformation) | `chaos` | The idle formation bots take around the leader. |
| [`AiPlayerbot.RaidFollowWedge`](#aiplayerbotraidfollowwedge) | `0` | Spreads instance followers behind the leader and has stragglers walk its path. |
| [`AiPlayerbot.FollowOwnerSteps`](#aiplayerbotfollowownersteps) | `0` | A follower repeats your jumps where the navmesh has no route to you (the chains up to Upper Blackrock Spire, a ledge). |
| [`AiPlayerbot.CatchUpToOwner`](#aiplayerbotcatchuptoowner) | `0` | A follower that still cannot reach you after 15 seconds is set down beside you. |
| [`AiPlayerbot.TeleportLandingFall`](#aiplayerbotteleportlandingfall) | `0` | Drops a bot to the floor after a teleport that ends in mid-air. |
| [`AiPlayerbot.OwnedBotMaintenanceEnabled`](#aiplayerbotownedbotmaintenanceenabled) | `0` | Enables `.bot maintenance`. |
| [`AiPlayerbot.OwnedBotAutogearEnabled`](#aiplayerbotownedbotautogearenabled) | `0` | Enables `.bot autogear`. |
| [`AiPlayerbot.OwnedBotAutogearQualityCap`](#aiplayerbotownedbotautogearqualitycap) | `2` | Highest item quality `.bot autogear` may give. |
| [`AiPlayerbot.OwnedBotAutogearIlvlCap`](#aiplayerbotownedbotautogearilvlcap) | `0` | Highest item level `.bot autogear` may give. |
| [`AiPlayerbot.VariedCompanionGear`](#aiplayerbotvariedcompaniongear) | `0` | Companions of one class and spec get different, equally strong gear; enables `.bot regear`. |
| [`AiPlayerbot.CompanionRegearCooldown`](#aiplayerbotcompanionregearcooldown) | `300` | Seconds before the same companion may be re-geared again. |
| [`AiPlayerbot.PlayerAutogearForAll`](#aiplayerbotplayerautogearforall) | `0` | Lets every player run `.autogear` on themselves instead of GMs only. |
| [`AiPlayerbot.OwnedBotSummonCooldown`](#aiplayerbotownedbotsummoncooldown) | `300` | Seconds between two summons of one bot. |
| [`AiPlayerbot.OwnedBotSummonWhenGroup`](#aiplayerbotownedbotsummonwhengroup) | `0` | Summons an owned bot to you when it accepts your invite. |
| [`AiPlayerbot.SummonAtInnkeepersEnabled`](#aiplayerbotsummonatinnkeepersenabled) | `1` | An innkeeper lets a bot summon you there (and come to you). |
| [`AiPlayerbot.NonGmFreeSummon`](#aiplayerbotnongmfreesummon) | `0` | Instant summon from a summoning object without a stone or innkeeper. |
| [`AiPlayerbot.PlayerGotoOwnBot`](#aiplayerbotplayergotoownbot) | `0` | Enables `.bot goto`. |
| [`AiPlayerbot.PlayerGotoOwnBotCooldown`](#aiplayerbotplayergotoownbotcooldown) | `0` | Seconds between two `.bot goto` trips by one character. |
| [`AiPlayerbot.PlayerGotoOwnBotCostCopper`](#aiplayerbotplayergotoownbotcostcopper) | `0` | Copper charged for one `.bot goto` trip. |
| [`AiPlayerbot.RollBadItemsWithPlayer`](#aiplayerbotrollbaditemswithplayer) | `0` | Lets bots need-roll filler equipment instead of greeding it. |
| [`AiPlayerbot.SyncQuestForPlayer`](#aiplayerbotsyncquestforplayer) | `0` | Completes your copy of a quest when your bot turns it in. |
| [`AiPlayerbot.SyncQuestWithPlayer`](#aiplayerbotsyncquestwithplayer) | `0` | Completes a bot's quest when you turn it in. |
| [`AiPlayerbot.AltBots`](#aiplayerbotaltbots) | `0` | Lets one of your own alts keep playing when it leaves your party. |
| [`AiPlayerbot.AltBotsLogoutWithOwner`](#aiplayerbotaltbotslogoutwithowner) | `0` | Logs your alts that play on their own out when you log out. |

## Owned bots

A player logs one of their own characters in as a bot with `.bot add <name>`. It joins their party and follows them; `.bot logout <name>` sends it away. Both characters must be on the same Battle.net account, the player must lead the group (and the party must have room), and one player may run only a few at once (`TortoiseBots.Player.MaxBots`, default 4). See [Roster and character commands](../../play/commands/roster-and-hiring.md).

### `AiPlayerbot.SyncAltLevelToMaster`
Levels a bot in your group up to your level.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

While a bot is in your group, you are the group leader, and you are alive, the bot gains one character level per AI update until it matches your level (never past the server's maximum level). Each gain writes an `AltLevelSync` row to `bot_events.csv` when that log is enabled.

The bot must be in your group to benefit; a bot that is merely following you is not levelled.

</details>

## Follow and formations

### `AiPlayerbot.BoostFollow`
Lets a bot that has fallen far behind mount up and catch up.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When a follower is farther than `ReactDistance` (150 yd by default) behind its leader and is not mounted and not in combat, it asks the mount logic to mount up. It then rides until it is back at normal follow distance. This uses normal mounts and normal speed; it is not a speed cheat.

</details>

### `AiPlayerbot.DungeonFollowHoldBeforePacks`
Stops a follower before an unpulled pack in a dungeon.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Inside a dungeon or raid, with the bot out of combat and no stay or passive order, its leader more than 30 yards ahead, the bot walks the route to the leader itself instead of using the core follow. If an unpulled hostile creature stands on that route, the bot stops 3 yards outside its aggro radius and waits. It stays on until the leader is closer than 25 yards, the pack is gone, or the route changes.

While the leader is fighting, the route walk still brings the bot to the fight: the pack the leader fights is already pulled and never blocks, and only an unpulled pack whose aggro radius the route actually enters stops the bot. A tick that cannot start a move and has no pack to hold before is handed back to ordinary follow and combat movement.

While waiting it whispers its master once per pack, at most every 30 seconds: `Pack in the way: <name>. Waiting here - pull it or come back for me.` The check runs once per second and is suspended on a transport.

</details>

### `AiPlayerbot.DefaultFormation`
The idle formation bots take around the party leader.
**Default:** `chaos` · **Values:** `near`, `melee`, `queue`, `chaos`, `circle`, `line`, `shield`, `arrow`, `far` (also `default` = `near`, and `custom`) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

- `chaos`: a loose cluster with small random offsets, so bots do not stack.
- `near`: a tight circle inside melee reach.
- `melee`: follow positions keyed to the leader's target.
- `far`: holds the follow angle at a longer range.
- `circle`: an evenly spaced ring around the leader.
- `line`: a line abreast of the leader.
- `shield`: role-aware lines, tanks forward and the rest behind.
- `arrow`: an arrowhead behind the leader's facing.
- `queue`: a single-file column.

Each bot keeps this formation while it follows; a dungeon or raid can override it with `RaidFollowWedge`. A bot walks back to its slot when the leader moves 0.5 yd or more, or turns past about 45 degrees and the slot leaves the 1 yd settle band; smaller turns in place do not move the slot. "Update follow", the formation station, the pack hold and the stall rescue share one 5 yd dead zone.

</details>

### `AiPlayerbot.RaidFollowWedge`
Spreads instance followers behind the leader and makes stragglers walk the leader's path.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Inside a dungeon or raid, the chosen formation gives way to a `near` formation spread over a 150-degree arc directly behind the leader, so no slot is ahead of or beside the tank. The follow distance is `AiPlayerbot.RaidFollowDistance` (4 yd).

With more than ten followers the non-tank, non-healer bots use a second ring 3 yards further back; tanks and healers stay on the inner ring.

A follower more than 20 yards behind the leader, with neither in combat, walks the leader's recorded recent positions instead of the direct line to its slot, so stairs and corners are taken the way the leader took them. The open world keeps the configured formation.

</details>

### `AiPlayerbot.FollowOwnerSteps`
A follower repeats your jumps where the navmesh has no route to you.
**Default:** `0` (off until it has been checked live) · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Each follower of a real player keeps the last stretch of his way: a step every 3 yards while he runs, and every jump with where he left the ground, where he came down and how long he was in the air. Once a second, while his way has a jump in it and he is 8 yards or more away and more than 3 yards above or below the bot (or the bot's own last move found no route while he is 8 yards or more away or more than 3 yards above or below it), the bot asks the navmesh for a walking route to him. After two looks in a row with no route (none, a straight shortcut only, or a partial route that stops more than 4 yards short) it joins his way at the nearest step it can walk to, walks the steps one by one and makes his jumps. That is the run up the chains to Upper Blackrock Spire (a chain, a jump to the next, a jump onto the ledge), and any ledge with no walkway. The walk ends at his latest step; a bot that does not reach a step in 4 seconds, or comes down short of his landing, has lost the way and is left to `AiPlayerbot.CatchUpToOwner`.

The catch-up works in any movement mode (follow, wander or none) except a stay, guard or free the player gave the bot (a free bot is never brought back, unless the player has set it to follow again); the steps need the follow mode. It applies to free follow and to the followers of a player-led run. A bot-led run keeps its own summons and orders, and the lead bot of a player-led run walks the run's pulls, so neither is moved by it. With `AiPlayerbot.DungeonFollowHoldBeforePacks` on, neither this nor the catch-up works inside a dungeon, so the hold keeps its pack. It stops while he or the bot is in a fight, and it forgets his way on a taxi, a ship, a swim, a flying mount or a teleport. Just after he steps off a ship, the tram or a lift, the catch-up lands the bot on his own position for 30 seconds (the spot beside him can resolve to the water's bed or the floor under the station). The jumps are his own: a bot copies a jump he made, from the spot he took off, so the open-world and instance rule against automatic jumps (`AiPlayerbot.JumpWithPlayer`, `AiPlayerbot.JumpFollow` and the dungeon jump ban) does not apply to it. The rules come from Karrz's bots (credited in `NOTICE.md`).

</details>

### `AiPlayerbot.CatchUpToOwner`
A follower that still cannot reach you after 15 seconds is set down beside you.
**Default:** `0` (off until it has been checked live) · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Once a second each follower of a real player counts a look as "no way closer" when it is more than 40 yards from him, or more than 8 yards above or below him and more than 12 yards away, and has not come at least 3 yards closer than its best gap so far. A bot that gets closer, or comes within reach, starts the count again; a bot more than 100 yards away counts even while it walks closer (a long teleport of the player), unless it set a new best gap more than 2 yards under its smallest so far within the last 5 seconds (a gap that only swings back and forth does not count), and never over that distance for a follower of a player-led run inside a dungeon. Under 100 yards a dungeon follower that makes no progress may still be set beside the player, since he is out of combat and the spot is his own; with both keys off by default this is checked live first. After 15 such looks the bot is teleported to a spot beside him (the core's free spot next to him, behind him; combat and pet kept), at most once every 10 seconds. The count stops while the bot or he is in a fight, in the air, swimming, flying, on a ship or a taxi, being teleported or dead, and it never brings a bot from another map: the dungeon entry and the run's own summons do that.

It applies to free follow and to the followers of a player-led run (whose own summon of a straggler only fires while the player stands still). A bot-led run keeps its own summons, and the lead bot of a player-led run is not moved by it. The rule comes from Karrz's bots (credited in `NOTICE.md`).

</details>

### `AiPlayerbot.TeleportLandingFall`
Drops a bot to the floor after a teleport that ends in mid-air.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A player's client makes the character fall to the floor after the server moves it. A bot has no client, so a teleport that ends above the floor can leave it hovering. A known case is Jin'do's Banish in Zul'Gurub, which drops a character over the pit floor; melee bots then hovered there and never walked back into the fight.

With this on, every near teleport looks for the floor under its destination (navigation mesh and map floor); a floor taken from the map alone counts only within `AiPlayerbot.JumpHeightLimit`. The bot then plays the landing fall: it hovers for about the fall time plus a second, lands and carries on. A destination less than a yard above its floor does not fall, so an ordinary summon or revive is unaffected. Because it changes every near teleport, it is off by default.

</details>

## Maintenance and gear

### `AiPlayerbot.OwnedBotMaintenanceEnabled`
Enables the `.bot maintenance` command.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

`.bot maintenance <bot>` restocks the bot's class reagents, a healing potion (and a mana potion and dark rune for mana users), the class consumable (weapon oils for the casters by spec, sharpening stones and weightstones for warriors and paladins, the rogue poisons), level-fitting food and drink, the cloth bandages for its First Aid skill, its ammunition and a thrown weapon for warriors and rogues, repairs all equipped gear and saves the character. Everything is granted free; nothing is bought and nothing is taken from the bot's bags.

With this off the command answers that maintenance is disabled. An owner or a GameMaster may run it on an owned bot; random pool bots are refused.

</details>

### `AiPlayerbot.OwnedBotAutogearEnabled`
Enables the `.bot autogear` command.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

`.bot autogear <bot> [quality|ilvl]` equips a bot with better items from the same gear pool a new bot is geared from, choosing by its class and spec. It only upgrades: the replaced item goes to the bot's bags, or to its mailbox when the bags are full. An owner gears their own bots; a GameMaster may gear any bot. Pool bots, dead bots and bots in an active dungeon run are refused.

With this off the command answers that owned-bot autogear is disabled. Random pool bots are not geared this way.

</details>

### `AiPlayerbot.OwnedBotAutogearQualityCap`
Highest item quality `.bot autogear` may give.
**Default:** `2` · **Values:** `0` poor, `1` common, `2` uncommon, `3` rare, `4` epic, `5` legendary · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A quality named in the command is clamped to this ceiling. The default `2` keeps autogear to uncommon items.

</details>

### `AiPlayerbot.OwnedBotAutogearIlvlCap`
Highest item level `.bot autogear` may give.
**Default:** `0` (no cap) · **Values:** item level · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Limits candidate items to this item level or lower. `0` leaves the character level and the quality cap as the only limits; an item level named in the command is clamped to this ceiling.

</details>

### `AiPlayerbot.VariedCompanionGear`
Enables varied companion gear and `.bot regear`.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When on, a hire of a class and spec gets a kit drawn from the pieces that are as good as the best one: same quality, within four item levels and 92% of the stat score for the levelled kit, three item levels and 95% for a contract tier set. A per-bot guard keeps the summed item level within one average item level and the summed score within 4% of the unvaried kit, so companions of one class are no longer identical and none is clearly weaker.

- Applies to hire provisioning, `.bot autogear` and `.bot regear`; pool bots, real players' `.autogear` and the GameMaster `.tb gear set` stay deterministic.
- `.bot autogear` only replaces a worn piece at +10% or better.
- The two ring slots and the two trinket slots always hold different pieces: a piece the other slot took is not a candidate, and a slot whose tier piece went to the other slot takes the best remaining tier piece instead of keeping its levelled one.
- `.bot regear` redraws a contract slot that wears its tier item (a slot with no other candidate keeps its piece) and redraws the levelled slots the contract set cannot fill from the levelled pieces; it draws from a fresh salt on every call, and a replacement is only destroyed once the new piece is known to fit.
- The picks are stable across restarts (a hash of the bot's character id), so an automatic pass does not flip a companion's kit back and forth.

With this off every gear path behaves as before and `.bot regear` answers that varied companion gear is off.

</details>

### `AiPlayerbot.CompanionRegearCooldown`
Seconds before the same companion may be re-geared again.
**Default:** `300` · **Values:** seconds (`0` to `86400`; `0` no wait) · **Restart:** not needed (`.reload config` applies it)

<details>
<summary>How it works in detail</summary>

`.bot regear` stamps the wait after a run that checked the kit, not on a refusal (dead, in combat, in a dungeon run, not yours). GameMasters are exempt. The wait is kept in memory and forgotten on a restart.

</details>

### `AiPlayerbot.PlayerAutogearForAll`
Lets every player gear themselves with `.autogear`.
**Default:** `0` · **Values:** `0` GMs only, `1` every player on themselves · **Restart:** needed

<details>
<summary>How it works in detail</summary>

`.autogear [player name] <spec> [ilvl]` equips a real player from the same gear pool a spawned bot of that level gets, with the same scoring and limits. It only upgrades; replaced items go to the bags or the mailbox.

- `0`: only a GameMaster can run it, on any online player including themselves.
- `1`: every player can run it, on themselves only.

Characters on a challenge mode stay GM-only whatever this says. Bots are never geared by this command; owned bots use `.bot autogear`.

</details>

### `AiPlayerbot.OwnedBotSummonCooldown`
Seconds between two summons of the same bot: `.bot summon`, `.bot revive` (its own stamp) and the summon-on-invite.
**Default:** `300` · **Values:** seconds (`0` to `3600`; `0` no wait) · **Restart:** not needed for `.bot summon` (`.reload config` applies it)

`.bot summon` and `.bot revive` read this key from `worldserver.conf` or `worldserver.conf.d/tortoisebots.conf`; the summon-on-invite reads the engine's copy in `aiplayerbot.conf`, which needs a restart.

<details>
<summary>How it works in detail</summary>

`.bot summon <bot>` brings a bot to the caller. The caller must own that bot (a character on the same Battle.net account) or be the player who hired it; it need not be in the caller's party or raid, and a GameMaster may summon any bot. After a use the same bot cannot be summoned again for this many seconds, so it cannot be used in a loop. `.bot revive` counts the same number of seconds per bot on its own stamp. The summon-on-invite keeps its own per-bot stamp (a refused accept spends nothing).

</details>

### `AiPlayerbot.OwnedBotSummonWhenGroup`
Summons a bot to you when it accepts your party invite from the game client, if you are on the same map and farther apart than `AiPlayerbot.SightDistance`.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Only your own bot (an owned character) or a hire is summoned; pool bots never are. The five companion keys below govern the summon: all are off by default, and all are read at the engine's config load.

| Key | Default | What it opens |
| :--- | :---: | :--- |
| `AiPlayerbot.OwnedBotSummonAllowInCombat` | `0` | a summon while either of you fights (a reposition, never a free resurrection) |
| `AiPlayerbot.OwnedBotSummonAllowMasterDead` | `0` | a summon to a dead master (the bot arrives at your body) |
| `AiPlayerbot.OwnedBotSummonAllowBotDead` | `0` | a dead bot may be summoned |
| `AiPlayerbot.OwnedBotSummonRevive` | `0` | with the key above, the bot is raised at once (never inside a fight unless `AllowInCombat` is on) |
| `AiPlayerbot.OwnedBotSummonRepair` | `0` | the bot is fully repaired after it arrives (never inside a fight unless `AllowInCombat` is on) |

`.bot summon` applies the same six switches, so a server that turns them on gets them for the command and the invite alike.

</details>

### `AiPlayerbot.SummonAtInnkeepersEnabled`
Lets a bot beside an innkeeper summon you there when you use a summoning object, and lets a bot come to you when an innkeeper stands beside you.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The character that moves spends its hearthstone cooldown (item 6948, spell 8690). A missing hearthstone or one still cooling down refuses the route with a line from the bot (`You have no hearthstone`, `My hearthstone is not ready`). Meeting stones use the same routes without the hearthstone; see [Summon](../../play/commands/roster-and-hiring.md#summon).

</details>

### `AiPlayerbot.NonGmFreeSummon`
Gives a non-GameMaster the instant summon when a bot answers a summoning object, with no meeting stone or innkeeper needed.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Without it, a summoning object moves a bot only when a meeting stone or (with the key above) an innkeeper is involved. GameMasters are never limited by it. The bot must still be alive and out of combat.

</details>

### `AiPlayerbot.PlayerGotoOwnBot`
Enables `.bot goto <bot>`, which takes you to one of your own bots.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

`.bot goto <CharacterName>` is the reverse of `.bot summon`: you travel to the bot through the same shared teleport, so the map,
instance and entry rules and the refusal codes are the same. Going into a dungeon or raid needs the bot to be in your group and the
instance's own entry rule to pass. Only your own bots may be named (the same ownership `.bot summon` uses, plus a hire whose
recorded master you are), and a bot inside a running dungeon run is refused. The caller must be alive, out of combat, not on a taxi and not being
teleported, and the trip is never into or out of a battleground. Off by default because some servers see it as a free teleport.

</details>

### `AiPlayerbot.PlayerGotoOwnBotCooldown`
Seconds between two `.bot goto` trips by the same character.
**Default:** `0` · **Values:** seconds (`0` to `3600`; `0` no wait) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A trip stamps the caller only when it lands on its destination, so a refused trip costs no wait, and so does a trip the destination
turns away at the map load (the instance filled up or its encounter started in transit, and the server sends the caller to their home
bind instead). A GameMaster is not held by the wait. The wait is per character and lives in memory; a server restart forgets it.

</details>

### `AiPlayerbot.PlayerGotoOwnBotCostCopper`
Copper charged for one `.bot goto` trip.
**Default:** `0` · **Values:** copper (`0` to `1000000000`; `0` free, `10000` = one gold) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The fee is taken when the trip starts, before the teleport is asked for, so the landing always keeps exactly the amount the caller was
told: a balance that changes in between cannot shorten it. A landing the destination turns away at the map load returns exactly that
fee, by mail when the purse is too full to take the credit (the money cap). A caller who cannot pay is refused `poor` before anything
is taken. A second trip cannot start while the first is still in the air (`trip-pending`). A GameMaster pays nothing.

</details>

## Party loot and quests

### `AiPlayerbot.RollBadItemsWithPlayer`
Lets a bot need-roll equipment that is only filler for its slot.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Item scoring labels some drops as filler for the bot's spec. With this on, the bot rolls Need on them; with it off, a bot that has a real player master greeds them instead (a bot without a master still needs them). A real upgrade is always a Need roll regardless of this setting.

</details>

### `AiPlayerbot.SyncQuestForPlayer`
Completes your copy of a quest when your bot turns it in.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When a bot turns in a quest and its master is on the same quest (incomplete or failed), the master's copy is completed too.

</details>

### `AiPlayerbot.SyncQuestWithPlayer`
Completes a bot's quest when you turn it in.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When the master has a quest complete and the bot's copy is still incomplete or failed, the bot's copy is completed at its next turn-in. Bots then do not pick up quest items they no longer need.

</details>

## Alt-bots

### `AiPlayerbot.AltBots`
Lets one of your own alts keep playing when it leaves your party.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

It only applies to a character you logged in with `.bot add`: when it is kicked from your party, or the party breaks up, it drops your follow order and plays on its own with the free-bot kit (quests, grind, travel, food, loot, rolls). A GameMaster's `.tb ungroup` counts as leaving too. When the switch is off (the default) a kicked alt stays your companion, as before.

With `TortoiseBots.AltBots.LevelZone = 1` (the default, read at world startup and on `.reload config`) an alt that starts outside the zone band that fits its level is moved once to a graveyard of a zone that does: a zone whose average level is within 5 of the alt's, and a second look at 8 when no point within 5 could be used. The zone the alt stands in and every destination are rated the same way, from the server's own zone levels, so a town inside a fitting zone does not move it; a destination is used only when the server's loaded terrain places its graveyard inside the zone it is rated as. It never moves below level 10, in an instance or battleground (a release through the exit portal or the graveyard stays as it was, and the alt is not moved again after it), while a real player shares its group, in combat, while dead or teleporting, or into a zone that is the other faction's home; a guarded hostile town is skipped while `AiPlayerbot.AvoidHostileTowns` is on. The destinations are `forever/data/zones/alt-level-spots.csv`. `0` leaves the alt where it stands. The move happens once at the start, never per tick, and the alt then simply plays from there.

The character stays yours: its gear and bags are kept, it spends gold only on trainer spells, repairs and flight paths (never mounts, bags or respecs), never spends talent points, never uses the auction house, mail or guild bank, leaves its guild and PvP flag alone, abandons only quests it took itself while playing, and keeps 10 quest-log slots free for you. Strangers may give it combat orders; only your account may change anything else. While an alt plays it takes one random-bot pool slot (`TortoiseBots.Pool.TargetOnline`).

The session ends with a summary on `.bot logout`, on `.bot add` (it becomes your companion again without a relog) or when you log in on the character yourself. Everything is in memory: alts do not come back after a server restart.

</details>

### `AiPlayerbot.AltBotsLogoutWithOwner`
Logs your alts that play on their own out when you log out.
**Default:** `0` · **Values:** `0` they keep playing, `1` they log out with you · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With `0`, an alt keeps playing after your logout until you `.bot remove` it or the server restarts. Your next login prints one away line per alt (level, gold, quests, deaths, equipped upgrades, zone); `.bot alts` shows the same lines at any time. With `1`, each alt logs out at your logout, with its end-of-session summary in the server log.

</details>

## Raid and party chat calls

These keys live in `tortoisebots.conf` (`worldserver.conf.d/tortoisebots.conf`), not in `aiplayerbot.conf`, and `.reload config` applies them.

### `TortoiseBots.RaidChat.Enable`
Lets bots call out six group-useful mechanics in party and raid chat.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config`)

<details>
<summary>What is said, when, and the limits</summary>

The bots are silent by default (the module's chatter removal still rules): this is a narrow, opt-in exception. With the switch on, a bot in your party or raid sends exactly one line for each of these events:

| Event | Line (English) |
| :--- | :--- |
| A bomb debuff appears on the bot (Living Bomb, Burning Adrenaline, Mutating Injection, Emerald Rot, Detonate Mana) | `<spell> on me! Keep away from me.` |
| A creature charms the bot | `I'm mind controlled! Crowd-control me, don't kill me.` |
| The bot applied a polymorph, banish, shackle undead, sap or sleep | `<spell> on [icon]<target>. Don't break it.` |
| That crowd control ended sooner than the aura was due to expire (after diminishing returns), with the target alive and in combat | `<spell> on [icon]<target> broke!` |
| A dungeon or world boss died with the bot's group credited | `<boss> down.` |
| Every group member on an instance map is dead; a priest in Spirit of Redemption counts as lost | `Wipe. Release and run back.` |

Fear, stun, root, freezing trap and charm are not called out: they break by design or are placed before the pull. The bot never changes what it does because of a line; the feature only talks.

**Who hears it.** Only a party or raid that has at least one real player in the world. A bots-only group gets nothing, and a battleground or arena map gets nothing. A line goes only to the group members who are real players in the world and have not opted out; a player held in a battleground raid is not one of them, even though the server keeps their party reference. The line is sent as raid chat in a raid group and as party chat in a party, always in the common language. A player can stop the lines for themselves with `.bot raidchat off` (kept in RAM until the server restarts); a group where every real player opted out hears nothing.

**Limits.** Per bot one line per 8 seconds; the same bot, event and subject once per 30 seconds; per group a 3-second gap and at most 6 lines per minute; the same event and subject from any bot in the group once per 10 seconds, with a bomb counted per carrier so two bots carrying the same bomb both call it out; a wipe once per 120 seconds per group. Bomb and charmed calls skip only the 3-second group gap. A line the limits drop is never queued, so nothing arrives late.

</details>

### `TortoiseBots.RaidChat.Bombs`, `.Charm`, `.CrowdControl`, `.Boss`
Turn single triggers on or off.
**Default:** `1` each · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config`)

### `TortoiseBots.RaidChat.BotCooldownSeconds`, `.GroupGapSeconds`, `.GroupPerMinute`
The two gaps and the group cap: per-bot seconds (2-120), the shortest gap in a group in seconds (1-30), and the most lines in a group in any minute (1-30).
**Default:** `8` / `3` / `6` · **Restart:** not needed (`.reload config`)
