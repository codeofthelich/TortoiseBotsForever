// Quest operations the bot brain needs of ForeverCore, kept here because the core's quest model differs from the 1.12 one
// the brain was written against: objectives are data rows (QUEST_OBJECTIVE_*) instead of four ReqItem/ReqCreature slots, the
// rewarded state lives in the rewarded list instead of the log row, and taking/paying a quest is the core's own handler call.
// The eligibility sets back "is this quest playable on a classic server" (a giver and an ender are spawned here).
//
// Threading: world thread only. The eligibility sets are built in one pass at world load (or on the first question after a
// clear) and then only read.
#pragma once

#include "ObjectMgr.h"
#include "QuestDef.h"
#include "QuestPackets.h"
#include "Player.h"
#include "World.h"
#include "ai/playerbot/policy/quest/QuestFilterPolicy.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace tbhost
{
namespace quest
{

// ---- objective facts -------------------------------------------------------------------------------------------------

// Objectives of type item: the items the quest's own objectives ask for, in objective order.
inline std::vector<std::pair<uint32, uint32>> RequiredItems(Quest const* quest)
{
    std::vector<std::pair<uint32, uint32>> items;
    if (!quest)
        return items;
    for (QuestObjective const& obj : quest->GetObjectives())
        if (obj.Type == QUEST_OBJECTIVE_ITEM && obj.ObjectID > 0 && obj.Amount > 0)
            items.emplace_back(uint32(obj.ObjectID), uint32(obj.Amount));
    return items;
}

// The source item a quest hands out is an item objective of its own.
inline bool HasItemObjective(Quest const* quest)
{
    if (!quest)
        return false;
    if (quest->GetSrcItemId() && quest->GetSrcItemCount())
        return true;
    for (QuestObjective const& obj : quest->GetObjectives())
        if (obj.Type == QUEST_OBJECTIVE_ITEM && obj.ObjectID > 0 && obj.Amount > 0)
            return true;
    return false;
}

// A deliver quest turns items in at the ender (the item objectives again).
inline bool HasDeliverObjective(Quest const* quest)
{
    if (!quest)
        return false;
    for (QuestObjective const& obj : quest->GetObjectives())
        if (obj.Type == QUEST_OBJECTIVE_ITEM && obj.ObjectID > 0 && obj.Amount > 0)
            return true;
    return false;
}

inline bool HasRequiredDeliverItems(Player* bot, Quest const* quest)
{
    if (!bot || !quest)
        return true;
    for (QuestObjective const& obj : quest->GetObjectives())
        if (obj.Type == QUEST_OBJECTIVE_ITEM && obj.ObjectID > 0 && obj.Amount > 0)
            if (bot->GetItemCount(uint32(obj.ObjectID)) < uint32(obj.Amount))
                return false;
    return true;
}

inline bool HasObjectiveProgress(Player* bot, Quest const* quest)
{
    if (!bot || !quest)
        return false;
    for (QuestObjective const& obj : quest->GetObjectives())
        if (bot->GetQuestObjectiveData(obj) > 0)
            return true;
    return false;
}

// The item objective at `index` among the quest's item objectives (in objective order).
inline bool RequiredItem(Quest const* quest, int index, uint32& itemId, uint32& count)
{
    int seen = 0;
    if (!quest)
        return false;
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

// ---- objective slots (the four the bot's travel code tracks) -----------------------------------------------------

inline uint32 ObjectiveSlotCount(Quest const* quest)
{
    return quest ? std::min<uint32>(4, uint32(quest->GetObjectives().size())) : 0;
}

inline int32 CreatureOrGoId(Quest const* quest, uint32 index)
{
    if (!quest || index >= quest->GetObjectives().size())
        return 0;
    QuestObjective const& objective = quest->GetObjectives()[index];
    return objective.Type == QUEST_OBJECTIVE_MONSTER || objective.Type == QUEST_OBJECTIVE_GAMEOBJECT ? objective.ObjectID : 0;
}

inline uint32 CreatureOrGoCount(Quest const* quest, uint32 index)
{
    if (!quest || index >= quest->GetObjectives().size())
        return 0;
    QuestObjective const& objective = quest->GetObjectives()[index];
    return objective.Type == QUEST_OBJECTIVE_MONSTER || objective.Type == QUEST_OBJECTIVE_GAMEOBJECT ? uint32(std::max(0, objective.Amount)) : 0;
}

inline uint32 ItemIdAt(Quest const* quest, uint32 index)
{
    if (!quest || index >= quest->GetObjectives().size())
        return 0;
    QuestObjective const& objective = quest->GetObjectives()[index];
    return objective.Type == QUEST_OBJECTIVE_ITEM ? uint32(std::max(0, objective.ObjectID)) : 0;
}

inline uint32 ItemCountAt(Quest const* quest, uint32 index)
{
    if (!quest || index >= quest->GetObjectives().size())
        return 0;
    QuestObjective const& objective = quest->GetObjectives()[index];
    return objective.Type == QUEST_OBJECTIVE_ITEM ? uint32(std::max(0, objective.Amount)) : 0;
}

// The live counters of one objective slot: kill/use (monster, game object) and item counts.
inline void ObjectiveCounters(Player* bot, uint32 questId, Quest const* quest, uint32 index, uint32& kill, uint32& item)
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

inline uint32 LevelForPlayer(Player const* bot, Quest const* quest)
{
    int32 const ql = bot && quest ? bot->GetQuestLevel(quest) : 0;
    return ql > 0 ? uint32(ql) : 0u;
}

// The quest's money reward, or the money its objectives require (negative). Classic quests carry only the required sum.
inline int32 RewardOrRequiredMoney(Quest const* quest)
{
    if (!quest)
        return 0;
    uint32 const required = quest->GetClassicRequiredMoney();
    return required > 0 ? -static_cast<int32>(required) : 0;
}

// How many quests the log holds: the core keeps 40 update slots but a player may only fill CONFIG_QUEST_LOG_SIZE of them
// (Player::SatisfyQuestLog), so the configured value is the capacity the bot can use.
inline uint8 LogCapacity()
{
    return uint8(std::min<uint32>(sWorld->getIntConfig(CONFIG_QUEST_LOG_SIZE), uint32(MAX_QUEST_LOG_SIZE)));
}

// ---- taking, paying and dropping a quest ----------------------------------------------------------------------------

// The core's own log-row removal (the handler a client's CMSG_QUEST_LOG_REMOVE_QUEST ends in); a sessionless bot removes
// the quest directly. Both paths, so the answer for a bot is the same as for a player.
inline void RemoveFromLog(Player* bot, uint32 questId)
{
    if (!bot || !questId)
        return;
    if (bot->GetSession())
    {
        for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
        {
            if (bot->GetQuestSlotQuestId(slot) == questId)
            {
                WorldPackets::Quest::QuestLogRemoveQuest packet{ WorldPacket(CMSG_QUEST_LOG_REMOVE_QUEST) };
                packet.Entry = static_cast<uint8>(slot);
                bot->GetSession()->HandleQuestLogRemoveQuest(packet);
                return;
            }
        }
    }
    bot->RemoveActiveQuest(questId);
    bot->AbandonQuest(questId);
}

inline bool AcceptDirect(Player* bot, Quest const* quest, WorldObject* giver)
{
    if (!bot || !quest || !giver)
        return false;
    if (!bot->CanTakeQuest(quest, false) || !bot->SatisfyQuestLog(false) || !bot->CanAddQuest(quest, false))
        return false;
    bot->AddQuestAndCheckCompletion(quest, giver);
    if (quest->GetSrcSpell() > 0)
        bot->CastSpell(bot, quest->GetSrcSpell(), true);
    return bot->GetQuestStatus(quest->GetQuestId()) != QUEST_STATUS_NONE;
}

inline bool AcceptByGiver(Player* bot, Quest const* quest, ObjectGuid giverGuid)
{
    return bot && AcceptDirect(bot, quest, ObjectAccessor::GetWorldObject(*bot, giverGuid));
}

inline bool CanReward(Player* bot, Quest const* quest, bool msg)
{
    return bot && quest && bot->CanRewardQuest(quest, msg);
}

inline bool CanRewardWithChoice(Player* bot, Quest const* quest, uint32 rewardIndex, bool msg)
{
    if (!bot || !quest)
        return false;
    if (quest->GetRewChoiceItemsCount() == 0)
        return bot->CanRewardQuest(quest, msg);
    if (rewardIndex >= quest->GetRewChoiceItemsCount())
        return false;
    if (quest->RewardChoiceItemType[rewardIndex] != LootItemType::Item)
        return false;
    return bot->CanRewardQuest(quest, LootItemType::Item, quest->RewardChoiceItemId[rewardIndex], msg);
}

// The bag room the hand-in's rewards need together (the core's own inventory check, one destination set across every
// reward, so two rewards cannot each fit the same last slot): every fixed reward, and the picked choice when the quest
// offers choices. RewardQuest skips a fixed item it cannot store, so this runs before the quest is completed, not after.
inline bool CanStoreReward(Player* bot, Quest const* quest, uint32 rewardIndex, bool msg)
{
    if (!bot || !quest)
        return false;
    uint32 rewardItemId = 0;
    if (quest->GetRewChoiceItemsCount() > 0)
    {
        if (rewardIndex >= quest->GetRewChoiceItemsCount())
            return false;
        if (quest->RewardChoiceItemType[rewardIndex] != LootItemType::Item)
            return false;
        rewardItemId = quest->RewardChoiceItemId[rewardIndex];
    }
    return bot->CanRewardQuest(quest, LootItemType::Item, rewardItemId, msg);
}

inline bool RewardDirect(Player* bot, Quest const* quest, uint32 rewardIndex, WorldObject* questGiver, bool announce)
{
    if (!bot || !quest)
        return false;
    uint32 rewardItemId = 0;
    if (quest->GetRewChoiceItemsCount() > 0)
    {
        if (rewardIndex >= quest->GetRewChoiceItemsCount())
            return false;
        if (quest->RewardChoiceItemType[rewardIndex] != LootItemType::Item)
            return false;
        rewardItemId = quest->RewardChoiceItemId[rewardIndex];
    }
    bot->RewardQuest(quest, LootItemType::Item, rewardItemId, questGiver, announce);
    return true;
}

inline void PushToParty(Player* bot, uint32 questId)
{
    if (!bot || !bot->GetSession())
        return;
    WorldPackets::Quest::PushQuestToParty packet{ WorldPacket(CMSG_PUSH_QUEST_TO_PARTY) };
    packet.QuestID = questId;
    bot->GetSession()->HandlePushQuestToParty(packet);
}

// What happened to a bot's pending quest share.
enum class ShareConfirm : uint8
{
    NotPending,    // the share is not for the quest this bot is deciding on; the pending share is left alone
    PolicyRefused, // the pending share matched and was cleared, but bot policy refused taking it
    Refused,       // the pending share matched and was cleared, but the quest could not be taken
    Taken
};

// Which of the core's two offers left the bot with a pending share. It writes the same pending record for both and a bot session
// drops both packets, so the offer kind is recorded when the packet arrives (BotSession::TakeQuestShareOffer, bound to the pending quest and sharer): a hand share keeps
// the sharing player as the quest's giver and answers him; the game's automatic party offer is taken with no giver, as the core's
// own confirm handler does. A quest being marked to push itself to the party on accept says nothing about how this share arrived.
enum class ShareOffer : uint8
{
    Manual,        // SMSG_QUEST_GIVER_QUEST_DETAILS for a player's share: the sharer stays the quest's source
    PartyConfirm   // SMSG_QUEST_CONFIRM_ACCEPT: the game's offer to the whole party, taken with no giver
};

// A bot answering the party-accept confirmation for a shared quest. The popup is matched to the pending share and that
// record is cleared before policy or eligibility checks, as the core's own confirm handler does, so a refused popup
// cannot leave the bot busy for the next share. The quest is then taken with no quest giver so its start script does not
// run a second time with the sharing player as its source; AddQuest applies the quest's source spell itself.
inline ShareConfirm ConfirmPartyAccept(Player* bot, uint32 questId, Quest const* quest, bool allowAccept = true)
{
    if (!bot || !questId)
        return ShareConfirm::NotPending;
    if (bot->GetPlayerSharingQuest().IsEmpty() || bot->GetSharedQuestID() != questId)
        return ShareConfirm::NotPending;
    ObjectGuid const sharerGuid = bot->GetPlayerSharingQuest();
    bot->ClearQuestSharingInfo();
    if (!allowAccept || !quest || quest->GetQuestId() != questId)
        return ShareConfirm::PolicyRefused;
    Player* sharer = ObjectAccessor::FindPlayer(sharerGuid);
    if (!sharer || !bot->IsInSameRaidWith(sharer) || !sharer->IsActiveQuest(questId))
        return ShareConfirm::Refused;
    if (!bot->CanTakeQuest(quest, false) || !bot->CanAddQuest(quest, false))
        return ShareConfirm::Refused;
    bot->AddQuestAndCheckCompletion(quest, nullptr);
    return bot->GetQuestStatus(questId) != QUEST_STATUS_NONE ? ShareConfirm::Taken : ShareConfirm::Refused;
}

// A shared quest: the sharer's push asks the bot, and the bot takes the quest from the core as a player's handler would.
// A party-accept offer is answered exactly as the core's confirm handler would: no quest giver and no second source-spell
// cast. A bot session drops that packet as well as the quest details packet, so the share poll answers both here, and
// `offer` says which one arrived (recorded by the session): a hand share takes the manual path below even when the quest
// is marked to push itself to the party on accept. A matching pending share is cleared before policy or eligibility
// checks, as the core does, so a refused share cannot leave the bot busy for the next one. AddQuest applies the quest's
// source spell itself.
inline ShareConfirm AcceptShareDirect(Player* bot, Player* requester, uint32 questId, Quest const* quest, bool allowAccept = true,
                                     ShareOffer offer = ShareOffer::Manual)
{
    if (!bot || !questId)
        return ShareConfirm::NotPending;
    if (bot->GetPlayerSharingQuest().IsEmpty() || bot->GetSharedQuestID() != questId)
        return ShareConfirm::NotPending;
    if (offer == ShareOffer::PartyConfirm)
        return ConfirmPartyAccept(bot, questId, quest, allowAccept);

    ObjectGuid const sharerGuid = bot->GetPlayerSharingQuest();
    bot->ClearQuestSharingInfo();
    if (!allowAccept || !quest)
        return ShareConfirm::PolicyRefused;
    // The core only allows a player quest object to be a share source while the
    // two players are still in the same raid (HandleQuestgiverAcceptQuestOpcode);
    // a pending share must not survive a leave, kick, disband or logout. Keep
    // the manual source only when that relation and the quest are still live.
    Player* sharer = ObjectAccessor::FindPlayer(sharerGuid);
    if (!sharer || !bot->IsInSameRaidWith(sharer) || !sharer->IsActiveQuest(questId))
        return ShareConfirm::Refused;
    if (!bot->CanTakeQuest(quest, false))
        return ShareConfirm::Refused;
    sharer->SendPushToPartyResponse(bot, QuestPushReason::Accepted, quest);
    if (!bot->CanAddQuest(quest, false))
        return ShareConfirm::Refused;
    bot->AddQuestAndCheckCompletion(quest, sharer ? static_cast<Object*>(sharer) : static_cast<Object*>(bot));
    return bot->GetQuestStatus(questId) != QUEST_STATUS_NONE ? ShareConfirm::Taken : ShareConfirm::Refused;
}

// ---- relations (who gives and who takes a quest) ---------------------------------------------------------------------

// Visits the quest ids a creature (positive entry) or a game object (negative entry) gives (starter) or takes (ender).
// ForeverCore keeps the rows in QuestRelations behind ObjectMgr::GetCreatureQuestRelations and friends; the results skip
// the quests the pool leaves out of rotation, which is the closest answer to the 1.12 Quest::IsActive here.
template <class Fn>
inline void ForEachRelation(int32 entry, bool starter, Fn const& fn)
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

// ---- is the quest playable on this server ---------------------------------------------------------------
// Spawned creature/GO entry sets (O(spawns) to build) so every filter check is O(1).
struct EligibilitySets
{
    std::unordered_set<uint32> spawnedCreatures;
    std::unordered_set<uint32> spawnedGOs;
    std::unordered_set<uint32> questsWithGiver;
    bool built = false;
};

inline EligibilitySets& Eligibility()
{
    static EligibilitySets sets;
    return sets;
}

// Called at world load and after quest reloads, so no bot tick pays for the build.
inline void RebuildEligibility()
{
    EligibilitySets& sets = Eligibility();
    sets = EligibilitySets();
    for (auto const& pair : ObjectMgr::instance()->GetAllCreatureData())
        sets.spawnedCreatures.insert(pair.second.id);
    for (auto const& pair : ObjectMgr::instance()->GetAllGameObjectData())
        sets.spawnedGOs.insert(pair.second.id);
    if (QuestRelations const* creatureRelations = ObjectMgr::instance()->GetCreatureQuestRelationMapHACK())
    {
        for (auto const& relation : *creatureRelations)
            if (sets.spawnedCreatures.count(relation.first))
                sets.questsWithGiver.insert(relation.second);
    }
    if (QuestRelations const* goRelations = ObjectMgr::instance()->GetGOQuestRelationMapHACK())
    {
        for (auto const& relation : *goRelations)
            if (sets.spawnedGOs.count(relation.first))
                sets.questsWithGiver.insert(relation.second);
    }
    sets.built = true;
}

// Drops the sets without rebuilding: the next eligibility check rebuilds them. A quest-table reload while the module is
// off takes this path, so a re-enable cannot read pre-reload rows.
inline void ClearEligibility()
{
    Eligibility() = EligibilitySets();
}

inline bool IsVanillaEligible(Quest const* quest)
{
    if (!quest)
        return false;
    uint32 const questId = quest->GetQuestId();

    EligibilitySets& sets = Eligibility();
    if (!sets.built)
        RebuildEligibility();

    bool const hasGiver = sets.questsWithGiver.count(questId) > 0;
    bool hasEnder = false;
    for (auto const& relation : ObjectMgr::instance()->GetCreatureQuestInvolvedRelationReverseBounds(questId))
    {
        if (sets.spawnedCreatures.count(relation.second))
        {
            hasEnder = true;
            break;
        }
    }
    if (!hasEnder)
    {
        for (auto const& relation : ObjectMgr::instance()->GetGOQuestInvolvedRelationReverseBounds(questId))
        {
            if (sets.spawnedGOs.count(relation.second))
            {
                hasEnder = true;
                break;
            }
        }
    }

    return ai::IsVanillaOrCustomQuest(questId, quest->GetExpansion(), hasGiver, hasEnder, quest->GetLogTitle());
}

}
}
