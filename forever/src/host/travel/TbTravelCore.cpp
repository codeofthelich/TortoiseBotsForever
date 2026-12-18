#include "host/TbCoreGlue.h"
#include "host/travel/TbTravelCore.h"
#include "host/TbHostTravelPurposes.h"

#include <algorithm>
#include <memory>
#include <mutex>
#include <set>

#include "host/TbWorldQueryHelpers.h"

#include "AuctionHouseMgr.h"
#include "DataStores/DB2Stores.h"
#include "Entities/Creature/CreatureData.h"
#include "Entities/Creature/GossipDef.h"
#include "Entities/GameObject/GameObjectData.h"
#include "Globals/ObjectMgr.h"
#include "Log.h"
#include "Map.h"
#include "Maps/TerrainMgr.h"
#include "Quests/QuestDef.h"
#include "Timer.h"

#include "playerbot/ChatHelper.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/RandomBotFacade.h"
#include "playerbot/TravelNode.h"
#include "host/travel/TbTravelNodeCore.h"
#include "host/TbQuestHelpers.h"
#include "playerbot/policy/travel/CreatureLevelPolicy.h"
#include "playerbot/policy/travel/TravelErrandPolicy.h"
#include "playerbot/policy/quest/QuestFilterPolicy.h"

using namespace ai;

namespace
{
    // ===============================================================================================================
    // The quest relation map: who starts and who ends a classic quest, plus the creature/game-object objectives.
    // ===============================================================================================================

    void TravelAddQuestRelationRows(EntryQuestRelationMap& out, char const* sql, int32 sign, bool giver)
    {
        QueryResult result = tbhost::travel::WorldQuery(sql);
        if (!result)
            return;

        uint32 const flag = uint32(giver ? TravelDestinationPurpose::QuestGiver : TravelDestinationPurpose::QuestTaker);
        do
        {
            Field* fields = result->Fetch();
            uint32 const entry = fields[0].GetUInt32();
            uint32 const questId = fields[1].GetUInt32();

            // The three retail leftovers on the classic quest table (challenge NPCs and their quest).
            if (entry == 81030 || entry == 62609 || questId == 80388)
                continue;

            Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
            if (!quest)
                continue;

            // A starter row needs the pickup's spawned giver+ender gate (cached sets, build-time only); a turn-in row
            // keeps the scope rule, so an item-started quest keeps its reward NPC.
            bool const inScope = ai::QuestInBotScope(questId, quest->GetExpansion(), quest->GetLogTitle());
            bool const pickupEligible = giver && tbhost::quest::IsVanillaEligible(quest);
            if (!ai::QuestRelationRowInTravelScope(giver, inScope, pickupEligible))
                continue;

            out[sign * int32(entry)][questId] |= flag;
        } while (result->NextRow());
    }

    EntryQuestRelationMap const& TravelQuestRelationMapData()
    {
        static EntryQuestRelationMap const map = []()
        {
            EntryQuestRelationMap out;

            TravelAddQuestRelationRows(out, "SELECT `id`, `quest` FROM `creature_queststarter`", 1, true);
            TravelAddQuestRelationRows(out, "SELECT `id`, `quest` FROM `creature_questender`", 1, false);
            TravelAddQuestRelationRows(out, "SELECT `id`, `quest` FROM `gameobject_queststarter`", -1, true);
            TravelAddQuestRelationRows(out, "SELECT `id`, `quest` FROM `gameobject_questender`", -1, false);

            // Creature and game-object objectives of classic quests, by objective slot (QuestObjective1..4).
            for (auto const& [questId, questPtr] : sObjectMgr->GetQuestTemplates())
            {
                Quest const* quest = questPtr.get();
                if (!quest || !ai::QuestInBotScope(questId, quest->GetExpansion(), quest->GetLogTitle()))
                    continue;

                QuestObjectives const& objectives = quest->GetObjectives();
                for (std::size_t slot = 0; slot < objectives.size() && slot < 4; ++slot)
                {
                    QuestObjective const& objective = objectives[slot];
                    int32 entry = 0;
                    if (objective.Type == QUEST_OBJECTIVE_MONSTER)
                        entry = objective.ObjectID;
                    else if (objective.Type == QUEST_OBJECTIVE_GAMEOBJECT)
                        entry = -objective.ObjectID;
                    else
                        continue;

                    if (entry && entry != -81030 && entry != -62609)
                        out[entry][questId] |= 1u << (slot + 1);
                }
            }

            return out;
        }();

        return map;
    }

