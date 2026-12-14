// The abandoned-instance sweeps and the master's map change (host/TbHostAbandoned.h): every 15 seconds
// the world thread looks for pool and autonomous bots left in a dungeon or raid nobody real is in, and
// for bot-only parties whose real player never came back. A real player who leaves an instance lets the
// owned bots still inside follow through the ordinary catch-up.
//
// Rules: host/TbHostAbandonedPure.h. World thread only, no database, no per-bot tick work.
#include "host/TbCoreGlue.h"
#include "host/TbHostAbandoned.h"
#include "host/TbHostAbandonedPure.h"

#include "ai/playerbot/policy/group/ExplicitPartyPolicy.h"

#include "TbBotMgr.h"
#include "host/TbHostAltBots.h"
#include "host/TbHostBotLfg.h"
#include "host/TbPerfGuard.h"
#include "host/cmd/TbCmdBinding.h"
#include "runtime/BotActivityLease.h"
#include "runtime/CommandedGroupQuery.h"
#include "runtime/HireLifecycle.h"

#include "Group.h"
#include "Log.h"
#include "Map.h"
#include "MotionMaster.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "WorldSession.h"

#include "playerbot/PlayerbotAI.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/TravelMgr.h"
#include "PlayerbotAIStorage.h"

#include <cstdint>
#include <ctime>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace tbhost
{
namespace abandoned
{
namespace
{

constexpr std::uint32_t kSweepIntervalMs = 15 * 1000;

struct State
{
    std::uint32_t instanceMs = 0;
    std::unordered_map<ObjectGuid, std::time_t> instanceSince;
    std::uint32_t groupMs = 0;
    std::unordered_map<ObjectGuid, std::time_t> groupSince;
    std::unordered_set<ObjectGuid> explicitParties;
};

State& S()
{
    static State state;
    return state;
}

bool Headless(Player* player)
{
    return player && player->GetSession() && player->GetSession()->IsBot();
}

bool PoolOrAutonomous(ObjectGuid guid)
{
    return TortoiseBots::BotMgr::Instance().IsPoolBot(guid) || altbots::IsAutonomous(guid);
}

bool OnInstanceMap(Player* player)
{
    Map* const map = player->GetMap();
    return map && (map->IsDungeon() || map->IsRaid());
}

bool DungeonCrew(ObjectGuid guid)
{
    if (TortoiseBots::botlfg::IsCrewMember(guid))
        return true;
    return TortoiseBots::BotActivityLeaseManager::Instance().GetActivity(guid.GetCounter()) ==
        TortoiseBots::BotActivity::Dungeon;
}

bool MemberIsBot(ObjectGuid guid)
{
    if (TortoiseBots::BotMgr::Instance().IsBot(guid))
        return true;
    if (Player* const player = ObjectAccessor::FindPlayer(guid))
        return player->GetSession() && player->GetSession()->IsBot();
    return false;
}

bool GroupHasAnyRealPlayer(Group const* group)
{
    if (!group)
        return false;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        if (!MemberIsBot(slot.guid))
            return true;
    }
    return false;
}

// A live real player in the bot's party: a bot-only party is nobody's business.
bool GroupHasRealPlayer(Player* bot)
{
    Group* const group = bot->GetGroup();
    if (!group)
        return false;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        Player* const member = ObjectAccessor::FindPlayer(slot.guid);
        if (member && member != bot && member->IsInWorld() && member->GetSession() && !member->GetSession()->IsBot())
            return true;
    }
    return false;
}

bool MasterInSameInstance(Player* bot, Player* master)
{
    return master && master->IsInWorld() && master->GetSession() && !master->GetSession()->IsBot() &&
        master->GetMapId() == bot->GetMapId() && master->GetInstanceId() == bot->GetInstanceId();
}

void ExpireTravelTarget(Player* bot)
{
    PlayerbotAI* const ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!ai || !ai->GetAiObjectContext())
        return;
    ai::Value<ai::TravelTarget*>* const value = ai->GetAiObjectContext()->GetValue<ai::TravelTarget*>("travel target");
    if (!value)
        return;
    ai::TravelTarget* const target = value->Get();
    if (!target || !target->IsActive())
        return;
    sTravelMgr.SetNullTravelTarget(target);
    target->SetStatus(ai::TravelStatus::TRAVEL_STATUS_EXPIRED);
    target->SetExpireIn(1000);
}

