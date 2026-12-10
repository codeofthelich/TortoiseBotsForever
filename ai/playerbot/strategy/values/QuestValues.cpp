
#include "playerbot/playerbot.h"
#include "host/TbItemTemplateHelpers.h"
#include "QuestValues.h"
#include "SharedValueContext.h"
#include "ItemUsageValue.h"
#include "MaintenanceValues.h"
#include "playerbot/GrindSpotPolicy.h"
#include "playerbot/TravelMgr.h"
#include <unordered_set>

using namespace ai;

namespace
{
	// The spawn entry of a creature spawn row.
	uint32 SpawnEntry(CreatureData const& data) { return data.id; }

	// The first objective slots a quest shows (the vanilla four-slot model).
	uint32 ObjectiveSlotCount(Quest const* quest)
	{
		return quest ? std::min<uint32>(4, uint32(quest->GetObjectives().size())) : 0;
	}

	uint32 ObjectiveItemId(Quest const* quest, uint32 index)
	{
		if (!quest)
			return 0;
		QuestObjectives const& objectives = quest->GetObjectives();
		if (index >= objectives.size())
			return 0;
		if (objectives[index].Type != QUEST_OBJECTIVE_ITEM)
			return 0;
		return uint32(std::max(0, objectives[index].ObjectID));
	}

	uint32 ObjectiveItemCount(Quest const* quest, uint32 index)
	{
		if (!quest)
			return 0;
		QuestObjectives const& objectives = quest->GetObjectives();
		if (index >= objectives.size())
			return 0;
		if (objectives[index].Type != QUEST_OBJECTIVE_ITEM)
			return 0;
		return uint32(std::max(0, objectives[index].Amount));
	}

	int32 ObjectiveCreatureOrGoId(Quest const* quest, uint32 index)
	{
		if (!quest || index >= quest->GetObjectives().size())
			return 0;
		QuestObjective const& objective = quest->GetObjectives()[index];
		return objective.Type == QUEST_OBJECTIVE_MONSTER || objective.Type == QUEST_OBJECTIVE_GAMEOBJECT ? objective.ObjectID : 0;
	}

	uint32 ObjectiveCreatureOrGoCount(Quest const* quest, uint32 index)
	{
		if (!quest || index >= quest->GetObjectives().size())
			return 0;
		QuestObjective const& objective = quest->GetObjectives()[index];
		return objective.Type == QUEST_OBJECTIVE_MONSTER || objective.Type == QUEST_OBJECTIVE_GAMEOBJECT ? uint32(std::max(0, objective.Amount)) : 0;
	}

	// The live counters of one objective slot.
	void ObjectiveProgress(Player* bot, uint32 questId, Quest const* quest, uint32 index, uint32& kill, uint32& item)
	{
		kill = 0;
		item = 0;
		if (!bot || !quest || index >= quest->GetObjectives().size())
			return;
		QuestObjective const& objective = quest->GetObjectives()[index];
		int32 const value = std::max(0, bot->GetQuestObjectiveData(questId, objective.ID));
		if (objective.Type == QUEST_OBJECTIVE_ITEM)
			item = uint32(value);
		else if (objective.Type == QUEST_OBJECTIVE_MONSTER || objective.Type == QUEST_OBJECTIVE_GAMEOBJECT)
			kill = uint32(value);
	}

	int32 QuestMinLevel(Quest const* quest) { return quest ? quest->GetClassicMinLevel() : 0; }

	bool QuestStatusIncomplete(QuestStatusData const& status) { return status.Status == QUEST_STATUS_INCOMPLETE; }
	bool QuestStatusComplete(QuestStatusData const& status) { return status.Status == QUEST_STATUS_COMPLETE; }

	bool QuestAutoComplete(Quest const* quest) { return quest && quest->IsTurnIn(); }

	bool QuestIncomplete(Player* player, Quest const* quest) { return player->GetQuestStatus(quest->GetQuestId()) == QUEST_STATUS_INCOMPLETE; }

	// How many quests the log holds: the core keeps MAX_QUEST_LOG_SIZE update slots but a player may only fill the configured
	// CONFIG_QUEST_LOG_SIZE of them.
	uint8 QuestLogCapacity()
	{
		return uint8(std::min<uint32>(sWorld->getIntConfig(CONFIG_QUEST_LOG_SIZE), uint32(MAX_QUEST_LOG_SIZE)));
	}

