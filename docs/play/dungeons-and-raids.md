---
id: play-dungeons-and-raids
title: Dungeon & Raid Tactics Guide
category: play
summary: How companion bots fight in ForeverCore instances, including pulling, crowd control, interrupts, hazards, wipe recovery, loot and the GameMaster run leader.
tags: [dungeon, raids, tactics, pulling, cc, wipes, instances, loot]
relates_to:
  - play-commands-party-actions
  - play-dungeon-reference
  - play-known-limitations
  - server-settings-dungeons-raids
---

# Dungeon & Raid Tactics Guide

A bot party on **ForeverCore** fights with the same class AI it uses in the open world: it assists, interrupts, crowd-controls, loots and follows. This page covers what works inside instances, the orders that help, and the parts that are not built yet.

## Before you go in

- The server must be built with the bot engine (`TORTOISEBOTS_SLICE1=ON`) and the module enabled.
- Your party is made of your own characters (`.bot add <Name>`, four by default; `TortoiseBots.Player.MaxBots` allows up to 39) and, if the server runs a pool, free bots that joined you.
- Bring a tank and a healer. A bot picks its role from its talents; a protection warrior, a protection paladin or a bear druid tanks, a holy/restoration bot heals.
- Everything in the instance, including the loot rules below, applies to bots in your group. A free bot that is not grouped with you is not yours to order.

## Pulling

| You want | Order | What happens |
| :--- | :--- | :--- |
| Open a pull | `pull` (or `.bot attack <Name>` on your target) | The tank attacks. With `AiPlayerbot.RangedPull = 1` it opens with a ranged weapon before closing in. |
| Start the fight without an order | *(automatic)* | A protection warrior, protection paladin or bear druid with no fight in progress opens a pull from range and walks the pack back to the group. |
| Pull around a corner | `pullback` (addon action) | The tank pulls from range and runs back to your spot; the party waits for it. |
| Abandon a pull | `end pull` | The tank drops the pull and returns. |
| Give the pull time | `pull 5`, `pull ranged`, `pull body` | Sets the opener or a wait in seconds (up to 60). |

The pull waits are `AiPlayerbot.PullDpsJoinDelay` (10 seconds before damage dealers join an ordinary pull) and, for a pullback, `AiPlayerbot.PullBackMaxReturnTime` (15 seconds for the tank to come back) plus `AiPlayerbot.PullBackDpsJoinDelay` (5 seconds before damage dealers join). If the pack does not arrive, the pull ends instead of holding the party forever. An automatic pull by a tank kit uses the same return leg, so the pack comes to the group instead of being fought where it stands.

## Crowd control

- Bots use their own class control: Polymorph, Sap, Shackle Undead, Banish, Hibernate, Freezing Trap and fear effects. A bot keeps damage off a unit it is holding.
- `cc clear` clears the bot's mark. Assigning a mark from the party (`cc <mark>`) is **not on ForeverCore yet**; a GameMaster can set one with `.tb cc <bot> <mark> <unit>`.
- Area spells are not the main danger they are in the Turtle build: the engine checks its area targets, but it does not have the full Turtle CC-protection rules. Call your AoE off with the `aoe` behaviour toggle when a pull depends on a sheep or a sap.
- Pets follow their owner's target. A hunter's pet and a warlock's demon are part of the fight.

## Interrupts and dispels

The addon's `interrupt` action picks one party member that can interrupt the current cast and sends it. The engine also interrupts on its own when a dangerous cast is in progress (`AiPlayerbot.InterruptIgnoresThreat`, `AiPlayerbot.InterruptAllowStun`). Healers and hybrid bots dispel what their class can dispel.

## Hazards

Bots step out of harmful ground effects and area auras when `AiPlayerbot.HazardEvasionDistance` (12 yards) and `AiPlayerbot.AvoidCreatureAuras` (on) apply. This is a general reaction, not per-boss scripting: a boss mechanic that needs a specific movement (a kite, a jump, a lineup) is still your call. The same goes for Gnomeregan's Dark Iron Land Mines: every bot but a pack-holding tank steps out of a mine's ring; the tank waits until the walk out fits in the arming time left (about 2.5 seconds at normal speed), then steps out before the mine can fire, dragging its target along. Neither the stand-pull leash nor the fight tether walks anyone into one, follow and chase hold outside a live mine's ring when the bot or its goal stands on that mine's level, and the stand-pull walk is judged by the route it really takes (the navmesh path, or the straight line when none is found), so a walk out of a ring is never refused. A leash or tether walk already under way is checked again twice a second: a mine that appears on its way, or a re-path after a root, stops the walk.

