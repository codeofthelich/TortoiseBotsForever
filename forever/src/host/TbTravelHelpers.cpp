// Out-of-line parts of the W4-A2 compat pair (forever/src/compat/TbCompat_WL4.h): the three travel data sets ForeverCore
// builds for itself, the reduced value answers, and the registry check of the purpose gate. Compiled only with the slice
// (TORTOISEBOTS_SLICE1); it includes the bot brain, so the OFF build leaves it out (CMakeLists.txt filters it like
// TbCompat_C.cpp).

#include "host/TbCoreGlue.h"
#include "host/TbTravelHelpers.h"
#include "host/TbFishingStore.h"
#include "host/TbHostAuction.h"
#include "host/TbHostCapitalErrands.h"
#include "host/TbHostTown.h"
#include "host/travel/TbTravelCore.h"
#include "host/TbQuestHelpers.h"

#include "playerbot/TravelMgr.h"
#include "playerbot/TravelNode.h"
#include "playerbot/BotState.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/RandomBotFacade.h"
#include "playerbot/strategy/values/TravelValues.h"
#include "playerbot/strategy/values/QuestValues.h"
#include "playerbot/strategy/values/SharedValueContext.h"
#include "playerbot/strategy/values/MaintenanceValues.h"
#include "playerbot/policy/rpg/ZoneMigratePolicy.h"
#include "playerbot/policy/travel/TravelPurposeGatePolicy.h"
#include "playerbot/policy/travel/TravelErrandPolicy.h"
#include "playerbot/policy/quest/QuestFilterPolicy.h"
#include "runtime/policy/ah/AhBuyerPolicy.h"
#include "host/TbHostGuildOrders.h"

#include "Maps/TerrainMgr.h"

#include <ctime>
#include <mutex>
#include <set>
#include <typeinfo>


using namespace ai;

namespace
{
    // ===============================================================================================================
    // The quest relation map: who starts and who ends a classic quest, plus the creature/game-object objectives.
    // ===============================================================================================================

    void TravelAddQuestRelationRows(EntryQuestRelationMap& out, char const* sql, int32 sign, bool giver)
    {
        QueryResult result = WorldQueryCompat(sql);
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

    // One index at boot, held only while the destinations are built: the loader copies the points it keeps into
    // TravelMgr::pointsMap, so the boot copy is dropped afterwards (TravelEntryGuidpsReleaseCompat) instead of staying
    // resident beside them.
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

            // The spawn's guid here is the entry + the spawn id (the shim's pair constructor has no ForeverCore form).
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

    // Set once the loader dropped the boot index. After that the index is NOT rebuilt: a later reader (W2's MaintenanceValues
    // reads `entry guidps` once) would silently pay a 2 s world-thread rebuild with the terrain held again and keep a second copy
    // of 123k points resident. It gets an empty index and one log line naming the caller's miss instead.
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

    // The loader's points are copies in TravelMgr::pointsMap; on this core the boot index has no other reader, so it is
    // dropped after the destination build and a later ask answers empty (TravelEntryGuidpsData above), never a rebuild.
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
    // The purpose map: the one the world data builds (host/travel/TbTravelCore.cpp). The compat value forwards to it so
    // the two can never disagree on what a template is visited for.
    // ===============================================================================================================

    EntryTravelPurposeMap const& TravelEntryPurposeMapData()
    {
        return tbhost::travel::PurposeMap();
    }

    // ===============================================================================================================
    // The purpose gate's facts: does the bot's own registry hold the keys of the slice that serves a purpose?
    // ===============================================================================================================

    struct TravelRegisteredKeys
    {
        bool vendor = false;
        bool quest = false;
        bool checked = false;
    };

    TravelRegisteredKeys const& TravelRegistryFacts(PlayerbotAI* ai)
    {
        static std::mutex mutex;
        static TravelRegisteredKeys facts;

        std::lock_guard<std::mutex> guard(mutex);
        if (!facts.checked && ai && ai->GetAiObjectContext())
        {
            std::set<std::string> actions, strategies, values;
            ai->GetAiObjectContext()->GetSupportedActions(actions);
            ai->GetAiObjectContext()->GetSupportedStrategies(strategies);
            ai->GetAiObjectContext()->GetSupportedValues(values);

            // W2's vendor keys: the two actions, the strategy, and the `vendor trip needed` value the need below reads.
            facts.vendor = actions.count("sell") && actions.count("repair") && strategies.count("maintenance") &&
                values.count("vendor trip needed");
            facts.quest = strategies.count("rpg quest") > 0;
            facts.checked = true;
        }

        return facts;
    }

    travel_purpose::Group GroupOf(TravelDestinationPurpose purpose)
    {
        switch (purpose)
        {
        case TravelDestinationPurpose::Vendor:
            return travel_purpose::Group::Vendor;
        case TravelDestinationPurpose::Repair:
            return travel_purpose::Group::Repair;
        case TravelDestinationPurpose::GenericRpg:
            return travel_purpose::Group::Town;
        case TravelDestinationPurpose::Explore:
            // A zone walk with no service key behind it, like the town visit: keep it out of the quest-key gate so a bot
            // with questing off can still wander.
            return travel_purpose::Group::Town;
        case TravelDestinationPurpose::Grind:
            return travel_purpose::Group::Grind;
        case TravelDestinationPurpose::AH:
            return travel_purpose::Group::Auction;
        case TravelDestinationPurpose::Mail:
            return travel_purpose::Group::Mail;
        case TravelDestinationPurpose::GuildVault:
            // A guild bank vault is a town service the order leg requests.
            return travel_purpose::Group::Town;
        case TravelDestinationPurpose::Boss:
            return travel_purpose::Group::Boss;
        default:
            return travel_purpose::Group::Quest;
        }
    }

    bool IsQuestPurpose(TravelDestinationPurpose purpose)
    {
        uint32 const flag = uint32(purpose);
        return (flag & uint32(TravelDestinationPurpose::QuestGiver)) ||
            (flag & uint32(TravelDestinationPurpose::QuestTaker)) ||
            (flag & uint32(TravelDestinationPurpose::QuestAllObjective));
    }
}

namespace ai
{
    EntryQuestRelationMap const& TravelQuestRelationMapCompat()
    {
        return TravelQuestRelationMapData();
    }