	// The item a quest hands out at its start (one, in the first slot).
	bool QuestSourceItem(Quest const* quest, int index, uint32& itemId, uint32& count)
	{
		if (index != 0 || !quest->GetSrcItemId())
			return false;
		itemId = quest->GetSrcItemId();
		count = quest->GetSrcItemCount();
		return true;
	}

	// The quest's required item i of the first four item objectives; a quest with fewer item objectives answers false for the rest.
	bool ObjectiveItem(Quest const* quest, int index, uint32& itemId, uint32& count)
	{
		int seen = 0;
		for (QuestObjective const& objective : quest->GetObjectives())
		{
			if (objective.Type != QUEST_OBJECTIVE_ITEM)
				continue;
			if (seen++ == index)
			{
				itemId = uint32(objective.ObjectID);
				count = uint32(std::max(0, objective.Amount));
				return true;
			}
		}
		return false;
	}

	uint32 QuestLevelForPlayer(Player const* bot, Quest const* quest)
	{
		int32 const ql = bot && quest ? bot->GetQuestLevel(quest) : 0;
		return ql > 0 ? uint32(ql) : 0u;
	}

	// Calls fn(questId) for every quest the entry starts (starter) or ends. The results skip the quests the pool leaves out of rotation.
	template <class Fn>
	void ForEachQuestRelation(int32 entry, bool starter, Fn const& fn)
	{
		if (!entry)
			return;

		if (entry > 0)
		{
			QuestRelationResult const relations = starter
				? sObjectMgr->GetCreatureQuestRelations(uint32(entry))
				: sObjectMgr->GetCreatureQuestInvolvedRelations(uint32(entry));
			for (QuestRelationResult::Iterator itr = relations.begin(); itr != relations.end(); ++itr)
				fn(*itr);
			return;
		}

		QuestRelationResult const relations = starter
			? sObjectMgr->GetGOQuestRelations(uint32(-entry))
			: sObjectMgr->GetGOQuestInvolvedRelations(uint32(-entry));
		for (QuestRelationResult::Iterator itr = relations.begin(); itr != relations.end(); ++itr)
			fn(*itr);
	}
}


//What kind of a relation does this entry have with this quest.
EntryQuestRelationMap EntryQuestRelationMapValue::Calculate()
{
	EntryQuestRelationMap rMap;

	auto addRelations = [&rMap](int32 entry)
	{
		// Filter out challenge NPCs like Mysterious Stranger (81030) and Echo (62609) and their quest.
		if (entry == 81030 || entry == 62609)
			return;

		for (bool giver : { true, false })
		{
			uint32 flag = uint32(giver ? TravelDestinationPurpose::QuestGiver : TravelDestinationPurpose::QuestTaker);

			ForEachQuestRelation(entry, giver, [&rMap, entry, flag](uint32 questId)
			{
				if (questId != 80388)
					rMap[entry][questId] |= flag;
			});
		}
	};

	// The keys come from the entries the world spawns, not from the relation tables: every reader asks this map by the
	// entry of a spawn point (TravelMgr's destination build, FindQuestObjectData), so an entry without a spawn can never
	// change an answer, and the cores expose the relation tables whole only per entry.
	std::unordered_set<uint32> creatureEntries;
	auto collectCreatureEntries = [&creatureEntries](std::pair<ObjectGuid::LowType const, CreatureData> const& dataPair)
	{
		creatureEntries.insert(SpawnEntry(dataPair.second));
		return false;
	};
	for (auto const& pair : sObjectMgr->GetAllCreatureData())
		collectCreatureEntries(pair);
	for (uint32 entry : creatureEntries)
		addRelations(int32(entry));

	std::unordered_set<uint32> gameObjectEntries;
	auto collectGameObjectEntries = [&gameObjectEntries](std::pair<ObjectGuid::LowType const, GameObjectData> const& dataPair)
	{
		gameObjectEntries.insert(dataPair.second.id);
		return false;
	};
	for (auto const& pair : sObjectMgr->GetAllGameObjectData())
		collectGameObjectEntries(pair);
	for (uint32 entry : gameObjectEntries)
		addRelations(-int32(entry));

	//Quest objectives
	auto const& questMap = sObjectMgr->GetQuestTemplates();

	for (auto& [questId, questPtr] : questMap)
	{
		Quest* quest = questPtr.get();

		for (uint32 objective = 0; objective < ObjectiveSlotCount(quest); objective++)
		{
			uint32 relationFlag = 1 << (objective+1);

			//Kill objective
			if (int32 objectiveEntry = ObjectiveCreatureOrGoId(quest, objective))
				rMap[objectiveEntry][questId] |= relationFlag;

			// Loot and vendor objectives need the shared item drop and vendor lists, which are not built here.
		}
	}

	//Hard coded:
	return rMap;
}