## Following and catching up

- Followers that fall far behind mount up when `AiPlayerbot.BoostFollow = 1` (on by default).
- A follower that is far behind does **not** stop before a skipped pack: `AiPlayerbot.DungeonFollowHoldBeforePacks = 0`. Clear the pack or walk back for the stragglers.
- In a narrow corridor, let the party bunch up before the next pull; the engine has no special anti-aggro hold.

## Dead bots {#dead-bots}

- A dead bot can be revived by a player, a healer or a spirit healer. `.bot summon` refuses a dead bot.
- A **commanded** bot whose body lies in a dungeon with nothing raising it releases after `TortoiseBots.Slice.DeadBackstopSeconds` (180 seconds) and comes back at the instance entrance.
- A GameMaster can raise a bot directly with `.tb revive`.
- Free bots (not commanded by you) handle their own death: they release, run back as a ghost and reclaim their body.
- **Release inside a dungeon:** the bot comes back at the instance entrance. In Scarlet Monastery and Uldaman it comes back at the door nearest its body, so a wipe in the Library does not raise the party in the Graveyard wing; other dungeons keep the instance's own entrance.
- **Body in a dungeon, ghost outside:** the ghost walks to the door on its own map whose destination lies nearest its body and steps into the instance.
- **Five minutes in an instance without reaching the body:** the bot revives at the dungeon entrance (and is alive when it arrives, not a ghost).
- **Stopped corpse run:** a ghost that makes no headway toward its body for 60 seconds is moved a step toward it and keeps running. The spirit healer is used only after a long dead time (ten minutes with failed runs, twenty minutes always) or when little is lost (already resurrection-sick, badly damaged gear, or three failed runs in a row).
- The `corpse run` order (or a whisper) sends the dead bot's ghost back to its body now instead of waiting for its master to resurrect it.

## Loot {#loot}