    EntryGuidps const& TravelEntryGuidpsCompat()
    {
        return TravelEntryGuidpsData();
    }

    void TravelEntryGuidpsReleaseCompat()
    {
        TravelReleaseEntryGuidps();
    }

    EntryTravelPurposeMap const& TravelEntryPurposeMapCompat()
    {
        return TravelEntryPurposeMapData();
    }

    EntryGuidps TravelEntryGuidpsLegacyCompat()
    {
        return TravelEntryGuidpsData();
    }

    EntryTravelPurposeMap TravelEntryPurposeMapLegacyCompat()
    {
        return TravelEntryPurposeMapData();
    }

    bool TravelPurposeRegisteredCompat(PlayerbotAI* ai, TravelDestinationPurpose purpose)
    {
        TravelRegisteredKeys const& keys = TravelRegistryFacts(ai);
        travel_purpose::Registered const registered{ keys.vendor, keys.quest };

        if (IsQuestPurpose(purpose))
            return travel_purpose::Allows(travel_purpose::Group::Quest, registered);

        return travel_purpose::Allows(GroupOf(purpose), registered);
    }

    // The named purposes this core serves (city, guild meeting, mount, trainer class/mount/trade/pet) are answered by
    // the native host (tbhost::travel::NamedPurposeNeeded); this compat body keeps the purposes the module does not
    // serve (pvp, guild order, petition, order focus/vendor) answering false.
    bool TravelNamedPurposeCompat(PlayerbotAI* /*ai*/, Player* /*bot*/, ChatHelper* /*chat*/, std::string const& /*qualifier*/,
        TravelProbeCache& /*activeTrainerProbe*/)
    {
        return false;
    }