//Get all the objective entries for a specific quest.
void FindQuestObjectData::GetObjectiveEntries()
{
	// The shared "entry quest relation" context is not read here: no quest destination is known.
}

//Data worker. Checks for a specific creature what quest they are needed for and puts them in the proper place in the quest map.
bool FindQuestObjectData::operator()(std::pair<ObjectGuid::LowType const, CreatureData> const& dataPair)
{
	uint32 entry = SpawnEntry(dataPair.second);

	for (auto& [questId, flag] : relationMap[entry])
	{
		data[questId][flag][entry].push_back(GuidPosition(&dataPair));
	}

	return false;
}

//GameObject data worker. Checks for a specific gameObject what quest they are needed for and puts them in the proper place in the quest map.
bool FindQuestObjectData::operator()(std::pair<ObjectGuid::LowType const, GameObjectData> const& dataPair)
{
	int32 entry = dataPair.second.id * -1;

	for (auto& [questId,flag] : relationMap[entry])
	{
		data[questId][flag][entry].push_back(GuidPosition(&dataPair));
	}

	return false;
}

//Goes past all creatures and gameobjects and creatures the full quest guid map.
questGuidpMap QuestGuidpMapValue::Calculate()
{
	FindQuestObjectData worker;
	for (auto const& pair : sObjectMgr->GetAllCreatureData())
		worker(pair);
	for (auto const& pair : sObjectMgr->GetAllGameObjectData())
		worker(pair);
	return worker.GetResult();
}

//Selects all questgivers for a specific level (range).
questGiverMap QuestGiversValue::Calculate()
{
	uint32 level = 0;
	std::string q = getQualifier();
	bool hasQualifier = !q.empty();

	if (hasQualifier)
		level = stoi(q);

	questGuidpMap const questMap;

	questGiverMap guidps;

	for (auto const& [questId, questRelationGuidps]: questMap)
	{
		auto it = questRelationGuidps.find((uint8)TravelDestinationPurpose::QuestGiver);
		if (it == questRelationGuidps.end())
			continue;

		for (auto const& entry : it->second)
		{
			for (auto const& guidp : entry.second)
			{
				if (hasQualifier)
				{
					Quest const* quest = sObjectMgr->GetQuestTemplate(questId);

					if (quest && ((int32)level < QuestMinLevel(quest) || (int32)level > quest->GetClassicQuestLevel() + 10))
						continue;
				}

				guidps[questId].push_back(guidp);
			}
		}
	}

	return guidps;
}

std::list<GuidPosition> ActiveQuestGiversValue::Calculate()
{
	questGiverMap const qGivers;

	std::list<GuidPosition> retQuestGivers;

	for (auto const& [questId, guidPs] : qGivers)
	{
		Quest const* quest = sObjectMgr->GetQuestTemplate(questId);

		if (!quest)
		{
			continue;
		}

		if (!bot->CanTakeQuest(quest, false))
			continue;

		QuestStatus status = bot->GetQuestStatus(questId);

		if (status != QUEST_STATUS_NONE)
			continue;

		for (auto& guidp : guidPs)
		{
			CreatureTemplate const* creatureInfo = guidp.GetCreatureTemplate();

			if (creatureInfo)
			{
				if (!ai->IsFriendlyTo(creatureInfo->faction))
					continue;
			}

			if (guidp.isDead(bot->GetInstanceId()))
				continue;

			retQuestGivers.push_back(guidp);
		}
	}

	return retQuestGivers;
}

std::list<GuidPosition> ActiveQuestTakersValue::Calculate()
{
	questGuidpMap const questMap;

	std::list<GuidPosition> retQuestTakers;

		QuestStatusMap& questStatusMap = bot->getQuestStatusMap();

	for (auto& [questId, questStatusData]: questStatusMap)
	{
		Quest const* quest = sObjectMgr->GetQuestTemplate(questId);

		if (!quest)
		{
			continue;
		}

		if ((!QuestStatusComplete(questStatusData) || bot->GetQuestRewardStatus(questId)) && (!QuestAutoComplete(quest) || !bot->CanTakeQuest(quest, false)))
			continue;

		auto q = questMap.find(questId);

		if (q == questMap.end())
			continue;

		auto qt = q->second.find((uint8)TravelDestinationPurpose::QuestTaker);

		if (qt == q->second.end())
			continue;

		for (auto& [entry, guidps] : qt->second)
		{
			if (entry > 0)
			{
				CreatureTemplate const* info = sObjectMgr->GetCreatureTemplate(entry);

				if (info)
				{
					if (!ai->IsFriendlyTo(info->faction))
						continue;
				}
			}

			for (auto& guidp : guidps)
			{
				if (guidp.isDead(bot->GetInstanceId()))
					continue;

				retQuestTakers.push_back(guidp);
			}
		}
	}

	return retQuestTakers;
}