- Bots in your group take part in the group's loot rolls. They roll for gear they can use; a bot does not Need an item just to fill a bag.
- `AiPlayerbot.RollBadItemsWithPlayer = 0`: bots do not roll Need on items that only fill an empty gear slot while a player is in the group.
- A bot that wins a roll while its bags are full keeps the win: the item stays on the corpse or chest reserved for it, the bot throws out grey or white junk to free the slot (never green or better items, quest items, tools, ammo, reagents it uses, keys, bags or an order's stock), and comes back to loot it. If nothing may go, it tells its master the bags are full and retries while the corpse lasts. Bots left on their own (autonomous alts) throw nothing out.
- A GameMaster can inspect a bot's bags, equipment and recent rolls with `.tb gear`, `.tb equip` and `.tb lootlog`.
- Mages and warlocks can conjure food, water and healthstones. `.bot service <bot>` reports what a bot knows; `.bot service <bot> conjure <food|water|healthstone>` orders it. The addon's trade verb moves items between you and a bot.

## The run leader (GameMaster) {#run-leader}

The run leader walks a stored dungeon plan for a bound party. It is a **server-admin tool**, not a player command:

```text
.tb master party <LeadBot> <Commander>
.tb plan list
.tb run start <LeadBot> <plan>
.tb run status <LeadBot>
.tb run pause|resume|stop <LeadBot>
```

- The lead bot must be in your party and bound to a commander first. A player-led start (`lead=player`) is opt-in and still experimental.
- Plans live in the world database (`ai_dungeon_plan`, `ai_dungeon_step_unit`). `.tb plan <plan> check <character>` checks that every unit of a plan can be found in a fresh instance.
- The run pulls, fights, loots, opens doors and regroups. It is work in progress: expect a plan to get stuck at a step, and use `.tb run status` and `.tb run events` to see where.

See [Dungeon run leader](dungeon-run-leader.md) for the full command set and route fields.

## Raids

- Generic raid behaviour runs: assist, tank assignment, healing, dispels, hazard avoidance and loot.
- **Universal raid survival is behind `AiPlayerbot.RaidReactions` (off by default).** With it on, every bot runs out with a bomb, flanks a dragon's breath, splits a stacked caster line, rotates off a Four Horsemen mark at three stacks and steps out of environmental hazards. Nothing is tied to one boss: a dragonkin target, a known bomb spell, the Four Horsemen marks and group distance are the data.
- **The rule engine runs on five-man and raid maps; the rows decide what a fight does.** The shared kinds (interrupt, kill-first, hold and gate holds, linked death, damage holds, freeze, flee, dispel ranking, tank swap, taunt-after, tank post, stand seats, use object, seek, spread, burn mana, ranged-only, anchor, heal reserve, protection potion and threat caps) are in the build. Deadmines, Uldaman, Zul'Farrak, Scholomance, Stratholme, Ragefire Chasm and Wailing Caverns ship interrupt, kill-first, stay-behind, avoid-cast and stand-seat rows. Raid boss rows arrive with the per-raid work; until then a raid has no rows, so no rule fires and there is no Patchwerk role yet. See [Boss tactics](boss-tactics.md).
- Two player orders do exist: `.bot raid tankface` steps the tank the boss is holding one pull away from the raid so the boss's front turns off it, and `.bot raid douse` uses the Eternal or Aqual Quintessence on a rune within 5 yards of the bot. `.bot raid status` reads back the raid work a bot runs. The automatic boss rules, the automatic rune walk and douse triggers remain absent; see [Party Actions](commands/party-actions.md#raid-tactics).

## Dungeon guides

The [dungeon reference](dungeon-reference.md) lists every plan; a plan that has a full-run proof also has a guide:

<!-- BEGIN generated: dungeon-guides -->
- [Gnomeregan](dungeons/gnomeregan.md): the five legs, 79 pulls and four bosses, proven at level 34.
- [Uldaman](dungeons/uldaman.md): the fourteen legs, the 63 pulls and the bosses' tactic rows, proven at level 44.
- [Sunken Temple](dungeons/sunken-temple.md): the eight legs, 101 pull groups and six bosses, cleared at level 54 (one member died at the Shade).
- [Razorfen Downs](dungeons/razorfen-downs.md): the three legs, the 59 pulls and the three bosses, proven at level 40.
- [Razorfen Kraul](dungeons/razorfen-kraul.md): the nine legs, 107 pulls and six bosses, proven at level 30.
- [Zul'Farrak](dungeons/zulfarrak.md): the ten areas, seven bosses and the pyramid event, proven at level 48.
- [Dire Maul East](dungeons/dire-maul-east.md): the four legs, 94 pulls, four bosses and the Conservatory Door, proven at level 58.
- [Krol'dok Stronghold](dungeons/kroldok-stronghold.md): the six legs, 63 pulls and six bosses, proven at level 45.
- [Maraudon Orange](dungeons/maraudon-orange.md): the seven legs, 139 pulls and six bosses, proven at level 52.
- [Hall of Thanes](dungeons/hall-of-thanes.md): the five legs, 59 pulls, four bosses and the Magmatus Summoner stands, proven at level 16.
- [Maraudon Purple](dungeons/maraudon-purple.md): the six legs, 135 pulls and five bosses, proven at level 50.
- [Blackfathom Deeps](dungeons/blackfathom-deeps.md): the seven legs, 142 pulls, five bosses and the shrine event, proven at level 26.
- [Dire Maul West](dungeons/dire-maul-west.md): the six legs, 112 pulls and five bosses, cleared at level 60 (the tank died once at step 230).
- [Dire Maul North](dungeons/dire-maul-north.md): the five legs, 74 pulls and four bosses, proven at level 60 with the step-94 body pull.
<!-- END generated: dungeon-guides -->

## Turtle content

The [dungeon reference](dungeon-reference.md) is written for ForeverCore and lists the Forever plans and creature entries. Turtle raid guides and Turtle custom raids do not apply to ForeverCore.