    // The numeric purposes travel actually asks on this core. Quest purposes are not asked by name (the legacy switch never
    // had them either): their destinations are gated where they are built and picked.
    bool TravelPurposeNeedCompat(PlayerbotAI* ai, std::string const& qualifier, TravelProbeCache& activeNodeProbe)
    {
        (void)activeNodeProbe;
        Player* bot = ai ? ai->GetBot() : nullptr;
        AiObjectContext* context = ai ? ai->GetAiObjectContext() : nullptr;
        if (!bot || !context)
            return false;

        TravelDestinationPurpose purpose;
        try
        {
            purpose = TravelDestinationPurpose(std::stoi(qualifier));
        }
        catch (...)
        {
            return false;
        }

        if (!TravelPurposeRegisteredCompat(ai, purpose))
            return false;

        switch (purpose)
        {
        case TravelDestinationPurpose::Grind:
        {
            if (AI_VALUE2(bool, "manual bool", "is travel refresh"))
                return false;

            // The first 45 minutes of the hour allow a grind errand; a beginner (a free pool bot below level 5, no real master)
            // grinds all hour, as on Turtle (issue #393): the RPG walk of the last 15 minutes refuses it below level 5.
            return travel_purpose::GrindPhaseOpen(bot->GetLevel(), sRandomBotFacade.IsFreeBot(bot), ai->HasRealPlayerMaster(),
                ai->GetFixedBotNumber(BotTypeNumber::RPG_PHASE_NUMBER, 60, 1));
        }
        case TravelDestinationPurpose::GenericRpg:
        {
            uint32 const rpgPhase = ai->GetFixedBotNumber(BotTypeNumber::RPG_PHASE_NUMBER, 60, 1);
            if (rpgPhase < 15) // only the last 45 minutes of the hour allow generic rpg
                return false;

            return !AI_VALUE2(bool, "manual bool", "is travel refresh");
        }
        case TravelDestinationPurpose::Vendor:
            // The real need, not the retired `should sell && can sell` pair (issue #379: true for every pool bot holding food, 2,300
            // vendor errands in 65 minutes): W2's `vendor trip needed` value, the snapshot of the Turtle side's
            // `VendorTripNeeded`. The purpose is already refused above until W2's keys (that value among them) are registered, so
            // this line never asks a value the context does not have. The Turtle `BagPressureVendorTrip` valve is W2's request
            // path (ChooseTravelTargetAction), not a value, and comes with it.
            {
                TravelRegisteredKeys const& keys = TravelRegistryFacts(ai);
                travel_purpose::Registered const registered{ keys.vendor, keys.quest };
                bool const tripNeeded = registered.vendorKeys && AI_VALUE(bool, "vendor trip needed");
                return travel_purpose::VendorErrandNeeded(registered, tripNeeded);
            }
        case TravelDestinationPurpose::Explore:
            return ai->HasStrategy("explore", BotState::BOT_STATE_NON_COMBAT);
        case TravelDestinationPurpose::Repair:
            return AI_VALUE2(bool, "has strategy", "maintenance") && AI_VALUE(bool, "should repair") && AI_VALUE(bool, "can repair");
        case TravelDestinationPurpose::AH:
            // One need rule for both legs: a free pool bot with gear to sell (deposit covered) or empty/white slots and
            // spare gold walks to a faction auction house on its own continent. The request-side trip stamp rate-limits it.
            return tbhost::ah::IsWorldAuctionEnabled() && AhBuyerTripNeeded(ai);
        case TravelDestinationPurpose::Mail:
            // The arrival action collects only what it is allowed to take, and the inbox hibernation decides waiting
            // mail is worth the walk. An unread count alone walked bots to a mailbox to leave fresh mail sitting.
            return travel_errand::MailTripNeeded(AI_VALUE(bool, "can get mail"), AI_VALUE(bool, "should get mail"));
        case TravelDestinationPurpose::Boss:
            return AI_VALUE(bool, "can fight boss");
        default:
            return false;
        }
    }

    namespace
    {
        // A finished quest the bot can hand in now. Anything else would pin the leave rule in the zone forever: an
        // unrewardable quest, a dungeon quest without a group that fights bosses, or a bot without the quest strategy
        // (its quest travel never starts).
        bool HasHandInAbleQuest(PlayerbotAI* ai, Player* bot)
        {
            AiObjectContext* context = ai->GetAiObjectContext();
            if (!context || !ai->HasStrategy("rpg quest", BotState::BOT_STATE_NON_COMBAT))
                return false;

            bool const canFightBoss = AI_VALUE(bool, "can fight boss");
            for (auto& [questId, questStatus] : bot->getQuestStatusMap())
            {
                if (questStatus.Status != QUEST_STATUS_COMPLETE)
                    continue;

                Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
                if (!quest)
                    continue;
                if (quest->GetQuestTag() && *quest->GetQuestTag() == QuestTagType::Dungeon && !canFightBoss)
                    continue;
                if (!bot->CanRewardQuest(quest, false))
                    continue;
                return true;
            }
            return false;
        }

        // Does a service errand this core serves still stand in the capital? Trainer, auction, mail, vendor and
        // repair: each answers false while its value is not registered, so a capital with no real business for this
        // bot lets it go.
        bool CapitalErrand(PlayerbotAI* ai)
        {
            AiObjectContext* context = ai->GetAiObjectContext();
            if (!context)
                return false;

            if (AI_VALUE2(bool, "should travel named", "trainer class"))
                return true;
            if (AI_VALUE2(bool, "should travel named", "trainer mount"))
                return true;
            if (AI_VALUE2(bool, "should travel named", "trainer trade"))
                return true;
            if (AI_VALUE2(bool, "should travel named", "mount"))
                return true;
            if (AI_VALUE2(bool, "need travel purpose", std::to_string((uint32)TravelDestinationPurpose::AH)))
                return true;
            if (AI_VALUE2(bool, "need travel purpose", std::to_string((uint32)TravelDestinationPurpose::Mail)))
                return true;
            if (AI_VALUE2(bool, "need travel purpose", std::to_string((uint32)TravelDestinationPurpose::Vendor)))
                return true;
            if (AI_VALUE2(bool, "need travel purpose", std::to_string((uint32)TravelDestinationPurpose::Repair)))
                return true;
            return false;
        }
    }

