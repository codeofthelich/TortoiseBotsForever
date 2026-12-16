# Slice 9, package L9: item loot, group-loot rolls, the item usage value

Branch `s9/l` (from `port/forever`), worktree `~/wt-s9-l`, build slot 2. Spec: `FOREVER-SLICE9-SPEC.md` section 6 row L9 and the lead decisions of 2026-11-20:
**group loot, greed only, no auto-equip, at least 12 free bag slots**. Core pin 6517af0, `~/ForeverCore` untouched (zero core changes). No server was started.
Owner decision 2026-11-22 retires greed-only (TB parity, `feat/f-rollvote`): TB's need/greed/pass votes reach the wire, constrained only by the roll's own vote mask.

## 1. What loot and rolls do on ForeverCore now

| Part | What happens | Where |
|---|---|---|
| Open a corpse | unchanged (slice 2): `HandleLootOpcode` through `LootOpenCompat`; the engine event `loot response` is raised by the open | `TbCompat_I2.h` `LootOpenCompat` |
| Read the window | the event's packet is rebuilt: money from `Loot::gold`, one row per item the core shows this bot (`LootItem::GetUiTypeForPlayer`, Loot.cpp:212) in the 1.12 row layout `StoreLootAction` reads; slot type 0 = takeable (ALLOW_LOOT, OWNER), 1 roll running, 2 locked, 3 master: the loop skips everything but 0 | `TbCompat_I2.h:142` `LootWindowReadCompat` |
| Slot rights | `BotMayTakeLootSlot` is fed from the same UI type: blocked = roll ongoing, shared allowed = ALLOW_LOOT/OWNER, quest copy = `needs_quest && !follow_loot_rules`, FFA copy = `freeforall` | `TbCompat_I2.h:212` `LootSlotFactsCompat` |
| Take an item | `CMSG_LOOT_ITEM` into `HandleAutostoreLootItemOpcode` (LootHandler.cpp:77); the request names the Loot's own guid; the core runs `Player::StoreLootItem` (Player.cpp:28834) with every check | `TbCompat_I2.h:235` `LootAutostoreCompat` |
| Allowed to take | `IsLootAllowed` runs (T's rules: always/skip lists, unique, quest items, loot strategy); quest items from F's item objectives | `TbCompat_I2.h:248` `ItemLootingUnportedCompat` (false), `:252` `QuestRequiredItemCompat` |
| What the corpse offers | `LootContentForCompat` (items takeable now), `LootStatusForCompat` (gold, items, rolling items count as unfinished), `CorpseHasVisiblePersonalItemForCompat` (`Loot::hasItemFor`) | `TbCompat_V2.h:74`, `:209`, `:229` |
| Bag floor | an item that needs a NEW slot is left when two or fewer bag slots are free (stacking is always allowed; an ordered item is exempt). The start check of 12 free slots is package C9's | `TbCompat_S9.h:269` `LootBagFloorCompat`, `LootAction.cpp:693` |
| A group-loot roll starts | the roll is in `Player::GetLootRolls()` (Player.h:2358, the core's read-only list of rolls waiting for this player). `WorldPacketTrigger::Check` polls it for the two triggers `loot start roll` and `loot response`, builds the legacy event packet `[owner guid][slot][item id][0][0][timeout]` once per roll and hands it to the existing `LootStartRollAction` | `WorldPacketTrigger.h:24`, `TbCompat_S9.h:119` `PollPacketEventCompat` |
| The vote | `RollOnItemInSlot` is the ONE sink: vote normalised, then `RollVoteCompat` constrains it to the roll's own vote mask (`TbRollVoteMaskFallback`: NEED not offered -> GREED, GREED not offered -> PASS) and sends the typed `CMSG_LOOT_ROLL` packet into `WorldSession::HandleLootRoll` (LootHandler.cpp:507) | `LootRollAction.cpp:595-597`, `TbCompat_S9.h` `RollVoteCompat`, `host/TbRollVote.h` |
| Roll winner | the core stores the item itself (`LootRoll::Finish`); the `loot roll won` trigger is fed by the PollRollWon host poll, so `log roll won` logs the win and `equip upgrades` equips it when it is an upgrade (piece C) | `TbRollWon.h`, `slice_gen_context.py` SLICE9_KEYS comment |
| A chest | `LootGatherUnportedCompat(object)` is false for a game object chest, so `DoLoot` casts the opening spell as on T; the chest window is announced by the same poll (game object owners only) and read like a corpse. Herb/ore nodes, skinning, pickpocket, fishing stay unported | `TbCompat_I2.h:191`, `TbCompat_V2.h:137` |
| Loot tables | `creature_`, `gameobject_`, `reference_`, `item_loot_template` are copied once (first use, or `LootTablePreloadCompat()`), through a guarded reader (information_schema first: a missing table or column reads empty, never aborts the server), into the layout classes the readers use. Used by the chest check (`IsCommonWorldProp`); the shared drop maps stay unported | `TbCompat_V2.h:298-390` |

Honest votes (owner decision 2026-11-22, TB parity): TB's need/greed/pass — item usage, etiquette, explicit `roll need|greed|pass` — reaches the wire; only the roll's own vote mask constrains it (NEED not offered -> GREED, GREED not offered -> PASS). `ShouldWaitForPlayers` is not reached for a bots-only party (no real player in the group); with `GroupLootTimerCompat` = 0 the bot votes at once in any case.

## 2. The compat pair

`forever/src/compat/TbCompat_S9.h` and `ai/cmangos-compat-s9.h` (same names, T bodies are the original expressions): `BotRollVote` (alias of T `RollVote`, F `RollType`), `ROLL_NOT_VALID`, `MAX_ROLL_FROM_CLIENT`, `BIND_WHEN_PICKED_UP`, `BIND_WHEN_EQUIPPED`, `ITEM_SPELLTRIGGER_CHANCE_ON_HIT`, `ITEM_CLASS_JUNK`, two aura names; `PollPacketEventCompat`, `NoteLootWindowAnnouncedCompat`, `RollVoteCompat` (F constrains the vote to the roll's mask via `host/TbRollVote.h`), `LootItemOfSlotCompat`, `LootItemAtIndexCompat`, `LootItemAllowedForCompat`, `MemberInLootRangeCompat`, `GroupLootTimerCompat`, `RandomRollCompat`, `AddRandomPropertyStatsCompat`, `LootBagFloorCompat`, `AuctionItemCountCompat`, `QuestIncompleteCompat`, `QuestSourceSlotsCompat`/`QuestSourceItemCompat`, `SkillLineIdCompat`/`SkillLineCategoryCompat`/`SkillLineAbilitySkillCompat`/`SkillLineAbilitySpellCompat`, `ItemRequiredHonorRankCompat`, `ItemDisenchantIdCompat`, `PlayerAmmoIdCompat`, `EquipSlotOfProtoCompat`. Edited in place (slice-2 files, same names): `TbCompat_I2.h` (`LootWindowReadCompat`, `LootSlotFactsCompat`, `LootAutostoreCompat` now takes the `Loot*`, `LootGatherUnportedCompat` now takes the object, `ItemLootingUnportedCompat`, `QuestRequiredItemCompat`), `TbCompat_V2.h` (see table), and the Turtle twin `cmangos-compat-s2i.h` for the two changed signatures. `AuctionEntry` (F, `TbCompat_Unported.h`) gained the four field names the price code reads; nothing creates one.

Shared files changed on the Turtle side, each with the T behaviour word for word: `LootRollAction.cpp/.h` (`RollVote` -> `BotRollVote`, the helpers above), `ItemUsageValue.cpp/.h` (helpers; `IsItemUsedBySkill` takes `uint32`), `LootAction.cpp` (two helper calls, the bag floor, T false), `WorldPacketTrigger.h` (T no-op poll). Test pin updated: `tools/test_quest_source_item_wiring.py` (the quest source fields moved behind `QuestSourceItemCompat`; the twin is pinned instead).

> **Integration (batch 3, merge into main).** `AhDepositMinCompat`/`AhDepositRateCompat` were dropped: main already reads both auction-deposit settings through the W2 config helpers (`WorldU32ConfigW2`/`WorldFloatConfigW2`, `forever/src/compat/TbCompat_W2.h`, included by `ItemUsageValue.cpp` through `ai/playerbot/TbCompatW2.h`), and the same branch's `SLICE9.txt` line pointed at that file, so the two helpers were left without a caller.

## 3. Registry and slice list

- `forever/tools/slice_gen_context.py`: `SLICE9_KEYS` = strategy `roll`; actions `loot start roll`, `loot vote`, `loot roll`, `auto loot roll`, `roll`, `release loot`, `log roll won`; triggers `loot start roll`, `loot vote`, `loot roll`, `loot roll won`; values `active rolls`, `seen need rolls`, `item usage`, `skip go loot list`. Generated file: 39 strategies / 143 actions / 161 triggers / 210 values. Piece C feeds `loot roll won` from the PollRollWon host poll (`forever/src/host/TbRollWon.*`); still left out on purpose: `delayed roll`, `equip upgrades` (fed by the maintenance keys, W6_KEYS), `item push result` (fed by the same strategy's bag-generation poll). `SliceMissingKeyGuard.h`: inert stand-ins for `std::vector<uint32>` (`craft spells`) and `std::vector<MountValue>` (`mount list`), which `ItemUsageValue.cpp` reads.
- `SliceAiFactory.cpp`: every non-combat kit gets `roll`; the tank (leader, carrier) gets `loot` and `roll` too (it had neither). One token each: the merge worker may drop the tank's `loot` if the run's own loot steps clash.
- `forever/SLICE9.txt` = the slice-4 list plus `LootRollAction.cpp` and `ItemUsageValue.cpp` (the "# L9" trailer). **Integration batch 2 merged after this list was cut:** `forever/SLICE9.txt` is now the union that the merge of `tbf/main` into `integ/batch-2` wrote: this list plus every path of `forever/SLICE11.txt` it lacked (87 lines under the "Integration batch 2" trailer), 265 paths, and it is still what CMake and `slice_registry_check.py` read, and every earlier list is a subset of it. CMake and `slice_registry_check.py` read it. List the L9 files for a census: `FOREVER_SLOT=2 FOREVER_CENSUS_LIST=forever/SLICE9.txt forever/tools/vm-census.sh "" 14` (the whole list; the two L9 files alone are the last two lines). The merge worker combines the L9 trailer with SLICE8.
- The four stand-ins of `ItemUsageValue` in `SliceLinkStubs.cpp` are deleted. `UnportedFeatures.h`: `ItemUsage` row removed; `LootItems` -> `LootBoost`; `LootTables`, `GatheringLoot`, `IncomingLoot` re-worded (`UNPORTED.md`, "slice 9" section).

## 4. Things the merge worker must know

- Rebased onto main (S5+S6 merged): the loot table copy now reads through `WorldQueryCompat` (TbCompat_S5.h, included at the top of TbCompat_V2.h); `forever/SLICE9.txt` = the newest `SLICE5.txt` + the L9 trailer; the AH deposit reads use main's `WorldU32ConfigW2` / `WorldFloatConfigW2`.
- `LootTablePreloadCompat()` is optional: a boot hook may call it (`OnWorldInitialized`); without it the tables are copied on first use (a few hundred ms on the world thread, once per table).
- `loot response` poll covers game object windows only. A chest opened by an order (package O9) arrives as that event; O9's result check reads the item in the bags.
- The roll poll runs inside the trigger check, which runs in the engine tick: no packet parsing (the core's `GetLootRolls()` is the source); the only host change on the vote path is the mask fallback (`host/TbRollVote.*`). Rolls of a bot that logs out with a window open leave one small memo entry until the bot's next poll prunes it.
- Not done on purpose: auto-equip, master loot, `PERSONAL_LOOT` (reads as unsupported by the policy), gathering/skinning, the shared drop maps, `loot roll won` / vote echo.

## 5. U4: a roll vote from a socketless session (answered at merge time, one RFC boot after L9)

Needs a worldserver built option ON from the merged tree, a free test server (`docker ps --format '{{.Names}}' | grep -c forever-world` = 0), and a party of at least two bots on a group-loot party (a new group gets `GROUP_LOOT`, threshold uncommon, spec fact 5). Pattern: `~/forever-build/s6m-sess.sh` (`start`, `ready`, `c "<cmd>" [s]`, `log`, `stop`); copy it to a new session script, point it at the new binary.
1. `start`; `ready` (World initialized). Boot lines to read: `slice: registered 18/54/78/174`, `slice: N features not ported` (75), no `slice: missing ...` line naming a loot key.
2. `c "tb login <tank> <commander>"` and the same for a second bot (a priest or arms warrior), then the group exists (`tb where <bot>`); the commander is a GM outside the group, as slice 4 C4.
3. Put the party into Ragefire Chasm with the slice-4 sequence (`TB-COMMANDS.md`: `.tb tele ... to ...`, `.tb enter`; the entry rule is level 10), the group loot method is the default of a new group (spec fact 5: `Loot.SharedEncounterLoot` 1, threshold uncommon).
4. Let the party fight (the slice-3 pull/fight orders) and kill mobs until the first green (uncommon) item drops: the owner bot opens the corpse (`LootOpenCompat`), which starts the roll (`Loot::OnLootOpened`).
5. Expected in `world.out`, in this order: `LootRoll` start for the owner corpse (the core's `LogTable`/`LogGiven` lines of `playerbot.v2` at INFO), a `[BOT LOOT]`/`LootRoll` event row per bot (`bot_events.csv`, event `LootRoll`, vote = the TB vote: need for an upgrade, greed to vendor, pass where TB passes), then the core's `roll winner takes it` line (`playerbot.v2` `LogGiven`) and the item in the winner's bags (a bag listing of the character). PASS = every bot voted its TB vote once, one winner, no roll timed out (no `all passed`/60 s gap), no crash.
6. FAIL signatures and what each means: no `LootRoll` row at all -> the poll did not see the roll (check `Player::GetLootRolls()` non-empty with `.tb where`, the `roll` strategy on the bot, `slice: missing trigger loot start roll`); a vote row but the roll times out -> `HandleLootRoll` did not reach the roll (the session has no Player, or the loot guid differs: compare `Loot::GetGUID` with the owner); a crash in `LootRoll::PlayerVote` -> the session lacks something `SendRoll` needs (note the stack and stop). `stop` afterwards.

### 5a. Cross-check against the ForeverCore team's own module (read only, nothing copied; `~/ref-wfb`, `PlayerbotAPI.cpp` `loot_roll` and `loot_corpse`)
Their roll vote is `p->GetLootRoll(loot_object, loot_list_id)` then `roll->PlayerVote(p, vote)`; `WorldSession::HandleLootRoll` (LootHandler.cpp:507) is exactly those two calls on `GetPlayer()`, so our `RollVoteCompat` is the same path. It confirms: (1) the vote needs only the Player and the roll in its own list, no client and no socket state (their bots have no client either); (2) `loot_object` is the Loot's own GUID (`IsLootItem` compares `m_loot->GetGUID()`), which is what we pass; (3) the roll list holds a roll for a player that never opened the corpse, and the rolls an open started stay alive after the opener releases the window (their party-loot path does `SendLoot` + `DoLootRelease` at once): our release after the take does not cancel rolls. Nothing to add for session state or looter status. It does NOT replace U4: their code path is a read, we still need one boot to see a vote accepted end to end. Two things we do that they do not: the method gate (GROUP_LOOT only) and the bag floor before a vote.

## 6. Gates

All in build slot 2 of `<build-host>`; Turtle gates ran with `docker ps | grep -c forever-world` = 0.

| Gate | Result |
|---|---|
| census, list `forever/SLICE9.txt` (176 files = the slice-4 list + `LootRollAction.cpp` + `ItemUsageValue.cpp`) | `files 176  compile clean 176  with errors 0  error places 0` (before: the two L9 files alone had 121 error places: 67 + 53 + 2) |
| `slice_gen_context.py --check` | `SliceAiObjectContext.cpp is up to date` |
| `slice_registry_check.py` | `(a)=0` (every registered key is a key of the full build with the same creator) |
| option ON `worldserver` (`FOREVER_CMAKE_EXTRA=-DTORTOISEBOTS_SLICE1=1`) | `CMAKE_RC=0 MAKE_RC=0`, `grep -c "undefined reference\|multiple definition"` = 0 (the first link had 61 undefined: `RandomItemMgr` rules and weights, `MountValue`, `RandomBotFacade` price calls, `GuildOrders`, `QueryItemUsageAction` vtable; each is now a stand-in in `SliceLinkStubs.cpp`, "slice 9" block, with the LESS value) |
| option OFF `tortoisebots` (`-DTORTOISEBOTS_SLICE1=OFF`) | `CMAKE_RC=0 MAKE_RC=0` |
| policy tests (`policy-tests.sh` copy, 476+ tests) | 472 PASS, 4 COMPILE_FAIL, 2 RUN_FAIL: identical to the same run on the unchanged `port/forever` tree (the 6 are `test_combat_monitor_service*`, `test_decision_capture_*`, `test_log_file_rotation`, `test_run_trace_writer`) |
| python wiring pins | `forever/tools/test_roll_vote_pure.cpp` 25 checks OK; `forever/tools/test_slice9_l9_wiring.py` 9 tests OK (mutation: re-adding `GreedOnlyVoteCompat` fails the honest-vote pin); the 23 `tools/` and `forever/tools/` wiring tests that name an edited file all pass (one re-pinned, see section 2) |
| round 2 (Codex fixes: rolls only in GROUP_LOOT, no vote past the bag floor) | pins `test_rolls_are_announced_and_voted_only_in_group_loot`, `test_a_roll_vote_respects_the_bag_floor` fail on the previous TbCompat_S9.h and pass now; ON, OFF, census, generator, registry, policy tests: see the final report |
| Turtle `vm-build` | `RC=0`, `QUEUE_RC=0` (sha 6fb3e2431) |
| Turtle `vm-test tb` | `RESULT: PASS  kind=tb wt=wt-s9-l sha=6fb3e2431` |

Fixes the first link found, kept for the merge worker: `ItemUsageValue::PopulateSoldByVendorItemIds` (called at config load, `PlayerbotAIConfig.cpp:1575`) names the 1.12 table `npc_vendor_template` and uses printf placeholders in a `PQuery`: on F that aborts the server, so `VendorItemListsUnportedCompat()` returns early there (T: unchanged). The two reagent populators were stand-ins and are the real code now (DB2 reads only, never called at boot).

## 7. Piece D of #136 (2026-11-22): loot methods like TB

Rolls are announced and voted in GROUP_LOOT and NEED_BEFORE_GREED and stay silent in free-for-all, round robin and master loot (no roll window there;
the human master distributes), like TB (`LootMethodTakesRolls`). The table lives in `forever/src/host/TbRollMethodsPure.h` and both gates call it:
`BotRollsInGroupLootCompat` (the group's method and the roll's own loot must each take rolls) and the run gate `RunLootMethodOk`. `.tb lootmethod`
and `.tb cmd lootmethod` carry out every method now; a run goes on only under group loot and need-before-greed. Test: `test_roll_methods_pure.cpp`.
`DungeonRunLootFfa` stays off (`f.lootFfaOn = false;` in `TbRunFactsPure.h`, no free-for-all detour on ForeverCore).

Forever adaptation, unchanged: `GroupLootTimerCompat` still returns 0 (the roll's end time is private), so bots vote at once instead of waiting for
real players the way TB does. The core still resolves the roll at its own timeout, so a later human vote counts the same in a mixed human+bot group.
