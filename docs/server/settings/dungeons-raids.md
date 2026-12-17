---
id: server-settings-dungeons-raids
title: Dungeon & Raid Settings
category: server
summary: "Settings for the run leader and for bot behaviour in dungeons: pulls and rests, retreats, charmed allies, threat lines, creature auras, the combat monitor and reach."
tags: [config, dungeons, raids, runs, hazards]
relates_to:
  - play-dungeons-and-raids
  - play-dungeon-reference
  - play-dungeon-run-leader
---

# Dungeon & Raid Settings

> Work in progress. These features are not officially released and not supported yet. Enable them at your own risk. Until the official release, bug reports and feedback about them are not handled through the issue tracker; ask in the project's Discord server (see the [README](../../../README.md)).

These settings shape how bots behave in dungeons and how the run leader paces a clear. They go in `aiplayerbot.conf`; see [How configuration works](../configuration.md). Commands are typed in game or in the server console with the `.tb` prefix, and the run leader's commands need Game Master rights.

Every value is read when the bot engine starts, so a change needs a server restart. A setting that this page does not list is not read by the ForeverCore build: writing it into the file changes nothing.

## Summary

| Setting | Default | What it does |
| :--- | :---: | :--- |
| [`AiPlayerbot.AvoidCreatureAuras`](#aiplayerbotavoidcreatureauras) | `1` | Bots keep out of permanent damaging creature auras and hazardous monsters. |
| [`AiPlayerbot.BombRunoutDistance`](#aiplayerbotbombrunoutdistance) | `30` | Yards a bomb carrier must be clear of the group before its debuff may be cured. |
| [`AiPlayerbot.BotAreaTriggers`](#aiplayerbotbotareatriggers) | *(empty)* | Allowlist of scripted area triggers a bot may start for its party. |
| [`AiPlayerbot.BotGossipNpcs`](#aiplayerbotbotgossipnpcs) | *(empty)* | Allowlist of NPCs a commanded bot may talk to for its gossip order. |
| [`AiPlayerbot.CombatMonitor`](#aiplayerbotcombatmonitor) | `0` | Per-fight combat numbers of every bound group for the dashboard. |
| [`AiPlayerbot.CombatTimeline`](#aiplayerbotcombattimeline) | `0` | The boss timeline in each fight record: health, target changes and watched auras. |
| [`AiPlayerbot.DungeonRunAuraGatedTargets`](#aiplayerbotdungeonrunauragatedtargets) | `0` | Bots without a row's aura leave the unit that needs it alone. |
| [`AiPlayerbot.DungeonRunAutoCc`](#aiplayerbotdungeonrunautocc) | `0` | The run leader marks crowd control on a pack from the spells the party really has. |
| [`AiPlayerbot.DungeonRunAutoCcAbove`](#aiplayerbotdungeonrunautoccabove) | `2` | Bodies a pull may bring before the automatic crowd control starts. |
| [`AiPlayerbot.DungeonRunAutoCcRisky`](#aiplayerbotdungeonrunautoccrisky) | `0` | The automatic crowd control may also use Fear and Scare Beast. |
| [`AiPlayerbot.DungeonRunCarrierHold`](#aiplayerbotdungeonruncarrierhold) | `0` | A cursed bot keeps its own Shade instead of switching to the raid's focus. |
| [`AiPlayerbot.DungeonRunCharmYield`](#aiplayerbotdungeonruncharmyield) | `0` | A charmed bot stops playing, and the party leaves charmed members alone; a damage-break possess is fought with direct damage, one attacker below 40 % and stopped below 30 % health. |
| [`AiPlayerbot.DungeonRunCureIgnoresThreat`](#aiplayerbotdungeonruncureignoresthreat) | `0` | Party cures and dispels are not held back by the damage threat limit. |
| [`AiPlayerbot.DungeonRunFightForward`](#aiplayerbotdungeonrunfightforward) | `1` | After a won fight the next pack close by is pulled from where the tank stands. |
| [`AiPlayerbot.DungeonRunFightWalkerWaitSec`](#aiplayerbotdungeonrunfightwalkerwaitsec) | `600` | The fight's progress ceiling does not count the time a member is still walking back from the graveyard. |
| [`AiPlayerbot.DungeonRunLightRest`](#aiplayerbotdungeonrunlightrest) | `1` | Before a small pull the party rests to light lines instead of the full ones. |
| [`AiPlayerbot.DungeonRunLinkedDeath`](#aiplayerbotdungeonrunlinkeddeath) | `0` | The run leader treats a "die together" group of boss units as one fight. |
| [`AiPlayerbot.DungeonRunMaxMinutes`](#aiplayerbotdungeonrunmaxminutes) | `180` | Time limit of a run (`0` = none). |
| [`AiPlayerbot.DungeonRunNearWipeStop`](#aiplayerbotdungeonrunnearwipestop) | `2` | Near wipes within the window that pause a run once the fight is over. |
| [`AiPlayerbot.DungeonRunNearWipeStopMinutes`](#aiplayerbotdungeonrunnearwipestopminutes) | `10` | The near-wipe stop's window, in minutes of running time. |
| [`AiPlayerbot.DungeonRunNearWipeStopParty`](#aiplayerbotdungeonrunnearwipestopparty) | `0` | `1`: a party run gets the near-wipe stop too; `0`: it never happens. |
| [`AiPlayerbot.DungeonRunPackClearMarginYd`](#aiplayerbotdungeonrunpackclearmarginyd) | `10` | The band around a pull step's radius in which a living unit still counts. |
| [`AiPlayerbot.DungeonRunPackClearRepulls`](#aiplayerbotdungeonrunpackclearrepulls) | `3` | Residue pulls a pull step may send before it pauses for a human. |
| [`AiPlayerbot.DungeonRunPlaceUnstick`](#aiplayerbotdungeonrunplaceunstick) | `0` | A bot whose path is cut off is put beside its master instead of staying stuck. |
| [`AiPlayerbot.DungeonRunPlayerLed`](#aiplayerbotdungeonrunplayerled) | `1` | Lets a player who leads his own party start a player-led run. |
| [`AiPlayerbot.DungeonRunPlayerLedAwayMinutes`](#aiplayerbotdungeonrunplayerledawayminutes) | `10` | How long the leading player may be away before the run stops. |
| [`AiPlayerbot.DungeonRunPlayerLedPullYd`](#aiplayerbotdungeonrunplayerledpullyd) | `40` | How close he stands to a pack or boss for the run to pull it. |
| [`AiPlayerbot.DungeonRunPullHealerFloor`](#aiplayerbotdungeonrunpullhealerfloor) | `20` | Under this mana percent the spent pull hold stops the run instead of pulling. |
| [`AiPlayerbot.DungeonRunPullHealerMana`](#aiplayerbotdungeonrunpullheelermana) | `40` | A pull waits while the party's lowest living healer is under this mana percent. |
| [`AiPlayerbot.DungeonRunPullHealerManaAfterDeath`](#aiplayerbotdungeonrunpullheelermanaafterdeath) | `70` | The line the next pull uses after a party member died. |
| [`AiPlayerbot.DungeonRunPullHealerWaitSec`](#aiplayerbotdungeonrunpullhealerwaitsec) | `90` | How long that hold may rest the party before it decides. |
| [`AiPlayerbot.DungeonRunPullHoldHealer`](#aiplayerbotdungeonrunpullholdhealer) | `1` | At a pull the run keeps each healer where it stands instead of letting it follow the tank in. |
| [`AiPlayerbot.DungeonRunLosPull`](#aiplayerbotdungeonrunlospull) | `0` | `1`: when a pull's ranged units stand back and shoot, the party steps out of their sight and holds until they come in. |
| [`AiPlayerbot.DungeonRunRetreatAt2Dead`](#aiplayerbotdungeonrunretreatat2dead) | `0` | `1`: with two dead in a losing fight the living pull back once. |
| [`AiPlayerbot.DungeonRunFightTetherYd`](#aiplayerbotdungeonrunfighttetheryd) | `30` | In a bot-only run's fight every member but the tank stays this close to the tank (the stand during a stand pull); `0` off. |
| [`AiPlayerbot.DungeonRunReturnWalkBackYd`](#aiplayerbotdungeonrunreturnwalkbackyd) | `60` | After a death, a party this far from the last reached point is walked back to it. |
| [`AiPlayerbot.DungeonRunReturnWalkBackIdleSec`](#aiplayerbotdungeonrunreturnwalkbackidlesec) | `30` | How long nobody moves before that walk back starts. |
| [`AiPlayerbot.DungeonRunReturnWalkBackTries`](#aiplayerbotdungeonrunreturnwalkbacktries) | `3` | Walk backs a step before the run pauses "walk-back failed"; 0 is off. |
| [`AiPlayerbot.DungeonRunReviveRouteReturn`](#aiplayerbotdungeonrunreviveroutereturn) | `1` | A member revived away from the party walks to the lead bot instead of following through unpulled packs. |
| [`AiPlayerbot.DungeonRunRouteReturnStallSec`](#aiplayerbotdungeonrunroutereturnstallsec) | `60` | A walking-back member with no progress toward the lead bot for this long is brought to it by teleport (bots only). |
| [`AiPlayerbot.DungeonRunRouteReturnFightCeilingSec`](#aiplayerbotdungeonrunroutereturnfightceilingsec) | `120` | A walking-back member in a fight of its own gets the tank instead of a pause; the run waits this long with the enemy losing no health. |
| [`AiPlayerbot.DungeonRunRouteReturnFarYd`](#aiplayerbotdungeonrunroutereturnfaryd) | `30` | A revived member starts the walk to the lead bot only this far from it (or at the entrance). |
| [`AiPlayerbot.DungeonRunResumeLiveGate`](#aiplayerbotdungeonrunresumelivegate) | `1` | The first move after a resume or a wipe return does not walk the party into a live pack: it pauses and names the pack. A safety fix, on by default. |
| [`AiPlayerbot.DungeonRunStandPullLeash`](#aiplayerbotdungeonrunstandpullleash) | `1` | Once a stand-pull row's pack is engaged the tank is walked back to the stand and held there, so the pack comes to the party, and never chases toward the next packs. |
| [`AiPlayerbot.DungeonRunStandPullLosPause`](#aiplayerbotdungeonrunstandpulllospause) | `0` | A stand-pull row whose stand cannot see the pull's unit may step the tank up to 8 yd off the stand for the sight; farther (or no point on the way seeing it) the pull pauses, and `1` pauses on any step off. |
| [`AiPlayerbot.DungeonRunStallGuards`](#aiplayerbotdungeonrunstallguards) | `0` | A walk the party never moves on, or a partial route it keeps looping, is given up with a pause once the walk's own retries, stand-in search and rescues have failed. |
| [`AiPlayerbot.DungeonRunTauntGate`](#aiplayerbotdungeonruntauntgate) | `0` | A tank does not taunt a unit that needs an aura it does not carry. |
| [`AiPlayerbot.DungeonRunThreatSuccessorKeepsAway`](#aiplayerbotdungeonrunthreatsuccessorkeepsaway) | `0` | A cursed tank still counts as on the boss for the threat line. |
| [`AiPlayerbot.DungeonRunThreatSuccessorNotHolder`](#aiplayerbotdungeonrunthreatsuccessornotholder) | `0` | The threat line is drawn against the tank the boss is not hitting. |
| [`AiPlayerbot.DungeonRunThreatSuccessorStrict`](#aiplayerbotdungeonrunthreatsuccessorstrict) | `0` | The white-damage stop on the threat line holds until the bot drops well below it. |
| [`AiPlayerbot.DungeonRunWalkBackAfterWonFight`](#aiplayerbotdungeonrunwalkbackafterwonfight) | `0` | `1`: after a won fight the party walks back to the stand (the old way). |
| [`AiPlayerbot.RaidReactions`](#aiplayerbotraidreactions) | `0` | Every bot reacts to raid hazards: traps, bombs, dragon breath, spread and Four Horsemen marks. |
| [`AiPlayerbot.RaidTankHealerAssist`](#aiplayerbotraidtankhealerassist) | `0` | A second healer on a tank helps injured raid members while the tank is safe. |
| [`AiPlayerbot.RangedReachHoverTarget`](#aiplayerbotrangedreachhovertarget) | `0` | A ranged damage dealer closes under a hovering boss inside a dungeon. |

## Settings

### `AiPlayerbot.AvoidCreatureAuras`
Keeps bots out of the permanent damage aura of a few creatures.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Three creatures carry a keep-out ring (a fourth, below, is a mine):

| Creature | Where | Keep-out | Tanks |
| :--- | :--- | :---: | :--- |
| Creeping Sludge | Maraudon | 8 yards | may stand inside while fighting |
| Living Poison | Naxxramas | 10 yards | no exception (one hit is lethal) |
| Sand Vortex | Ruins of Ahn'Qiraj | 8 yards | no exception (a slowed tank cannot anchor the boss) |

- Bots step out of the ring, and a path or a landing point keeps 1 yard more, so a bot does not walk back to the rim.
- Gap-closer abilities (Charge, Intercept, Feral Charge and the like) refuse a landing point inside the ring.
- A bot held outside the creature for 3 seconds sets it aside for 30 seconds and fights something else.
- The ring wins over a dungeon run's leash walks: a stand-pull walk back or a fight-tether walk whose end point lies inside the ring is not made,
  a member held at a point inside it is released, so it casts from where its own step-out put it, and a stand-pull walk whose
  end point lies inside the ring ends at the ring's edge instead (never inside it, and never past the stand's leash). A walk the leash
  shortens to the stand's edge is kept out of the ring as well: if that edge point would stand inside one, the member holds
  (`AiPlayerbot.DungeonRunFightTetherYd`).
- During a stand pull a leashed member keeps 2 yards more than the row's own keep-out from every ringed unit (the pulled pack's auras
  overlap the stand there): it steps out to that clear point, and every leash walk or hold point stays outside it. Outside a stand pull
  (the fight tether included) a walk keeps the row's own radius. The point a member steps out to must stand on the walkable mesh, on a
  floor within 2 yards of its feet and in its sight, within 10 yards of the stand, and no nearer to a unit nobody has pulled than the
  member's own spot. The search tries each heading with those checks, so a landing that fails one is passed over for the next; with none
  of them it holds where it stands. While a stand pull's leash holds a member in combat, that step-out is
  the only one that moves it: the plain step-out of a ringed creature (the AoE avoidance action) leaves the member to it, so a leashed
  member is never walked out of the stand's bound or through an idle pack's reach by it, and passing that ring over never hides another
  hazard in the same scan (a mine, a ground cloud or a spin), wherever the hazard stands in the list.
- An explicit attack order on that creature is never refused and never set aside.

- Gnomeregan's Dark Iron Land Mine (a hostile creature the Dark Iron Agents summon at their feet; it arms for about 11 seconds, then blows up on any player within 10 yards) is given a keep-out ring of the core's 10-yard trigger plus both units' combat reaches plus 1.5 yards (roughly 13 to 14 yards for a player beside a mine), because the core's range check adds the two reaches. Every bot but a tank in combat steps out of its ring; the tank holds its pack until the walk out of the ring fits in the arming time left (about 2.5 seconds at normal run speed), then steps out before the mine can fire, dragging its target along. No landing point of a step-out is inside another mine's ring, and neither the stand-pull leash nor the fight tether walks a member to a point inside a live mine's ring. follow and chase hold outside a live mine's ring when the bot or its goal stands on that mine's level, and the stand-pull walk is judged by the route it really takes (the navmesh path, or the straight line when none is found), so a walk out of a ring is never refused. Unlike the creatures above, the mine is still an ordinary target. A leash or tether walk already under way is checked again twice a second: a mine that appears on its way, or a re-path after a root, stops the walk.

Off: bots treat the creatures like any other mob.

</details>

### `AiPlayerbot.BombRunoutDistance`
How far a bomb carrier must be from the group before its bomb debuff may be cured.
**Default:** `30` · **Values:** yards · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Some debuffs drop a damaging cloud where they end (Mutating Injection in Naxxramas). Before a cure removes one, the party waits until its carrier stands at least this many yards from the nearest group member, so the cloud lands away from the group. A boss-tactic `clear` row that names its own distance overrides this value for that fight.

</details>

### `AiPlayerbot.BotAreaTriggers`
Allowlist of scripted area triggers a bot may start for its party.
**Default:** *(empty)* · **Values:** comma-separated area-trigger ids; empty starts none beyond a run's own trigger steps · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A bot has no game client, so it never tells the server that it walked into a scripted area trigger, and an event gated behind one never starts for an all-bot party. Inside a dungeon (not a raid), a grouped, living bot checks its map's triggers twice a second. For one on this list whose script exists, the module runs the core's own trigger script as the bot entered it: once per entry, and again only after the bot leaves and walks back in. Before it runs the script it asks what a player's client message goes through: the bot must be inside the trigger in its own phase and shape (the core's `IsInAreaTrigger`), and the trigger's client-triggered conditions must pass.

- A trigger script can spawn guards, start an arena or move the party. Off by default; read the script before adding its id.
- The party must be clearing on purpose: a bot bound to a remote commander (every run-leader party is), or one with a player within 40 yards. A follower that runs ahead of its player cannot start an event alone; the player's own client starts it on arrival.
- A script that refuses is retried every 2 seconds while the bot stays inside. Zul'Farrak's `at_zumrah` returns false until the boss is close enough, so a refused try keeps waiting for the pull.
- One event per instance: once a trigger's script has run, no bot starts it again in that instance, and the core's record of a one-shot trigger a player's own script already ran is honoured too. A new instance starts empty. For a trigger the core does not record (Zum'rah's included), a player who walks in first still fires it through their own client; the script's own guard is what keeps that second entry harmless.
- Each dispatch writes one line at the default log level: `TortoiseBots: <bot> fires area trigger <id> (map <map>, instance <instance>).` It appears in the server console and `Server.log`; with `AiPlayerbot.BotLogFile` set (see [Logging](logging.md#aiplayerbotbotlogfile)) the bot lines go to that file instead. Nothing is written while a bot stands in a trigger without a new dispatch, so the lines count the fires.
- Instance entrances and exits, taverns and battleground entrances are never started this way.
- Zul'Farrak: `962` is `at_zumrah`, which turns Witch Doctor Zum'rah hostile. With `AiPlayerbot.BotAreaTriggers = 962`, an all-bot party walking into the amphitheatre starts the event.

A run leader's plan can arm its own trigger: a `move` or `move_direct` step whose `entry` names an area trigger starts it for the run's bots, listed or not. The run records it as fired only when the script actually ran, so a refusal leaves it armed for a retry. The shipped Zul'Farrak plan names `962` on the walk in (a later migration sets the entry on the plan's row), so a run needs no allowlist edit there.

</details>

### `AiPlayerbot.BotGossipNpcs`
Allowlist of creature entries a commanded bot may talk to.
**Default:** *(empty)* · **Values:** comma-separated creature entries; empty refuses every gossip order except a run's own current gossip step · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A gossip option runs the NPC's script, which can spend money, hand over items or teleport the party. List only NPCs whose script you have read.

- Audited: `7604` Sergeant Bly and `7607` Weegli Blastfuse, so `7607,7604` allows both.
- A run's own gossip step is always allowed, by its own entry.
- Any other order is refused with `not-allowed`.

See [the gossip order](../../play/commands/commander.md#bot-cmd-gossip).

</details>

### `AiPlayerbot.CombatMonitor`
Collects per-fight combat numbers for the dashboard.

**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Numbers of every bound group:

- casts, damage, healing and overheal, damage taken, deaths with the killing hit, debuff uptime
- live damage and healing hit events on `COMBAT_EVENTS` (TortoiseBots.Dashboard.LiveHits, on by default): merged per source, target and heal flag over the 100 ms drain, at most 48 per group per drain, biggest amounts kept; live-only and not in the finished fight record
- casts made in the 3 seconds after a fight ends are listed apart
- a fight shorter than 5 seconds is not recorded
- each finished fight is sent twice (a lost datagram is deduplicated by the dashboard)
- up to 500 different creatures are followed per fight; past that the rest counts in the record's `dropped` number (which stops at 4096)
- a rolling 10-second window rides the dashboard's commanders update

It needs the dashboard feed: `TortoiseBots.Dashboard.Enable = 1` (the default) and an open dashboard socket.

</details>

### `AiPlayerbot.CombatTimeline`
Adds the boss timeline to each finished fight record, so a fight can be replayed against the boss's health and its targets.

**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Needs [`AiPlayerbot.CombatMonitor`](#aiplayerbotcombatmonitor). The fight record gains three lists, times in ms since the fight's start:

- `boss_hp`: the boss's health each 2 seconds (one decimal); at most 600 samples.
- `victims`: one row per change of the boss's target, with the unit and whether it was a tank, healer, damage dealer, a player, a pet or nobody; at most 400 rows.
- `auras`: an apply or a remove of a watched aura on a bot of the group; at most 1000 rows.

Past a cap the oldest row is dropped. The watched spells are the rows of the world table `ai_combat_aura_watch` (read once at startup), never spell ids in code. The Forever build ships no rows for that table, so on a stock database the timeline records no aura rows and the module logs one warning at startup; add rows to watch auras.

</details>

### `AiPlayerbot.DungeonRunAuraGatedTargets`
Leaves a unit that a boss-table row gates behind an aura to the bots that carry that aura.

**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Some creatures take damage only from a player who carries a certain aura (Jin'do's Shade of Jin'do needs Delusions of Jin'do). With this on:

- a bot without the aura does not pick such a unit as a target, and sends no pet at it
- its direct damage spells and damage-over-time spells skip it
- an attack order on it is answered `immune to my damage without its aura`
- a healer weighs a group member that such a unit is hitting higher

Off: bots target it like any other creature and their damage is wasted.

</details>

### `AiPlayerbot.DungeonRunAutoCc`
The run leader marks crowd control on a pack from the spells the party really has.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With this on, a pull that brings more bodies than `AiPlayerbot.DungeonRunAutoCcAbove` is marked before it: the run picks the pack's most dangerous units (casters and healers first, then the plan's `cc_always`/`cc_priority` rank) and orders the spell a free member of the party actually knows. In the fight it marks a joiner while more than the threshold of units are still unheld.

The families are the mage's Polymorph, a priest's Shackle Undead, a warlock's Banish, a druid's Hibernate, a warlock's Seduction while its succubus lives, a paladin's Repentance, and, only with `AiPlayerbot.DungeonRunAutoCcRisky`, Fear and Scare Beast. A rogue's Sap needs a real player as its master, which a bot-led run does not have, so it is not ordered there. A hunter's Freezing Trap is never an automatic pick (a trap only freezes a mob that walks onto it); the hunter's class row still uses a mark a player or the plan set.

Only elite units are candidates, plus any unit the plan lists in `cc_always`/`cc_priority`; a unit the plan lists in `cc_never` is never marked. The pull target, the tank's own target, the party's focus, a unit the boss tactics kill first (or must die together with) and a unit the party has dotted are left alone, as is a unit that already carries a hold or whose spawn comes back within a minute. A unit may be more than three levels over its bot's, in which case another bot is tried. The order names its family, so only that class row casts on the mark; the run records the icon and clears its own icons and the bots' marks when the run ends.

Off: the run uses only the plan's own crowd-control rows, and no automatic mark is placed.

</details>

### `AiPlayerbot.DungeonRunAutoCcAbove`
How many bodies a pull may bring before the automatic crowd control starts.
**Default:** `2` · **Values:** `2` to `40` (`2` marks a pack of 3 or more) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Crowd control starts above this number, counting only the bodies that are not trivial non-elite trash. A plan row's own `max_bodies`, where it is lower, is the ceiling instead. Reads only while `AiPlayerbot.DungeonRunAutoCc` is on.

</details>

### `AiPlayerbot.DungeonRunAutoCcRisky`
The automatic crowd control may also use the fear families.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The fear families (Fear, Scare Beast) send the mob running. They are used only when no other family has a free bot, and only while the unit has 35 yd of clear room to the nearest creature outside its pack, so the fear does not wake another pack. Reads only while `AiPlayerbot.DungeonRunAutoCc` is on.

</details>

### `AiPlayerbot.DungeonRunCarrierHold`
A bot cursed by Delusions of Jin'do keeps fighting its own Shade of Jin'do instead of following the raid's focus target.

**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

While the bot carries the aura and the Shade it is on needs that aura, the "dps assist" target does not pull the bot to the skull. A hostile player always wins over the hold, and a bot without the aura is unaffected.

</details>

### `AiPlayerbot.DungeonRunCharmYield`
A bot a creature charms stops playing, and the party leaves a charmed member alone; a damage-break possess is fought with direct damage, one attacker below 40 % and stopped below 30 % health.

**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

- A bot charmed by a creature (Hakkar's Cause Insanity) skips its whole update: the charmer drives it.
- No attack, pet attack, interrupt or spell lands on a charmed group member, and an attack order on one is refused.
- Pets are set passive while a charmed member is up, and their stance is restored when the charm ends.
- A charm cast by a player keeps the old behaviour.
- Baroness Anastari's Possess 17244 is the exception: a possessed member is attacked with direct single-target damage
  only (no area damage, crowd control, interrupt, pet attack, damage-over-time, channeled spell or execute-type
  finisher); below 40 % health only one damage dealer attacks it — the same pick for every bot, from the group
  alone: a melee non-rogue (warrior, paladin, shaman), else a wand user, else a hunter, else a rogue, never the tank
  or a healer — and it only auto-attacks (melee swings, Shoot, Auto Shot), no spell or ability. Below 30 % the
  attack stops. With no eligible damage dealer nobody attacks it below 40 % and the party stays on the boss.
  Damage-over-time procs from allowed hits (Deadly Poison, Deep Wounds, Ignite) can still tick on it. Healers stay
  off it, the tank keeps the boss, and its health loss counts as run fight progress. This happens whether the
  setting is on or off.

Off: the general charm hold is off, except the damage-break Possess 17244 rule above.

</details>

### `AiPlayerbot.DungeonRunCureIgnoresThreat`
Party cures and dispels are not held back by the damage threat limit.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Heals are never held by the damage threat limit. With this on, a cure or a dispel is exempt too, so a decurse on the tank goes out at the threat level where a damage spell would be refused. Off: a cure can be held back, except that a healer's own party cure (a holy priest's Dispel Magic on a party member) is never held, with this on or off. A shadow priest, mage or other non-healer keeps the limit.

</details>

### `AiPlayerbot.DungeonRunFightForward`
After a won fight the run pulls the next pack close by from where the tank stands.
**Default:** `1` · **Values:** `0` the plan's moves as written, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The next pull may come from the tank's position when:

- the pack's point is within 30 yards of the tank,
- the steps between are plain moves (no exact point, no launch step, no direct move), at most 4 of them,
- the pack is not an ambush and was not left uncleared,
- and the straight line to it passes no other living pack.

Off: each pull starts from its own stand in the plan.

</details>

### `AiPlayerbot.DungeonRunFightWalkerWaitSec`
The fight's progress ceiling waits for a member that is still walking back from the graveyard.
**Default:** `600` · **Values:** `0` off (the ceiling counts that time as before), otherwise seconds · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A fight that lasts more than 180 s with no engaged unit losing hp in the last 60 s pauses the run. After a wipe the revived members walk back from the
graveyard (in Dire Maul East 600 yd) while the rest stand at the pack, and that clock used to run out before they arrived. While a member that came back
alive is still farther than the gather distance from the lead bot and the run is bringing it back, that time is not counted against the ceiling, for at
most this many seconds in one fight; a member that never comes is then left to the ceiling and to the return's own pauses. The same time is not counted
while no living member stands within 40 yd of any engaged unit (the fight is left open by units nobody is near yet), or while the full wipe's return is
still owed, and the revive after a full wipe starts the fight's clock over. Only the ceiling gets the
allowance: the fight's own clock keeps running, so the wipe level's regroup and stop, the raid guard's re-arm and the boss and hold caps are on time. A party
at the wipe level (three dead), a raid and a run with a real player get none.

</details>

### `AiPlayerbot.DungeonRunLightRest`
Before a small pull the party rests to the light lines only.
**Default:** `1` · **Values:** `0` the full lines everywhere, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The light lines are 60% health, 50% healer mana and 25% mana before a pull (35% healer mana with no fight ahead), up to 75/60/45. Before a boss, a scripted event or a big pull the party always rests to the full lines.

</details>

### `AiPlayerbot.DungeonRunLinkedDeath`
The run leader treats a "die together" group of boss units as one fight.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With this on, the run leader reads the linked-death groups from the world database's boss-tactic rows. It reports the group's units together by health, records which of them fall and when, and never sends a straggler pull at one member alone: the group is fought together.

The Forever SQL creates the boss-tactic table but ships no rows for it, so on a stock database there is nothing to group. Other boss-tactic rows still do nothing here; see [Not on ForeverCore yet](#not-on-forevercore-yet).

</details>

### `AiPlayerbot.DungeonRunMaxMinutes`
How long a run may last before it ends by itself.
**Default:** `180` · **Values:** minutes; `0` = no limit · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The limit ends the run like a stop, so a fight in progress is not cut off. The end note names the limit.

</details>

### `AiPlayerbot.DungeonRunNearWipeStop`
How many near wipes within the window pause a run once the fight is over.
**Default:** `2` · **Values:** `0` off, `1`-`10` events · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A pause keeps the binding and the plan; `.tb run resume <leader>` goes on. This only happens in a party run with [`AiPlayerbot.DungeonRunNearWipeStopParty`](#aiplayerbotdungeonrunnearwipestopparty) on: on the ForeverCore build a raid run gets it whenever `AiPlayerbot.DungeonRunRaid` lets the raid start, and a party run only with that party key on.

</details>

### `AiPlayerbot.DungeonRunNearWipeStopMinutes`
The near-wipe stop's window, in minutes of running time.
**Default:** `10` · **Values:** `1`-`60` minutes · **Restart:** needed

Only read while [`AiPlayerbot.DungeonRunNearWipeStop`](#aiplayerbotdungeonrunnearwipestop) is not `0`.

### `AiPlayerbot.DungeonRunNearWipeStopParty`
Whether a party run gets the near-wipe stop.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

A run cannot be a raid on the ForeverCore build, so `0` means the near-wipe stop never happens.

### `AiPlayerbot.DungeonRunPackClearMarginYd`
The extra band around a pull step's radius in which one of its living units still counts as left behind.
**Default:** `10` · **Values:** `0` no extra band, any number of yards up to `30` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A pull step is done only when none of its creatures stands within the step's radius plus this band (a unit hovering above the centre counts at any height), and none of its own plan spawns stands alive, hostile and attackable for more than 60 s without having fought the step: a spawn the step's fight engaged is held and pulled again like a unit, and a patrol-role spawn or one the read classifies as Left never holds. A patroller the wait gave up on, a unit pulls passed and one given up as out of reach (a pullback refused unreachable included) never hold the row. A spawn the fight never engaged holds the row for at most 60 s, then the row clears naming the entry and spawn id it left behind. A unit of the step's own entry left alive within 40 yd of the pull point and not fled counts whatever this key says: it is the row's own pack, not another row's. A leftover is pulled again up to [`AiPlayerbot.DungeonRunPackClearRepulls`](#aiplayerbotdungeonrunpackclearrepulls), otherwise the run pauses and names it with its health percentage (`pack left alive: 6212 13% ...`) so a human sees what was skipped.

</details>

### `AiPlayerbot.DungeonRunPackClearRepulls`
How many residue pulls a pull step may send before it pauses for a human.
**Default:** `3` · **Values:** `1`-`10` pulls · **Restart:** needed

Read on every pull step: the row's own 40 yd rule holds with [`AiPlayerbot.DungeonRunPackClearMarginYd`](#aiplayerbotdungeonrunpackclearmarginyd) at `0` too. The same budget covers a survivor of the step's own fight that the pull read no longer lists (one that leashed home): each re-pull goes to it where it stands, and at the cap the run pauses naming its entry, handle and health. A re-pull of it refused as unreachable is a residue pull refused: the unit is left for the step (named in the clear note), the pull is given back, and the row clears as it would without the hold.

### `AiPlayerbot.DungeonRunPlaceUnstick`
Puts a bot whose path is cut off beside its master instead of leaving it stuck.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

In a dungeon run (a run started with `.tb run start`), a bot whose moves have failed to start for 10 seconds because it stands on a disconnected piece of the map's walkable ground is put beside its master, keeping its combat state and its pet; a stranded pet comes along. A bot that can still walk out is never moved. The bot lands at the nearest safe spot beside its master (or on the master's own spot): never in water or lava, never behind a wall or over a ledge, and never farther from the master than the game's own spot-beside distance (about 8 yards on the flat); when no such spot exists it stays where it is. It does nothing while the master is in combat (the bot is not put into his fight or toward the next pack), for a party that is not in a dungeon run, and it tries at most once every 30 seconds. Off: the bot keeps failing those moves.

</details>

### `AiPlayerbot.DungeonRunPlayerLed`
Lets a player who leads his own party start a player-led run.
**Default:** `1` · **Values:** `0` refused, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The start is `.tb run start <tank> <plan> lead=player`, typed by the player who leads the party. He walks wherever he likes; the run reads where he stands and its tank pulls the plan's open pack or boss near him. The run never orders a walk.

`0` refuses the word with `disabled` and ends a player-led run already going on the next tick. Without `lead=player` a run is bot-led, as always.

</details>

### `AiPlayerbot.DungeonRunPlayerLedAwayMinutes`
How long the leading player of a player-led run may be off the plan's dungeon, or dead, before the run stops.
**Default:** `10` · **Values:** `1`-`60` minutes · **Restart:** needed

Only read while [`AiPlayerbot.DungeonRunPlayerLed`](#aiplayerbotdungeonrunplayerled) is `1`.

### `AiPlayerbot.DungeonRunPlayerLedPullYd`
How close the leading player of a player-led run stands to a plan pack or boss for the run to pull it.
**Default:** `40` · **Values:** `5`-`100` yards · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The pick is the nearest open pack or boss step within this distance, on the same floor and team, with a walk no longer than 1.5 times the straight line. It pulls when he stands still near his bots. Read only while [`AiPlayerbot.DungeonRunPlayerLed`](#aiplayerbotdungeonrunplayerled) is `1`.

</details>

### `AiPlayerbot.DungeonRunPullHoldHealer`
At a pull the run keeps each healer where it stands.
**Default:** `1` · **Values:** `0` the healer follows as before, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When the run's own `pull` or `pullback` goes out, every party healer is held on the spot it already has, under the pull's own hold and release (the same
one the damage bots get), and heals only. It is held only while the tank is within 30 yd of it and in its sight, and let go the moment either fails, so a
healer is never left standing beyond heal range of the fight. Without this the healer follows the tank into the pack.

</details>

### `AiPlayerbot.DungeonRunPullHealerMana`
A pull waits while the party's lowest living healer is under this mana percent.
**Default:** `40` · **Values:** `0`-`100` percent (`0` = off) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Before its `pull` or `pullback`, and on the walks back and hop pulls, the run sends the party `rest` and waits until the lowest living healer reaches this
line. The rest is the gate's own: it ends at the line, not at the full rest lines. The hold has its own clock
([`AiPlayerbot.DungeonRunPullHealerWaitSec`](#aiplayerbotdungeonrunpullhealerwaitsec)) and its own floor
([`AiPlayerbot.DungeonRunPullHealerFloor`](#aiplayerbotdungeonrunpullhealerfloor)).

The pull also waits for a healer within 30 yards of the tank in its line of sight. A healer in reach with no sight of the tank is walked to it by its own path
4 seconds after the gather starts, again every 8 seconds, at most three times a pull.

A raid run keeps its own healer rules and is never held by this gate; a body pull is a fight already on and never waits.

</details>

### `AiPlayerbot.DungeonRunPullHealerManaAfterDeath`
The healer mana line the next pull uses after a party member died.
**Default:** `70` · **Values:** `0`-`100` percent (`0` = off) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A tick with a dead party member raises the line to this one for the next pull, so a pack after a death is not pulled on the mana the fight just spent. The
dead member's recovery or the run's wipe back-off usually rests the party past it already, in which case the pull goes out with no extra rest. The line goes
back to [`AiPlayerbot.DungeonRunPullHealerMana`](#aiplayerbotdungeonrunpullheelermana) when that pull goes out or the step changes. A player who resumes the run after the pause the gate itself made lets its
current pull go out below the line; a resume after any other pause keeps it.

</details>

### `AiPlayerbot.DungeonRunPullHealerWaitSec`
How long the pull's healer mana hold may rest the party before it decides.
**Default:** `90` · **Values:** `0`-`600` seconds (`0` = decide at once) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When the wait runs out, the pull goes out anyway if the healer reached
[`AiPlayerbot.DungeonRunPullHealerFloor`](#aiplayerbotdungeonrunpullhealerfloor); the note says the gate was spent and names the healer and its mana. Below
the floor the run stops and names the healer instead, since a pull on that little mana is what the gate exists to prevent. Rest or revive the healer, then
`.bot run resume`.

</details>

### `AiPlayerbot.DungeonRunPullHealerFloor`
The mana percent under which the spent pull hold stops the run instead of pulling.
**Default:** `20` · **Values:** `0`-`100` percent · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Read only when [`AiPlayerbot.DungeonRunPullHealerWaitSec`](#aiplayerbotdungeonrunpullhealerwaitsec) runs out with the healer still under the line. Above or
at the floor the pull goes out with a "gate spent" note; under it the run pauses naming the healer. `0` never pauses.

</details>

### `AiPlayerbot.DungeonRunFightTetherYd`
In a bot-only dungeon run's fight, how far from the tank (the stand during a stand pull) a member may stand.
**Default:** `30` · **Values:** yards, `0` off · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Every member except the tank is held to this distance of the tank while the tank or the member is in combat. Ranged members and healers always; a healer also stays within its heal range of the living tank and in line of sight of it. A melee member is held only while the unit it chases runs from the fight. A member past the bound stops chasing or kiting and is walked back to a point inside it, every two seconds for as long as it stays out; a cast under way finishes unless the member is more than 8 yd past the bound. A unit the member would have to leave the bound to reach is not picked, and a hunter's kite or a flee lands inside it. A follow is measured where it would walk (the formation slot beside the unit it follows), not at that unit, so a unit standing inside the stand does not take its follower out past it. When a pack sits on the route that follow would take, a guarded walk to the same slot replaces it: the member takes up its slot (or holds where it stands when that route is refused too), never the point on the target's near side, and a route the engine re-plans is checked as soon as it appears instead of on the next quarter-second read. While a stand pull's leash is armed the stand is the anchor; once it is gone or the tank's hold on the stand was released, the tank, or where the tank fell. A walk back that makes no headway (a wall or another floor between) heads straight for the tank, ending 5 yd short of it, and after six such walks the member is left to its own movement for 10 s; a unit a member was walked back from is no pick for it for 8 s unless it can shoot it from where it stands. A healer with a living tank is held to the tank (its heal range and sight), not to the stand. A walk back waits while the member stands in, or would end in, an active hazard. The stand-pull leash is tighter and goes first. Parties with a real player, player-led runs, boss-tactic movement and a revive's run back are left alone. See [Fight tether](../../play/dungeon-run-leader.md#fight-tether).

</details>

### `AiPlayerbot.DungeonRunReturnWalkBackYd`
After a member died at a step, a party this far from the last reached point is walked back to it.
**Default:** `60` · **Values:** yards, `0` off · **Restart:** needed

<details>
<summary>How it works in detail</summary>

After a graveyard return the party can fight trash on its way and end up standing far off the route with the step going nowhere (Maraudon, 280 yd off).
Once a member has died at the step, and every fight is over, and nobody in the party has moved for
[`AiPlayerbot.DungeonRunReturnWalkBackIdleSec`](#aiplayerbotdungeonrunreturnwalkbackidlesec), and the lead bot stands farther than this from the way between the last
point the run reached (the point the walk back goes to) and the step's own point, the run regroups and walks the party back to that
point as it does after a wipe. A party that fell mid-way on a long leg and stands on that way is not walked back. It does not act while a member is still
walking back from the graveyard, while the party rests, gathers, waits for a pull, holds, escorts or waits, with a real player in the party, or in an
event. Arriving within this distance ends it. After [`AiPlayerbot.DungeonRunReturnWalkBackTries`](#aiplayerbotdungeonrunreturnwalkbacktries) walk backs
at one step the run pauses with `walk-back failed: <yd> yd from step <n>`; only your own `.bot run resume` gives it fresh tries.

</details>

### `AiPlayerbot.DungeonRunReturnWalkBackIdleSec`
How long nobody in the party moves before the walk back starts.
**Default:** `30` · **Values:** `5`-`600` seconds · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Every living member must have stood still (within 2 yd) this long. See [`AiPlayerbot.DungeonRunReturnWalkBackYd`](#aiplayerbotdungeonrunreturnwalkbackyd).

</details>

### `AiPlayerbot.DungeonRunReturnWalkBackTries`
Walk backs a step before the run pauses `walk-back failed`.
**Default:** `3` · **Values:** `0` off, up to `20` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Never an endless loop and never a silent stall: the walk back is tried this many times at one step, then the run pauses naming the distance and the step.
See [`AiPlayerbot.DungeonRunReturnWalkBackYd`](#aiplayerbotdungeonrunreturnwalkbackyd).

</details>

### `AiPlayerbot.DungeonRunReviveRouteReturn`
A member revived away from the party walks to the lead bot.
**Default:** `1` · **Values:** `0` the old follow, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A bot revived away from the party is sent a walk to the lead bot's own spot, re-sent while it is not there (the lead bot may step on), not the plan's
cleared points: those can stand on another floor and turn a 100 yd return into minutes of walking. It starts only for a member farther than
[`AiPlayerbot.DungeonRunRouteReturnFarYd`](#aiplayerbotdungeonrunroutereturnfaryd) from the lead bot, or at the instance entrance; a member resurrected
near its party just follows. When it is back within 20 yd the ordinary regroup takes over. The walk is held while the party fights. A member that makes no
way toward the lead bot is brought to it by teleport
([`AiPlayerbot.DungeonRunRouteReturnStallSec`](#aiplayerbotdungeonrunroutereturnstallsec)); a real player in the party is never teleported and the
regroup walks the member in by its own follow. A member farther from the lead bot than one walk reaches (`AiPlayerbot.ReactDistance`) is never
walked to it: the teleport brings it instead. A summon walk the run had converted for a straggler, refused as beyond that reach while the member lies
behind the lead bot on the plan's route, falls back to the plan's cleared points, one walk per point, up to the lead bot's own point; there a point
beyond one walk's reach is passed, and three points without a way on end the route at the ordinary gather. A player-led run never uses it (the bots
follow the player). With `0` the revived bot follows the lead again.

</details>

### `AiPlayerbot.DungeonRunRouteReturnStallSec`
How long a route-returning member may make no progress toward the lead bot before the run brings it there by teleport.
**Default:** `60` · **Values:** `5`-`600` seconds · **Restart:** needed

Only read while [`AiPlayerbot.DungeonRunReviveRouteReturn`](#aiplayerbotdungeonrunreviveroutereturn) is `1`. A member that did not get 5 yd closer to the
lead bot for this long is teleported to it, and the run notes it (the teleport is refused while either side is in combat: the walk keeps going and the next
budget tries again). A lead bot off the floor is no landing for the teleport: the budget is spent and the walk goes on. Two teleports, each with
its own budget, then the route is dropped and the ordinary regroup gather walks the member in by its own follow: the route itself never pauses the
run, and still waits for the member (the gather keeps its own ceiling). A real player in the party is never teleported. A fight of its own is no stall: the walk is held while it fights and the time does not
count ([`AiPlayerbot.DungeonRunRouteReturnFightCeilingSec`](#aiplayerbotdungeonrunroutereturnfightceilingsec)). The time the walk is held back while the
party fights does not count either.

### `AiPlayerbot.DungeonRunRouteReturnFightCeilingSec`
How long a route-returning member may fight on its own before the run pauses.
**Default:** `120` · **Values:** `10`-`900` seconds · **Restart:** needed

Only read while [`AiPlayerbot.DungeonRunReviveRouteReturn`](#aiplayerbotdungeonrunreviveroutereturn) is `1`. A member walking the route back that meets
live trash and fights it alone (the lead bot not in combat) is no reason to stop the run: the walk is held, the tank is sent at the enemy the member
fights (an `attack` order; the lead bot itself when it is the tank), and the route goes on when that fight ends. The run pauses only when the fight has
lasted this long and the enemy lost no health in it, that is the member is not winning it; the pause names the enemy and says whether the member is
losing. A drop in the enemy's health starts the ceiling over, so a fight the member is winning is never paused.

### `AiPlayerbot.DungeonRunRouteReturnFarYd`
How far from the lead bot a revived member must be, or at the instance entrance, for the walk to the lead bot to start.
**Default:** `30` · **Values:** `25`-`500` yards · **Restart:** needed

Only read while [`AiPlayerbot.DungeonRunReviveRouteReturn`](#aiplayerbotdungeonrunreviveroutereturn) is `1`. A member closer than this just follows. A member
at least this far away, or within 40 yd of the plan's first point (the entrance a release comes back at), is walked to the lead bot.

### `AiPlayerbot.DungeonRunStandPullLeash`
Once a stand-pull row's pack is engaged the tank is walked back to the stand and held there, so the pack comes to the party.
**Default:** `1` (it is the fix for the party being pulled off its stand) · **Values:** `0` off (no walk back, no hold, no chase bound), `1` on · **Restart:** not needed (read every tick)

<details>
<summary>How it works in detail</summary>

On a plan row with the stand-pull flag (8192) the party waits on the stand (the move row right before it) and the pull goes out from there. The tank's opening
shot can still make it walk off the stand to get line of sight, and the fight then follows it down the stairs or the ramp: Maraudon step 118 (the slimes' ramp)
killed the party 25-60 yd from its stand twice. With the key on, once a unit of the pulled pack has a party member as its victim and the tank's pullback is over (the lead bot's pull strategy has ended) and the party has joined the fight (a member other than the tank is in combat and none is still waiting in the pull's join delay: until both, the pull
is the tank's own, and a walk would cut it off before the party takes over), the run walks the tank back to the
stand (one walk, sent again after 5 s only while the tank is still more than 8 yd off and has not come 3 yd nearer, at most six times a fight) and the host keeps the tank's run hold there for the fight
(the rule that lifts a run hold while a mob is on a party member does not apply to it). The hold ends with the fight, and is released earlier, once, when the
tank is under 50% health, when a healer is hit while more than 30 yd from the tank, when any other member has had attackers for 3 s in a row or drops under 50% health
(the held tank would leave the adds on them), when the six walks are spent with the tank still off the stand, when the host refuses the walk (the line says so, the run never pauses for it), when the engaged fight has run 90 s, or when the tank stands more than 50 yd from the stand (that fight is not the stand's). A walk the host drops before it runs because the hold changed in between is sent again: it neither counts toward the six walks nor releases the hold. A walk a newer walk replaced before it ran is given back the same way, and a dropped walk that arrives after the hold ended changes nothing. A tank that stays within 8 yd of the stand is not walked. A pack with a keep-out ring (Maraudon's Creeping Sludge) is met 10 yd in front of the stand instead while its nearest ringed unit is still out (more than 11 yd from the stand), and that meeting walk is the one move sent before the party has joined: it goes out as soon as the pull is handed over, because the join delay ends with the pack on the stand, where a meeting point is refused; a pack already at the stand is not met, the tank holds the stand.
On a fight-back row (the fight runs at the row right before the stand) the tank waits while a member still stands on the firing stand's side of that point: it walks off only once every other member has left the stand, and a pack that engaged before the party was placed is fought where the party stands. The wait writes `stand-pull-tank-wait` once to the run's events. The healer is held by the fight tether to the fight point, not the tank, while the fight-back stand pull is armed, the tank hold is enabled (`AiPlayerbot.DungeonRunStandPullLeash`) and live on the pull's step, and the tank still stands on the firing stand's side of the fight point, so the tether does not walk the healer back to the firing stand; once the setting is off, the hold is released or the tank is thrown off that side, the healer follows its heal reach and sight of the tank again. The tank's wait lasts at most 4 s per pull: it then walks to the fight point anyway and the run writes `stand-pull-tank-wait-end` once, naming the member still on the firing stand's side. An emergency release of the tank's hold (the tank under 50% health, a healer hit or a member under attack, as listed above) while the tank stands more than 20 yd from the fight point frees the members from the leash and moves the ranged fight tether's anchor to the living tank too: they follow the tank and fight with it, as after a routine release. Within 20 yd of the fight point the members keep the leash, and a row without a fight point is unchanged. The tank's return to the firing stand and the walks to the fight point (the tank's and the members') ask the bot for the arrival they need, a quarter of the gap between the stand and the fight point and never more than 3 yd: the bot's usual stay range (about 4 yd) would call a bot 2.7 yd from a point 4.4 yd from the other one arrived and walk it nowhere. Once the tank's wait has run out, its walk goes out before the members' retreats, so a party that keeps retreating cannot hold the tank at the stand until the hold's release.
While another rule moves the tank in the fight the hold stands aside. The walk back is sent only when nothing else of that tick sent an order. It keeps the tank's pull handoff (its current target, attack target and selection survive the reset the walk makes), and the host drops a queued walk at execution when the hold was released, the step moved on or a newer walk of the hold went out. A release writes `stand-pull-tank-hold-lifted` with its reason to the run's events. The existing member leash
(ranged members and healers within 6 yd of the stand) is unchanged.

Neither the tank nor a melee member walks to a unit that stands inside an idle pack's waking range (the range the core wakes that unit on a party member at that
level, plus the walking bot's own melee reach, at least 1 yd), at any distance from the stand: the walk would wake the pack beside it. The tank holds and lets the
pack come to the stand, whatever the unit does, and its taunt, its target switch and its shot still run; a ranged member is unchanged, it shoots from the
stand's edge, and a melee member fights a unit that already stands in its reach. The tank's hold outlasts its 20 s give-up here (the give-up frees it only where
the hold is not the idle pack's), and a melee member stays with the tank then instead of following the unit out alone, and a chase the member already began
ends there too once its unit stands inside an idle pack's waking range. When the give-up has fired and
the hold still stands the run pauses instead of standing silent under fire: `held: target stands by an idle pack (N yd off the stand). Pull it away from the pack,
then .bot run resume`, N the unit's distance from the stand. Only a stalled hold pauses: a unit inside the tank's own melee reach is fought where it stands, and a
pack the party has hurt since the give-up is a fight that is going on (a patrol wandering near it included), never a stall. The distance from the stand is no
condition: a unit at the stand that the tank cannot hit and the party cannot hurt is the same stall as one farther out, and the give-up's clock runs there too (for a
unit inside the edge the give-up's release stays off: only the clock runs for the stall read, so the members' leash is not suspended by it). The
run reads the stall on its own tick, after that tick refreshed the fight's evidence; the idle unit that held the walk is read again then, so a patrol that has since
walked off the unit's spot pauses nothing, and neither does a unit that has been hurt or died. A player's or a GM's explicit attack order is not held by the leash:
that bot walks and chases its ordered unit as it would without the leash, and the tank's chase veto below does not stop that order either (player control comes
first), while the party's own reaches keep it. The pause stops the run, not the fight:
the party keeps the stand's leash until that fight ends, so nobody walks to the unit or wakes the pack while the operator resumes; a fight that ends while the
run is paused takes the leash with it (the paused run's tick ends it exactly as a running one does), so a later fight of the step is not held to the old stand.
Sunken Temple step 2930: the
pulled High Priest held at range and ran for help, 12.6 yd from the
next pack, and the tank and the rogue walked the whole way to it; the same rows with the unit met 20.9 yd from that pack played out without a death.

The tank's reach also has a step-long outer bound. From the row's pullback from the stand, once the row's fight has begun, until the step ends, the tank
never walks or chases toward a unit more than 40 yd from the stand that is within 50 yd of one of the next four pull or boss rows of the leg: it stands
where it is, its other actions (its taunt, its target switch, its ranged shot, a dodge) go on, and no movement is added. Before the fight the bound is off:
the tank walks out to the unit the row's pull selected, wherever it stands. The bound holds whatever the target is: after the hold is lifted, after the
fight's leash has ended and for a unit running from the fight, which the leash lets the tank go after. A creature of the row's own pack is never held, wherever
it stands: the bound is about the next packs, and the tank must reach the pack it pulled. The row's own creatures are the ones its authored unit rows name,
plus the spawns of its entries in its radius that no later row owns, and every member of the formations those creatures walk in (a follower that joins the
pack without a unit row of its own), i.e. the same set the pack read uses; a unit the row's fight recorded as its own survivor is the row's too, even with no
spawn or formation of the row's own (a joiner that fought with the pack), and so is every unit the row's own pull selected, from the moment the pull goes
out. A later row's unit at its own spot (and a pet, which has no spawn or formation) is
still held. One `[BOT] stand-chase-veto` line per tank per 5 s names the unit and the tank's distance from the stand. Gnomeregan step
170 (12-09): the tank's hold was lifted 10 s into the fight, it chased the next packs and died 105 yd from the stand with the whole party (a wipe); with the
bound it stays on the stand's ramp. Maraudon Orange step 171's dryad pair spawns 59 yd from its stand and 21 yd from the later larva row's point: without
the own-pack rule the bound refused the tank its own dryads.

The opening is logged whatever the key says: `stand-pull-order` when the pullback goes out (where the tank stands and its distance from the stand) and
`stand-pull-open` on the fight's first tick (the same two numbers), and `stand-pull-tank-hold` for each walk back.
</details>

### `AiPlayerbot.DungeonRunStandPullLosPause`
A stand-pull row whose stand cannot see the pull's unit walks the tank a few yards off the stand for the sight, and pauses when the sight is farther off.
**Default:** `0` (a corner stand's few steps can be the plan's design) · **Values:** `0` a step up to 8 yd is allowed, farther pauses, `1` any step off the stand pauses · **Restart:** not needed (read every tick)

<details>
<summary>How it works in detail</summary>

When the pullback of a stand-pull row is about to go out, the tank stands within 8 yd of the stand, the unit is within the tank's shot and the game's line-of-sight check from the
stand's point (at eye height) to the unit says no, the tank would walk off the stand to get a line of sight. The run says `stand <point> has no line of sight to <unit>` once for that unit and
step (a `stand-pull-no-los` event), then reads where the tank's first point with a line of sight lies: the first point on the straight way from the stand toward the unit, on the ground, that
sees it. Within 8 yd of the stand (a corner stand's few steps) the run walks the tank to that point itself and the pull waits for the walk; the pullback goes out once the tank's own sight
holds from where it stands, so the shot happens at the point the patrol clearance was read at, never wherever the pull's own walk at the unit happens to stop. A tank that reaches the point
and still cannot see the unit pauses there. Farther off, or no such point on the way at all, the run pauses with that line whatever the key says, and the note names the distance: pull the
unit from the stand, then `.bot run resume` (the pull then goes out as it did before, without a second pause), or `.bot run skip`. The sight and the point are read again on every attempt, so
a unit that moved while a mark, a gather or another rule held the order is judged where it stands. The key at `1` is the strict rule and pauses on any step off the stand. The gate's own
pick, and the away-patrol re-pull (after the bounded wait the row pulls the nearest unit left where it walks), are judged the same way: a unit of the row in the tank's shot that the stand
cannot see starts the same short walk from the gate itself, so a patrol that never comes into the stand's sight cannot spend the row's wait. The walk is that unit's, and the shot never
goes out from more than 8 yd off the stand: a route that bows past it walks the tank on to the point (or back to the stand, when the gate picked another unit meanwhile or the point the
unit moved to is past the bound), and the pull goes out only once the tank stands within the bound. An allowed step also moves the patrol clearance:
another patrol must be clear of the stand and of the point the tank steps to, like the clearance at the stand. A unit past the tank's shot is not judged (the range, not the sight, walks the
tank), nor is a hop or body pull, or a row without the stand-pull flag.
</details>

### `AiPlayerbot.DungeonRunStallGuards`
A walk the party never moves on, or a partial route it keeps looping, is given up with a pause once the walk's own retries, stand-in search and rescues have failed.
**Default:** `0` · **Values:** `0` off (the walk keeps its own retry rule), `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Before it moves the party to the next step, the run watches the lead bot's own position. It does not stop the walk at the first sign of trouble: the walk's
own recovery runs first (a direct move, the search for a dry stand-in, three tries to the point, the walk-back rescue and the approach). Only when all of
that is spent does a goal the lead bot has not moved 3 yards toward for four 8-second windows (about 32 seconds) pause the run with `stall:no-motion` and
name the point. A move whose path came back partial is counted separately: after nine partial routes toward one goal without getting 5 yards closer the walk
is re-sent past its own three tries and then pauses with `stall:partial`, so a walk that keeps looping between two local minima stops instead of running out
the plan. Either pause is an ordinary pause: `.tb run resume` goes on and sends the walk again, and nothing is teleported. Waiting for the party is not
counted (a hold is not a move). The guards judge the lead bot's walk to the next point; a member's walk back has its own no-progress pause, and a direct
step or exact hop is not a partial route. With the key on, the run's tank also writes one `[tank_still]` line every 30 seconds of standing out of combat in
the instance, naming what it is waiting for; with the key off that line is written only at debug log level.

</details>

### `AiPlayerbot.DungeonRunLosPull`
When a pull's ranged units stand back and shoot, the party steps out of their sight and holds until they come in.
**Default:** `0` · **Values:** `0` off (nothing changes), `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Casters and archers that stand where they are and shoot make the tank run out to them, often into the next pack. With this on, in a pull step's fight, a unit that hits a party bot (it reaches its victim, or stands and casts or shoots at it, or its own victim lost health in the last 3 seconds), stands still for 3 seconds and is more than 8 yards from every living bot starts the sight pull, once per fight. A unit on a pet and a rooted or stunned unit never count (they stand still because of the pet or the root, not to shoot). The run then reads points around the stand, nearest ring first (the search stops at the first ring with a usable point), (the plan's own stand on a stand-pull row when the lead bot fights from it, else where the lead bot stands) and takes the nearest one that is:

- within 15 yards of the stand;
- on dry ground, reached by a complete navmesh path that ends on the point, is at most 30 yards long, passes no pack not cleared yet and stays 15 yards from any living hostile that is not in the fight (a pack not in the plan, a patrol), along its whole length;
- out of the line of sight of every such unit (a ray from the point to each one);
- at least 20 yards from every living hostile that is not in the fight (another pack not pulled yet); the read covers the tank's route and every living follower's own route from where it stands (75 yards around the lead bot), so a pack beside a follower's way is seen before the key is on.

The party moves there with one move order (sent again once after 5 seconds, 10 seconds at most) and holds out of their sight. The hold starts only once the lead bot is at the point and a check says no ranged unit still has a line of sight to any bot of the party, the followers and their pets included (asked once a second); a party still in sight 10 seconds after the lead bot reached the point ends the pull and the fight goes on as before. An answer is for where the lead bot stood when it was asked: a lead bot that leaves the point loses it. The hold ends when one of the ranged units comes within 8 yards of the lead bot (the tank is then sent at it), a unit stands on the tank, a tank is under 50 percent health, a living healer is hit, a shooter regains a line of sight to a bot of the party (asked once a second), or after 15 seconds; then the fight is the bots' own as before. Only the tick that sends the move is held: the guard, crowd control and focus rules run on every other tick. A follower left behind past the search's read is not walked to the cover: one that was following the lead holds its own ground and follows again when the hold ends (a member that leaves the party takes its hold with it), and one that was not gets no order at all. The straggler's hold is temporary and belongs to the run alone: it is never saved with the bot's AI settings (a save or reload during the pull leaves follow in place), and a `co` or `nc` change to a movement mode, the combat list included, ends it at once and leaves the bot following unless the change itself gave it another mode. While the party moves and holds, the tank's run hold is not lifted by the fight, so it stays at the point until one of those releases; the hold that move placed is dropped after the fight, so the tank does not walk back to the point (also when the last shooter dies or the pack evades before the fight ever lifted it: the hold is released as soon as the tank is out of combat). On a stand-pull row the stand's own leash does not walk the ranged members back toward the shooters while the sight pull has the party in cover. As the move goes out the run checks the point once more: the way to the point is read again with the search's own rules, for the lead bot and for each living follower from where it stands (a complete, dry way that ends on the point, at most 30 yards long, past no pack not cleared yet, and no pack out of combat within 20 yards of the point or 15 yards of any stretch of the way: a patrol that walked in); the search takes only a point every such way passes, and a way that fails any of them cancels it and the pull goes on as before. With no point found (the run log then counts the points it read by the reason each was refused: seen by a shooter, no or partial path, a detour, beside its path, too near another pack, in liquid, too far), a refused move, or a point not reached in time, the pull goes on as before and nothing is held. The reason each sight pull ended is written to the run's event line (`los-pull-end`).

The design follows the idea of the sight pull in Karrz's playerbots (stepping the party behind a corner so ranged mobs must walk in); the code is our own. Off by default until a live comparison with and without it (Scarlet Monastery Library, Zul'Farrak Antu'sul's camp) shows fewer deaths without more wipes, extra packs or longer runs.

</details>

### `AiPlayerbot.DungeonRunResumeLiveGate`
The first move after a `.tb run resume` or a wipe return does not walk the party into a live pack: the run pauses and names the pack and the point.
**Default:** `1` (a safety fix, on by default) · **Values:** `0` off (the old walk: the move goes out with no check), `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

After a resume, or after a wipe return has landed the party, the next plain move reads the live hostiles around its own point (not around the lead bot, so a
pack far from the lead is seen) and judges the point the way the wipe return does: a live creature within its own aggro reach plus 8 yd of the point holds it.
The move walks only on two consecutive clear reads of the point, and the check stays armed through any gather or direct-join wait until the walk itself starts, a test-speed walk's wait for the party included: a cleared point is read again before the walk goes out when its read is 2 s old on the run's clock (a fight or rest in between ages it), a re-read that fails takes the clearance away, and the check's time on one point while it is holding is capped at 30 s (a patrol flickering in and out of reach pauses the run, naming the pack; a long walk after the point has cleared is not capped). A resume that walks the route back first (a party revived at the entrance) reads every replay point the same way before the walk to it goes out. A held point is read again for about 6 seconds first (a patrol that crosses the point at that moment moves on), and only a pack that is still there pauses the
run with `resume would walk into a live pack at <point>`, naming the creature and the step; the operator pulls the pack or skips the step (`.tb run skip`, or
`.tb run stop`), and a `.tb run resume` that finds it held again pauses again. The check reads the step's own plan points, the landing first and
then the exact launch: a direct move whose exact waypoint the lead bot still has to walk to is read at its own landing first, then at that
waypoint, and at its landing again (a fresh read) once the waypoint is proved. A point counts as reached, and its walk as walked nowhere,
only within 1.5 yd on an exact point (3 yd elsewhere): a lead bot 2 yd off a held exact waypoint is still read and pauses. A pack that belongs to the plan's own next target
in the same leg (a pull, a boss, an escort or event row after the move, a direct move included; a row of the other team does not count) is no
refusal: the run takes it from there. A point whose read does not come pauses once, and the resume after that passes that point alone: each
unread point passes in turn (the launch after an unread landing, the landing after an unread launch), so a step whose two points both stay
unread walks on the resume after both pauses, and an unread point never turns the check off. The path between the points (hops, the detour, an island escape, a backoff) is not read and walks as on the old walk. Only the first move after the resume or the return is checked (a resume on a pull or boss row checks its route replay only), so the cost is one read.
Units that cannot threaten the party are left out of that read: a critter, a passive, unattackable, civilian or trigger creature, so they never hold a point. A non-elite unit that no plan row lists, at or below the party's lowest level, is left out only when it stands alone (no other unit of the read within 30 yd: a lone ambient insect); two or more together, or one above the party's level, are a camp no row owns and hold the point, and so does an elite or a unit a plan row lists, grey or not (grey aggro suppression is off by default in ForeverCore). The lone-trash exception is this resume check's only: a rescue or wipe-return landing counts every aggressive unit, so a lone one on the landing holds the teleport like any other. Off (`0`) is the old behaviour. The wipe return's own read of a point now loads the grids round it first, still refuses a scan over an unloaded grid (no read,
never an empty one), and counts a creature running home in evade mode at its home position (found up to 60 yd beyond the scan radius).

</details>

### `AiPlayerbot.DungeonRunRetreatAt2Dead`
With two dead in a losing fight, the living pull back to the run's last stand once.
**Default:** `0` · **Values:** `0` the party fights on, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The retreat happens in a five-player party with exactly two members dead, the lead bot alive and the fight behind its progress watch. The living walk back to the run's last stand (at most 40 yards away) for at most 20 seconds, once per fight. It never starts inside a scripted event, on the steps leading into one, on a hold step, or on a boss step that is an event.

</details>

### `AiPlayerbot.DungeonRunTauntGate`
A tank's taunt skips a unit it must not hold.
**Default:** `0` · **Values:** `0` off (every taunt goes out as before), `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A unit that a boss-table row says needs an aura (Jin'do's Shade of Jin'do needs Delusions of Jin'do) is no pick for a tank's taunt, or for a warrior's Charge, unless the bot carries that aura. Off: every unit is a pick.

</details>

### `AiPlayerbot.DungeonRunThreatSuccessorKeepsAway`
A tank cursed by Delusions of Jin'do still counts as fighting the boss for the threat line.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

On a boss whose boss-table row asks for a threat successor (Hakkar, Jin'do), the successor pick skips a tank that is not on the boss. With this on, a cursed tank that keeps a real share of the boss's threat counts as on it, so its threat stays the reference.

</details>

### `AiPlayerbot.DungeonRunThreatSuccessorNotHolder`
On a boss with a threat-successor row, the damage dealers' threat line is drawn against the tank the boss is not hitting.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The reference is the highest-threat tank among those that do not hold the boss and are hitting it. A tank on an add, held on a Shade, away, dead or charmed is no successor. A zero reference (the boss has no victim, or a damage dealer holds it) holds the damage dealers.

Off: the reference is the highest-threat tank that is on the boss, with the off-tank kept as the reference while it is there.

</details>

### `AiPlayerbot.DungeonRunThreatSuccessorStrict`
On a boss whose threat-successor row carries the word `strict`, the white-damage stop holds.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A bot whose auto-attack, Shoot or Auto Shot was stopped on the threat line does not start it again until it drops to 85% of the reference. It stops at 92%. A plain successor row keeps the old rule; a target without the row clears the stop.

</details>

### `AiPlayerbot.DungeonRunWalkBackAfterWonFight`
Whether the run walks the party back to the guard's stand point after every guarded fight.
**Default:** `0` · **Values:** `0` no walk back once the step's pack is cleared, `1` the old walk back · **Restart:** needed

### `AiPlayerbot.RaidReactions`
Adds the raid survival reactions to every bot.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With this on, every bot's reaction engine gets the raid rows at emergency priority:

- step out of an environmental hazard (a brazier, a ground cloud, a trigger NPC) in or out of combat;
- a bot carrying a bomb or plague debuff (Living Bomb, Burning Adrenaline, Mutating Injection, Emerald Rot, Detonate Mana) runs clear of the group, keeping a healer's reach where one exists;
- a dragonkin current target on a raid map is flanked: the head-holding tank stays, everyone else leaves the front breath arc and the rear tail arc for the sides;
- ranged bots split out from a stacked groupmate while fighting (`AiPlayerbot.HazardEvasionDistance` caps the step);
- a bot at three stacks of a Four Horsemen mark moves to the next horseman's corner, and a tank only leaves a corner another tank covers.

The content is data, not per-boss scripting: the dragon check is the creature type, the bomb and mark checks are spell ids, and the spread check is group distance. A stay order and a pull hold still win over the spread and the rotation.

Off: the engine has no reaction rows, as before.

</details>

### `AiPlayerbot.RaidTankHealerAssist`
Lets a second healer on a tank help the raid while that tank is safe.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A bound raid's layout can put two or more healers on one tank. Only the tank's first healer stays on it; with this on, a second seat may heal a raid member it can see and reach who is below 70% health, while the tank is alive, off the boss and at 90% health or more after the damage it is taking. A player who edits the tank's focus list keeps the tank healer but loses this assist.

</details>

### `AiPlayerbot.RangedReachHoverTarget`
A ranged damage dealer closing on a hovering boss inside a dungeon walks under it instead of standing still out of range.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A hostile that stands at least 8 yards above the floor under it counts as hovering (Onyxia in the air). A ranged damage dealer walks the path to the floor under it and stops where its spell reaches the target, counted from the floor point. Tanks, melee and healers keep the normal approach.

One `BossReachHover` row per bot per 5 seconds goes to `bot_events.csv` when that log is on.

</details>

## Not on ForeverCore yet

These settings exist in the configuration file but do nothing on the ForeverCore build:

- **Boss tactics (general):** the shared rule kinds run from the rows of the `ai_boss_tactic` table: interrupt, kill first, stay behind, avoid cast, hold and gate holds, linked death, damage holds, freeze, flee, dispel ranking, tank swap and swap-hold, taunt-after, tank post (with `OwnsSubject`, `KeepsUnit`, `Taunts` and `Healers`), use object, seek aura, spread (with the protection potion), burn mana, ranged only, anchor, heal reserve, tank ignore and the threat-successor cap. `DungeonTactics`, `DungeonRunBossSpread`, `DungeonRunBossProtectionPotion`, `DungeonRunBurnMana`, `DungeonRunRangedOnly`, `DungeonRunHealReserve`, `DungeonRunGateHold`, `DungeonRunUseObject`, `DungeonRunTankSwap`, `DungeonRunTankPost` and the tank-post sub-keys above are read. `DungeonRunAvoidCastAll` is read for an avoid-cast row in mode `all`: with it off a tank the caster is on holds position, with it on every role steps out. `DungeonRunBossSpreadSlots` (ring slots), `DungeonRunAddCrew`, `DungeonRunPullGate`, `DungeonRunKillFirstGrid`, the tank-post `HoldSpot`, `Leash`, `OwnsUnit`, `Main`, `Walks` and `Waits` keys still do nothing. Raid rows do not ship yet; they arrive with the per-raid tickets. `DungeonRunTauntAfterSkipsMain` and `DungeonRunAuraTactics` are **not on ForeverCore yet**.
- **Boss tactics (seek and Hakkar):** the seek-aura cloud and gather rules run with `DungeonRunSeekAura`. Still absent: `DungeonRunSeekPullCycle`, `DungeonRunSeekSonMeet` (with `MeetTakeReach`, `MeetPrePlace`, `MeetPrePlaceLate`, `MeetPrePlaceHold`, `ShotWaitsReceiver`, `MeetNoHeal` and `TakenSonThreatCap`), `DungeonRunSeekTakeEdge`, `DungeonRunSeekNearestTake`, `DungeonRunSeekNearestTakeReach`, `DungeonRunSeekVictimRelief`, `DungeonRunSeekWalkoutFocus`, `DungeonRunSeekWalkoutHoldCombat`, `DungeonRunSeekWalkoutFaceCast`, `DungeonRunSeekWalkoutStandLog`, `DungeonRunSeekWalkoutStandSight`, `DungeonRunSeekSiphonClock`, `DungeonRunSeekCycleRoll`. The walk-out and meet half is not on ForeverCore yet.
- **Boss tactics (threat, carrier and encounter extras):** the carrier strike runs with `DungeonRunCarrierStrike`; the threat-successor and reset-window rows are read; the taunt-immune victim escape runs with `DungeonRunImmuneBossVictimEscape` (a non-tank victim of an untauntable boss escapes, or a paladin's Blessing of Protection covers it). Still absent: `DungeonRunCarrierScan`, `DungeonRunShadeHealerCover`, `FankrissSwapStacks`, `PatchwerkOpeningDelay`, `OnyxiaWhelpsAndEggs`, `BossTacticsKeepsEngagedBoss`, `DungeonRunFactJudgeCharmedLead`. These are not on ForeverCore yet.
- **Boss stand seats:** the `ai_boss_stand` table and its reader run on the five-mans, and `BossStandWholeRaid` is read; `BossStandOutranksBreathDodge` and `BossStandEvents` are **not on ForeverCore yet**.
- **Raid runs:** `DungeonRunRaidBossRules`, `DungeonRunRaidHealerGuard`, `RaidHealerSeatsByClass`. **Not on ForeverCore yet.**
- **Raid runs, the start:** `DungeonRunRaid` is read on ForeverCore (`.tb run start` on a raid group, a raid map only, up to 40 members, the leader the one main tank): the run walks the plan and fights its trash, without the boss rules or the healer guard above.
- **Bot LFG crews:** `BotLfgGroups` (default `0`), `BotLfgChat`, `BotLfgFillAfterMinutes`, `BotLfgGroupsPer100Bots`, `BotLfgMaxGroups`, `BotLfgOnlyWithPlayersOnline` are live: the server forms crews of four free bots from `ai_bot_lfg_plan`, leaves one role open for a player, advertises in LookingForGroup and releases the crew when it ends. They need `DungeonSelfClear = 1`. See [Dungeon & battleground queues](../../world/queues.md#bot-formed-lfg-crews) and [Queue settings](queues.md#aiplayerbotbotlfggroups).
- **Run leader: aggro and pulls:** `DungeonSelfClear` is read. The keys `DungeonRunAggroEstimate`, `DungeonRunAggroCeiling`, `DungeonRunAggroWalkRing`, `DungeonRunStragglerPull`, `DungeonRunRespawnNest`, `DungeonRunPullStand`, `DungeonRunStandClearance`, `DungeonRunStandDiscipline`, `DungeonRunStandPullPlainFallback`, `DungeonRunAutoCc`, `DungeonRunAutoCcAbove`, `DungeonRunAutoCcRisky`, `DungeonRunPullHealerMana`, `DungeonRunPullHealerManaAfterDeath`, `DungeonRunPullHealerWaitSec` and `DungeonRunPullHealerFloor` are copied into the run's facts every tick, so a reload switches them mid-run (`DungeonRunStandPullPlainFallback`, default 0: a stand-pull row whose patroller never came into shot within two of its laps (a row's `timeout_s` still caps it) pauses the run naming it, and `.bot run resume` pulls it plain; 1 pulls it plain after one lap with no pause, as before, except on a plan row that forbids the fallback, which pauses after its two laps whatever the key says); the readers behind the straggler pull, the firing stand and the nest are not all ported yet, so those keys may pause where TortoiseBots walked (see the run knob table). Still absent: `DungeonRunAggroRingYd`, `DungeonRunTotemFocus`, `DungeonRunPackFocusSparesTacticUnits`, `DungeonRunStandPullPreCc`. **Not on ForeverCore yet.**
- **Run leader: loot, death and recovery:** `DungeonRunGiveItems` and `DungeonRunBotKeysForPlayers` run the plan's item needs (the start check, the handed-out items, the door keys), and `DungeonRunWalkBackRescue` runs the stranded lead bot's rescue scan and teleport. Still absent: `DungeonRunRezHold`, `DungeonRunLootFfa`, `DungeonRunDryWalk`, `RunTeleportReturnYd`, `DungeonReviveHoldYd`. **Not on ForeverCore yet.**
- **Other combat extras:** `HazardEvasionDistance`, `ReactionHealCastGuardPct`, `AirborneWandYieldsToNukes`, `HoverCastHoldsSpread`, `SpreadRangedMinRange`, `RaidEntryByCommander`. **Not on ForeverCore yet.**