    // ===============================================================================================================
    // The spawn index: every creature and game-object spawn point of a template, area resolved once.
    // ===============================================================================================================

    // Held only while the destinations are built: the loader copies the points it keeps into TravelMgr::pointsMap, so the
    // boot copy is dropped afterwards instead of staying resident beside them.
    std::shared_ptr<EntryGuidps const>& TravelEntryGuidpsCache()
    {
        static std::shared_ptr<EntryGuidps const> cache;
        return cache;
    }

    EntryGuidps TravelBuildEntryGuidps()
    {
        uint32 const started = getMSTime();
        EntryGuidps out;
        uint32 spawns = 0, skippedMaps = 0;

        // TerrainMgr keeps only a weak reference to a map's terrain: with no live map yet, every area lookup would
        // reload the continent's grid files. Holding the two continents' terrain for this pass makes each lookup a
        // grid read (the first one per grid loads it) and releases everything when the index is built.
        std::vector<std::shared_ptr<TerrainInfo>> terrain;
        for (uint32 mapId : { 0u, 1u })
            if (std::shared_ptr<TerrainInfo> continent = TerrainMgr::Instance().LoadTerrain(mapId))
                terrain.push_back(continent);

        // Travel covers the two continents; the instance and battleground spawns are no destination and no terrain
        // file of theirs is loaded for this.
        auto indexedMap = [](uint32 mapId) { return mapId <= 1; };

        for (auto const& spawn : sObjectMgr->GetAllCreatureData())
        {
            if (!indexedMap(spawn.second.mapId)) { ++skippedMaps; continue; }

            // The spawn's guid here is the entry + the spawn id.
            AsyncGuidPosition point(GuidPosition(ObjectGuid::Create<HighGuid::Creature>(spawn.second.mapId, spawn.second.id, spawn.first),
                WorldPosition(spawn.second.mapId, spawn.second.spawnPoint.GetPositionX(), spawn.second.spawnPoint.GetPositionY(),
                    spawn.second.spawnPoint.GetPositionZ(), spawn.second.spawnPoint.GetOrientation())));
            if (!point.isValid() || point.IsEventUnspawned())
                continue;

            point.FetchArea();   // boot only: the area flag is cached, no rule below loads terrain again
            out[point.GetEntry()].push_back(point);

            if ((++spawns % 20000) == 0)
                sLog.outString(">> travel destination index: %u spawns, %u ms", spawns, GetMSTimeDiffToNow(started));
        }

        for (auto const& spawn : sObjectMgr->GetAllGameObjectData())
        {
            if (!indexedMap(spawn.second.mapId)) { ++skippedMaps; continue; }

            AsyncGuidPosition point(GuidPosition(ObjectGuid::Create<HighGuid::GameObject>(spawn.second.mapId, spawn.second.id, spawn.first),
                WorldPosition(spawn.second.mapId, spawn.second.spawnPoint.GetPositionX(), spawn.second.spawnPoint.GetPositionY(),
                    spawn.second.spawnPoint.GetPositionZ(), spawn.second.spawnPoint.GetOrientation())));
            if (!point.isValid() || point.IsEventUnspawned())
                continue;

            point.FetchArea();
            out[-int32(point.GetEntry())].push_back(point);

            if ((++spawns % 20000) == 0)
                sLog.outString(">> travel destination index: %u spawns, %u ms", spawns, GetMSTimeDiffToNow(started));
        }

        sLog.outString(">> Loaded %u travel destination spawn entries (%u spawns on maps 0/1, %u skipped on other maps) in %u ms.",
            uint32(out.size()), spawns, skippedMaps, GetMSTimeDiffToNow(started));
        return out;
    }