    // Outgrown-zone leave for pool bots: the zone's level against the bot's own, plus the holds (guild order,
    // targetless latch, hand-in quest, capital service, grind dry streak). Every hold is bounded: a bot whose errand
    // never starts a trip still leaves, or the rule would wait forever.
    bool TravelLeaveOutgrownCompat(PlayerbotAI* ai)
    {
        Player* bot = ai ? ai->GetBot() : nullptr;
        if (!bot || !sPlayerbotAIConfig.leaveOutgrownZones)
            return false;

        if (!sRandomBotFacade.IsFreeBot(bot) || ai->HasRealPlayerMaster())
            return false;

        if (!bot->IsAlive() || bot->GetLevel() < 10)
            return false;

        AiObjectContext* context = ai->GetAiObjectContext();
        if (!context)
            return false;

        // A guild order owns the bot's travel: its legs pick their own zones.
        if (tbhost::guild_orders::HasOpenOrder(bot->GetGUID().GetCounter()))
            return false;

        time_t const now = time(0);

        // The targetless latch: two minutes of back-to-back target resets mean no errand below is going to start, so
        // the holds no longer keep the bot. A trip the leave rule itself started keeps the rule on for its whole walk.
        bool targetlessTrip = AI_VALUE2(bool, "manual bool", "targetless leave trip");
        if (targetlessTrip)
        {
            TravelTarget* const trip = AI_VALUE(TravelTarget*, "travel target");
            TravelDestination* const tripDest = trip ? trip->GetDestination() : nullptr;
            TravelStatus const tripStatus = trip ? trip->GetStatus() : TravelStatus::TRAVEL_STATUS_NONE;
            if (!tripDest || typeid(*tripDest) == typeid(NullTravelDestination) ||
                (tripStatus != TravelStatus::TRAVEL_STATUS_READY &&
                 tripStatus != TravelStatus::TRAVEL_STATUS_TRAVEL &&
                 tripStatus != TravelStatus::TRAVEL_STATUS_WORK))
            {
                SET_AI_VALUE2(bool, "manual bool", "targetless leave trip", false);
                targetlessTrip = false;
            }
        }

        time_t targetlessLatchUntil = AI_VALUE2(time_t, "manual time", "targetless leave until");
        if (!targetlessTrip && targetlessLatchUntil <= now)
        {
            time_t const targetlessSince = AI_VALUE2(time_t, "manual time", "targetless since");
            if (ai::TargetlessLeaveDue(targetlessSince, now))
            {
                targetlessLatchUntil = now + ai::TARGETLESS_LEAVE_LATCH_SECONDS;
                SET_AI_VALUE2(time_t, "manual time", "targetless leave until", targetlessLatchUntil);
                sPlayerbotAIConfig.logEvent(ai, "TargetlessLeave", WorldPosition(bot).GetAreaName(true, true),
                    std::to_string((long long)(now - targetlessSince)));
            }
        }

        // Zone level, not sub-area: sub-areas scatter around their zone, and the Grind floor below is a zone-level
        // test, so the trigger must be one too or the two disagree on what "outgrown" means.
        AreaTableEntry const* const botArea = WorldPosition(bot).GetArea();
        // A spot the area table does not cover has no zone level: nothing to leave.
        uint32 const zoneId = botArea ? AreaZoneIdOrSelfWL4(botArea) : 0;

        int32 zoneLevel = 0;
        bool const zoneKnown = zoneId && sTravelMgr.TryGetValidatedAreaLevel(zoneId, zoneLevel) && zoneLevel > 0;

        ai::OutgrownLeaveFacts facts;
        facts.outgrown = zoneKnown && zoneLevel + 5 < int32(bot->GetLevel());
        facts.now = now;
        facts.targetlessTrip = targetlessTrip;
        facts.targetlessLatchUntil = targetlessLatchUntil;

        facts.outgrownSince = AI_VALUE2(time_t, "manual time", "outgrown since");
        if (facts.outgrown)
        {
            if (!facts.outgrownSince)
            {
                facts.outgrownSince = now;
                SET_AI_VALUE2(time_t, "manual time", "outgrown since", facts.outgrownSince);
            }
        }
        else if (facts.outgrownSince)
            SET_AI_VALUE2(time_t, "manual time", "outgrown since", (time_t)0);

        facts.capital = WorldPosition(bot).HasAreaFlag(AreaFlags::LinkedChat);
        facts.handInAbleQuest = HasHandInAbleQuest(ai, bot);
        facts.capitalErrand = facts.capital && CapitalErrand(ai);
        facts.grindEmptyStreak = AI_VALUE2(int32, "manual int", "grind empty streak");
        facts.grindEmptyAt = AI_VALUE2(time_t, "manual time", "grind empty at");

        return ai::DecideOutgrownLeave(facts) != ai::OutgrownLeaveReason::Stay;
    }

