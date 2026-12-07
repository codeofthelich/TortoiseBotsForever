---
id: developers-bot-mechanics
title: Deep Bot Mechanics, Quirks & Capabilities
category: developers
summary: Target selection, interrupt and crowd-control rules, movement, upkeep, and the guards that are active in the Forever engine build.
tags: [mechanics, quirks, targeting, threat, interrupts, movement, ai]
relates_to:
  - developers-strategy-engine
  - developers-architecture
---

# Deep Bot Mechanics, Quirks & Capabilities

This page describes the engine that the `TORTOISEBOTS_SLICE1` build compiles. A value, trigger or action that the slice registry does not list never runs, however complete its class looks in `ai/playerbot`; see [Strategy Engine & Action Scheduling](strategy-engine.md).

Pure rules live in policy headers next to the values that call them. The value file translates game objects to plain facts; the policy decides. That split is why a rule can be read and tested without a server.

## 1. Target selection

| Intent | Registered key(s) | Rule owner | Main rule |
| :--- | :--- | :--- | :--- |
| Tank | `tank target` | `TankTargetValue.cpp`, `TankAddPickupPolicy.h`, `MainTankPolicy.h`, `policy/combat/AttackerOfNonTankPolicy.h` | Bucketed order: loose mobs the tank holds nothing on first, then held mobs in reach, then held mobs out of reach. Loose mobs on a non-tank group member come first (the healer's before a damage dealer's, nearest within a rank). An explicit main tank with an off-tank beside it holds its mob; off-tanks peel to loose adds. |
| DPS, single target | `dps target` | `DpsTargetValue.cpp`, `policy/combat/DpsTargetPolicy.h`, `policy/combat/RunnerFinishPolicy.h` | Explicit attack-order target first; then a raid mark and runners below 30% health; then the group tank's target (which the skull yields to while the tank is on another mob: the skull picks only when the tank is on it or has none); then the lowest-health non-CC attacker. A melee DPS bot of a dungeon group (not a raid) skips a mob when its straight walk goes deeper into an unpulled pack's aggro reach (plus 3 yd; a pack with no sight of the walk does not count) than the bot already stands (`policy/combat/PackSafeKillPolicy.h`; a mob within 6 yd and in sight, an explicit order and a raid mark are not filtered; creatures already fighting or passive are no pack; a mob on a non-tank member is never refused while no tank lives or a member is below half health; one mob is refused for at most 8 s; the verdict is kept 2 s per bot and mob and a pass reads sight at most 24 times); with nothing left it waits by the tank. |
| DPS, area | `dps aoe target` | `DpsTargetValue.h` | Highest-health enemy, so damage-over-time and cleaves run their full duration. |
| Crowd control | `cc target`, `rti cc target`, `rti cc` | `CcTargetValue.cpp`, `policy/combat/CcMarkHoldPolicy.h` has the mark-hold rule; `AutoCcStrategy` the automatic pick | One mark has one owner. The assigned mark wins over any free pick. Automatic CC takes loose adds on healers, skips targets with periodic damage, the last mob, the skull and the tank's target, and does not re-sheep. |
| Grind destination | `travel target`, `grind target` | `GrindSpotPolicy.h`, `GrindTargetValue.cpp` | A destination is level-appropriate: below level 10 the creature window is `[bot-2, bot+1]`, from 10 it is `[bot-2, bot+2]`. A spot is skipped once as many bots hold it as it has room for. |
| Grind mob | `grind target` | `GrindTargetValue.cpp`, `PullRegenPolicy.h` | `attack anything` picks the mob (solo grind only). A masterless bot below 10 takes mobs at most 1 level above it; from 10 the ceiling is +4. A wounded masterless pool bot starts no new pull below `AiPlayerbot.MediumHealth` (70) or `AiPlayerbot.MediumMana` (40). |
| Attack arming | `attack` | `AttackAction.cpp` | `Player::Attack(target, meleeAttack)` arms melee. A bot designated ranged with no usable ranged weapon is armed for melee so it swings once the mob closes. |
| Dispel / decurse | `party member to dispel` | `PartyMemberToDispel.cpp`, `policy/heal/DispelTargetPolicy.h` | Spreaders first, then players/bots, then combat pets; explicit boss priorities stay above spreading. Each bot claims a pick per dispel type for a few seconds so several decursers clear different targets. |
| Enemy player | `enemy player target`, `enemy player targets`, `enemy player near` | `EnemyPlayerValue.cpp`, `WorldPvpSeekChecks.cpp` | Duel opponent and players attacking the bot come first, then proximity. Open-world seeking needs a PvP-flagged target and stands down near a graveyard (80 yd, either faction). |
| Enemy healer | `enemy healer target` | `EnemyHealerTargetValue.cpp` | Surfaces an enemy casting an interruptible heal as the interrupt/focus target. |

