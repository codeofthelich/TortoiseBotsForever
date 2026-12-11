# Pin move fed11fd515 -> 23275285f8 (0.1.41.2), 2026-12-05

Branch `chore/pin-0141`, off `tbf/main`. Old pin `fed11fd51575fec66f5a15aa431d5c22491b6823` (0.1.40), new pin
`23275285f8e65fe69f33774242d3228e76f9ae0c` (0.1.41.2; merge #532, "Near teleports: an empty transport guid is no
transport"). The range is 36 commits (18 first-parent), 405 files, +66,034/-563. Of that, 116 files under
`src/server`, `src/common`, `src/framework` and `dep` are code (+6,233/-517); 279 files are SQL data (+59,589/-38).
Release 0.1.41.2 was built from `forever-bots` `c34ff4b395`; the core source is identical to the pin and only the bot SQL
differs there. The pin sits on `origin/forever` and `origin/forever-bots`.

The new pin needs one module code change: `TbBotMgr.cpp` used `InstanceMap::GetMaxPlayers()` for its admission mirror,
but the core now distinguishes the map's client-size count from the configurable admission capacity and offers
`GetPlayerCapacity()`. Everything else that the module calls is unchanged or was already written for the new API.

## 1. Call sites

| Module call site | Core at old pin | Core at new pin | Verdict |
|---|---|---|---|
| `forever/src/TbBotMgr.cpp:290` `facts.full` | `InstanceMap::GetMaxPlayers()` | `InstanceMap::GetPlayerCapacity()` (`Maps/Map.h:951`), the map count raised by `Instance.MaxPlayers.Dungeon/Raid`; `GetMaxPlayers()` keeps its old meaning | **adapt**: changed to `GetPlayerCapacity()`; `forever/tools/test_summon_party_wiring.py` now requires it and forbids `GetMaxPlayers()` in that entry |
| `forever/src/host/TbUnported.h:493,496`; `ai/playerbot/PlayerbotAI.cpp:1575,1578` | no capacity/encounter admission API on `InstanceMap` | `GetPlayerCapacity()` and `IsEncounterInProgress()` (`Maps/Map.h:935/951`) | **same**: already written for the new API (module commits `5ff3230f9`, `d5771ca9e`); no edit |
| `ai/playerbot/strategy/values/PartyMemberWithoutAuraValue.cpp:67` | no `CONFIG_CLASSIC_PET_GEAR_SCALING` | `World.h:224`, default true (`World.cpp:742`), read by `Spell.cpp:8691` | **same**: already written for the new API (`5ff3230f9`); no edit |
| `ai/playerbot/BotAreaTriggers.cpp:157` `ScriptMgr::OnAreaTrigger` | present (`ScriptMgr.h:1370`) | present (`ScriptMgr.h:1564`); new `PlayerScript::OnAreaTrigger` (`ScriptMgr.h:1127`, dispatch `ScriptMgr.cpp:1893`) | **same**: signature unchanged; the direct `ScriptMgr` call is still the path the module uses |
| `forever/src/TbBotMgr.cpp:1883` area-trigger packet | `WorldSession::HandleAreaTriggerOpcode`, `MiscHandler.cpp:586-804` | `MiscHandler.cpp:588-806` | **same**: cite fixed |
| `forever/src/TbBotMgr.cpp:209` admission reasoning | `InstanceMap::CannotEnter`, `Maps/Map.cpp:3138-3144` | `Maps/Map.cpp:3151-3157` | **same**: cite fixed |
| `forever/src/host/TbEngineGlue.cpp:50` | `FollowMovementGenerator::GetTarget()` | present | **same** |
| `forever/src/host/TbActionHelpers.h:146-155` | `MoveSplineInit` | unchanged | **same** |
| `forever/src/host/TbUnitHelpers.h:563`; `forever/src/host/TbHostRaidTactics.cpp:190` | `PathGenerator::GetPathLength()` | present (`PathGenerator.cpp:1868`); now returns 0 for an empty path | **same**: the module's empty-path guard stays correct; `PathOk` consumes the result |
| `forever/src/host/TbPetHelpers.h:137-181` | `Player::RemovePet`, pet stable and login resummon | `RemovePet` now guards a load in flight (`m_loading`); visibility-destroy parks the pet (`Player.cpp:26540+`) | **same**: the module's `PetResummonGuard` remains useful and no signature changed |
| `forever/src/host/TbLootViewCompat.h:35` | `Player::PruneDeadLootViews` | present | **same**: the compatibility call compiles and does the same thing |
| `forever/src/host/TbPetActionHelpers.h:8,12,13,52` | `Pet::learnSpell`, `Pet::ToggleAutocast`, Call/Revive Pet ranges | moved | **same**: cites corrected to `Pet.cpp:2105`, `Pet.cpp:2279`, `PetHandler.cpp:700-705`, `Spell.cpp:6874-6882`, `Spell.cpp:6784-6808` |

No removed symbol used by the module was found: `SetPetSpellPower`, `SPELL_AURA_547`, `GROUP_ALL`,
`PET_SPIRIT_WOLF` and the other names checked in the audit are not module dependencies. DB transaction APIs, the pet
factory (`InitTamedPet`, `Pet::LoadPetFromDB`) and `MoveSplineInit` are unchanged.

## 2. Behaviour changes that need no module edit

- **Instance admission.** `InstanceMap::CannotEnter` now refuses at `GetPlayerCapacity()` and skips the "encounter in
  progress" refusal for a loading player and for a bot session (`Maps/Map.cpp:3160-3178`). A bot owner can therefore
  call a companion into a raid whose encounter has started, which is the behaviour the module's own admission mirror
  already wanted. `TbBotMgr`'s mirror still asks the same question before teleporting.
- **Pet gear scaling.** `Classic.PetGearScaling` (default true) gates the new owner-gear stat conversion and the core's
  refusal to apply stat buffs to a pet. The module's `PetRefusesBuff` reads the same config and its party-member value
  filters the same buffs, so no second rule is needed. The new pet expertise/crit/hit/haste/mana-regen values are read
  from the core pet object like every other stat.
- **Enemy damage.** New `Classic.EnemyDamage.OutdoorPct` (default 20) and `HighDungeonPct` (default 10) apply to bots
  because bots are players; the module does not model damage itself.
- **Loot.** `Loot.JunkToGold` defaults to 0 and the core skips bot sessions when it is on; the module's loot views and
  money rolls are unchanged.
- **Item caster DPS.** The "item cast uses caster DPS" bit moved to an explicit `ITEM_FLAG5`; the module reads core item
  data, not the old flag.
- **Near teleports.** `ResolveNearTeleportPosition` now treats an engaged empty transport guid as no transport
  (`Player.cpp:1322+`, PR #532). The module's same-map teleport workaround stays valid and is now only a workaround for
  the original transport case.
- **Day cycle.** `World::UpdateDayCycle` pushes the shown date when the sky passes midnight; bots are players and get the
  same update. No module clock code changed.
- **PlayerScript notifications.** The new pin adds hooks for area triggers, item use/equip/unequip/bag add, spell/talent/
  skill learn, quest abandon, money loot, text emote, taxi-node discovery, trade/mail, combat/resurrect/environmental
  death and game-event start/stop. The module only calls the area-trigger hook directly; none of the others is wired
  into a module host, so they are additive and inert here.

## 3. Cites and PORT-PLAN rule 3

`forever/tools/check_core_cites.py --old fed11fd515 --new 23275285f8 --docs` listed 404 cites into 117 changed core
files before the refresh: 123 same, 141 MOVED, 134 MOVED? (no `T`/`F` marker on the line), 2 GONE, 2 GONE?, 2
AMBIGUOUS. One `--apply` rewrote 246 cite lines across the module and docs. Its line arithmetic only shifts by the
diff hunks, so every added cite in `forever/src` and `forever/tools` was then checked against `git show 23275285f8:`;
the cites of the `forever/data/waterys/core-howto/` pages are relative to their own header's core `6517af05` and were
left unchanged. The remaining classes the checker cannot rewrite were fixed by hand:

- `docs/PORT-PLAN.md`: the loader paragraph now cites the calls at `World.cpp:1515-1546` and `:1654`; line 13 keeps
  `World.cpp:1654` because it names the `LoadItemTemplates` call, not the log line at 1653. The historical
  "Re-checked at 25fc7ca / d02645dd21 / d3358c21dc" paragraphs keep the line numbers of their own pin; only the
  current-state paragraphs and the new `23275285f8` block carry the new ones.
- `forever/src/TbBotMgr.cpp:1883`: `MiscHandler.cpp:588-806`; `:209`: `Maps/Map.cpp:3151-3157`.
- `forever/src/host/TbReadyCheck.h:30`: `Player.cpp:26950-26966`.
- `forever/src/host/TbUnitHelpers.h:559,566`: `PathGenerator.cpp:1868` and `:169` (the core's
  `src/server/game/Movement/PathGenerator.cpp`; the second `PathGenerator.cpp` is the mmaps tool and is not the one
  cited).
- `forever/src/host/TbPetActionHelpers.h`: the pet definition/handler cites listed in the table above; several were
  already wrong at the old pin (the comment named `learnSpell` but cited `addSpell`, and the autocast range started
  before the handler's dispatch).

Rule 3 was re-checked at `23275285f8`: `SpellInfo.cpp`, `SpellMgr.cpp` and `World.cpp` are the only files of the rule's
set in the diff; `Main.cpp`, `ObjectMgr.cpp` and `cs_reload.cpp` are unchanged. `World.cpp` still loads the spell store
once at `:1515` and the item store once at `:1654`, before `ScriptMgr::OnWorldInitialized` (`Main.cpp:372`,
`ScriptMgr.cpp:1606`); the new `LoadForeverSpellApShares` (`:1530`) only edits existing `SpellInfo` rows from
`forever_spell_ap_share`, has `World.cpp` as its only caller, and no `.reload` handler gained a store loader.

## 4. Camps (#258/#602)

The brief's `254695` is not a creature, gameobject or template entry at either pin; only coordinate substrings match
it. `260105` is the Seed Hybridizer creature row below. The camp script is
`src/server/scripts/Custom/Classic/world/classic_go_scripts.cpp` (`CampFeatures` at 111, `CampPlacements` at 346).
The pin adds `sql/custom/world/2026_11_29_84_world_forever_missing_camp_features.sql`, which supplies the missing
profession-station templates and the Reagent Bot; no module change is involved.

**Fully working at the new pin** (template, placement spell and a `CampFeatures` buff):

| Feature | Entry / placement | Buff |
|---|---|---|
| Camp Tent | `528996` / `1307230`, creature `263398` | rest |
| Camp Chair | `612275` / `1307229` | crit |
| Lodestone | `651956` / `1307254` | attack power |
| Mana Well | `651948` / `1307259` | mana regen |
| Sharpening Wheel | `651950` / `1307392` | strength |
| Incense Candle | `651955` / `1307251` | intellect |
| Faction Banner | `612350`, `612351` / `1307239`, `1307240` | spirit |
| First Aid Kit | `651953` / `1307244` | stamina |
| Fish Bowl | `651954` / `1307245` | stats % |
| Enchanted Lute | `651952` / `1307234` | stats (lute) |
| Fermenter | `612120` / `1307242` | mana regen |
| Fishing Rack | `612090` / `1307247` | stats % |
| Greenhouse | `612087` / `1307248` | intellect |
| Master Forge | `612136` / `1307261` | strength |
| Arcane Salvager | `612130` / `1307223` | stats (lute) |
| Field Guide | `612088` / `1307243` | crit |
| Loom | `612142` / `1307255` | spirit |
| Molten Foundry | `612134` / `1307264` | attack power |
| Anvil | `612125` / `1307175` | strength |
| Alchemy Laboratory | `612139` / `1307172` | mana regen |
| Rock Garden | `654285` / `1307386` | attack power |
| Tanning Rack | `612122` / `1307395` | rest |
| Sewing Machine | `612140` / `1307391` | rest |
| Spinning Wheel | `612123` / `1307393` | spirit |
| Trapper's Workbench | `612082` / `1307397` | crit |
| Reagent Bot | creature `242498` / `1307266` | none; vendor, counts toward the camp limit |

**Placeable, no camp buff:**

- Anarchist's Workbench `612145` is in `CampPlacements` (`1307174`) but not in `CampFeatures`.
- Iron Oven `612132` has a template but no `CampPlacements` row: the client says it needs a Cooking Fire, not a
  Campfire, so it is not counted or buffed by the camp script.

**Still missing after the pin:**

- Fishing Hut `612092` (placement `1307246`), Plague Doctor's Laboratory `612110` (`1307265`), Arcane Forge `612143`
  (`1307176`) and Toxin Study `612091` (`1307396`) have `CampPlacements` and `CampFeatures` rows but no
  `gameobject_template`, so the placement spell has nothing to summon.
- Seed Hybridizer `260105` has a `CampFeatures` creature row but no placement spell (`1307387` is absent from
  `CampPlacements`) and no `creature_template`.
- Repair Bot spell `1307385` is not wired in the scripts or the SQL.

## 5. Checks

Per the brief this move is docs/static only: no core change, no build and no live boot. The touched policy tests pass:
`test_cmd_p2_wiring`, `test_ready_check_wiring`, `test_summon_party_wiring`, `test_classic_aq_encounter_ids` and
`test_wl4_wiring` ran together with 90 tests OK (5 skipped) in 68.9 s. The full gate's `forever/tools` suite is
353/353 (0 known-failing, 0 failed). The standalone stage failed only the pre-existing wall-clock assertion in
`tools/test_decision_capture_codec.cpp:521` (`minCapUs < minHashUs`) under the shared box's load; that test is
unrelated to this pin and documents `TB_RELAX_TIMING=1` for a busy box. The busy-box run
(`TB_RELAX_TIMING=1`, same gate) passed all 507 standalone policy checks and the whole gate
(“ALL TORTOISEBOTS CHECKS PASSED CLEANLY”).