std::list<GuidPosition> ActiveQuestObjectivesValue::Calculate()
{
	questGuidpMap const questMap;

	std::list<GuidPosition> retQuestObjectives;

		QuestStatusMap& questStatusMap = bot->getQuestStatusMap();

	for (auto& [questId, questStatusData] : questStatusMap)
	{
		Quest const* quest = sObjectMgr->GetQuestTemplate(questId);

		if (!quest)
		{
			continue;
		}

		if (!QuestStatusIncomplete(questStatusData))
			continue;

		for (uint32 objective = 0; objective < ObjectiveSlotCount(quest); objective++)
		{
			uint32 hasKill = 0;
			uint32 hasItem = 0;
			ObjectiveProgress(bot, questId, quest, objective, hasKill, hasItem);

			if (uint32 reqCount = ObjectiveItemCount(quest, objective))
			{
				if (hasItem >= reqCount)
					continue;
			}

			if (uint32 reqCount = ObjectiveCreatureOrGoCount(quest, objective))
			{
				if (hasKill >= reqCount)
					continue;
			}

			auto q = questMap.find(questId);

			if (q == questMap.end())
				continue;

			auto qt = q->second.find((uint8)TravelDestinationPurpose(1<<(objective+1)));

			if (qt == q->second.end())
				continue;

			for (auto& entry : qt->second)
			{
				for (auto& guidp : entry.second)
				{
					if (guidp.isDead(bot->GetInstanceId()))
						continue;

					retQuestObjectives.push_back(guidp);
				}
			}
		}
	}

	return retQuestObjectives;
}

bool NeedForQuestValue::Calculate()
{
	if (!Qualified::isValidNumberString(getQualifier()))
		return false;

	int32 entry = stoi(getQualifier());

	const PlayerTravelInfo& info(bot);

	std::list<GuidPosition> retQuestObjectives;

		QuestStatusMap& questStatusMap = bot->getQuestStatusMap();

	for (auto& questStatus : questStatusMap)
	{
		uint32 questId = questStatus.first;

		Quest const* quest = sObjectMgr->GetQuestTemplate(questId);

		if (!quest)
		{
			continue;
		}

		QuestStatusData statusData = questStatus.second;

		if (!QuestStatusIncomplete(statusData))
			continue;

		for (uint32 objective = 0; objective < ObjectiveSlotCount(quest); objective++)
		{
			std::vector<std::string> qualifier = { std::to_string(questId), std::to_string(objective) };

			if (!AI_VALUE2(bool, "need quest objective", Qualified::MultiQualify(qualifier, ",")))
				continue;

			// The creature's own objective only: QuestAllObjective would count a finished objective's creature as fair
			// prey while any other objective of the quest is open (#1074 follow-up).
			uint32 const purpose = ai::QuestObjectivePurposeBit(objective);
			if (!purpose)
				continue;

			DestinationList destinations = sTravelMgr.GetDestinations(info, purpose, {int32(questId)}, false, 0);

			for (auto destination : destinations)
			{
                if (entry == destination->GetEntry())
					return true;

			}
		}
	}

	return false;
}

uint8 FreeQuestLogSlotValue::Calculate()
{
	uint8 capacity = QuestLogCapacity();

	uint8 numQuest = 0;
	for (uint8 slot = 0; slot < capacity; ++slot)
	{
		uint32 questId = (bot && slot < MAX_QUEST_LOG_SIZE ? bot->GetQuestSlotQuestId(slot) : 0);

		if (!questId)
			continue;

		Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
		if (!quest)
			continue;

		numQuest++;
	}

	return capacity - numQuest;
}