    // Set once the loader dropped the boot index. After that the index is NOT rebuilt: a later reader would silently pay a
    // 2 s world-thread rebuild with the terrain held again and keep a second copy of 123k points resident. It gets an empty
    // index and one log line naming the caller's miss instead.
    bool& TravelEntryGuidpsReleased()
    {
        static bool released = false;
        return released;
    }

    EntryGuidps const& TravelEntryGuidpsData()
    {
        if (TravelEntryGuidpsReleased())
        {
            static EntryGuidps const empty;
            static std::once_flag logged;
            std::call_once(logged, []()
            {
                sLog.outError("TortoiseBots: the travel destination spawn index was asked for after the boot build released it; "
                    "answering empty (it is not rebuilt at runtime). A reader of `entry guidps` needs the index kept: change the release.");
            });
            return empty;
        }

        std::shared_ptr<EntryGuidps const>& cache = TravelEntryGuidpsCache();
        if (!cache)
            cache = std::make_shared<EntryGuidps const>(TravelBuildEntryGuidps());

        return *cache;
    }

    void TravelReleaseEntryGuidps()
    {
        std::shared_ptr<EntryGuidps const>& cache = TravelEntryGuidpsCache();
        if (!cache)
            return;

        size_t entries = 0, points = 0;
        for (auto const& entry : *cache)
        {
            ++entries;
            points += entry.second.size();
        }

        cache.reset();
        TravelEntryGuidpsReleased() = true;

        sLog.outString(">> travel destination index released: %u entries, %u spawn points", uint32(entries), uint32(points));
    }

    // ===============================================================================================================
    // The purpose map: what a template can be visited for. The reduced classic set (grind, town, vendor, repair); the
    // trainer, auction, mail, boss and gather purposes belong to slices this core does not build yet.
    // ===============================================================================================================

    uint32 CreatureNpcFlags(CreatureTemplate const& info)
    {
        return uint32(info.npcflag);
    }

    uint32 CreatureGoldMin(uint32 entry)
    {
        CreatureTemplate const* info = sObjectMgr->GetCreatureTemplate(entry);
        CreatureDifficulty const* difficulty = info ? info->GetDifficulty(DIFFICULTY_NONE) : nullptr;
        return difficulty ? difficulty->GoldMin : 0;
    }

    // The maps that hold an auctioneer spawn: filled with the purpose map, read by the AH buyer need (which must not
    // rebuild the spawn index after the boot build released it).
    std::set<uint32>& AuctionHouseMapData()
    {
        static std::set<uint32> maps;
        return maps;
    }

    // The auctioneer spawns themselves, with the house they sell in: the
    // guild order's auction leg sends a bot with no counter in reach to one.
    std::vector<TortoiseBots::GuildOrders::AuctioneerSpawn>& AuctionHouseSpawnData()
    {
        static std::vector<TortoiseBots::GuildOrders::AuctioneerSpawn> spawns;
        return spawns;
    }

