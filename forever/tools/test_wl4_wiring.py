"""Wiring pins for the travel slice W4: round A1 (the node graph on ForeverCore) and round A2 (travel destinations).

Round A1: the decisions are text only here: the graph is read through the schema guard, flight links are usable when the
bot knows both ends and can pay the fare and transport links board through the W5 host seams (W5T), the generator runs
its map passes on the world thread there, and the stand-ins of the Travel block in
SliceLinkStubs are gone now that ai/playerbot/TravelNode.cpp is in the slice (FOREVER-W0-W4-SPEC 2.3, W4-A1).

Round A2: TravelMgr.cpp and TravelValues.cpp. The decisions themselves are exercised by standalone tests
(forever/tools/test_zone_level_policy.cpp, test_travel_purpose_gate_policy.cpp); these pins read the sources and prove the ORDER
and the CUTS stay where FOREVER-W0-W4-SPEC 2.3 and the notes put them: the two shared files read the core only through the WL4
pair, the loader reads its three data sets through the pair (the shared values are not registered on this core), the area-level
resolution asks the parent zone before the DBC level and has no sub-area average, no module table is read outside the guard, the
fish locations are real, the taxi node zone cache is built once at startup, and the Turtle side keeps the legacy
expressions verbatim.

Run: python3 -m unittest forever/tools/test_wl4_wiring.py
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
MGR = (ROOT / "ai/playerbot/TravelMgr.cpp").read_text()
TRAVEL = (ROOT / "ai/playerbot/TravelNode.cpp").read_text()
VALUES = (ROOT / "ai/playerbot/strategy/values/TravelValues.cpp").read_text()
COMPAT_F = (ROOT / "forever/src/host/TbTravelHelpers.h").read_text()
COMPAT_F_CPP = (ROOT / "forever/src/host/TbTravelHelpers.cpp").read_text()
CORE = (ROOT / "forever/src/host/travel/TbTravelCore.cpp").read_text()
COMPAT_FN = (ROOT / "forever/src/host/TbTravelNodeHelpers.h").read_text()
WRAPPER = (ROOT / "forever/src/host/TbTravelHelpers.h").read_text()
WRAPPER_N = (ROOT / "forever/src/host/TbTravelNodeHelpers.h").read_text()
STUBS = (ROOT / "forever/src/slice/SliceLinkStubs.cpp").read_text()
LIST_W1 = (ROOT / "forever/SLICE-W1.txt").read_text()
LIST_W4 = (ROOT / "forever/SLICE-W4.txt").read_text()
CMAKE = (ROOT / "CMakeLists.txt").read_text()
SCHEMA = (ROOT / "data/sql/world/20260824090000_world.sql").read_text()
GRAPH_POLICY = (ROOT / "ai/playerbot/policy/travel/TravelGraphPolicy.h").read_text()
LEVEL_POLICY = (ROOT / "ai/playerbot/policy/travel/CreatureLevelPolicy.h").read_text()
BOOT_CHECK = (ROOT / "forever/tools/travel_graph_boot_check.sh").read_text()
ZONE_POLICY = (ROOT / "ai/playerbot/policy/travel/ZoneLevelPolicy.h").read_text()
PURPOSE_POLICY = (ROOT / "ai/playerbot/policy/travel/TravelPurposeGatePolicy.h").read_text()


def func(text, signature):
    """The text of the function whose definition line contains `signature` (up to its closing brace)."""
    i = text.index(signature)
    j = text.index("{", i)
    depth = 0
    for k in range(j, len(text)):
        if text[k] == "{":
            depth += 1
        elif text[k] == "}":
            depth -= 1
            if depth == 0:
                return text[i:k + 1]
    raise AssertionError(signature)


class PairAndFiles(unittest.TestCase):
    def test_both_files_read_the_core_natively(self):
        for text, name in ((MGR, "TravelMgr.cpp"), (VALUES, "TravelValues.cpp")):
            self.assertNotIn("#if TORTOISEBOTS_CORE_" "FOREVER", text, name)   # the bot brain keeps no core switch
        # The engine reads the travel data from the native host header; the values package still goes through its compat pair.
        self.assertIn('#include "host/travel/TbTravelCore.h"', MGR)
        self.assertNotIn("host/TbTravelHelpers.h", MGR)
        self.assertIn('#include "host/TbTravelHelpers.h"', VALUES)

    def test_the_build_and_census_lists_carry_both_files(self):
        for line in ("ai/playerbot/TravelMgr.cpp", "ai/playerbot/strategy/values/TravelValues.cpp"):
            self.assertIn(line, LIST_W1.splitlines())
            self.assertIn(line, LIST_W4.splitlines())
        # The pair's out-of-line part is slice-only: the OFF build must not compile it.
        self.assertIn("TbTravelHelpers", CMAKE)
        self.assertIn("if(NOT TORTOISEBOTS_SLICE1)", CMAKE)

    def test_the_stand_ins_of_the_two_files_are_gone(self):
        for gone in ("void TravelMgr::LoadAreaLevels() {", "void TravelMgr::LoadQuestTravelTable() {",
                     "int32 TravelMgr::GetAreaLevel(uint32) {", "TravelTarget::TravelTarget(PlayerbotAI* ai)",
                     "std::string EntryTravelDestination::GetShortName()", "bool GrindTravelDestination::IsPossible("):
            self.assertNotIn(gone, STUBS)
        # The node graph is in the slice too (round A1): its stand-ins went with that file.
        self.assertNotIn("TravelNodeMap::getMapOffset", STUBS)


class LoaderData(unittest.TestCase):
    def test_the_three_data_sets_come_from_the_native_host_not_the_shared_context(self):
        loader = func(MGR, "void TravelMgr::LoadQuestTravelTable()")
        self.assertIn("tbhost::travel::SpawnIndex()", loader)
        self.assertIn("tbhost::travel::QuestRelations()", loader)
        self.assertIn("tbhost::travel::PurposeMap()", loader)
        self.assertNotIn('GAI_VALUE_REF(EntryGuidps', MGR)
        self.assertNotIn('GAI_VALUE_REF(EntryQuestRelationMap', MGR)
        self.assertNotIn('GAI_VALUE_REF(EntryTravelPurposeMap', MGR)
        self.assertNotIn('GAI_VALUE(trainableSpellMap', MGR)
        # The values themselves build from the pair's own data (never back through their own shared key).
        self.assertIn("TravelEntryGuidpsLegacyCompat()", VALUES)
        self.assertIn("TravelEntryPurposeMapLegacyCompat()", VALUES)

    def test_the_loader_loads_a_graph_and_fishes_only_where_they_exist(self):
        loader = func(MGR, "void TravelMgr::LoadQuestTravelTable()")
        self.assertIn("tbhost::travel::LoadGraph();", loader)
        self.assertIn("LoadFishLocations();", loader)
        self.assertNotIn('sPlayerbotAIConfig.openLog(', loader)
        self.assertNotIn("sTravelNodeMap.loadNodeStore()", loader)
        self.assertNotIn("TravelOpenRunLogsCompat", loader)
        # Both sides load the node store through the same call; the native host and the compat pair each answer it.
        self.assertIn("void LoadGraph();", (ROOT / "forever/src/host/travel/TbTravelCore.h").read_text())
        self.assertIn("sTravelNodeMap.loadNodeStore();", COMPAT_F_CPP)

    def test_no_module_table_is_read_outside_the_guard(self):
        self.assertNotIn("WorldDatabase.Query(", MGR)
        self.assertNotIn("WorldDatabase.PQuery(", MGR)
        self.assertIn('tbhost::travel::WorldQuery("SELECT `id`, `level` FROM `ai_playerbot_zone_level`", &schemaMissing)', MGR)
        self.assertIn("WorldQueryCompat(sql, schemaMissing)", COMPAT_F)
        # Every query the pair's own data builders run goes through the guard too.
        self.assertEqual(COMPAT_F_CPP.count("WorldQueryCompat("), 1)
        self.assertIn("creature_queststarter", COMPAT_F_CPP)
        self.assertIn("gameobject_questender", COMPAT_F_CPP)


class AreaLevels(unittest.TestCase):
    def test_parent_before_dbc_and_no_sub_area_average_on_fervercore(self):
        area = func(MGR, "int32 TravelMgr::GetAreaLevel(")
        parent = area.index("if (area->ParentAreaID)")
        self.assertLess(parent, area.index("area->ExplorationLevel"))
        self.assertIn("GetAreaLevel(area->ParentAreaID)", area[parent:])
        self.assertIn("area->ExplorationLevel > 0 ? area->ExplorationLevel : -1", area)
        self.assertNotIn("AreaStoreCountWL4()", area)       # no sub-area average here
        self.assertIn("inline bool AreaPreferParentCompat()", COMPAT_F)
        self.assertIn("return true;", func(COMPAT_F, "inline bool AreaPreferParentCompat()"))
        # The zone-level rule itself is pure and tested (less than five samples answers the parent zone).
        self.assertIn("kMinSamples = 5", ZONE_POLICY)
        self.assertIn("inputs.parentLevel > 0", ZONE_POLICY)

    def test_the_runtime_reads_no_terrain(self):
        # The spawn index resolves the area flag once, at build time; the rules only read the cached flag.
        self.assertIn("point.FetchArea();", COMPAT_F_CPP)
        area = func(MGR, "int32 TravelMgr::GetAreaLevel(")
        self.assertNotIn("= point->GetArea();", area)
        self.assertNotIn("WorldPosition().GetArea()", area)
        # The one terrain read is the startup taxi-node zone cache: a single boot pass, never a travel tick.
        taxi = func(MGR, "void TravelMgr::LoadTaxiNodeZones()")
        self.assertIn("sTerrainMgr.GetZoneAndAreaId(", taxi)
        self.assertNotIn("sTerrainMgr", MGR.replace(taxi, ""))


class PurposeGate(unittest.TestCase):
    def test_the_gate_reads_the_registry_and_refuses_what_its_slice_does_not_serve(self):
        self.assertIn("travel_purpose::Allows", COMPAT_F_CPP)
        self.assertIn('actions.count("sell")', COMPAT_F_CPP)
        self.assertIn('actions.count("repair")', COMPAT_F_CPP)
        self.assertIn('strategies.count("maintenance")', COMPAT_F_CPP)
        self.assertIn('strategies.count("rpg quest")', COMPAT_F_CPP)
        self.assertIn("Refusal::VendorKeysMissing", PURPOSE_POLICY)
        self.assertIn("Refusal::QuestKeysMissing", PURPOSE_POLICY)
        # The compat value forwards to the native map the loader builds (#583); the two can never disagree.
        compat = func(COMPAT_F_CPP, "EntryTravelPurposeMap const& TravelEntryPurposeMapData()")
        self.assertIn("return tbhost::travel::PurposeMap();", compat)
        self.assertNotIn("spawns.find(", compat)
        # The native map composes the purpose bits through the pure policy and adds the flagged extras.
        purpose = func(CORE, "EntryTravelPurposeMap const& TravelEntryPurposeMapData()")
        self.assertIn("travel_errand::CreaturePurposeFlags(", purpose)
        self.assertIn("travel_errand::GameObjectPurposeFlags(", purpose)
        self.assertIn("travel_errand::AuctionHouse", purpose)
        self.assertIn("UNIT_NPC_FLAG_AUCTIONEER", purpose)
        self.assertIn("GAMEOBJECT_TYPE_MAILBOX", purpose)
        self.assertIn("GAMEOBJECT_TYPE_SPELL_FOCUS", purpose)
        self.assertIn("travel_errand::BossRankWorthTrip(", purpose)
        self.assertIn("AuctionHouseMapData().insert(", purpose)
        # Turtle keeps its gate open: the slice pair never refuses a legacy pick.


class TurtleSide(unittest.TestCase):
    def test_the_fervercore_value_answers_do_less(self):
        named = func(COMPAT_F_CPP, "bool TravelNamedPurposeCompat(")
        self.assertIn("return false;", named)
        need = func(COMPAT_F_CPP, "bool TravelPurposeNeedCompat(")
        self.assertIn("TravelPurposeRegisteredCompat(ai, purpose)", need)
        self.assertIn("TravelDestinationPurpose::Vendor", need)
        self.assertIn("TravelDestinationPurpose::Repair", need)
        self.assertIn("TravelDestinationPurpose::Grind", need)
        self.assertIn("TravelDestinationPurpose::GenericRpg", need)
        # #583: the auction house, mail and boss purposes are answered from this world's data.
        for answered in ("TravelDestinationPurpose::AH", "TravelDestinationPurpose::Mail",
                         "TravelDestinationPurpose::Boss"):
            self.assertIn(answered, need)
        leave = func(COMPAT_F_CPP, "bool TravelLeaveOutgrownCompat(")
        self.assertIn("TryGetValidatedAreaLevel", leave)
        self.assertIn("zoneLevel + 5 < int32(bot->GetLevel())", leave)


class FishAndTaxi(unittest.TestCase):
    def test_fishing_is_real_and_taxi_zones_are_built_on_forevercore(self):
        # TBF #155: the fish-location store is loaded on ForeverCore too; the
        # classic area flag in the FISH_LOCATION rows is mapped to an area id
        # (the store's key on this core) through the area table once.
        self.assertIn("inline bool TravelFishingCompat() { return true; }", COMPAT_F)
        self.assertIn("AreaIdOfStoredFishFlagWL4", COMPAT_F)
        self.assertIn("StoredFishAreaKeyWL4", COMPAT_F)
        self.assertIn("tbhost::travel::StoredFishAreaKey(stoi(description), mapId)",
            func(MGR, "void TravelMgr::LoadFishLocations()"))
        self.assertIn("AreaBit", COMPAT_F)
        self.assertIn("FishingBaseSkillQuietWL4", COMPAT_F)
        self.assertIn("skill_fishing_base_level", COMPAT_F)
        self.assertIn("tbhost::travel::FishingBaseSkill(", MGR)
        self.assertNotIn("sObjectMgr.GetFishingBaseSkillLevel(", MGR)
        self.assertIn("sTerrainMgr.GetZoneAndAreaId(", func(MGR, "void TravelMgr::LoadTaxiNodeZones()"))
        self.assertIn("sTaxiNodesStore", func(MGR, "void TravelMgr::LoadTaxiNodeZones()"))
        self.assertIn("taxiNodeZones.Record(", func(MGR, "void TravelMgr::LoadTaxiNodeZones()"))


class NodeStore(unittest.TestCase):
    def test_the_three_tables_are_read_through_the_guard(self):
        body = func(TRAVEL, "void TravelNodeMap::loadNodeStore()")
        for table in ("ai_playerbot_travelnode`", "ai_playerbot_travelnode_link`", "ai_playerbot_travelnode_path`"):
            self.assertIn("FROM `" + table, body)
        self.assertEqual(body.count("tbhost::travel::NodeQuery("), 3)
        self.assertNotIn("WorldDatabase", body)
        self.assertNotIn("CharacterDatabase", body)
        self.assertNotIn("LoginDatabase", TRAVEL)

    def test_a_missing_table_is_an_empty_graph_with_one_line(self):
        body = func(TRAVEL, "void TravelNodeMap::loadNodeStore()")
        self.assertEqual(body.count("if (missing)"), 3)
        self.assertIn("emptyGraph(", body)
        empty = func(body, "auto const emptyGraph")
        self.assertEqual(empty.count("sLog.out"), 1)
        self.assertIn("m_nodes.clear()", empty)
        self.assertIn("m_map_nodes.clear()", empty)
        self.assertIn("hasToGen = false;", empty)

    def test_the_shipped_schema_has_the_columns_the_queries_name(self):
        for table in ("ai_playerbot_travelnode", "ai_playerbot_travelnode_link", "ai_playerbot_travelnode_path"):
            self.assertIn("CREATE TABLE IF NOT EXISTS `" + table + "`", SCHEMA)
        self.assertIn("`max_creature_2`", SCHEMA)


class LinkTypes(unittest.TestCase):
    def test_get_cost_refuses_a_link_the_slice_does_not_use(self):
        body = func(TRAVEL, "float TravelNodePath::getCost(TravelCostContext& context")
        self.assertLess(body.index("ai::travel_graph::LinkUsableOnForever(uint8(getPathType()))"), body.index("float modifier"))

    def test_the_f_side_routes_taxis_and_transports_and_turtle_keeps_all(self):
        f = COMPAT_FN
        # Every known link type is a route (W5T added flight/transport; the teleport edges and portals came back with the
        # parity round); the per-bot refusals live in getCost and the rule is the tested policy.
        self.assertIn("return ai::travel_graph::LinkUsableOnForever(pathType);", f)
        # The A* is the only user: every link cost goes through getCost.
        route = func(TRAVEL, "TravelNodeRoute TravelNodeMap::getRoute(TravelNode* start, TravelNode* goal")
        self.assertIn("link.second->getCost(costContext, currentNode->currentGold)", route)
        # A flight link costs -1 unless the bot knows both ends and can pay the fare (the pure per-link decision).
        cost = func(TRAVEL, "float TravelNodePath::getCost(TravelCostContext& context")
        self.assertIn("tbhost::travel::FlightLinkUsable(bot, taxiPath, cGold)", cost)
        self.assertIn("return ai::DecideFlightLinkUsable(access).action == ai::TaxiChoiceResult::Fly;", f)

    def test_the_travel_executor_boards_through_the_w5_host_seams(self):
        move = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
        # Graph flight legs fly through tbhost::taxi::Fly (never instant flight); Turtle runs its legacy body.
        self.assertIn("tbhost::travel::TaxiFly(ai, entry, nullptr)", move)
        self.assertIn("tbhost::taxi::Fly(bot, npc, TaxiPathToCompat(taxiPath), &fail)", COMPAT_FN)
        self.assertNotIn("BotInstantFlightFinish", COMPAT_FN)
        # Graph transport legs arm the W5 ride; the legacy teleport to the far dock never runs on ForeverCore.
        self.assertIn("tbhost::travel::RideBoard(ai, entry, nullptr)", move)
        self.assertIn("tbhost::ride::StartRide(bot, entry, &fail)", COMPAT_FN)
        self.assertNotIn("TravelTransportTeleportCompat()", move)
        # Spellcaster portals are clicked through the core's typed game-object use instead of being refused.
        self.assertIn("tbhost::UseGameObject(bot, go)", move)
        self.assertIn("GAMEOBJECT_TYPE_SPELLCASTER", move)

    def test_the_a_star_adds_the_portal_edges_on_forevercore(self):
        route = func(TRAVEL, "TravelNodeRoute TravelNodeMap::getRoute(TravelNode* start, TravelNode* goal")
        # The hearthstone trip home and each known class teleport become per-search edges at the baseline costs.
        self.assertIn("new PortalNode", route)
        self.assertIn("SetPortal(start, homeNode, ai::travel_link::kHearthstoneSpell)", route)
        self.assertIn("ai::travel_link::HearthstoneSeconds(AI_VALUE(uint32, \"death count\"))", route)
        self.assertIn("for (uint32 spellId : ai::travel_link::kTeleportSpells)", route)
        self.assertIn("ai::travel_link::kTeleportSpellSeconds", route)
        self.assertNotIn("TravelTeleportLinksCompat", route)
        self.assertIn("return true;", func(COMPAT_FN, "inline bool TravelTeleportLinksCompat()"))
        # The per-bot checks that can still refuse one are in getCost.
        cost = func(TRAVEL, "float TravelNodePath::getCost(TravelCostContext& context")
        self.assertIn("ai::travel_link::TeleportUsable(facts)", cost)
        self.assertIn("GAMEOBJECT_TYPE_SPELLCASTER", cost)


class Generator(unittest.TestCase):
    def test_every_generator_pass_runs_on_the_calling_thread(self):
        for signature in (
            "void TravelNodeMap::generateWalkPaths()",
            "void TravelNodeMap::generateHelperNodes()",
            "void TravelNodeMap::removeUselessPaths()",
            "void TravelNodeMap::calculatePathCosts()",
        ):
            body = func(TRAVEL, signature)
            self.assertNotIn("std::async", body, signature)
            self.assertNotIn("std::future", body, signature)
            self.assertNotIn("TravelGenParallelCompat()", body, signature)

    def test_the_sequential_pass_runs_on_the_calling_thread(self):
        walk = func(TRAVEL, "void TravelNodeMap::generateWalkPaths()")
        self.assertIn("generateWalkPathMap(map.first, &bar);", walk)
        helper = func(TRAVEL, "void TravelNodeMap::generateHelperNodes()")
        self.assertIn("generateHelperNodes(map.first, &bar);", helper)
        useless = func(TRAVEL, "void TravelNodeMap::removeUselessPaths()")
        self.assertIn("removeUselessPathMap(map.first);", useless)

    def test_forevercore_is_serial_and_turtle_keeps_its_threads(self):
        self.assertIn("return false;", func(COMPAT_FN, "inline bool TravelGenParallelCompat()"))

    def test_the_mmap_tile_load_is_the_cores_own(self):
        f = func(COMPAT_FN, "inline bool MmapTileLoadCompat")
        self.assertIn("LoadMapAndVMap(x, y)", f)
        self.assertIn("LoadMMap(instanceId, x, y)", f)

    def test_the_first_boot_build_runs_only_when_the_store_is_empty_and_on(self):
        # A missing table is not an empty store: emptyGraph leaves hasToFullGen clear and generateAll returns, so no build
        # that could never be saved runs on every boot.
        all_fn = func(TRAVEL, "void TravelNodeMap::generateAll()")
        self.assertLess(all_fn.index("if (!hasToFullGen)"), all_fn.index("generateNodes();"))
        self.assertIn("sPlayerbotAIConfig.generateTravelNodes", all_fn)
        self.assertIn("generatePaths(false);", all_fn)
        store = func(TRAVEL, "void TravelNodeMap::loadNodeStore()")
        self.assertIn("hasToFullGen = true;", store)
        self.assertNotIn("skipping startup graph generation", store)
        # The walk links are the generator's own Detour pass (no bot), not buildPath.
        sync = func(TRAVEL, "void TravelNodeMap::generateWalkPathMapSync(")
        self.assertIn("LinkTravelNodesDetour(", sync)
        link = func(TRAVEL, "bool LinkTravelNodesDetour(")
        self.assertIn("FindTravelWalkPath(", link)
        find = func(TRAVEL, "TravelDetourPath FindTravelWalkPath(")
        self.assertIn("tbhost::travel::NavMeshQueryScope", find)
        self.assertIn("findNearestPoly", find)
        self.assertIn("findStraightPath", find)
        # The native host owns the navmesh access, with the core's own calls.
        self.assertIn("class NavMeshQueryScope", (ROOT / "forever/src/host/travel/TbTravelNodeCore.h").read_text())
        self.assertIn("tbhost::travel::NavMeshQueryScope", TRAVEL)
        self.assertIn("class TravelGenNavMeshCompat", COMPAT_FN)
        self.assertIn("mmap->GetNavMesh(mapId, instanceId)", COMPAT_FN)
        self.assertIn("NavMeshTileLoadedCompat", COMPAT_FN)
        # The slider: on by default in the code and in both shipped templates.
        code = (ROOT / "ai/playerbot/PlayerbotAIConfig.cpp").read_text()
        self.assertIn('GetBoolDefault("AiPlayerbot.GenerateTravelNodes", true)', code)
        self.assertIn("AiPlayerbot.GenerateTravelNodes = 1", (ROOT / "forever/conf/aiplayerbot.conf.dist").read_text())

    def test_the_navmesh_tile_probe_uses_detour_tiles_not_world_grid_indices(self):
        # calcTileLoc answers tile indices relative to the navmesh origin (13, 13 at Stormwind), not the world grid (48, 32):
        # comparing them rejected every tile. The native host probe keeps only the 64x64 guard and getTileAt.
        host = (ROOT / "forever/src/host/travel/TbTravelNodeCore.h").read_text()
        probe = func(host, "inline bool NavMeshTileLoaded(")
        self.assertIn("ai::TravelGenGridInBounds(gridX, gridY, MAX_NUMBER_OF_GRIDS)", probe)
        self.assertNotIn("TravelGenTileCoordsMatch", probe)
        world = (ROOT / "ai/playerbot/WorldPosition.cpp").read_text()
        loaded = func(world, "bool WorldPosition::isMmapLoaded(")
        self.assertIn("tbhost::travel::NavMeshTileLoaded(", loaded)
        self.assertNotIn("TravelGenTileCoordsMatch", loaded)
        load = func(world, "bool WorldPosition::loadMapAndVMap(")
        self.assertIn("ai::TravelGenGridInBounds(x, y, MAX_NUMBER_OF_GRIDS)", load)
        # The core names its tiles in the same axis order (Map.cpp:298-301 passes gx, gy straight to LoadMMap), so the load
        # pair is (x, y): no transpose.
        self.assertIn("loadMap(sWorld->GetDataPath(), mapId, instanceId, x, y)", func(world, "bool NavMeshLoadTile("))

    def test_the_point_mmap_probe_validates_horizontal_coords_before_grid_conversion(self):
        world_h = (ROOT / "ai/playerbot/WorldPosition.h").read_text()
        world_cpp = (ROOT / "ai/playerbot/WorldPosition.cpp").read_text()
        self.assertNotIn("bool isMmapLoaded(uint32 instanceId) const { return isMmapLoaded(getMapId(), instanceId, getmGridPair().first", world_h)
        point_probe = func(world_cpp, "bool WorldPosition::isMmapLoaded(uint32 instanceId)")
        self.assertIn("ai::TravelGenPointToGrid(x, y, MAX_NUMBER_OF_GRIDS, SIZE_OF_GRIDS, gridX, gridY)", point_probe)
        self.assertLess(point_probe.index("ai::TravelGenPointToGrid("), point_probe.index("isMmapLoaded(getMapId(), instanceId, gridX, gridY)"))

    def test_the_first_boot_walk_pass_warns_and_counts_nodes_not_failed_pairs(self):
        all_fn = func(TRAVEL, "void TravelNodeMap::generateAll()")
        self.assertIn("building the bot travel map;", all_fn)
        self.assertNotIn("This happens once, on the first start only.", all_fn)
        self.assertNotIn("Later starts just load it.", all_fn)
        self.assertIn("builtFromEmptyStore = true;", all_fn)
        save = func(TRAVEL, "void TravelNodeMap::saveNodeStore(")
        self.assertIn("ai::DecideTravelGenPersistNotice(", save)
        self.assertLess(save.index("tbhost::travel::DbCommit();"), save.rindex("ai::DecideTravelGenPersistNotice("))
        self.assertIn("later starts just load it.", save)
        self.assertIn("next start will build again.", save)
        sync = func(TRAVEL, "void TravelNodeMap::generateWalkPathMapSync(")
        self.assertIn("uint32& doneNodes, uint32 totalNodes, uint32& donePairs", sync)
        self.assertIn("ai::TravelGenProgressDue(doneNodes, totalNodes, loggedNodes)", sync)
        self.assertIn("ai::TravelGenEtaMinutes(elapsedSec, doneNodes, leftNodes)", sync)
        self.assertIn("++doneNodes;", sync)
        self.assertNotIn("%u/%u pairs", sync)
        paths = func(TRAVEL, "void TravelNodeMap::generatePaths(")
        self.assertIn("generateWalkPathMapSync(mapId, doneNodes, totalNodes, donePairs, linkedPairs, loggedNodes, startMs);", paths)
        self.assertIn("travel walk links started for %u nodes.", paths)


class StandIns(unittest.TestCase):
    def test_the_travel_stand_ins_are_gone(self):
        for gone in (
            "TravelNodeMap::getMapOffset",
            "TravelNodeMap::getFullPath",
            "TravelPath::ClipPath",
            "TravelPath::UpcommingSpecialMovement",
            "TravelPath::cutTo",
            "TravelPath::makeShortCut",
        ):
            self.assertNotIn(gone, STUBS)
            self.assertIn(gone, TRAVEL)
        # TravelMgr.cpp is in the slice too (round A2): the generator's map transfer call is the real one.
        self.assertNotIn("void TravelMgr::LoadMapTransfers()", STUBS)
        self.assertIn("void TravelMgr::LoadMapTransfers()", MGR)

    def test_the_slice_list_and_the_cmake_pointer(self):
        paths = [line.strip() for line in LIST_W4.splitlines() if line.strip() and not line.startswith("#")]
        w1 = [line.strip() for line in LIST_W1.splitlines() if line.strip() and not line.startswith("#")]
        self.assertEqual(paths[:len(w1)], w1, "the merged W1 list comes first, unchanged")
        self.assertIn("ai/playerbot/TravelNode.cpp", paths)
        self.assertTrue((ROOT / "ai/playerbot/TravelNode.cpp").exists())
        self.assertIn("forever/SLICE-W4.txt", CMAKE)
        self.assertNotIn("set(TB_SLICE_LIST ${CMAKE_CURRENT_SOURCE_DIR}/forever/SLICE-W1.txt", CMAKE)

    def test_the_pair_and_its_wrapper(self):
        self.assertIn('#include "host/travel/TbTravelNodeCore.h"', TRAVEL)
        self.assertNotIn("host/TbTravelNodeHelpers.h", TRAVEL)
        for name in ("TravelNodeQueryCompat", "TravelGenParallelCompat", "MmapTileLoadCompat", "TravelLinkUsableCompat",
                     "TravelTeleportLinksCompat", "TravelNodeStoreWritableCompat", "TravelNodeExecuteCompat",
                     "AreaTriggerKnownCompat", "AreaTriggerZoneContainsCompat"):
            self.assertIn(name, COMPAT_FN)

class PointIdentity(unittest.TestCase):
    def test_the_key_carries_both_guid_halves(self):
        # ForeverCore: the high half (type, map, entry) is part of the key, not only the spawn counter in the low half.
        self.assertIn("MakeTravelPointKey(guid.GetRawValue(1), guid.GetRawValue(0))", COMPAT_F)
        # Turtle keeps the legacy 64-bit identity exactly.
        self.assertIn("std::unordered_map<TravelPointKey, AsyncGuidPosition, TravelPointKeyHash> pointsMap;",
                      (ROOT / "ai/playerbot/TravelMgr.h").read_text())

    def test_the_boot_index_is_released_after_the_destination_build(self):
        loader = func(MGR, "void TravelMgr::LoadQuestTravelTable()")
        self.assertLess(loader.index("GetPopulatedGrids();"), loader.index("tbhost::travel::ReleaseSpawnIndex();"))
        self.assertIn("void ReleaseSpawnIndex();", (ROOT / "forever/src/host/travel/TbTravelCore.h").read_text())
        self.assertIn("TravelReleaseEntryGuidps();", COMPAT_F_CPP)
        # Turtle's index is a shared value other code reads: nothing to release.
        # Only templates with an indexed spawn enter the native purpose map (both loops); the compat value forwards.
        purpose = func(CORE, "EntryTravelPurposeMap const& TravelEntryPurposeMapData()")
        self.assertEqual(purpose.count("spawns.find("), 2)
        compat = func(COMPAT_F_CPP, "EntryTravelPurposeMap const& TravelEntryPurposeMapData()")
        self.assertNotIn("spawns.find(", compat)


class PathPoints(unittest.TestCase):
    def test_path_points_are_appended_in_place(self):
        body = func(TRAVEL, "void TravelNodeMap::loadNodeStore()")
        self.assertIn("path->appendPathPoint(WorldPosition(", body)
        self.assertNotIn("std::vector<WorldPosition> ppath = path->GetPath();", body)
        header = (ROOT / "ai/playerbot/TravelNode.h").read_text()
        self.assertIn("path.push_back(point);", func(header, "appendPathPoint"))

    def test_the_graph_load_reads_the_node_store(self):
        body = func(COMPAT_F_CPP, "void TravelGraphLoadCompat()")
        self.assertLess(body.index("sTravelNodeMap.loadNodeStore();"), body.index("sTravelNodeMap.generateAll();"))
        self.assertIn("if (sPlayerbotAIConfig.generateTravelNodes)", body)


class ReviewFixes(unittest.TestCase):
    """The round-A review's findings (claude-w4a.md, codex-w4a-r2.txt). The decisions are exercised by standalone tests
    (test_travel_graph_policy.cpp, test_travel_purpose_gate_policy.cpp); these pin that the production code asks them."""

    def test_reachability_and_map_transfers_ask_the_link_rule(self):
        node_map = func(TRAVEL, "std::vector<TravelNode*> TravelNode::getNodeMap(")
        self.assertIn("ai::travel_graph::CollectReachable<TravelNode*>", node_map)
        self.assertIn("ai::travel_graph::LinkUsableOnForever(uint8(path->getPathType()))", node_map)
        transfers = func(MGR, "void TravelMgr::LoadMapTransfers()")
        self.assertIn("ai::travel_graph::MapTransferWanted(ai::travel_graph::LinkUsableOnForever(uint8(path->getPathType()))", transfers)
        self.assertLess(transfers.index("MapTransferWanted"), transfers.index("AddMapTransfer("))
        # Every known link type is a route candidate; the per-bot checks (teleport cast, portal template, area-trigger
        # conditions) live in getCost. The tram exit is still gone.
        allow = func(GRAPH_POLICY, "inline bool LinkUsableOnForever(")
        self.assertIn("return LinkTypeKnown(type);", allow)
        self.assertNotIn("LeaveDeeprunTram", TRAVEL)
        self.assertIn("return false;", func(COMPAT_FN, "inline bool TravelTramExitAllowedCompat()"))

    def test_max_creature_comes_from_the_classic_level(self):
        helper = func(COMPAT_FN, "inline uint32 CreatureTemplateMaxLevelCompat(")
        self.assertIn("CreatureLevelMaxWL4(info->Entry)", helper)
        self.assertNotRegex(helper, r"return 0;")
        cost = func(TRAVEL, "void TravelNodePath::calculateCost(")
        self.assertIn("ai::travel_graph::RecordCreatureLevel(maxLevelCreature,", cost)
        self.assertIn("ai::travel_level::ThreatLevelOf(tbhost::travel::CreatureMaxLevel(cInfo->Entry))", cost)

    def test_an_unknown_creature_level_is_not_zero(self):
        body = func(COMPAT_F, "inline int32 CreatureLevelMaxWL4(")
        self.assertIn("ai::travel_level::FromClassicRow(", body)
        self.assertNotIn(": 0;", body)
        # Turtle keeps its template level.

    def test_the_f_needs_use_the_tested_policies(self):
        need = func(COMPAT_F_CPP, "bool TravelPurposeNeedCompat(")
        self.assertIn("travel_purpose::GrindPhaseOpen(", need)
        self.assertNotIn("rpgPhase <= 45", need)
        self.assertIn("travel_purpose::VendorErrandNeeded(", need)
        self.assertIn('AI_VALUE(bool, "vendor trip needed")', need)
        self.assertNotIn('"should sell"', need)
        self.assertNotIn('"can sell"', need)
        self.assertIn('values.count("vendor trip needed")', COMPAT_F_CPP)

    def test_the_area_team_is_the_cores(self):
        body = func(COMPAT_F, "inline uint32 AreaTeamWL4(")
        self.assertIn("AreaTeamCompat(area)", body)
        self.assertNotIn("return AREATEAM_NONE;", body)

    def test_the_loader_refuses_cross_map_walk_links(self):
        body = func(TRAVEL, "void TravelNodeMap::loadNodeStore()")
        self.assertIn("ai::travel_graph::WalkLinkMapsConsistent(", body)
        self.assertIn("ai::travel_graph::WalkPathPointOnLinkMap(", body)
        self.assertNotIn("TravelLoaderChecksWalkMapsCompat()", body)   # the checks are unconditional now
        self.assertIn("return true;", func(COMPAT_FN, "inline bool TravelLoaderChecksWalkMapsCompat()"))

    def test_the_saver_writes_in_one_transaction(self):
        self.assertIn("WorldDatabase.BeginTransaction()", func(COMPAT_FN, "inline void TravelDbBeginCompat()"))
        self.assertIn("WorldDatabase.DirectCommitTransaction(transaction)", func(COMPAT_FN, "inline void TravelDbCommitCompat()"))
        execute = func(COMPAT_FN, "inline void TravelNodeExecuteCompat(")
        self.assertIn("transaction->Append(", execute)
        save = func(TRAVEL, "void TravelNodeMap::saveNodeStore(")
        self.assertLess(save.index("tbhost::travel::DbBegin();"), save.index("DELETE FROM ai_playerbot_travelnode"))
        self.assertLess(save.rindex("tbhost::travel::NodeExecute("), save.index("tbhost::travel::DbCommit();"))
        native = (ROOT / "forever/src/host/travel/TbTravelNodeCore.h").read_text()
        self.assertIn("WorldDatabase.BeginTransaction()", native)
        self.assertIn("transaction->Append(", native)

    def test_the_area_level_cache_is_filled_at_boot_and_then_read_only(self):
        rows = func(MGR, "void TravelMgr::LoadAreaLevels()")
        self.assertLess(rows.index("LoadAreaLevelRows();"), rows.index("FreezeAreaLevels();"))
        freeze = func(MGR, "void TravelMgr::FreezeAreaLevels()")
        self.assertNotIn("TravelPrecomputeAreaLevelsCompat()", freeze)
        self.assertLess(freeze.index("GetAreaLevel(areaId);"), freeze.index("areaLevelsFrozen = true;"))
        get = func(MGR, "int32 TravelMgr::GetAreaLevel(uint32 area_id)")
        self.assertLess(get.index("if (areaLevelsFrozen)"), get.index("areaLevels[area_id]"))
        self.assertIn("return true;", func(COMPAT_F, "inline bool TravelPrecomputeAreaLevelsCompat()"))

    def test_a_released_spawn_index_is_not_rebuilt_silently(self):
        data = func(COMPAT_F_CPP, "EntryGuidps const& TravelEntryGuidpsData()")
        self.assertLess(data.index("TravelEntryGuidpsReleased()"), data.index("TravelBuildEntryGuidps()"))
        self.assertIn("sLog.outError(", data)
        self.assertIn("TravelEntryGuidpsReleased() = true;", func(COMPAT_F_CPP, "void TravelReleaseEntryGuidps()"))

    def test_the_boot_check_refuses_a_database_that_is_not_scratch(self):
        call = BOOT_CHECK.index("\nrefuse_unless_scratch\n")
        self.assertLess(call, BOOT_CHECK.index("trap cleanup EXIT"))
        self.assertLess(call, BOOT_CHECK.index("for s in $WANT"))
        self.assertNotIn("DB=${FOREVER_WORLD_DB:-world}", BOOT_CHECK)


if __name__ == "__main__":
    unittest.main()