bool HasFinishedQuestValue::Calculate()
{
	if (!HasRewardableFinishedQuest(ai))
		return false;

	// This value ranks the turn-in request above the grind errand (6.36 vs 6.35,
	// see TravelStrategy), so it must stand down while the quest purpose is
	// parked: a hand-in search that came back with no reachable taker would
	// otherwise re-fire as soon as ChooseTravelTargetAction's park expired, abort
	// the grind errand again, and repeat forever for a quest whose ender never
	// becomes walkable. The park's own bool cannot carry this - any successful
	// travel pick writes it back to false (setNewTarget clears the whole value
	// map) while the timestamp stands - so the timestamp decides here. The
	// nearby-service hand-in and the log-upkeep latch use the raw predicate
	// (HasRewardableFinishedQuest), so a bot standing next to its taker still
	// gets paid during the park.
	return AI_VALUE2(time_t, "manual time", "no travel purpose until::quest") <= time(0);
}

uint32 DialogStatusValue::getDialogStatus(Player* bot, int32 questgiver, uint32 questId)
{
	uint32 dialogStatus = DIALOG_STATUS_NONE;

	// Check markings for quest-finisher
	ForEachQuestRelation(questgiver, false, [&](uint32 relationQuestId)
	{
		if (questId && relationQuestId != questId)
			return;

		Quest const* pQuest = sObjectMgr->GetQuestTemplate(relationQuestId);

		uint32 dialogStatusNew = DIALOG_STATUS_NONE;

		if (!pQuest)
		{
			return;
		}

		QuestStatus status = bot->GetQuestStatus(relationQuestId);

		if ((status == QUEST_STATUS_COMPLETE && !bot->GetQuestRewardStatus(relationQuestId)) ||
			(QuestAutoComplete(pQuest) && bot->CanTakeQuest(pQuest, false)))
		{
			if (QuestAutoComplete(pQuest) && pQuest->IsRepeatable())
			{
				dialogStatusNew = DIALOG_STATUS_REWARD_REP;
			}
			else
			{
				dialogStatusNew = DIALOG_STATUS_REWARD2;
			}
		}
		else if (status == QUEST_STATUS_INCOMPLETE)
		{
			dialogStatusNew = DIALOG_STATUS_INCOMPLETE;
		}

		if (dialogStatusNew > dialogStatus)
		{
			dialogStatus = dialogStatusNew;
		}
	});

	// check markings for quest-giver
	ForEachQuestRelation(questgiver, true, [&](uint32 relationQuestId)
	{
		if (questId && relationQuestId != questId)
			return;

		Quest const* pQuest = sObjectMgr->GetQuestTemplate(relationQuestId);

		uint32 dialogStatusNew = DIALOG_STATUS_NONE;

		if (!pQuest)
		{
			return;
		}

		QuestStatus status = bot->GetQuestStatus(relationQuestId);

		if (status == QUEST_STATUS_NONE)                    // For all other cases the mark is handled either at some place else, or with involved-relations already
		{
			if (bot->CanSeeStartQuest(pQuest))
			{
				if (bot->SatisfyQuestLevel(pQuest, false))
				{
					int32 lowLevelDiff = sWorld->getIntConfig(CONFIG_QUEST_LOW_LEVEL_HIDE_DIFF);
					if (QuestAutoComplete(pQuest) || (pQuest->IsRepeatable() && bot->IsQuestRewarded(relationQuestId)))
					{
						dialogStatusNew = DIALOG_STATUS_REWARD_REP;
					}
                    else if (lowLevelDiff < 0 || bot->GetLevel() <= QuestLevelForPlayer(bot, pQuest) + uint32(lowLevelDiff) || pQuest->GetAllowableClasses())
					{
						dialogStatusNew = DIALOG_STATUS_AVAILABLE;
					}
					else
					{
						dialogStatusNew = DIALOG_STATUS_CHAT;
					}
				}
				else
				{
					dialogStatusNew = DIALOG_STATUS_UNAVAILABLE;
				}
			}
		}

		if (dialogStatusNew > dialogStatus)
		{
			dialogStatus = dialogStatusNew;
		}
	});

	return dialogStatus;
}

bool NeedQuestRewardValue::Calculate()
{
	uint32 questId = stoi(getQualifier());
	Quest const* pQuest = sObjectMgr->GetQuestTemplate(questId);

	if (pQuest->GetAllowableClasses()) //Always try to do class quests.
        return true;

	for (uint8 i = 0; i < pQuest->GetRewChoiceItemsCount(); ++i)
	{
		ItemUsage usage = AI_VALUE2_LAZY(ItemUsage, "item usage", pQuest->RewardChoiceItemId[i]);
		if (usage == ItemUsage::ITEM_USAGE_EQUIP || usage == ItemUsage::ITEM_USAGE_BAD_EQUIP)
			return true;
	}

	return false;
}