    bool TravelQuestStageActiveCompat(Player* bot, std::string const& qualifier)
    {
        if (!bot)
            return false;

        uint32 const questId = Qualified::getMultiQualifierInt(qualifier, 0, ",");
        TravelDestinationPurpose const purpose = TravelDestinationPurpose(Qualified::getMultiQualifierInt(qualifier, 1, ","));

        uint32 objective = 0;
        switch (purpose)
        {
        case TravelDestinationPurpose::QuestGiver:
            if (PlayerHasQuestWL4(bot, questId))
                return false;
            break;
        case TravelDestinationPurpose::QuestTaker:
            if (bot->GetQuestRewardStatus(questId))
                return false;
            if (bot->GetQuestStatus(questId) != QUEST_STATUS_COMPLETE && !bot->CanCompleteQuest(questId))
                return false;
            break;
        case TravelDestinationPurpose::QuestObjective1: objective = 1; break;
        case TravelDestinationPurpose::QuestObjective2: objective = 2; break;
        case TravelDestinationPurpose::QuestObjective3: objective = 3; break;
        case TravelDestinationPurpose::QuestObjective4: objective = 4; break;
        default: break;
        }

        if (objective)
        {
            AiObjectContext* context = PlayerbotAIStorage::Instance().GetAI(bot)->GetAiObjectContext();
            if (!context->HasValue("need quest objective", "{" + std::to_string(questId) + "," + std::to_string(objective - 1) + "}"))
                return false;
            if (!context->GetValue<bool>("need quest objective", "{" + std::to_string(questId) + "," + std::to_string(objective - 1) + "}")->Get())
                return false;
        }

        return true;
    }

    // The travel graph: the shipped node store (W4-A1), read through the schema guard. The shipped graphs themselves are the
    // generation boot's output (round B); until it runs, the three tables are missing or empty, loadNodeStore says so once and
    // leaves an empty graph, generateAll returns on it, and travel picks no target - no error, no query on a missing table.
    void TravelGraphLoadCompat()
    {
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
}

namespace tbcompat
{
bool NearestFishingSpot(std::uint32_t mapId, float x, float y, float z, float maxDistanceYd,
    std::uint32_t maxZoneSkill, FishingSpot& out,
    std::function<bool(std::uint32_t)> const& zoneAllowed)
{
    WorldPosition const from(mapId, x, y, z);
    WorldPosition spot;
    uint32 zone = 0;
    int32 zoneSkill = 0;
    if (!sTravelMgr.NearestFishSpotOnMap(mapId, from, maxDistanceYd, maxZoneSkill, spot, zone, zoneSkill,
            zoneAllowed))
        return false;

    out.mapId = mapId;
    out.x = spot.getX();
    out.y = spot.getY();
    out.z = spot.getZ();
    out.zone = zone;
    out.zoneSkill = zoneSkill;
    return true;
}

bool FishingStoreLoaded()
{
    return sTravelMgr.HasFishSpots();
}

std::int32_t FishingBaseSkill(std::uint32_t areaId)
{
    return FishingBaseSkillQuietWL4(areaId);
}

bool SpotGuarded(std::uint32_t mapId, float x, float y, float z, float radiusYd,
    std::uint32_t botLevel, bool horde)
{
    // A hostile spawn whose level_max + 2 reaches the bot's level (anything
    // lower is grey). The point-danger index stores the static faction
    // reaction and the max level per spawn cell.
    WorldPosition const at(mapId, x, y, z);
    std::uint32_t const highest = at.getHighestHostileLevelNear(radiusYd, horde ? HORDE : ALLIANCE);
    return highest != 0 && highest + 2 >= botLevel;
}
} // namespace tbcompat
