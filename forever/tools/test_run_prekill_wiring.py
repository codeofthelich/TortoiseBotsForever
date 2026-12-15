"""Wiring pins for the test-setup command `.tb run prekill <leader> <plan> before <N>`.

The command lives in the one `.tb run` handler (forever/src/host/run/TbRunCommands.cpp). This proves, by reading
the sources, that (1) the verb is registered through the GM-only `.tb run` command and asks the console or an
administrator account on top of it, (2) its words are parsed as `<leader> <plan> before <N>` and a bad one is
refused before anything is read, (3) it refuses while a dungeon run owns the instance it would kill (the instance the run
was bound to at its start, so a paused run whose leader stepped out still counts, or the instance its leader stands in;
a run whose leader is out of the world blocks), and the refusal names that run, before the map or the plan check is read,
(4) it works on the leader's own map instance through the plan check the run uses, in dungeons and raids
alike, (5) the killed spawns are exactly the unit rows of the pull/boss steps before the start step (the step the
start's own preflight resolves to, so a scripted event's move-back is followed), minus every spawn a row at or after
it lists, read from those raw rows and their positions (TbPlanMatch.h SelectPrekillTargets)
and nothing is expanded from the pack data, (6) a boss encounter goes whole or not at all: a plan boss step's own
entry and its entries are one encounter, keyed by the step (else by the instance through InstanceScript), and a
later row of it skips every creature of it (`encounter later`), also when the later boss reads its plan step's key and
an unlisted member of the same core encounter reads the instance's key: an expanded group is checked against the later
rows' spawns before any of it dies; an encounter is claimed only after a row decided it
whole, so a row whose creature is dead or not loaded decides nothing and a later row of the encounter (the living
twin) still acts, (7) a creature in combat is skipped and counted as
`skipped: in combat`, (8) it kills through the victim-as-killer form of Unit::Kill, which pays no tapper (no loot,
XP, reputation or honor), (9) on a raid map no boss is killed (`raid boss`), because its linked bosses sit in
different rows, while a 5-man keeps the per-encounter rule, and (10) both manuals carry the entry, marked test setup
and administrator only, (11) the grids of every row it reads (the rows before the start it may kill and the rows after it
that protect them) are loaded before the selection, so a creature's encounter is read from the loaded creature and a pack
the instance never loaded is killed instead of left for the run; the reply counts the grids. The pure selection runs
here too, from tools/test_forever_plan_match.cpp. (12) a row bound to a pool alternate the pool did not pick kills the
live creature of that pool standing within 1 yd of its point (`pool stand-ins`, inside `killed`), else counts it `pooled out`;
a protected creature or protected point at that spot is `kept for the run`, and a different pool's member is never chosen.
(13) a door or object an earlier row opens (a gossip row's `door`, an `open` or `use_on` row's object) is set to the state the
plan's own wait_object row expects through the core's GM state on the leader's instance, never an object a row at or after the
start still uses, and never one whose lock asks for a key item or a lock skill; the reply counts `doors opened` and names every
skipped row in `door rows skipped`.

Run: python3 -m unittest forever/tools/test_run_prekill_wiring.py
"""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


def text(rel):
    return (ROOT / rel).read_text()


def prekill_body():
    cpp = text("forever/src/host/run/TbRunCommands.cpp")
    marker = "// ---- prekill (test setup)"
    assert marker in cpp, "the prekill section marker is gone"
    end = cpp.index("// ---- the verbs that name an existing run ----", cpp.index(marker))
    return cpp[cpp.index(marker):end]