bool NeedQuestObjectiveValue::CanGetItemSomewhere(const uint32 /*itemId*/, const uint32 /*reqCount*/, Player* /*bot*/)
{
    // Known nowhere in particular: the shared drop and vendor lists are not built here.
    return true;
}

bool NeedQuestObjectiveValue::Calculate()
{
	uint32 questId = getMultiQualifierInt(getQualifier(),0,",");
	if (!bot->IsActiveQuest(questId))
		return false;

	QuestStatusData& questStatus = bot->getQuestStatusMap().at(questId);

	if (getQualifier().find("reward") != std::string::npos)
    {
        return bot->IsActiveQuest(questId); //Still need the reward
    }

	if (!QuestStatusIncomplete(questStatus))
		return false;

	if (getQualifier().find(",") == std::string::npos) //Status of entire quest.
		return true;


	Quest const* pQuest = sObjectMgr->GetQuestTemplate(questId);

	uint32 objective = getMultiQualifierInt(getQualifier(), 1, ",");

	uint32  reqCount = ObjectiveItemCount(pQuest, objective);
	uint32  hasCount = 0;
	uint32  hasKill = 0;
	ObjectiveProgress(bot, questId, pQuest, objective, hasKill, hasCount);

	bool needItems = false;
    bool needCreatures = false;

	if (reqCount && hasCount < reqCount)
	{
		uint32 itemId = ObjectiveItemId(pQuest, objective);

        if (CanGetItemSomewhere(itemId, reqCount, bot))
            needItems = true;
	}

	reqCount = ObjectiveCreatureOrGoCount(pQuest, objective);

	if (reqCount && hasKill < reqCount)
        needCreatures = true;

	return needItems || needCreatures;
}

bool CanUseItemOn::Calculate()
{
	uint32 itemId = getMultiQualifierInt(getQualifier(), 0, ",");
	std::string guidPString = getMultiQualifierStr(getQualifier(), 1, ",");
	GuidPosition guidP(guidPString);

	Unit* unit = nullptr;
	GameObject* gameObject = nullptr;

	if (!guidP)
		return false;

	switch (itemId)
    {
        case 17117:                                                                                                                 //Rat Catcher's Flute
            return guidP.IsCreature() && guidP.GetEntry() == 13016;                                                                 //Deeprun Rat
    }

	if (guidP.IsUnit())
		unit = guidP.GetUnit(bot->GetInstanceId());
	else if (guidP.IsGameObject())
		gameObject = guidP.GetGameObject(bot->GetInstanceId());

	ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);

	if (!proto)
		return false;

	bool tryRandomCast = !urand(0, 20);

	uint32 spellId = tbhost::GetItemEffectSpellId(tbhost::GetItemEffectBySlot(proto, 0));
	if (spellId)
	{
		SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);

		if (unit)
		{
			if (spellInfo && !spellInfo->GetEffects().empty() && spellInfo->GetEffects()[0].Effect == SPELL_EFFECT_DUMMY && spellInfo->Id == 19938)  // Awaken Lazy Peon (hardcoded in core!)
			{
				// 17743 = Lazy Peon Sleep | 10556 = Lazy Peon
				if (!unit->HasAura(17743) || unit->GetEntry() != 10556)
					return false;

				return true;
			}

			if (ai->CanCastSpell(spellId, unit, 0, false, nullptr, true))
				return tryRandomCast;
		}
		else if (gameObject)
		{
			if (ai->CanCastSpell(spellId, gameObject, 0, false, true))
				return tryRandomCast;
		}
	}

	return false;
};

bool HasNearbyQuestTakerValue::Calculate()
{
	std::list<ObjectGuid> possibleTargets = AI_VALUE(std::list<ObjectGuid>, "possible rpg targets");

	int32 travelEntry = AI_VALUE(TravelTarget*, "travel target")->GetEntry();

	for (auto& target : possibleTargets)
	{
		if (target.GetEntry() == travelEntry)
			continue;

		if(AI_VALUE2(bool, "can turn in quest npc", target.GetEntry()))
			return true;
	}

	std::list<ObjectGuid> possibleObjects = bot->GetMap()->IsDungeon() ? AI_VALUE(std::list<ObjectGuid>, "nearest game objects") : AI_VALUE(std::list<ObjectGuid>, "nearest game objects no los");

	for (auto& target : possibleObjects)
	{
		if (target.GetEntry() == (travelEntry * -1))
			continue;

		if (AI_VALUE2(bool, "can turn in quest npc", target.GetEntry()))
			return true;
	}

	return false;
};