void Evacuate(Player* bot, std::uint32_t fromMapId)
{
    if (bot->GetGroup())
        bot->RemoveFromGroup();
    if (!bot->IsAlive())
    {
        bot->ResurrectPlayer(0.5f, false);
        bot->SpawnCorpseBones();
    }
    bot->GetMotionMaster()->Clear();
    if (!bot->TeleportTo(bot->m_homebind))
    {
        TC_LOG_ERROR("tortoisebots", "abandoned-instance: the home bind teleport failed for bot {} on map {}",
            bot->GetName(), fromMapId);
        return;
    }
    bot->SaveToDB();
    ExpireTravelTarget(bot);
    TC_LOG_INFO("tortoisebots", "abandoned-instance: brought bot {} (level {}) from map {} to its home bind",
        bot->GetName(), bot->GetLevel(), fromMapId);
}

void Prune(std::unordered_map<ObjectGuid, std::time_t>& since)
{
    for (auto it = since.begin(); it != since.end();)
    {
        if (TortoiseBots::BotMgr::Instance().IsBot(it->first))
            ++it;
        else
            it = since.erase(it);
    }
}

void SweepAbandonedInstances(std::uint32_t diff)
{
    State& state = S();
    state.instanceMs += diff;
    if (state.instanceMs < kSweepIntervalMs)
        return;
    state.instanceMs = 0;

    std::uint32_t const graceSec = sPlayerbotAIConfig.abandonedInstanceGraceSec;
    if (graceSec == 0)
    {
        state.instanceSince.clear();
        return;
    }

    std::time_t const now = std::time(nullptr);
    TortoiseBots::BotMgr& manager = TortoiseBots::BotMgr::Instance();
    std::vector<ObjectGuid> const guids = manager.BotGuids();
    for (ObjectGuid const& guid : guids)
    {
        Player* const bot = manager.FindBot(guid);
        InstanceFacts facts;
        if (bot)
        {
            ObjectGuid const master = manager.MasterOf(guid);
            facts.headless = Headless(bot);
            facts.poolOrAutonomous = PoolOrAutonomous(guid);
            facts.inWorld = bot->IsInWorld();
            facts.beingTeleported = bot->IsBeingTeleported();
            facts.inBattleground = bot->InBattleground();
            facts.onInstanceMap = OnInstanceMap(bot);
            facts.hired = TortoiseBots::HireLifecycle::Instance().IsHired(guid);
            // The Forever build has no pinned-bot set: AiPlayerbot.PinnedBots is read by nothing.
            facts.pinned = false;
            facts.dungeonCrew = DungeonCrew(guid);
            facts.groupHasRealPlayer = GroupHasRealPlayer(bot);
            facts.hasMaster = !master.IsEmpty();
            facts.masterInSameInstance = facts.hasMaster && MasterInSameInstance(bot, ObjectAccessor::FindPlayer(master));
            facts.alive = bot->IsAlive();
        }

        if (!IsAbandonedInInstance(facts))
        {
            state.instanceSince.erase(guid);
            continue;
        }

        auto const it = state.instanceSince.find(guid);
        if (it == state.instanceSince.end())
        {
            state.instanceSince.emplace(guid, now);
            continue;
        }
        if (!GraceElapsed(it->second, now, graceSec))
            continue;
        state.instanceSince.erase(it);
        Evacuate(bot, bot->GetMapId());
    }
    Prune(state.instanceSince);
}