    EntryTravelPurposeMap const& TravelEntryPurposeMapData()
    {
        static_assert(travel_errand::GenericRpg == uint32(TravelDestinationPurpose::GenericRpg), "purpose bit: GenericRpg");
        static_assert(travel_errand::Trainer == uint32(TravelDestinationPurpose::Trainer), "purpose bit: Trainer");
        static_assert(travel_errand::Repair == uint32(TravelDestinationPurpose::Repair), "purpose bit: Repair");
        static_assert(travel_errand::Vendor == uint32(TravelDestinationPurpose::Vendor), "purpose bit: Vendor");
        static_assert(travel_errand::AuctionHouse == uint32(TravelDestinationPurpose::AH), "purpose bit: AH");
        static_assert(travel_errand::Mail == uint32(TravelDestinationPurpose::Mail), "purpose bit: Mail");
        static_assert(travel_errand::Grind == uint32(TravelDestinationPurpose::Grind), "purpose bit: Grind");
        static_assert(travel_errand::Boss == uint32(TravelDestinationPurpose::Boss), "purpose bit: Boss");
        static_assert(travel_errand::GatherMining == uint32(TravelDestinationPurpose::GatherMining),
            "purpose bit: GatherMining");
        static_assert(travel_errand::GatherHerbalism == uint32(TravelDestinationPurpose::GatherHerbalism),
            "purpose bit: GatherHerbalism");
        static_assert(travel_errand::SpellFocus == uint32(TravelDestinationPurpose::SpellFocus),
            "purpose bit: SpellFocus");
        static_assert(travel_errand::GuildVault == uint32(TravelDestinationPurpose::GuildVault),
            "purpose bit: GuildVault");

        static EntryTravelPurposeMap const map = []()
        {
            uint32 const started = getMSTime();
            EntryQuestRelationMap const& relations = TravelQuestRelationMapData();
            // Only a template with a spawn point on maps 0/1 can become a destination: the loader drops the others, and
            // keeping them here (about 200k rows, most of them unused) costs memory for nothing.
            EntryGuidps const& spawns = TravelEntryGuidpsData();
            EntryTravelPurposeMap out;

            std::vector<uint32> const serviceFlags =
            {
                UNIT_NPC_FLAG_INNKEEPER, UNIT_NPC_FLAG_GOSSIP, UNIT_NPC_FLAG_BANKER, UNIT_NPC_FLAG_STABLEMASTER,
                UNIT_NPC_FLAG_PETITIONER, UNIT_NPC_FLAG_TABARDDESIGNER, UNIT_NPC_FLAG_AUCTIONEER, UNIT_NPC_FLAG_TRAINER
            };

            for (auto const& [entry, info] : sObjectMgr->GetCreatureTemplates())
            {
                // The legacy template filter: an invisible marker NPC is not a place to walk to.
                if (info.flags_extra & CREATURE_FLAG_EXTRA_TRIGGER)
                    continue;

                auto const spawnRow = spawns.find(int32(entry));
                if (spawnRow == spawns.end())
                    continue;

                uint32 questMask = 0;
                auto relation = relations.find(int32(entry));
                if (relation != relations.end())
                    for (auto const& [questId, flag] : relation->second)
                        questMask |= flag;

                uint32 const npcFlags = CreatureNpcFlags(info);
                bool const townService = std::any_of(serviceFlags.begin(), serviceFlags.end(),
                    [npcFlags](uint32 flag) { return (npcFlags & flag) != 0; });
                bool const boss = travel_errand::BossRankWorthTrip(
                    info.Classification == CreatureClassifications::Elite,
                    info.Classification == CreatureClassifications::RareElite,
                    info.Classification == CreatureClassifications::Rare, false,
                    uint32(spawnRow->second.size()));

                // A flagged-but-stockless NPC is not a vendor destination: the trip would sell nothing and each hello
                // prints a core "empty trading item list" error.
                bool const vendorStock = (npcFlags & UNIT_NPC_FLAG_VENDOR) && sObjectMgr->GetNpcVendorItemList(entry);

                // Coinless wildlife is a grind destination too (XP, grey loot, skins); critters pay nothing.
                bool const grind = CreatureGoldMin(entry) > 0 || info.type != CREATURE_TYPE_CRITTER;

                // A trainer with its own trainer data (#302): the destinations TravelMgr::LoadLocations builds from this map.
                DestinationPurose purpose = travel_errand::CreaturePurposeFlags(questMask, townService,
                    (npcFlags & UNIT_NPC_FLAG_TRAINER) != 0 && tbhost::travel::CreaturePurposes(info) != 0,
                    (npcFlags & UNIT_NPC_FLAG_REPAIR) != 0, vendorStock, boss, grind);
                if (npcFlags & UNIT_NPC_FLAG_AUCTIONEER)
                {
                    uint32 houseId = 0;
                    AuctionHouseEntry const* house = AuctionHouseMgr::GetAuctionHouseEntry(info.faction, &houseId);
                    FactionTemplateEntry const* faction = sFactionTemplateStore.LookupEntry(info.faction);
                    uint32_t const factionGroup = faction ? uint32_t(faction->FactionGroup) : 0;
                    // The neutral goblin house is not a faction capital; the bot market only uses faction houses.
                    if (house && houseId != 7)
                        purpose |= travel_errand::AuctionHouse;
                    for (auto const& spawn : spawnRow->second)
                    {
                        AuctionHouseMapData().insert(spawn.getMapId());
                        if (house)
                            AuctionHouseSpawnData().push_back({ spawn.getMapId(), houseId,
                                spawn.getX(), spawn.getY(), spawn.getZ(), spawn.getO(), factionGroup });
                    }
                }

                if (purpose > 0)
                    out[int32(entry)] = purpose;
            }

            for (auto const& [entry, info] : sObjectMgr->GetGameObjectTemplates())
            {
                if (spawns.find(-int32(entry)) == spawns.end())
                    continue;

                uint32 questMask = 0;
                auto relation = relations.find(-int32(entry));
                if (relation != relations.end())
                    for (auto const& [questId, flag] : relation->second)
                        questMask |= flag;

                // A herb or ore node (#302), only with TortoiseBots.World.Professions = 1 (the host gathers on arrival).
                uint32 const gather = tbhost::travel::GameObjectPurposes(info);
                DestinationPurose const purpose = travel_errand::GameObjectPurposeFlags(questMask,
                    info.type == GAMEOBJECT_TYPE_MAILBOX, info.type == GAMEOBJECT_TYPE_SPELL_FOCUS,
                    (gather & uint32(TravelDestinationPurpose::GatherMining)) != 0,
                    (gather & uint32(TravelDestinationPurpose::GatherHerbalism)) != 0,
                    info.type == GAMEOBJECT_TYPE_GUILD_BANK);

                if (purpose > 0)
                    out[-int32(entry)] = purpose;
            }

            sLog.outString(">> Loaded %u travel destination purpose entries in %u ms.", uint32(out.size()),
                GetMSTimeDiffToNow(started));
            return out;
        }();

        return map;
    }
}

