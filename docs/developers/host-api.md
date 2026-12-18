---
id: developers-host-api
title: Host Seams & Module Contract
category: developers
summary: "How the Forever module attaches to ForeverCore: bot sessions, lifecycle, script hooks, command entry points, host services, and data mirrors."
tags: [host-api, seams, c++, sessions, packets, contract]
relates_to:
  - developers-architecture
  - developers-strategy-engine
---

# Host seams and module contract

**Target:** ForeverCore (TrinityCore-based, branch `forever`) at the commit pinned in `forever/PINNED_CORE`.

**Purpose:** describe the generic core/module boundary the Forever build actually uses.

The core exposes generic capabilities. TortoiseBots assigns bot meaning to those capabilities.

```text
ForeverCore
    -> sessions, script hooks, public Player/Unit/Group APIs, DB2 data
TortoiseBots
    -> bot records, sessions, AI, commands, host services, gameplay behaviour
```

Normal gameplay systems do not need bot state. Do not reintroduce `WorldSession::GetBot()`, `WorldSession::SetBot()`, `Player::m_bot`, `sPlayerBotMgr`, `PlayerBotEntry`, or scattered module singletons into the core.

## 1. Build contract

| Option | Meaning |
| :--- | :--- |
| `BUILD_TORTOISEBOTS` | Builds the module library. Off by default; the core then builds and runs with no bot code. |
| `TORTOISEBOTS_SLICE1` | Also builds the legacy bot engine: the `ai/playerbot` files listed in `forever/SLICE-W4.txt`, the replaced factory and context sources, the shared run/why-trace runtime units, and the engine-facing host services (`forever/src/host/TbHost*.cpp`). |

The module refuses to configure beside the core's own PlayerbotV2 module: two bot systems would register two `.bot` command sets and two session drivers.

Sources are compiled from `forever/src` (recursively) plus the slice list. `forever/src/host` holds the host services and ForeverCore helpers.

## 2. Bot sessions

A bot is a `TortoiseBots::BotSession`, a `WorldSession` subclass created with the core's `isBot` flag. It uses only public `WorldSession` members.

| Aspect | Behaviour |
| :--- | :--- |
| Login | `BeginLogin(characterGuid)` builds the core's `LoginQueryHolder` and enters the world through the normal `HandlePlayerLogin` path, on the world thread. |
| Transport | No socket. The core skips socket teardown and the account-level `online` write, and clears only the bot character's online flag. |
| Inbound packets | Dropped, except `SMSG_SPELL_FAILURE`, `SMSG_CAST_FAILED` and `SMSG_SPELL_DELAYED` for the bot's own cast, which are copied into a bounded cast-result queue for the engine; `SMSG_READY_CHECK_STARTED`, whose fields the session keeps for the engine's `ready check` trigger (`host/TbReadyCheck.h`), the bot then answering through the core's own response handler; `SMSG_ROLE_POLL_INFORM`, kept as a pending role poll for the world tick that answers through the core's `CMSG_SET_ROLE` handler (`host/TbHostLfgRoles.h`); `SMSG_BUY_FAILED` and `SMSG_INVENTORY_CHANGE_FAILURE`, reduced to the result code for the failure queue below; `SMSG_SUMMON_REQUEST` and `SMSG_PARTY_INVITE`, kept as a pending flag for the world thread, which answers through `Player::SummonIfPossible` and the core's `PartyInviteResponse` handler (`host/TbHostSummonFlow.h`); the two quest-share offers (`SMSG_QUEST_GIVER_QUEST_DETAILS` with a sharing player, `SMSG_QUEST_CONFIRM_ACCEPT`), whose opcode the session keeps so the share poll can take a hand share with its sharer as the quest's giver and the game's party offer with no giver; and the guild offers: an owned alt's `SMSG_GUILD_INVITE` and `SMSG_PETITION_SHOW_SIGNATURES`, or any other bot's `SMSG_PETITION_SHOW_SIGNATURES`, copied into one host slot per bot and acted on by the world tick (`host/TbHostAltGuild`). The signature-list packet carries no sender, so the service also reads `CMSG_OFFER_PETITION` on the offering session (`ServerScript::OnPacketReceive`) and keeps that sender as a short-lived proof: an owned alt signs only an offer its own account made, a pool/free bot asks its own security check about that sender (`host/TbHostCharterSign`), and a request from anybody else never signs and never clears a stored proof. A queued client packet keeps its four opcode bytes at the front of the buffer and its read position at the payload (`WorldSocket::ReadDataHandler`), so the hook reads the offer from that position, never from byte 0. |
| Cast-result queue | Thread-safe; any sending thread may push. The engine drains it on the world thread at the start of the bot's turn. A refusal the engine caused synchronously is counted instead of queued. |
| Failure queue | The core's failed purchases and equipment changes (`SMSG_BUY_FAILED`, `SMSG_INVENTORY_CHANGE_FAILURE`), reduced to the opcode and the core's result code. Thread-safe; the engine's tell trigger takes one on the world thread and the notice is consumed when it is raised, so the same failure is never whispered twice (`host/TbFeedback.h`). |
| Teleports | The session acknowledges pending teleports and calls the host's teleport hook so the engine sees the landing. |
| Logout | `RequestLogout(reason)`; the next tick logs the character out. The engine brain is destroyed first. |