**Helping a party member in a fight.** A grouped bot fights what attacks a living member of its group within `AiPlayerbot.SightDistance` (default 60 yd), not only what attacks itself: `AttackersValue::AddTargetsOf(Group*)` adds each member's attackers, current and last target, and pet's attackers, and `IsValid` keeps one only while it fights that member. A bot in `follow`, `stay` or `guard` does not refuse such a target for its distance from its leader.

## 2. Interrupts and crowd control

An interrupt order first checks that the target is casting and picks one bot with a ready interrupt (`TbTactics`); the queued order then runs through that bot's class context, which supplies the spell action. The class contexts are compiled, so the class-keyed actions are real:

| Class | Interrupt action key(s) |
| :--- | :--- |
| Rogue | `kick` |
| Warrior | `pummel`, `shield bash`, `intercept` |
| Shaman | `earth shock interrupt` |
| Mage | `counterspell` |
| Priest | `silence` (shadow) |
| Warlock | spell lock (Felhunter) actions in the warlock context |
| Paladin | `hammer of justice interrupt` |
| Druid | `bash` |

The class actions re-check range and castability on their own turn; a refusal ends the order rather than inventing a fake cast.

**Pets stay off controlled targets.** `PossibleAttackTargetsValue::HasBreakableCC` and `HasUnBreakableCC` strip breakable and unbreakable control from the pet's candidate list. Breakable covers polymorph, frost nova/frozen, sap, gouge, shackle undead and seduce; unbreakable covers stuns, fears and roots. The skull mark remains an explicit override.

## 3. Movement