void SweepOrphanedBotGroups(std::uint32_t diff)
{
    State& state = S();
    state.groupMs += diff;
    if (state.groupMs < kSweepIntervalMs)
        return;
    state.groupMs = 0;

    std::uint32_t const graceSec = sPlayerbotAIConfig.abandonedInstanceGraceSec;
    if (graceSec == 0)
    {
        state.groupSince.clear();
        return;
    }

    std::time_t const now = std::time(nullptr);
    TortoiseBots::BotMgr& manager = TortoiseBots::BotMgr::Instance();
    std::vector<ObjectGuid> const guids = manager.BotGuids();
    for (ObjectGuid const& guid : guids)
    {
        Player* const bot = manager.FindBot(guid);
        GroupFacts facts;
        if (bot)
        {
            facts.headless = Headless(bot);
            facts.poolOrAutonomous = PoolOrAutonomous(guid);
            facts.inWorld = bot->IsInWorld();
            facts.beingTeleported = bot->IsBeingTeleported();
            facts.inBattleground = bot->InBattleground();
            facts.hasMaster = !manager.MasterOf(guid).IsEmpty();
            facts.hired = TortoiseBots::HireLifecycle::Instance().IsHired(guid);
            facts.pinned = false;
            facts.dungeonCrew = DungeonCrew(guid);
            Group* const group = bot->GetGroup();
            facts.commandedGroup = TortoiseBots::BotCommands::IsInCommandedGroup(bot);
            facts.explicitParty = group != nullptr && state.explicitParties.count(group->GetGUID()) != 0;
            facts.inGroup = group != nullptr;
            facts.groupHasRealPlayer = GroupHasRealPlayer(bot);
            facts.alive = bot->IsAlive();
        }

        if (!IsOrphanedInBotGroup(facts))
        {
            state.groupSince.erase(guid);
            continue;
        }

        auto const it = state.groupSince.find(guid);
        if (it == state.groupSince.end())
        {
            state.groupSince.emplace(guid, now);
            continue;
        }
        if (!GraceElapsed(it->second, now, graceSec))
            continue;
        state.groupSince.erase(it);
        bot->RemoveFromGroup();
        TC_LOG_INFO("tortoisebots", "abandoned-instance: bot {} left its orphaned bot-only party", bot->GetName());
    }
    Prune(state.groupSince);
}

class AbandonedInstancePlayerScript final : public PlayerScript
{
public:
    AbandonedInstancePlayerScript() : PlayerScript("tortoisebots_abandoned_instance") { }

    void OnMapChanged(Player* player) override { OnPlayerMapChanged(player); }
};

} // namespace

void Update(std::uint32_t diffMs)
{
    SweepAbandonedInstances(diffMs);
    SweepOrphanedBotGroups(diffMs);
}

void OnPlayerMapChanged(Player* player)
{
    TortoiseBots::perfguard::ScopedWork perfWork("entry", "map-changed", "abandoned");
    if (!player || !player->IsInWorld() || !player->GetMap())
        return;
    if (!player->GetSession() || player->GetSession()->IsBot())
        return;
    if (TortoiseBots::BotMgr::Instance().IsBot(player->GetGUID()))
        return;
    if (player->GetMap()->IsDungeon() || player->GetMap()->IsRaid())
        return;

    TortoiseBots::BotMgr& manager = TortoiseBots::BotMgr::Instance();
    for (Player* const bot : manager.BotsOfMaster(player->GetGUID()))
    {
        if (!bot)
            continue;
        MapChangeFacts facts;
        facts.playerReal = true;
        facts.playerInWorld = player->IsInWorld();
        facts.playerOnInstanceMap = false;
        facts.botInWorld = bot->IsInWorld();
        facts.botBeingTeleported = bot->IsBeingTeleported();
        facts.botOnInstanceMap = OnInstanceMap(bot);
        facts.commanded = TortoiseBots::cmd::IsCommandedBy(player, bot);
        facts.dungeonCrew = DungeonCrew(bot->GetGUID());
        if (!ShouldFollowOutOfInstance(facts))
            continue;
        manager.AllowInstanceExit(bot->GetGUID(), player->GetGUID());
    }
}

void NoteExplicitParty(Group* group, bool anyJoined)
{
    if (!group)
        return;
    bool const hasRealPlayer = GroupHasAnyRealPlayer(group);
    if (ai::ShouldMarkExplicitParty(true, anyJoined, hasRealPlayer))
        S().explicitParties.insert(group->GetGUID());
    else if (hasRealPlayer)
        S().explicitParties.erase(group->GetGUID());
}

void NoteGroupAdd(Group* group, ObjectGuid guid)
{
    if (!group)
        return;
    if (ai::ShouldClearExplicitPartyOnMemberAdd(MemberIsBot(guid)))
        S().explicitParties.erase(group->GetGUID());
}

void NoteGroupRemove(Group* group, ObjectGuid guid)
{
    if (!group)
        return;
    if (ai::ShouldClearExplicitPartyOnMemberRemove(MemberIsBot(guid)))
        S().explicitParties.erase(group->GetGUID());
}

void NoteGroupDisband(Group* group)
{
    if (!group)
        return;
    S().explicitParties.erase(group->GetGUID());
}

void AddScripts()
{
    new AbandonedInstancePlayerScript();
}

} // namespace abandoned
} // namespace tbhost