## 3. Lifecycle

`BotMgr` is the only owner of bot records and sessions.

```text
BotMgr::Login(characterGuid, master, free, pool, owned)
BotMgr::Logout(characterGuid, reason)
BotMgr::LogoutAll(reason)
BotMgr::CreateCharacter(accountId, name, race, class, gender)
BotMgr::Update(diff)            <- WorldScript::OnBeforeMapsUpdate
```

Rules the manager enforces:

- **One session per game account**, except owned bots of the same Battle.net account under the stated conditions. No caller can put two characters of an account into the world.
- **A new character gets a rolled look.** `CreateCharacter` picks one valid choice for every customisation group the race and gender have (from ForeverCore's own DB2 tables), checks the set with the core's appearance check and keeps the default look if the check refuses. Only creation rolls; an existing character keeps the look it loaded.
- **A bot is always a free bot when it has no master** and the engine is wanted: it grinds, loots and corpse-runs on its own. A masterless bot without the engine stands still.
- **A masterless bot that keeps dying is moved out.** On the dead-to-alive transition `BotMgr::TrackLife` calls `relocate::PostRevive` (`host/TbHostRelocate.cpp`, rules in `ai/playerbot/policy/death/RelocationPolicy.h`): a pool or otherwise free bot, with no master and no real player in its group, standing where the validated area level exceeds its own by more than five (or in a guarded hostile town, an isolated start zone or a town death loop) after the deaths the rule needs, is teleported once to a validated level-fitting zone; a sub-10 bot woken outside its band is sent home instead. `AiPlayerbot.RelocateHopelessDeaths = 0` turns both off.
- **The owner reclaims the character.** If the account's real session starts loading while a bot is in the world, the bot is asked to log out after a short guard window; its `Player` leaves and the human keeps the character.
- **Master grace.** A bot whose master logs out waits for `TortoiseBots.Slice.MasterGraceSeconds`, then logs out.
- **Shutdown.** The world script saves and logs out every bot while the world is still up.

## 4. Script hooks

The module registers no core patch. `AddSC_tortoisebots` creates the scripts below.

| Script | Hook | Use |
| :--- | :--- | :--- |
| `tortoisebots_world` | `OnConfigLoad`, `OnWorldInitialized`, `OnBeforeMapsUpdate`, `OnAfterReload`, `OnShutdown` | Load module and engine config, run the bot pass and host services, save/exit on shutdown. |
| `tortoisebots_player` | `OnCreatureKill`, `OnPlayerKilledByCreature`, `OnQuestStatusChange`, `OnLootItem`, `OnMoneyChanged`, `OnSpellCast`, `OnChat`, `OnChatSent`, `OnLogin`, `OnLevelChanged`, `OnFreeTalentPointsChanged`, `OnTalentsReset`, `OnLogout` | Dashboard events, bot life counters, commander chat orders, per-login/level syncs, engine teardown, and a count of executed auto-repeat ranged shots (the run leader's participation clock, `runtime/RangedShotLedger.h`). |
| `tortoisebots_unit` | `OnDamageSpell`, `OnHealOutcome`, `OnUnitDeath` | Death and fight numbers. Cancel a dying TortoiseBots character's pending pet load before the core clears the active pet slot. |
| `tortoisebots_group` | group hooks | Group bookkeeping used by the host services. |
| `tortoisebots_server` | `OnPacketReceive` | Reads the minimap-ping packet for a pending commander placement; a real player's `use` of a summoning object for the ritual fill and the summon routes; the core's handlers still run. |
| `tortoisebots_commands` | `CommandScript` table | The `.tb` GM/console commands. |
| Player command script | `PlayerScript::OnCommand` | Claims `.bot` before the core's lookup; without the engine or with the module off it declines and the core answers. |
| Addon script | `PlayerScript::OnAddonMessageSent` | TBM addon channel; queues requester key + text for a separate world `OnUpdate` drain, and records that the character's client has the add-on (which stops the one-time add-on hint). |
| Chat-in script | `PlayerScript::OnChat` | Copies whispers/party lines into bot inboxes. |
| Other host scripts | `PlayerScript::OnCommand` for `.autogear`, `ServerScript`/`PlayerScript` fight-monitor and battleground/LFG hooks | Registered by their host services in the slice build. |
| Mimic consumable | `PlayerScript::OnItemUse` | A real player's item use is copied as its item entry to each of his bots that has the mimic toggle (`host/TbHostMimic.*`); the bot's trigger poll hands it to the engine, which casts the class/level equivalent. The hook returns false, so the master's own use is untouched. |
| Raid chat | `WorldScript::OnUpdate` (1 s tick), `PlayerScript::OnSpellCast`, `UnitScript::OnUnitDeath` | The party/raid mechanic calls (`host/TbHostRaidChat.cpp`, rules in `host/TbRaidChatPure.h`). The cast and death hooks run on a map thread; they read only the unit in hand and the actor's own group reference, queue guids, entries, the map instance and that group id, and never a member list. The world tick resolves the queued group by its id, checks the audience and the wipe count, runs the rate limits and sends; a boss line goes to every group on the creature's tap list, and a priest in Spirit of Redemption counts as lost for the wipe test. Off by default (`TortoiseBots.RaidChat.Enable = 0`): every hook returns at its switch check and the tick does nothing. The config is read on `OnConfigLoad` and again at world start, when the spell store can resolve the bomb ids. |

## 5. World tick

`WorldScript::OnBeforeMapsUpdate` calls `BotMgr::Update` first; that pass drains the chat arrivals queued since the last tick, confirms pending character creations and then updates the bots. After it the world script runs the pool reset and (slice build) passing buffs, the pool scheduler and character creation, the battleground service, the dashboard, and the slice-build run/feed/trace services.

Bot scheduling and the per-tick budget are described in [Strategy Engine & Action Scheduling](strategy-engine.md).

Each visit of a bot in the world pass opens with `BotManager::CheckNewPetSpawn` (before the engine's throttled step, so not only when the AI runs): the first time a bot's current pet guid is seen, the pet's position and line of sight against the owner decide whether it is moved beside the bot once (thresholds in `runtime/policy/pet/PetSpawnPolicy.h`). The check runs before the maps update, so a pet a summon or Call Pet cast created inside the previous map update is moved before its own update can act on the bad spawn.

The scan that classifies every bot also pushes the core's 4 s login pet resummon out while the bot is in combat or badly hurt (`runtime/policy/pet/PetResummonGuardPolicy.h`; host entry `tbhost::pet::DeferPetResummonInDanger`). The core fires that resummon from `Player::Update` without a combat check, and a pet load started in the tick a bot dies is an abort: `Player::setDeathState` clears the stable's current-pet row while the pet is still loading, and the death's `RemoveAllControlled` then UnSummons it into `Player::RemovePet`'s assert. The push lands before the maps update, so the timer is moved before the tick reads it; the pet comes back when the fight is over.

The module is inert when `TortoiseBots.Enable = 0`: no bot is created or logged in, `.tb login`/`.tb create` refuse, and `.bot` hands the word back to the core. Building a bot's brain needs the engine config; if `aiplayerbot.conf` is missing or `AiPlayerbot.Enabled = 0`, the brain cannot be built and the bot keeps the spike behaviour (a bot with a master follows and assists; a masterless bot stands).

## 6. Command entry points

| Entry | Path | Rules |
| :--- | :--- | :--- |
| `.tb …` | `forever/src/TbScripts.cpp` command table, handlers in `forever/src/host` | GM permission by default; the console may use most rows. `.tb create` needs the account-creation permission; `.tb pool prune` needs the GM permission and `confirm` for the destructive half. |
| `.bot …` | `host/player/TbPlayerCmd.cpp` | Player words (help/version/features, who/roster/list, add, logout/remove, follow/stay/attack/flee, summon, revive, stats, maintenance, choice/service/totem/blessing/behavior, autogear, lfg). Inline on the world thread. |
| TBM addon messages | `host/TbAddonChannel.cpp` plus the `TbAddon*` verb services | Prefix `TBM`; bounded queue; a separate world `OnUpdate` drain; Send/Ack/Err answers. |
| Bot chat | `host/chat/TbChatIn.cpp` | `PlayerScript::OnChat` copies the line; the engine's `chat` strategy turns registered words into triggers/actions. |

`.bot` and `.tb` are separate surfaces: `.tb` is the server operator's/test surface, `.bot` is the player's. Do not document one as the other.

## 7. Host services

`forever/src/host` holds the server-side features the engine and the commands ask about. The main groups:

| Group | Files (representative) | What they answer |
| :--- | :--- | :--- |
| Pool | `pool/TbPoolCreate`, `TbPoolRegistry`, `TbPoolReset`, `TbPoolScheduler`, `TbPoolDayRhythm` | Pool accounts/characters, the registry, reset, the login/logout scheduler, and the day rhythm: the world clock, the real-player snapshot, the busy fact, the walking departures and the stored logout points. |
| Commander/orders | `cmd/TbCmdBinding`, `TbCmdOrders`, `TbCmdFeeds`, `TbPlace`, `TbOrders` | Commander bindings, party orders, position feeds, placement, stored orders. |
| Guild | `TbHostGuild`, `TbHostGuildJoin`, `TbHostAltGuild`, `TbHostCharterSign`, `TbHostGuildMail`, `TbHostGuildOrders*`, `TbHostGuildOrder*` | Guild participation, the player-asked invite into a bot-run guild, the owner's invite and charter for an owned alt, the security-checked charter answer of every other bot (pool/free and hired), mail, order board, farm/craft/enchant/disenchant/fish services. |
| Auction house | `TbHostAuction`, `TbHostAhMarket*` | Market reading/supply and the seller/buyer service the engine consumes. |
| Errands/professions | `TbHostCapitalErrands`, `TbHostDowntime`, `TbHostProfession`, `TbHostFishing`, `TbHostThievery` | Capital errands, the player-ordered downtime town errand (walk to a class trainer, vendor, repair NPC and back; the engine and Think stand down while the window walks the bot), profession travel/craft, fishing, pickpocketing. |
| Mail and trade gold | `TbHostMail`, `TbHostMailPure` | The `sendmail` and `trade <money>` whispers: a mailbox send through the core's mail handler, the item/money refusal rules (soulbound, conjured, guild-order stock, more than the purse), cash-on-delivery for an unclaimed pool bot's item, and the coins placed through the core's trade-gold handler. |
| Group Finder fill and bot crews | `TbHostLfgFill`, `TbHostGroupFinder`, `TbHostBotLfg`, `TbHostLfgRoles` | The Classic Group Finder listing board and the dungeon fill: a listing starts a fill timer, a search posts bot-led listings through `GroupFinderListings`, and an Apply or invite joins the player to one. `TbHostLfgRoles` remembers the role a player picked in the Group Finder window or with `CMSG_SET_ROLE` (the core drops a solo player's role) so the fill counts it, and answers a party role poll for bots through the core's set-role handler. `TbHostBotLfg` also forms server-owned crews of four free bots from `ai_bot_lfg_plan`, advertises them in LookingForGroup and takes a whisperer into the open role. Nothing writes `sLFGMgr`. |
| Open-world PvP | `TbHostWorldPvp` | Gives the seek role to a share of free bots and honours the core's PvP state. |
| Raids | `TbTactics`, `TbH3`, `TbH4`, `TbOnyxia`, `TbOnyxiaGround` | Raid tactics, group-fight commands, boss observation. |
| Raid orders | `TbHostRaidTactics` | The player's `raid status`, `raid tankface` and `raid douse` orders: one status read per bot, one step along the checked route away from the raid for the tank a boss holds, and one item cast on a rune object. The only raid-specific facts are the rows of `forever/data/raid/douse.csv` (item, game-object and instance-record ids), checked against the core's item and game-object stores at startup; the code names no boss, map or item. |
| Raid groups | `TbRaidLayout`, `BotMgr::Login`, `BotMgr::JoinParty` | Behind `TortoiseBots.Raid.Enable` (default 0) the host's party joins form raids up to 40: a sixth member converts the party with the core's public `Group::ConvertToRaid`. `.tb layout` applies the legacy `runtime/RaidLayoutPolicy.h` plan through the public `Group` subgroup and member-flag calls. No new core seam; see `forever/docs/RAID-GROUPS.md`. |
| Raid consumables | `TbRaidConsumables` | The compiled consumable table, the map and mode gate for one bot, and the held/due/uncovered answers `.tb state` prints; every row is checked against the item and spell mirrors at startup, a free cast is chosen from that checked index by the bot's role and category (a weapon row only for the main-hand weapon family the table names), and a weapon slot counts as kept only for one of the table's own temporary enchantments. The brain's due list (the same held/due answers, plus `GroupHasRealPlayer`: a group with a real player in it) drives the `raid consumable` trigger and action; mode 1 uses the bag item the host hands with its target (`BagUseFor`: a weapon row's equipped main hand, refused when the weapon does not fit), mode 2 casts the checked index row. A use the core refuses is held on one named cooldown (`RefusedUseRetry`, 30 s) so it is not repeated every trigger. |
| Automations | `TbAutoTrain`, `TbAutoSkillSpells`, `TbClassQuestSpells`, `TbTalents`, `TbAutoProfs`, `TbAutoTools`, `TbAutoHunterPet`, `TbAutoFood`, `TbAutogear`, `TbMountShop` | Login/level syncs that keep bots trained, profession-skilled and specialized, geared, fed and mounted. |
| Rolls/party state | `TbRollVote`, `TbRollWon`, `TbPartyState` | Loot-method votes, won-roll reporting, party state queries. |
| Alt-bots | `TbHostAltBots`, `TbHostAltLevelZone` | A player's own character playing on its own after it leaves the group, and the one-time move of a starting alt to a zone that fits its level. |
| Instance tidiness | `TbHostAbandoned`, `TbHostAbandonedPure` | The 15-second sweeps that bring pool and autonomous bots home from an instance no real player is in, and that disband orphaned bot-only parties (skipping bot-only parties explicitly formed with `.tb party`, per `ExplicitPartyPolicy.h`, until disbanded or a real player joins or leaves), plus the map-change pass that lets an owned bot follow its player out of an instance. |
| Ready check | `TbReadyCheck`, `TbReadyCheckPure` | The bot's answer to the core's party ready check (the session's `SMSG_READY_CHECK_STARTED`), TB's readiness checkers and thresholds, the readiness line whispered to the player, and `.bot action ready` / the addon's `action ready`, which run the same engine action. With `AiPlayerbot.ForceRebuffOnReadyCheck` on, an out-of-combat check is reported and held (`Defer`, a raised session start), the top-off window runs, and the `ready reply` action answers the held start by serial; a manual order and a bot in combat answer at once. The defer/cap rule is `ai/playerbot/ReadyRebuffPolicy.h`. |
| Summons | `TbHostSummon`, `TbHostSummonFlow`, `PlayerConvenience` | A bot's answer to a party invite (`SMSG_PARTY_INVITE`, through the core's `PartyInviteResponse` handler) and to a summon request (`SMSG_SUMMON_REQUEST`, through `Player::SummonIfPossible`), the summon-on-accept condition dials, the meeting-stone/innkeeper routes a player's summoning-object use starts, and the one summon service `.bot summon` and the engine's catch-up calls share: beside-spot landing, pet hand-over, arrival follow restore. |
| Runs/plans | `run/TbPlanCommands`, `TbRunCommands`, `TbRunHooks`, `TbPlanUnits`, `TbRunTasks`, `TbRunPlan` | Dungeon plans and the run controller. `TbRunPlan` is the engine-facing read of a bot's run: its plan (`PlanOfMember`, the plan's must-interrupt list), the current step's fight anchor (`FightAnchorOfMember`, the runner chase's leash centre), the live packs around a chased runner (`RunnerPacksOfMember`, the run's own flee read, cached per runner) and the `interrupt` event a rotation kick appends to the run ring. `TbRunHooks` answers the engine's few questions about a running run (`BotCommands::IsInRunningDungeonRun`, `IsRunKillFirst`, the armed area triggers, the plan map, and `RunEscortNpc`: the NPC an escort event protects, whose attackers the tank's taunt value takes off it). |
| Dashboard/observability | `TbDashboard`, `dash/TbDashLink`, `dash/TbDashRuns`, `host/TbDashboardLauncher` | Dashboard state, UDP feed (including the plan row’s `x`, `y` and `z` for each reported run step), run summaries, and the one dashboard program the server starts and stops itself (its decisions are the core-free `host/TbDashboardAutostartPure.h`, the busy-port check is the core-free `host/TbDashboardProbe.h`, and `host/TbDashboardWorkerThread.h` joins the start worker on every exit path). |
| Lua API | `TbLuaBots` | Provider for the ForeverLua bot API; compiled only with the engine and `BUILD_FOREVER_LUA`. |

`host/TbHostRaidTactics.cpp` is one-shot world-thread code with no engine key and no new registry entry: `raid status` reads each bot's own strategy graph and the boss-tactic map tables, `raid tankface` refuses a tank that is feared, charmed, confused, stunned, possessed or rooted (the step would replace the core's own control movement at equal top priority), then picks a landing point from the live group's centroid, checks the route to it and walks that checked route once (no second pathing at launch or after an interrupt), and `raid douse` casts the table item's on-use spell on the nearest rune the owning instance script does not record as doused, counting only that record's move to done. It reads no database: the douse rows are checked against the object manager's item and game-object stores at startup, and a row the core does not know is logged and dropped; the rune record ids are only read in the instance script that owns them. The pure half (`host/TbRaidTacticsPure.h`) holds the geometry, the path rule, the pick, the rune-record test, the refusal text and the answer caps, and is tested standalone.

A host service is engine-facing code. It may include legacy headers and read `Player`/`Unit` state on the world thread; it must not keep a `Player` pointer across ticks.

`host/TbHostAltLevelZone.cpp` runs once per alt start (from `TbHostAltBots.cpp`'s `TryStart`, and only when the exit picker asked for nothing, so an instance or battleground release stays first). A bot outside the zone band that fits its level is moved once to a graveyard spot of a zone that does; the rule is core-free (`host/TbAltLevelZonePure.h`), and the spots are the committed table `forever/data/zones/alt-level-spots.csv`, compiled into `host/data/TbAltLevelSpots.gen.h` and checked row by row at startup against the core's safe-loc, map and area stores and its loaded terrain data (the destination's tile is loaded first, so a cold grid answer never decides): a row is kept only when the core places its point in the zone the row names, and its level is the world's own zone level, the lookup the start check reads, never the level compiled into the table. It adds no engine registry key: the switch is `TortoiseBots.AltBots.LevelZone` in `tortoisebots.conf`, and the engine facts it needs (the validated zone level, `AiPlayerbot.AvoidHostileTowns` and the guarded hostile-town test) come through `host/TbEngineBrain.h`, so the file includes no legacy header and no database query.

`pool::dayrhythm` (`forever/src/host/pool/TbPoolDayRhythm.{h,cpp}`) is core-facing code that compiles in both slice builds and includes no engine header. The scheduler calls `BeginPass()` once a pass (a snapshot of every real player's map, instance and position), `Busy(bot)` from its sync, and `ArrivalAllowed(guid)` before a login; `BeginDeparture` / `TickDeparture` / `EndDeparture` drive a walk with `MotionMaster::MovePoint` and read the core's `RestMgr`, `Map::GetHeight` and `IsWithinLOS`. The inn index is one pass over `sObjectMgr->GetAllCreatureData()` on a continent map, built once. Nothing here queries a database or runs off the world thread. The one `TbBotMgr.cpp` change is the pause gate: `pauseEngineForErrand` is also true while `dayrhythm::HasActiveDeparture(me)`, so a walking bot's brain does not fight the walk.

### The Lua bot API provider

`host/TbLuaBots.cpp` is the module side of the ForeverLua bot API. It is compiled only when the engine and `BUILD_FOREVER_LUA` are both present, registers one provider for the server's lifetime, and answers nothing while `TortoiseBots.Enable = 0`; a shutdown holds it unavailable even if a later config load turns the module back on.

It gives scripts two things:

- A per-tick snapshot of the bots in the world (owner, group, role, spec, master, commander, last order, run) and the run ring's step/stop events.
- Orders. Every verb reaches the same module entry point the `.tb` command uses, so a script gets the console's checks, refusals and behaviour rather than a copy. A script has the server console's authority, not a player's: the checks that ask who is calling pass, and every check about the world still applies.

Run events wait in a bounded stream of 4096 rows. If the engine does not take them in time, the oldest rows are dropped and the next take starts with one `RUN_LOST` event that carries how many were dropped; a shutdown still hands over what it holds with one last take after the provider turned unavailable, and a disabled module keeps nothing.

Order rules a script can see:

| Rule | What happens |
| :--- | :--- |
| Ticket lifetime | A queued order answers a sequence number and ends once with `ok` or `fail:<code>`. A synchronous verb (crowd control, place, the run verbs) answers at once, unless the run stop came in a fight: that ticket ends on the next pass, once the run has really stopped (the run stops at once; only the party release waits for the fight). |
| Run stop in a fight | The verdict is accepted and the ticket ends `ok` only when the run has ended (or its record is gone), which a stop makes happen at once; the party release (the bots' `stay`) waits for the fight, at most 90 s. |
| Place | The player's own refusal code travels back in the verdict. The `cursor` anchor is refused with `cursor-needs-ping`, because it completes on the commander's minimap ping and a script cannot send one; the replies still go to the commander's chat. |
| Follow / assist member | The named character must be in the world, another member of the bot's own party, and not the bot itself. A follow of a named member also needs the `follow target` action at hand-off, the same as `.tb order`. |
| Outcome store | The newest word of at most 4096 orders is kept. Past that, the oldest order ends `fail:evicted` immediately instead of timing out as `lost`. |

The provider reads no database and keeps no `Player` pointer across ticks; `snapshot`, `submit`, `outcomes` and `takeRunEvents` run on the world thread.

## 8. Data helpers

The module reads item and spell data through ForeverCore's own `ItemTemplate` and `SpellInfo`. Two small headers keep the classic values that the core does not expose directly:

- `host/TbItemTemplateHelpers.h` — item facts the core keeps behind accessors or in another table (damage rows, required level, stack size, effect category/spell id, resistances).
- `host/TbSpellHelpers.h` — classic spell values from the core's `classic_spell_value`/`classic_spell_cost` rows (effect base points, dice, mana), the school index of a school mask, the Classic name for a core-renamed spell, and the immunity/power questions.
- `host/TbSpellChains.h` — the rank chains (the core's own chain, the SkillLineAbility links and the trainer prerequisite links), so no rank question is answered by name or level.

Features that do not work yet are listed in `forever/docs/UNPORTED.md`, counted through `host/TbUnported.h`, logged once (`TortoiseBots: not ported yet: <name>`) and printed by `.tb unported`. A helper returns "the action did not happen", never an invented value.

## 9. Ownership model

The run task adapter's `BeginRitual` accepts only the current plan's altar and
owned named roster. It shares `Update`, `Cancel`, `StateOf` and `Busy` with the
object tasks. Its aggregate reply confirms the following hold's `InstanceScript::GetData`
event start, not packet delivery. Ritual facts read this reply and the same event
id. Core interaction remains the typed `GameObjUse` session handler; the module
never writes encounter state. `TbRunRitualPure.h` holds bounded transition rules.

| Responsibility | Owner |
| :--- | :--- |
| Network session lifetime | Core `World` |
| Bot session lifetime | Module `BotMgr` |
| Character load/save, map, spells, combat | Core |
| Bot AI, strategy graph, decisions | Module (engine brain, slice build) |
| Bot commands and chat | Module |
| Pool registry rows | Module (`forever/sql` tables) |
| Durable module tables | Module migrations in `forever/sql/{world,characters}` |
| Module settings | `forever/conf/tortoisebots.conf.dist` |
| Engine settings | `forever/conf/aiplayerbot.conf.dist` (generated from the code's reads) |

## 10. Checks

Before claiming a module/core pair works:

- `forever/tools/slice_registry_check.py` — the generated registry matches the full build's keys and creators.
- `python3 forever/tools/gen_aiplayerbot_conf.py --check` — the shipped engine config is current.
- `python3 tools/verify_okf.py` — the docs graph and links resolve.
- The module build with `TORTOISEBOTS_SLICE1` on, and the option-off build, both configure and compile.

[`UNPORTED.md`](../../forever/docs/UNPORTED.md) and the notes in `forever/docs/` record why a feature is out and what porting it needs.

Placement order lifetime: a successful `guard` cancels queued automatic walk-backs and replaces the hold; a failed guard keeps it. `resume` waits for its own follow result even when another order is queued. A failed follow keeps the placement and tells the connected commander. Automatic walk-backs and row-release follows do not supersede a pending minimap ping; explicit commands still do.

### Instance-data holds and combat

An instance-data hold with listed creature entries reads those units inside the existing bounded event area as well as the instance completion value. The combat guard needs the awake units even when combat starts before the hold's first non-combat tick. That read enables the event guard; the instance value remains the completion authority. Dormant, immune, evading and held-CC units remain excluded from attack orders. A hold without listed entries and object-completed holds retain their existing read behavior.

The run's ordinary move/come order parks its leader using stay. Tank assist inherits the movement action's stay usefulness gate, while melee has its own usefulness rule. Stay blocks replacement via tank assist and closing movement, but does not itself invalidate a valid current target. The hold's existing bounded attack order ends stay for an awake event unit; it does not globally remove player stay or change target validity.

The host `attack`/`assist` order cancels queued movement and ends stay before dispatching its mark-based attack. Run-owned attacks on registered run leaders also remove restored follow from the non-combat and reaction engines (other members retain follow): a brief out-of-combat gap between event waves must not re-park the tank before it reaches the next awake unit. Autonomous attacks retain their existing movement rules. The compiled host-seam regression is `forever/tools/test_run_attack_release.py`; it covers repeated Keeper deaths and out-of-reach replacements, including the next leader-parking tick.