| Subsystem | Behaviour |
| :--- | :--- |
| Formations | `default`/`near`, `melee`, `queue`, `chaos`, `circle`, `line`, `shield`, `arrow`, `far`, `custom`. Offsets are relative to the master's orientation. Each bot walks to its own slot (`FormationStationPolicy.h`) and keeps it while the leader moves: the walk re-aims at the moving slot on a throttle, settles inside 1 yd, and re-arms past 1.5 yd or on the leader's stop, so the shape survives a walk instead of the follow generator's dead zone parking everyone several yards out. `queue` is a single-file column: each follower stands at follow range behind the member ahead, on that member's facing. |
| Catch-up mount | With `AiPlayerbot.BoostFollow` on, a bot far behind mounts to catch up; it does not mount inside combat. |
| Flee and kite | The `flee` strategy reacts to panic, being outnumbered, and critical health with no master; `kite` is registered too. A bot answering a real player keeps following the player's orders instead of running away on its own. In a dungeon a flee along the party's trail (a caster's back-off, or the general flee) never goes to a point more than 30 yd from the group's tank; outside dungeons there is no such leash. |
| Dungeon follow stall | A bot behind the leader inside a dungeon that has not moved a yard for 2 s (beyond follow range + 3 yd, while not eating, casting or rooted) latches a rescue: ledge step-down first, else a module `MoveTo` along the navmesh path, at most once per 2 s, backing off to 8 s, and giving up for a minute after five walks that could not start. Past sight range the same rescue arms at once. `DungeonFollowStallPolicy.h`, `FollowActions.cpp`. |
| Party facing | Tanks anchor face-away moves on their nearby held enemies, preserve the preferred flank, and allow four seconds for a move to settle. A candidate must keep the party outside every held enemy's front and the held enemies in the tank's forward half-plane when facing any of them; otherwise this action holds. Melee DPS retain `rear flank`. |

The legacy taxi and transport helpers remain unported (`forever/docs/UNPORTED.md`), so the engine's direct ride and fly calls answer "did not happen" rather than pretending to ride. The travel graph still gets bots onto boats and zeppelins and onto taxi flights through the host services (`host/TbHostTransport.cpp`, `host/TbHostTaxi.cpp`, wired in `compat/TbCompat_WL4n.h`). Jumping is ported: `JumpAction` drives the core's jump spline, and bots hop on their own while following (`AiPlayerbot.JumpFollow`), closing on a target (`AiPlayerbot.JumpChase`) and idling (`AiPlayerbot.JumpNoCombatChance`); automatic hops never run in dungeons or raids (`JumpPolicy.h`). Falling stays unported.

## 4. Sustenance and gear

| Mechanic | What the Forever build does |
| :--- | :--- |
| Food and water | `host/TbAutoFood` seeds pool bots, free bots and hired companions with level-fitting vendor food, and water for mana users, on login and level-up, and tops a hire's stack up every minute while it plays. The engine's `food` and `drink` strategies then eat and drink out of combat; a rest order sets the `rest to full` value. |
| Companion field kit | `host/TbFieldKit` is the one bounded top-up for a hire, a pool or free bot and `.bot maintenance`: class reagents, a healing potion, a mana potion and a dark rune for mana users, First Aid bandages, one thrown weapon for rogues and warriors, the vendor rations, and the named combat items at the gate each row asks for (Thistle Tea for a level-60 rogue, a Goblin Sapper Charge for a non-healer with Engineering 205, a Greater Stoneshield Potion for a tank spec from level 46, a Free Action Potion from level 20). The hire provisioner seeds it, the hire lifecycle re-runs it hourly, `BotMgr::Think` tops a pool or free bot up hourly, and each step is idempotent. `.bot maintenance` also runs TB's consumables step (`StockConsumables`): weapon oils by class and spec, sharpening stones and weightstones, and the four rogue poison lines; a hire's kit does not. |
| Group combat | A bot does not sit down while group members within sight are fighting; eating and drinking bots stand when combat starts. |
| Raid consumables | With `TortoiseBots.RaidConsumables` at 1 (items) or 2 (free), the non-combat `raid consumables` strategy runs `raid consumable` when the host's due list says a category is missing (raid map, dungeons with `.Dungeons`, a group with a real player, alive, out of combat, never mid-cast; one try per 3 s per bot). Mode 1 uses the item the bags hold (`BagUseFor`) on the bot itself or, for a weapon stone or oil, on the equipped main-hand weapon (never a cast at nothing); mode 2 casts the table's checked row (`ApplyFree`). A use the game refuses waits 30 seconds on one named cooldown instead of repeating every 3 s; a player's own bot gets free mode only with `.FreeForOwned`. Off at 0, the shipped default. |
| Conjured sharing | A mage bot fills an empty trade window with the best conjured food its spellbook allows for the player's level, plus water for a mana user; a warlock bot puts its best healthstone there (Improved Healthstone decides the variant). Real players only, once per window, never over an item already placed, and a player who already carries a healthstone gets no second one. `host/TbAddonTrade.cpp` tick, rank choice in `policy/item/ConjuredTradePolicy.h`, `AiPlayerbot.AutoShareConjuredOnTrade` (on). |
| Gear upgrades | `equipment audit` (300 s) plus the `item push result` trigger run `equip upgrades`; a commanded bot self-equips only when `AiPlayerbot.ClaimedBotSelfEquip` (default 1) allows it. Worn gear is never changed in combat. |
| Pool gear top-up | `pool gear top up`, only for a masterless pool bot and only with `AiPlayerbot.PoolGearTopUpOnLevel` on (default 0): one gear pass per level. |
| Pool money top-up | `pool money top up`, only for a masterless pool bot and only with `AiPlayerbot.PoolMoneyTopUp` on (default 0): once per level, a bot under its next class-trainer need is lifted to that need (the trip gate's reserves first), capped at 1 gold per level. Hired, claimed and player-led bots and gold-cheat bots are skipped. |
| Replaced gear | Every pass that takes a piece off a bot (seed, top-up, hire provisioning and tier kit, `.tb gear set`, `.bot autogear`, `.bot regear`, `.autogear`) calls `ReleaseReplacedItem` (`runtime/ReplacedGear.h`, `host/gear/TbReplacedGear.cpp`). A player-backed bot's piece goes to the bags, then its own mailbox (30 days); a masterless pool bot's piece is cleared. `ThrowawayGearScope` destroys the gear an operation generated itself (a new hire's starting outfit and levelled kit). |
| Vendor trips | `VendorTripPolicy` decides when a bot needs a vendor; `ChooseTravelTargetAction` turns that into a travel destination. |
| Bag pressure | The maintenance strategy has `smart destroy item`, and `bag space` is a registered value; the item-cleaning ladder uses them. |
| Starting kit | Bots are created and dressed by the host (`forever/src/host/pool`, `TbAutogear`, the gear index), not by the legacy factory: `PlayerbotFactory.cpp` is not in the Forever slice. |

## 5. Guards and limits that are active

| Guard | Rule |
| :--- | :--- |
| Ghost rescue | A free bot's ghost is never left dead: after 5 minutes without 5-yard headway toward its corpse or the spirit healer, or 5 minutes dead whatever the walk does, the host moves it to the graveyard and revives it there through the spirit healer's path (no healer NPC needed; a masterless pool bot pays no resurrection sickness). One attempt per death and per 5-minute deadline: a raise that does not end the death (the bot dies again before the host sees it alive, or where it landed) is retried, and a new corpse restarts the bookkeeping. The death clock is the host's own observation (or a newer corpse's ghost time); a body loaded with the character at login, possibly hours old, does not date this death. `GhostRescuePolicy.h`, `BotMgr::GhostRescue`. |
| Combat give-up | A fight with no damage dealt ends: a hostile creature still at full health after 5 minutes in combat is dropped and blacklisted for 5 minutes (the `combat stuck` trigger decides it, so a wedged reach that owns every engine tick cannot starve it; the `unstuck` action keeps the same rule). The five-minute window follows the fight, not one creature: swapping to another untouched mob, or a tick with the target cleared, does not restart it; hurting a target, a player fight or a poll gap that shows the fight ended does. A corpse, the bot itself and a target the bot has hurt are never given up this way. `CombatStuckPolicy.h`, `StuckTriggers.h`, `UnstuckAction.cpp`. |
| Graveyard peace | An open-world PvP seeker starts no fight while it or its target stands within 80 yd of a spirit healer of either faction; a fight already under way still answers attacks. |
| Stuck rescue | The registered `unstuck`, `hearthstone` and `repop` actions and the `move stuck` / `move long stuck` / `combat stuck` triggers form the rescue chain; `nopath` walks feed it. The long-stuck chain and a living bot's `repop` are world repairs and do not run inside a dungeon or raid (the party's run or the instance entrance owns the way out); a dead bot keeps its repop recovery. `StuckRescueMayRelocate` in `LongStuckRescuePolicy.h`. |
| Health and mana lines | `AiPlayerbot.LowHealth` (50), `AiPlayerbot.MediumHealth` (70) and `AiPlayerbot.MediumMana` (40) are the shipped defaults; many triggers read them instead of hard-coded numbers. |
| Sight | `AiPlayerbot.SightDistance` (60 yd) bounds the party-help scan and several travel and loot checks. |
| Chat gate | A bot whose activity is off ignores all chat; one that is not recording messages accepts orders only. The gate is published per bot for the packet hook and refreshed at most every 30 s. `PlayerbotAI::PublishChatGate`, `runtime/BotChatGate.h`. |

For player-facing consequences and troubleshooting, see [Known Limitations & Quirks](../play/known-limitations.md).

## 6. Chat rows from the Turtle build

The Turtle build kept a branch of strategy rows that talk: generic say rows, idle suggestions, role-play AI chat, guild-order rows and the hunter's ammo lines. Each was checked against this build. The say, ammo, suggestion and role-play rows became opt-in features; the guild-order rows stay host-run, with the reason below.

| Turtle row group | Turtle source | This build |
| :--- | :--- | :--- |
| Generic say rows: `critical health`, `low health`, `low mana`, `ranged medium aoe` -> `say::<condition>` | `strategy/generic/SayStrategy.cpp`, `strategy/actions/SayAction.cpp` | Ported as the `say` strategy and a native `SayAction` (`actions/SayAction.cpp`), opt-in with `TortoiseBots.Chat.Say` (default 0). The host owns the switch and the text (`host/TbBotSay.*`), the rules are core-free (`host/TbBotSayPure.h`): four rows, three English lines each, one line per bot per 30 s in `/say`. The triggers were already registered. |
| Hunter ammo say rows: `low ammo` -> `say::low ammo`, `no ammo` -> `equip ammo` + `say::no ammo` | `strategy/hunter/HunterStrategy.cpp`, `HunterLowAmmoTrigger` | Ported with the same switch. The trigger and its registration came back with the rows. A pool bot with the item cheat is refilled every tick, so the low-ammo row mostly speaks for a grouped player-owned hunter whose carried ammo drops under 100 rounds; the no-ammo row needs no party but only fires in the moment the equipped stack is gone while other ammo sits in the bags. `no ammo` keeps `equip ammo` first, as in the Turtle row. |
| Suggest rows: `often` -> `suggest what to do`, `often` -> `suggest trade` | `strategy/generic/EmoteStrategy.cpp`, `SuggestWhatToDoAction.cpp`, `BroadcastHelper.cpp` | Ported as the two `EmoteStrategy` rows and `actions/SuggestAction.cpp`, opt-in with `TortoiseBots.Chat.Suggest` (default 0). The actions rebuild the Turtle choices on this build's own pieces: a level-gated instance from the Turtle list, an unfinished quest through `ChatHelper::formatQuest`, a general line, and a trade-goods stack priced with `ItemUsageValue::GetBotSellPrice`. The host owns the switch and the text (`host/TbBotChat.*`, rules in `host/TbBotChatPure.h`): `/say` only, one line per bot per 5 min across both rows, a real player in say range, free pool bots that are not grouped or instanced. Channel posting and the `BroadcastHelper` text tables are not rebuilt. |
| Role-play AI chat: `rpg ai chat` | `strategy/generic/RpgStrategy.cpp`, `RpgAIChatAction` | Ported as the `rpg ai chat` row and `RpgAIChatAction` (`actions/RpgSubActions.cpp`), opt-in with `TortoiseBots.Chat.Rpg` (default 0). The Turtle action ran a language model and let the NPC answer; this build says one checked-in line in `/say` and the NPC never answers. `RpgAIChatTrigger` (`triggers/RpgTriggers.cpp`) fires on a unit rpg target, a real player in say range and the switch; the action spaces bots five minutes apart. No network call, endpoint or prompt store. |
| Guild-order rows: `guild order vendor`, `guild craft order`, `guild order buy`, `guild order take mail`, `guild disenchant service`, `guild order deliver`, `guild enchant order` | `strategy/generic/GuildStrategy.cpp` | Not strategy rows here, and not ported as rows: guild orders run in the host (`host/TbHostGuildOrders.*`, `host/TbHostGuildOrder*`, the store `tortoise_bots_guild_order`), which is where the supply chain, permissions and delivery live. The seven legacy action classes are not compiled in the live slice build, and the slice registers none of their names; a `GuildStrategy` carrying them would be dead rows next to the host tick that already drives every step. See [Guild supply](guild-supply.md). |

### Tank face-away positioning

The generic `tank face away` action uses a centroid of live nearby creatures whose current victim is the tank, rather than the selected target alone. The existing attacker set is bounded to 64 entries and at most 16 nearby held enemies; larger crowds or moving held enemies defer the sidestep. Same-map, same-floor party members within 50 yards supply the party centre; held enemies within 15 yards and 5 vertical yards constrain the position. Dormant creatures and mobs on other tanks do not contribute.

The trigger and action share the same fresh eligibility read, including tank strategy, stay/wait-for-attack, held current target and melee/stationary guards. The action keeps four seconds between successful move orders across target switches and deaths, and prefers the previous flank by a two-yard movement-cost margin for 30 seconds. Single-target candidates retain the existing 108-degree flanks; a point directly opposite the party is also considered. A resolved endpoint must remain in melee reach of all included enemies, keep the party outside their frontal half-planes with a small angular margin, and leave every included enemy in front when the tank faces any one of them. The straight segment may not cross a held enemy or put the held enemies on opposite sides of the tank. Ground/LOS/boss-anchor clipping is followed by another geometry check, plus creature-aura keep-out. A navigation path that bends away from this straight segment still needs live validation. No safe candidate means no face-away move and a three-second retry backoff before another action snapshot or LOS search; ordinary combat movement remains available. `AiPlayerbot.TankFaceAway` defaults on; set it to `0` and restart to disable this action. Both trigger and action refuse a marked dungeon-run hold/stand even when its combat stay strategy is absent.

This is a module movement policy, not a change to core attacks, taunts, rage or the separate raid `tank_face` action. It does not itself rotate the tank or claim to fix every source of back-facing. The pure geometry fixtures and compiled production-action seam cover target switching, settling, unsafe endpoints and explicit holds; neither is a live navigation/balance test.