class RunPrekillWiring(unittest.TestCase):
    def test_the_verb_runs_through_the_gm_only_run_command(self):
        scripts = text("forever/src/TbScripts.cpp")
        self.assertEqual(scripts.count('{ "run",    TortoiseBots::run::HandleRun'), 1)
        line = next(l for l in scripts.splitlines() if '{ "run",    TortoiseBots::run::HandleRun' in l)
        self.assertIn("rbac::RBAC_PERM_COMMAND_GM", line)
        self.assertIn("Console::Yes", line)
        cpp = text("forever/src/host/run/TbRunCommands.cpp")
        # The verb is one of the handler's own words: it is not a second command with a weaker permission.
        self.assertIn('verb != "prekill"', cpp)
        self.assertIn('Lower(args.w[3]) != "before"', cpp)
        self.assertIn('".tb run prekill <leader> <plan> before <N>"', cpp)

    def test_a_run_in_the_same_instance_refuses_before_the_instance_is_touched(self):
        body = prekill_body()
        # The rule is the whole run table, not one leader: only a run that stands in this instance (same map and same
        # instance id) or was bound to it at its start blocks, so two parties on one box can each prekill their own.
        self.assertIn("for (RunRec const* rec : All())", body)
        self.assertIn("PrekillBlockedByRun(Ended(*rec), otherInWorld, rec->instanceId,", body)
        self.assertIn("other->GetMapId()", body)
        self.assertIn("other->GetInstanceId()", body)
        self.assertIn("leader->GetMapId(), leader->GetInstanceId()", body)
        # The refusal names the run that holds the instance, so the message says which run to stop.
        self.assertIn("has an active run", body)
        self.assertIn("is running in this instance", body)
        self.assertIn('"already-running"', body)
        # The refusal stands before the map and the plan check are read: a running tick owns the packs.
        self.assertLess(body.index("is running in this instance"), body.index("CheckPlanOnMap("))
        match = text("forever/src/host/run/TbPlanMatch.h")
        start = match.index("inline bool PrekillBlockedByRun(")
        fn = match[start:match.index("\n}\n", start)]
        # A run whose leader is out of the world cannot say where it stands, so it blocks; an ended run never does. A run
        # also owns the instance it was bound to at its start, so a paused run whose leader stepped out still blocks.
        self.assertIn("if (ended)", fn)
        self.assertIn("if (!leaderInWorld)", fn)
        self.assertIn("if (boundInstance && boundInstance == instance)", fn)
        self.assertIn("return leaderMap == map && leaderInstance == instance;", fn)

    def test_the_cutoff_is_the_resolved_start_step(self):
        body = prekill_body()
        # `before <N>` is the step `.tb run start ... from step <N>` resolves to, and a start inside a scripted event
        # resolves to the step that starts it: the raw word is not the cutoff, the preflight's own fromStep is, so the
        # start step's own units are never killed.
        self.assertIn("std::size_t const beforeStep = check.fromStep;", body)
        self.assertIn("check.fromStep >= plan->steps.size()", body)
        self.assertIn("std::to_string(prekillBefore), DungeonRun::UntilArgs()", body)
        self.assertNotIn("prekillBefore, bossOf", body)
        self.assertNotIn("prekillBefore, killed", body)

    def test_the_selection_kills_only_the_listed_earlier_rows(self):
        body = prekill_body()
        self.assertIn("SelectPrekillTargets(*plan, units, *held, spawnsOf, encounterOf, beforeStep, bossOf)", body)
        self.assertIn("selection.targets", body)
        # No formation or pack-data walk: a member without a unit row stays alive (the start point's hot start is checked).
        for gone in ("GetFormation()", "GetLeaderSpawnId()", "while (grew)"):
            self.assertNotIn(gone, body)
        # The later rows' claims are the spawns of those rows' own entries on this map, at the rows' positions.
        self.assertIn("SpawnsOfEntryOnMap(map, entry)", body)
        match = text("forever/src/host/run/TbPlanMatch.h")
        start = match.index("inline PrekillSelection SelectPrekillTargets(")
        fn = match[start:match.index("\n}\n", start)]
        # The rows are the earlier-selected ones, and a spawn a later row lists is kept, not killed.
        self.assertIn("PrekillUnitRows(plan, units, beforeStep)", fn)
        self.assertIn("PrekillProtectedSpawns(plan, units, spawnsOf, beforeStep)", fn)
        self.assertIn("PrekillLaterEncounterKeys(plan, units, spawnsOf, encounterOf, beforeStep)", fn)
        self.assertIn("later.count(unit->spawnId)", fn)
        self.assertIn("out.kept.insert(unit->spawnId)", fn)
        self.assertIn("out.targets.push_back(", fn)
        # A raid boss is skipped before the encounter rule, counted as `raid boss`: the lookup is empty on a 5-man.
        self.assertIn("if (bossOf && bossOf(unit->spawnId, unit->entry))", fn)
        self.assertIn("++out.raidBoss;", fn)
        # A whole encounter a later row lists is skipped before a target is made.
        self.assertIn("if (encounter && laterEncounters.count(encounter))", fn)
        self.assertIn("++out.encounterLater;", fn)
        # A row the one-to-one check could not bind exactly is counted, never guessed at.
        self.assertIn("unit->result != UnitResult::Matched", fn)
        sel = match.index("inline std::set<std::uint32_t> PrekillProtectedSpawns(")
        later = match[sel:match.index("\n}\n", sel)]
        self.assertIn("i = beforeStep; i < plan.steps.size()", later)
        # Straight from the raw rows and their positions: the check binds a spawn two rows list to one of them, so a later
        # row the check leaves missing would not protect it.
        self.assertIn("spawnsOf(row.entry)", later)
        self.assertIn("<= kMatchYd", later)
        self.assertIn("spawn.spawnId", later)
        self.assertNotIn("check.units", later)
        self.assertNotIn("UnitResult::Matched", later)

    def test_prekill_is_administrator_only(self):
        cpp = text("forever/src/host/run/TbRunCommands.cpp")
        gate = "handler->GetSession()->GetSecurity() < SEC_ADMINISTRATOR"
        self.assertIn(gate, cpp)
        self.assertIn('"prekill: admin only"', cpp)
        # The refusal stands before the words are parsed, so no argument reaches a read, and the run verbs keep their GM command.
        self.assertLess(cpp.index(gate), cpp.index('Lower(args.w[3]) != "before"'))
        scripts = text("forever/src/TbScripts.cpp")
        line = next(l for l in scripts.splitlines() if '{ "run",    TortoiseBots::run::HandleRun' in l)
        self.assertIn("rbac::RBAC_PERM_COMMAND_GM", line)

    def test_a_creature_in_combat_is_skipped_and_counted(self):
        body = prekill_body()
        # Whoever it fights: a fight in progress is not the test setup's to take.
        self.assertIn("if (creature->IsInCombat())", body)
        self.assertIn("++skippedCombat;", body)
        self.assertIn("skipped: in combat %u", body)
        self.assertIn("uint32 killed = 0, alreadyDead = 0, skippedCombat = 0;", body)
        # A whole encounter with a member in the fight is left alone too.
        self.assertIn("if (member->IsAlive() && member->IsInCombat())", body)
        # The claim reads the earlier rounds took (tap list, threat list) are gone with the simpler rule.
        cpp = text("forever/src/host/run/TbRunCommands.cpp")
        self.assertNotIn("GetTapList()", cpp)
        self.assertNotIn("GetThreatManager()", cpp)
        self.assertNotIn("ClaimedByOutsidePlayer", cpp)

    def test_a_boss_encounter_is_killed_whole(self):
        body = prekill_body()
        # The encounter is the plan boss step's group when the plan lists the creature as a boss, else the instance's own
        # encounter of its boss AI (both Twin Emperors). Trash has none.
        self.assertIn("IsBossEntry(plan->map, entry)", body)
        self.assertIn("PrekillPlanRowEncounterKey(*plan, entry)", body)
        self.assertIn("InstanceEncounterKey(creature)", body)
        cpp = text("forever/src/host/run/TbRunCommands.cpp")
        self.assertIn("GetBossDungeonEncounter(creature)", cpp)
        # Every living creature of a killed encounter dies through the normal death path, one encounter at a time.
        self.assertIn("EncounterCreatures(map, creature)", body)
        self.assertIn("Unit::Kill(member, member, false)", body)
        self.assertIn("PrekillEncounterClaims claims(raid);", body)
        self.assertIn("claims.Claim(target.encounter)", body)
        # The later side reads a row's entry through the plan's boss step, its own creature or one of its entries.
        match = text("forever/src/host/run/TbPlanMatch.h")
        start = match.index("inline std::set<std::uint64_t> PrekillLaterEncounterKeys(")
        later = match[start:match.index("\n}\n", start)]
        self.assertIn("PrekillPlanRowEncounterKey(plan, row.entry)", later)
        # The linked death counts with the kill that ran it, and the reply names the encounter skip.
        self.assertIn("encounter later %u", body)
        self.assertIn("killed %u of %u (skipped: in combat %u, encounter later %u, raid boss %u, not loaded %u, grids loaded %u, pool stand-ins %u, pooled out %u, already dead %u", body)
        self.assertIn("skippedCombat + encounterLater + raidBoss + notLoaded + alreadyDead + keptForRun", body)

    def test_it_loads_the_grids_of_its_missing_targets(self):
        body = prekill_body()
        # A spawn the map has no creature for and no pending respawn for is read from its spawn row and its grid is
        # loaded before the selection, so the encounter of every creature it decides is read from the loaded creature; a
        # spawn with no creature row stays `not loaded`.
        self.assertIn("PrekillSpawnsToRead(*plan, units, *held, spawnsOf, beforeStep)", body)
        self.assertIn("sObjectMgr->GetCreatureData(spawnId)", body)
        self.assertIn("map->GetCreatureRespawnTime(spawnId) > GameTime::GetGameTime()", body)
        self.assertIn("PrekillGridsToLoad(missing, cellOf)", body)
        self.assertIn("map->LoadGrid(grid.x, grid.y)", body)
        self.assertIn("grids loaded %u", body)
        # The selection runs after the loads: an unloaded earlier target would otherwise be recorded without the
        # encounter a later row protects it by and then killed on its own.
        self.assertLess(body.index("map->LoadGrid(grid.x, grid.y)"), body.index("SelectPrekillTargets(*plan, units"))
        # The distinct cells are the core's own grid maths, and the pure decisions run in the standalone test.
        self.assertIn("Trinity::ComputeGridCoord(x, y)", body)
        self.assertIn("PrekillLoadsTheGridsOfItsMissingTargets", text("tools/test_forever_plan_match.cpp"))
        self.assertIn("PrekillReadsTheSpawnsOfBothSides", text("tools/test_forever_plan_match.cpp"))
        match = text("forever/src/host/run/TbPlanMatch.h")
        start = match.index("inline std::set<std::uint32_t> PrekillSpawnsToRead(")
        fn = match[start:match.index("\n}\n", start)]
        # Both sides: the earlier rows' exact targets and the later rows' own spawns at their positions.
        self.assertIn("PrekillProtectedSpawns(plan, units, spawnsOf, beforeStep)", fn)
        self.assertIn("PrekillUnitRows(plan, units, beforeStep)", fn)
        self.assertIn("unit->result == UnitResult::Matched", fn)
        self.assertIn("out.insert(unit->spawnId)", fn)

    def test_a_missing_pool_alternate_kills_the_stand_in_at_its_spot(self):
        body = prekill_body()
        # The grid loader creates no spawn its pool did not pick, so a row bound to another alternate finds no creature at
        # its spawn id after the load. The kill loop reads the live pool members once and, in the `!creature` branch only,
        # kills the one of that pool standing at the row's point: `pool stand-ins` are inside `killed`, and a spot with no live member
        # or one already taken is `pooled out`; a creature the run still meets is `kept for the run`.
        self.assertIn("for (auto const& loadedEntry : map->GetCreatureBySpawnIdStore())", body)
        self.assertIn("data->poolId", body)
        self.assertIn("creature->IsAlive()", body)
        self.assertIn("PrekillPoolStandIn(data->poolId, data->spawnPoint.GetPositionX(),", body)
        self.assertIn("data->spawnPoint.GetPositionY(), data->spawnPoint.GetPositionZ(), loaded, selection.later, protectedPoints)", body)
        missing = body.index("if (!creature)")
        self.assertLess(missing, body.index("PrekillPoolStandIn(", missing))
        self.assertLess(body.index("PrekillPoolStandIn(", missing), body.index("if (!standIn->IsAlive())", missing))
        # Only a live member of the same pool stands in, and a boss the raid protects is skipped before the kill.
        self.assertIn("candidate.poolId != poolId", text("forever/src/host/run/TbPlanMatch.h"))
        self.assertIn("bossOf && bossOf(pick.spawnId, standIn->GetEntry())", body)
        self.assertLess(body.index("bossOf && bossOf(pick.spawnId, standIn->GetEntry())"), body.index("Unit::Kill(standIn, standIn, false)"))
        # The stand-in dies through the same trash path, once per call, and a boss-linked one is left alone.
        self.assertIn("std::set<uint32> usedStandIns;", body)
        self.assertIn("usedStandIns.count(pick.spawnId)", body)
        self.assertIn("Unit::Kill(standIn, standIn, false)", body)
        self.assertIn("encounterOf(pick.spawnId, standIn->GetEntry())", body)
        self.assertIn("++poolStandIns;", body)
        self.assertIn("++pooledOut;", body)
        self.assertIn("++keptForRun;", body)
        # A non-pooled missing spawn keeps its old count.
        self.assertLess(body.index("++notLoaded;", missing), body.index("continue;", body.index("++notLoaded;", missing)))
        # The reply keeps its words and order; `pooled out` joins the total and stand-ins are inside `killed`.
        self.assertIn("grids loaded %u, pool stand-ins %u, pooled out %u", body)
        self.assertIn("killed + skippedCombat + encounterLater + raidBoss + notLoaded + alreadyDead + keptForRun + pooledOut", body)
        # The pure spot rule runs in the standalone test.
        self.assertIn("PrekillFindsThePoolStandInAtTheSpot", text("tools/test_forever_plan_match.cpp"))
        self.assertIn("PrekillPoolStandIn(10, 100.0f, 20.0f, 3.0f, one, { 42 }, {})", text("tools/test_forever_plan_match.cpp"))

    def test_the_doors_of_the_earlier_rows_are_opened(self):
        body = prekill_body()
        cpp = text("forever/src/host/run/TbRunCommands.cpp")
        # The rows that open an object before the start (gossip and quest: `door`, open/use_on: `entry`), read before the
        # grids so an unloaded door is not counted missing.
        self.assertIn("PrekillDoors const doors = PrekillDoorsToOpen(*plan, beforeStep);", body)
        self.assertLess(body.index("PrekillDoorsToOpen(*plan, beforeStep)"), body.index("map->LoadGrid(grid.x, grid.y)"))
        self.assertIn("for (PrekillDoorRow const& door : doors.rows)", body)
        # A row at or after the start keeps its object: the run still uses it (a wait would pass at once, a hold's event
        # would start early), and the check is the entry the rows at or after N use.
        self.assertIn("if (doors.protectedEntries.count(row.entry))", body)
        self.assertIn('"a row at or after the start uses it"', body)
        match = text("forever/src/host/run/TbPlanMatch.h")
        start = match.index("inline PrekillDoors PrekillDoorsToOpen(")
        fn = match[start:match.index("\n}\n", start)]
        self.assertIn("i >= beforeStep", fn)
        self.assertIn("out.protectedEntries.insert(entry)", fn)
        self.assertIn("PlanStepObjectUse(step)", fn)
        # The wanted state is the plan's own: the first wait_object row after the last opener row before the start.
        self.assertIn("lastOpener[entry] = i", fn)
        self.assertIn("plan.steps[j].kind == ai::PlanStepKind::WaitObject && plan.steps[j].entry == entry", fn)
        self.assertIn("readAt[entry] = ReadAt{ wait.param, wait.x, wait.y, wait.z };", fn)
        self.assertIn("row.state = hit->second.state;", fn)
        self.assertIn("row.x = hit->second.x;", fn)
        self.assertIn("row.radius = ai::kPlanDoorSearchYd;", fn)
        self.assertIn("std::uint32_t const entry = openerEntry(step);", fn)
        self.assertIn("case ai::PlanStepKind::Gossip:\n            case ai::PlanStepKind::Quest: return step.door;", fn)
        # A quest row's door wants its own `object_state`, and its point is the NPC's (kQuestDoorSearchYd to find the door).
        self.assertIn("if (step.kind == ai::PlanStepKind::Quest)\n            row.state = step.objectState;", fn)
        self.assertIn(": step.kind == ai::PlanStepKind::Quest ? ai::kQuestDoorSearchYd : 5.0f;", fn)
        self.assertIn("case ai::PlanStepKind::Open: return step.openProof ? 0 : step.entry;", fn)
        self.assertIn("case ai::PlanStepKind::UseOn: return step.entry;", fn)
        # A quest row's door is one the run uses: a later row keeps a prekill from opening it.
        self.assertIn("case ai::PlanStepKind::Gossip:\n        case ai::PlanStepKind::Quest: return step.door;", match)
        # The state is set through the core's GM path on the leader's own instance, and read back.
        self.assertIn("FindGameObjectNear(map, row.entry, row.x, row.y, row.z, row.radius)", body)
        # The wait row's own point is where the object is searched (the gossip row's point is the NPC, far from the door).
        self.assertIn("missing.push_back(PrekillMissingSpawn{ door.x, door.y, false });", body)
        self.assertIn("float radius = 5.0f;", match)
        self.assertIn("GAMEOBJECT_TYPE_DOOR && go->GetGoType() != GAMEOBJECT_TYPE_BUTTON", body)
        self.assertIn("GOState const wantedState = row.state == 2 ? GO_STATE_DESTROYED : GO_STATE_ACTIVE;", body)
        self.assertIn("go->SetGoState(wantedState)", body)
        self.assertIn("go->GetGoState() == wantedState", body)
        # The object's own lock row gates it: a key item or a lock skill is the plan's to satisfy, not the GM path's.
        self.assertIn("ObjectLockGate(go)", body)
        # The lock read lives in the file's own helper, next to the object search.
        self.assertIn("std::string ObjectLockGate(GameObject* go)", cpp)
        self.assertIn("sLockStore.LookupEntry(info->GetLockId())", cpp)
        self.assertIn("LOCK_KEY_ITEM", cpp)
        self.assertIn("LOCK_KEY_SKILL", cpp)
        # The report names the skipped rows and counts the doors and the skipped rows.
        self.assertIn('"prekill: door rows skipped: %s"', body)
        self.assertIn("doors opened %u, door rows skipped %u", body)
        self.assertIn("doorsOpened, doorRowsSkipped", body)
        # Null-safe: no object, no template and no lock row are all answered, never dereferenced.
        self.assertIn("if (!go || !go->isSpawned() || go->GetEntry() != entry)", cpp)
        self.assertIn("GameObjectTemplate const* const info = go ? go->GetGOInfo() : nullptr;", cpp)
        self.assertIn("if (!lock)", cpp)
        # The doors are set after the kills (the reply carries both counts), and the pure selection runs standalone.
        self.assertLess(body.index("Unit::Kill(creature, creature, false)"), body.index("go->SetGoState(wantedState)"))
        self.assertIn("PrekillPicksTheDoorRowsBeforeTheStart", text("tools/test_forever_plan_match.cpp"))

    def test_the_whole_encounter_is_checked_against_the_later_spawns(self):
        body = prekill_body()
        # The encounter key alone cannot protect a later boss: a plan-named boss reads its plan step's key there and an
        # unlisted member of the same core encounter reads the instance's own key, so the keys never meet. The expanded
        # group itself is checked against the spawns of the rows at or after the start before any creature of it dies.
        check = "if (selection.later.count(uint32(member->GetSpawnId())))"
        self.assertIn(check, body)
        self.assertIn("++encounterLater;", body[body.index(check):])
        self.assertLess(body.index(check), body.index("Unit::Kill(member, member, false)"))
        match = text("forever/src/host/run/TbPlanMatch.h")
        self.assertIn("std::set<std::uint32_t> later;", match)
        self.assertIn("out.later = PrekillProtectedSpawns(plan, units, spawnsOf, beforeStep)", match)
        # The pure selection carries the set, and the standalone test checks it.
        self.assertIn("sel.later.count(20)", text("tools/test_forever_plan_match.cpp"))

    def test_it_loads_the_grids_of_its_missing_targets(self):
        body = prekill_body()
        # A spawn the map has no creature for and no pending respawn for is read from its spawn row and its grid is
        # loaded before the selection, so the encounter of every creature it decides is read from the loaded creature; a
        # spawn with no creature row stays `not loaded`.
        self.assertIn("PrekillSpawnsToRead(*plan, units, *held, spawnsOf, beforeStep)", body)
        self.assertIn("sObjectMgr->GetCreatureData(spawnId)", body)
        self.assertIn("map->GetCreatureRespawnTime(spawnId) > GameTime::GetGameTime()", body)
        self.assertIn("PrekillGridsToLoad(missing, cellOf)", body)
        self.assertIn("map->LoadGrid(grid.x, grid.y)", body)
        self.assertIn("grids loaded %u", body)
        # The selection runs after the loads: an unloaded earlier target would otherwise be recorded without the
        # encounter a later row protects it by and then killed on its own.
        self.assertLess(body.index("map->LoadGrid(grid.x, grid.y)"), body.index("SelectPrekillTargets(*plan, units"))
        # The distinct cells are the core's own grid maths, and the pure decisions run in the standalone test.
        self.assertIn("Trinity::ComputeGridCoord(x, y)", body)
        self.assertIn("PrekillLoadsTheGridsOfItsMissingTargets", text("tools/test_forever_plan_match.cpp"))
        self.assertIn("PrekillReadsTheSpawnsOfBothSides", text("tools/test_forever_plan_match.cpp"))
        match = text("forever/src/host/run/TbPlanMatch.h")
        start = match.index("inline std::set<std::uint32_t> PrekillSpawnsToRead(")
        fn = match[start:match.index("\n}\n", start)]
        # Both sides: the earlier rows' exact targets and the later rows' own spawns at their positions.
        self.assertIn("PrekillProtectedSpawns(plan, units, spawnsOf, beforeStep)", fn)
        self.assertIn("PrekillUnitRows(plan, units, beforeStep)", fn)
        self.assertIn("unit->result == UnitResult::Matched", fn)
        self.assertIn("out.insert(unit->spawnId)", fn)

    def test_the_whole_encounter_is_checked_against_the_later_spawns(self):
        body = prekill_body()
        # The encounter key alone cannot protect a later boss: a plan-named boss reads its plan step's key there and an
        # unlisted member of the same core encounter reads the instance's own key, so the keys never meet. The expanded
        # group itself is checked against the spawns of the rows at or after the start before any creature of it dies.
        check = "if (selection.later.count(uint32(member->GetSpawnId())))"
        self.assertIn(check, body)
        self.assertIn("++encounterLater;", body[body.index(check):])
        self.assertLess(body.index(check), body.index("Unit::Kill(member, member, false)"))
        match = text("forever/src/host/run/TbPlanMatch.h")
        self.assertIn("std::set<std::uint32_t> later;", match)
        self.assertIn("out.later = PrekillProtectedSpawns(plan, units, spawnsOf, beforeStep)", match)
        # The pure selection carries the set, and the standalone test checks it.
        self.assertIn("sel.later.count(20)", text("tools/test_forever_plan_match.cpp"))

    def test_a_row_that_read_nothing_does_not_claim_its_encounter(self):
        # A row whose creature is not loaded or already dead decides nothing: it must not claim the encounter, or the
        # next row of it (the living twin after the dead one) is skipped and left alive.
        body = prekill_body()
        read = body.index("Creature* const creature = map->GetCreatureBySpawnId(spawnId);")
        claim = body.index("claims.Claim(target.encounter)")
        self.assertLess(read, claim)
        for missing in ("if (!creature)", "if (!creature->IsAlive())"):
            start = body.index(missing)
            self.assertNotIn("Claim(", body[start:body.index("continue;", start)])
        # The claim follows the whole decision (the single kill, the in-combat skip, the encounter skip or kill).
        self.assertLess(body.index("if (creature->IsInCombat())"), claim)
        self.assertLess(body.index("EncounterCreatures(map, creature)"), claim)
        # The behaviour runs in the pure test: first row dead, second alive -> the second acts and claims.
        self.assertIn("PrekillClaimsAnEncounterOnlyAfterARowDecidedIt", text("tools/test_forever_plan_match.cpp"))

    def test_raid_maps_leave_their_bosses_alive(self):
        body = prekill_body()
        # A raid is accepted like a dungeon (only a map, an instance and the unit rows matter), but no boss dies there:
        # a raid's linked bosses sit in different rows, so the creature itself decides, never the rows' encounters.
        self.assertIn("bool const raid = map->IsRaid();", body)
        self.assertIn("IsBossEntry(plan->map, entry)", body)
        self.assertIn("creature->IsDungeonBoss() || creature->isWorldBoss()", body)
        self.assertIn("++raidBoss;", body)
        self.assertIn("raid boss %u", body)
        self.assertIn("skippedCombat + encounterLater + raidBoss + notLoaded + alreadyDead + keptForRun", body)
        # The kill loop leaves a boss the selection could not read (not loaded then) alone, and expands no row to an
        # encounter on a raid: that expansion could take a boss.
        self.assertIn("if (raid && bossOf(spawnId, target.entry))", body)
        self.assertIn("if (!target.encounter || raid)", body)
        # The preflight is the start's own; it has no party-type rule, so a raid leader passes.
        self.assertIn("PreflightStart(handler, leader, leaderName, args.w[2], DungeonRun::StartFrom::Step,", body)
        commander = text("docs/play/commands/commander.md")
        self.assertIn("dungeons and raids", commander)
        self.assertIn("in raids earlier bosses are left alive", commander)
        run_leader = text("docs/play/dungeon-run-leader.md")
        self.assertIn("dungeons and raids", run_leader)
        self.assertIn("in raids earlier bosses are left alive", run_leader)

    def test_the_pure_selection_runs(self):
        # The selection is pure, so tools/test_forever_plan_match.cpp runs it: a wiring pin that only reads text cannot
        # see a wrong set.
        gxx = shutil.which("g++")
        if gxx is None:
            raise unittest.SkipTest("no g++")
        binary = pathlib.Path(tempfile.mkdtemp()) / "test_forever_plan_match"
        build = subprocess.run([gxx, "-std=c++17", "-Wall", "-Wextra", str(ROOT / "tools" / "test_forever_plan_match.cpp"),
            "-o", str(binary)], capture_output=True, text=True, timeout=600)
        self.assertEqual(build.returncode, 0, build.stderr)
        run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("test_forever_plan_match: ok", run.stdout)

    def test_it_reads_the_leaders_own_instance_through_the_plan_check(self):
        body = prekill_body()
        self.assertIn("leader->GetMap()", body)
        self.assertIn("CheckPlanOnMap(plan->name, map, false)", body)
        self.assertIn("UnitsOfPlan(plan->name)", body)
        # The unit table must have been read: an empty answer would report a kill the command never made.
        self.assertIn("LastStepUnitLoad().read", body)
        self.assertIn('"no-units"', body)

    def test_only_the_pull_and_boss_rows_before_the_start_are_collected(self):
        match = text("forever/src/host/run/TbPlanMatch.h")
        start = match.index("inline std::vector<StepUnit> PrekillUnitRows(")
        fn = match[start:match.index("\n}\n", start)]
        self.assertIn("i < plan.steps.size() && i < beforeStep", fn)
        self.assertIn("PlanStepKind::Pull", fn)
        self.assertIn("PlanStepKind::Boss", fn)

    def test_the_kill_pays_no_tapper(self):
        body = prekill_body()
        # attacker == victim: Unit::Kill's isRewardAllowed is false, so no loot, XP, reputation or honor.
        self.assertIn("Unit::Kill(creature, creature, false)", body)

    def test_both_manuals_carry_the_entry_marked_test_setup(self):
        commander = text("docs/play/commands/commander.md")
        self.assertIn(".tb run prekill <leader> <plan> before <N>", commander)
        self.assertIn("prekill: admin only", commander)
        self.assertIn("has an active run", commander)
        self.assertIn("is running in this instance", commander)
        self.assertIn("other instance copies do not block it", commander)
        self.assertIn("encounter later", commander)
        run_leader = text("docs/play/dungeon-run-leader.md")
        self.assertIn("prekill <leader> <plan> before <N>", run_leader)
        self.assertIn("prekill: admin only", run_leader)
        self.assertIn("has an active run", run_leader)
        self.assertIn("is running in this instance", run_leader)
        self.assertIn("other instance copies do not block it", run_leader)
        self.assertIn("encounter later", run_leader)
        self.assertIn("test setup", run_leader.lower())
        # The door pass is in both manuals with its own counts.
        for manual in (commander, run_leader):
            self.assertIn("doors opened", manual)
            self.assertIn("door rows skipped", manual)
            self.assertIn("key item or a lock skill", manual)

    def test_the_grids_and_the_pool_stand_ins_are_read(self):
        body = prekill_body()
        # The grids of every row the command reads (the rows before the start it may kill and the rows after it that
        # protect them) are loaded before the selection: an encounter is read from the loaded creature, and a pack the
        # instance never loaded is killed instead of left for the run. The reply counts them.
        self.assertIn("PrekillSpawnsToRead(*plan, units, *held, spawnsOf, beforeStep)", body)
        self.assertIn("PrekillGridsToLoad(missing, cellOf)", body)
        self.assertLess(body.index("PrekillGridsToLoad("), body.index("SelectPrekillTargets("))
        self.assertIn("grids loaded", body)
        # A row bound to a pool alternate the pool did not pick kills the live member of that pool at its point, or
        # counts it pooled out; a protected one is kept for the run.
        self.assertIn("PrekillPoolStandIn(data->poolId", body)
        self.assertIn("pool stand-ins", body)
        self.assertIn("pooled out", body)
        self.assertLess(body.index("PrekillPoolStandIn("), body.index("Unit::Kill(standIn, standIn, false)"))


if __name__ == "__main__":
    unittest.main()