namespace tbhost
{
namespace travel
{

EntryQuestRelationMap const& QuestRelations()
{
    return TravelQuestRelationMapData();
}

EntryGuidps const& SpawnIndex()
{
    return TravelEntryGuidpsData();
}

void ReleaseSpawnIndex()
{
    TravelReleaseEntryGuidps();
}

EntryTravelPurposeMap const& PurposeMap()
{
    return TravelEntryPurposeMapData();
}

std::set<uint32> const& AuctionHouseMaps()
{
    return AuctionHouseMapData();
}

std::vector<TortoiseBots::GuildOrders::AuctioneerSpawn> const& AuctionHouseSpawns()
{
    return AuctionHouseSpawnData();
}

int32 CreatureMaxLevel(uint32 entry)
{
    std::pair<uint8, uint8> const* classic = ObjectMgr::instance()->GetCreatureClassicLevel(entry);
    return ai::travel_level::FromClassicRow(classic != nullptr, classic ? uint32(classic->second) : 0u);
}

bool GuildBankerGossip(CreatureTemplate const* info)
{
    if (!info)
        return false;
    bool sawItems = false;
    for (uint32 menuId : info->GossipMenuIds)
    {
        auto bounds = sObjectMgr->GetGossipMenuItemsMapBounds(menuId);
        for (auto itr = bounds.begin(); itr != bounds.end(); ++itr)
        {
            sawItems = true;
            if (itr->second.OptionNpc == GossipOptionNpc::GuildBanker)
                return true;
        }
    }
    if (!sawItems)
    {
        auto bounds = sObjectMgr->GetGossipMenuItemsMapBounds(0);
        for (auto itr = bounds.begin(); itr != bounds.end(); ++itr)
            if (itr->second.OptionNpc == GossipOptionNpc::GuildBanker)
                return true;
    }
    return false;
}

void LoadGraph()
{
    // The trainer catalog and the mount-vendor index would otherwise be built on the first bot tick that asks for a
    // named trip; build them once here, on the world thread before any map or bot update.
    tbhost::travel::WarmTravelErrandData();

    // The first-boot build reads thousands of navmesh tiles and writes the whole graph in one transaction; the rest of the
    // box (ssh, the database, the map threads once the world is up) must not queue behind it. The tile scope keeps the
    // navmesh tiles the build loads in a bounded working set and drops what is left when the load returns; the priority
    // scope yields CPU and disk while it runs. Both are restored/released before the world starts ticking.
    GenBuildPriorityScope buildPriority;
    GenTileScope tileScope;

    sTravelNodeMap.loadNodeStore();
    sTravelNodeMap.generateAll();

    // A small graph (the boot check's) names what each node reaches over the links the A* may take, so the check can see that a
    // zeppelin or a skipped bad link is no route. A real graph has hundreds of nodes: no line.
    std::vector<TravelNode*> const nodes = sTravelNodeMap.GetNodes();
    if (!nodes.empty() && nodes.size() <= 16)
    {
        std::string reach;
        for (TravelNode* node : nodes)
            reach += (reach.empty() ? "" : " ") + node->GetName() + "=" + std::to_string(node->getRouteSize());
        sLog.outString(">> travel graph reach (usable links): %s", reach.c_str());
    }

    sTravelNodeMap.printMap();
    sTravelNodeMap.printNodeStore();
    if (sPlayerbotAIConfig.generateTravelNodes)
        sTravelNodeMap.saveNodeStore();
}

// The area's fishing requirement, read like ObjectMgr::GetFishingBaseSkillLevel (the row, then its parent areas) but without
// the core's "is not properly defined in skill_fishing_base_level" error line: a sub-area without its own row is the normal
// case here, and the loader asks for every fish spot.
int32 FishingBaseSkill(uint32 areaId)
{
    static std::unordered_map<uint32, int32> const base = []()
    {
        std::unordered_map<uint32, int32> out;
        if (QueryResult result = WorldQuery("SELECT `entry`, `skill` FROM `skill_fishing_base_level`"))
        {
            do
            {
                Field* fields = result->Fetch();
                out.emplace(fields[0].GetUInt32(), fields[1].GetInt32());
            } while (result->NextRow());
        }
        return out;
    }();

    uint32 id = areaId;
    for (uint32 depth = 0; id && depth < 8; ++depth)
    {
        auto const it = base.find(id);
        if (it != base.end())
            return it->second;
        AreaTableEntry const* area = sAreaTableStore.LookupEntry(id);
        if (!area)
            break;
        id = area->ParentAreaID;
    }
    return 0;
}

uint32 AreaIdOfStoredFishFlag(int16 flag, uint32 mapId)
{
    if (flag < 0)
        return 0;
    struct FlagIndex
    {
        std::unordered_map<uint32, uint32> byMapAndFlag;
        std::unordered_map<uint16, uint32> byFlag;
    };
    static FlagIndex const index = []()
    {
        FlagIndex out;
        for (AreaTableEntry const* area : sAreaTableStore)
        {
            if (!area || area->AreaBit < 0)
                continue;
            uint16 const bit = uint16(area->AreaBit);
            out.byMapAndFlag.emplace((uint32(area->ContinentID) << 16) | bit, area->ID);
            out.byFlag.emplace(bit, area->ID);
        }
        return out;
    }();
    auto const onMap = index.byMapAndFlag.find((mapId << 16) | uint16(flag));
    if (onMap != index.byMapAndFlag.end())
        return onMap->second;
    auto const anyMap = index.byFlag.find(uint16(flag));
    return anyMap == index.byFlag.end() ? 0u : anyMap->second;
}

int32 StoredFishAreaKey(int32 storedFlag, uint32 mapId)
{
    return int32(AreaIdOfStoredFishFlag(int16(storedFlag), mapId));
}

uint32 FishingZoneOf(AsyncGuidPosition const& pos)
{
    uint32 const areaId = pos.GetAreaFlag();
    AreaTableEntry const* area = areaId ? sAreaTableStore.LookupEntry(areaId) : nullptr;
    if (area && FishingBaseSkill(area->ID))
        return area->ID;

    uint32 const zoneId = area ? (area->ParentAreaID ? area->ParentAreaID : area->ID) : 0;
    AreaTableEntry const* zone = zoneId ? sAreaTableStore.LookupEntry(zoneId) : nullptr;
    if (zone && FishingBaseSkill(zone->ID))
        return zone->ID;

    return 0;
}

QueryResult WorldQuery(char const* sql, bool* schemaMissing)
{
    return WorldQueryCompat(sql, schemaMissing);
}

} // namespace travel
} // namespace tbhost
