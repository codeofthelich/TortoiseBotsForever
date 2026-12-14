#include "playerbot/strategy/values/PositionValue.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/policy/rpg/GroupHygienePolicy.h"
#include "playerbot/playerbot.h"
#include "../../runtime/PlayerbotAIStorage.h" // Headless storage shim
#include "../../../../runtime/BotActivityLease.h"
#include "../../../../runtime/HireLifecycle.h"
#include "LeaveGroupAction.h"
#include "PartyPackets.h"

namespace ai
{
	bool LeaveGroupAction::Leave(Player* player)
    {
        if (!player)
            return false;

        Group* group = bot->GetGroup();

        if (ai->HasActivePlayerMaster() && player != bot && player != ai->GetMaster() && player->GetSession() && player->GetSession()->GetSecurity() < SEC_MODERATOR)
            return false;

        bool aiMaster = (ai->GetMaster() && PlayerbotAIStorage::Instance().GetAI(ai->GetMaster()));

        ai->TellPlayer(player, BOT_TEXT("goodbye"), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_TALK, false);

        bool freeBot = sRandomBotFacade.IsFreeBot(bot);

        bool shouldStay = freeBot && bot->GetGroup() && player == bot;

        if (!shouldStay)
        {
            if (group)
                sPlayerbotAIConfig.logEvent(ai, "LeaveGroupAction", group->GetLeaderName(), std::to_string(group->GetMembersCount()-1));

            WorldPacket raw(CMSG_LEAVE_GROUP);
            WorldPackets::Party::LeaveGroup packet(std::move(raw));
            bot->GetSession()->HandleLeaveGroupOpcode(packet);
            if (ai->HasRealPlayerMaster() && ai->GetMaster()->GetGUID() != player->GetGUID())
                ai->TellPlayer(player, "I left my group");
        }

        if (freeBot)
        {
            if (!TortoiseBots::BotManager::Instance().ClearBotMaster(bot->GetGUID()))
                sLog.outError("TortoiseBots: failed to clear durable master for %s after leaving group",
                    (bot->GetName()).c_str());
            // LFT fill role is spent once the dungeon group is gone: drop it
            // so the next ResetStrategies falls back to the talent spec.
            ai->SetForcedRole(0);
            // The same full reset the alt-bot release runs: expire the travel
            // plan, clear follow/stay/guard anchors and stop, so the next tick
            // rebuilds the pool leisure kit from a clean slate. Hires leave via
            // the hire lifecycle, never this branch, and the guild claim stays.
            ai->Reset(true);
            bot->StopMoving();
            ai::PositionMap& posMap = context->GetValue<ai::PositionMap&>("position")->Get();
            posMap["stay"].Reset();
            posMap["guard"].Reset();
            posMap["return"].Reset();
            context->GetValue<ai::GuidPosition>("manual follow target")->Reset();
            context->GetValue<time_t>("stay time")->Set(0);
            SET_AI_VALUE2(time_t, "manual time", "bot party cross map since", time_t(0));
        }

        if(!aiMaster)
            ai->ResetStrategies();
        ai->Reset();

        return true;
	}

    bool LeaveFarAwayAction::isUseful()
    {
        if (bot->InBattleground())
            return false;

        if (bot->InBattlegroundQueue())
            return false;

        if (!bot->GetGroup())
            return false;

        // Issue #1014: a hire or a bot in a commanded group never leaves on its
        // own, whoever its master is at the moment.
        if (!ai::FarAwayLeaveAllowed(
                TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID()),
                TortoiseBots::BotCommands::IsInCommandedGroup(bot),
                TortoiseBots::BotActivityLeaseManager::Instance().GetActivity(bot->GetGUID().GetCounter()) == TortoiseBots::BotActivity::Dungeon))
            return false;

        Player* groupMaster = ai->GetGroupMaster();

        if (!groupMaster)
            return false;

        if (ai->HasActivePlayerMaster())
            return false;

        if (ai->IsInBotLedBotParty())
        {
            bool const isLeader = bot->GetGroup()->IsLeader(bot->GetGUID()) || groupMaster == bot;
            bool const sameMap = bot->GetMapId() == groupMaster->GetMapId();
            time_t const now = time(nullptr);
            time_t since = AI_VALUE2(time_t, "manual time", "bot party cross map since");
            if (isLeader || sameMap)
            {
                if (since != 0)
                    SET_AI_VALUE2(time_t, "manual time", "bot party cross map since", time_t(0));
                return false;
            }
            if (since == 0)
            {
                since = now;
                SET_AI_VALUE2(time_t, "manual time", "bot party cross map since", since);
            }
            return ai::BotPartyFarAwayLeave(isLeader, sameMap, now - since);
        }

        if (AI_VALUE2(time_t, "manual time", "bot party cross map since") != 0)
            SET_AI_VALUE2(time_t, "manual time", "bot party cross map since", time_t(0));

        // Far-away leave (SOC-G2): a different map, or more than twice the
        // RPG roam distance away, means the bot cannot contribute to the
        // group. Donor mod-playerbots LeaveFarAwayAction clause. This reads
        // only the bot and the live-resolved group master, so it evaluates
        // above the member-safety veto loop below: a cross-map master would
        // otherwise veto its own leave (IsSafe requires same map), making
        // the cross-map branch dead. Map sameness short-circuits inside the
        // rule before distance is weighed.
        if (ai::GroupFarAwayLeave(bot->GetMapId() == groupMaster->GetMapId(),
            bot->GetDistance2d(groupMaster), sPlayerbotAIConfig.rpgDistance))
            return true;

        for (Player* member : LiveGroupMembers(bot->GetGroup()))
        {
            if (!ai->IsSafe(member))
                return false;
        }

        if (!sPlayerbotAIConfig.randomBotGroupNearby)
            return true;

        if (ai->GetGrouperType() == GrouperType::SOLO)
            return true;

        uint32 dCount = AI_VALUE(uint32, "death count");

        if (ai->HasRealPlayerMaster() && !sRandomBotFacade.IsRandomBot(bot))
            return false;

        if (dCount > 9)
            return true;

        if (dCount > 4 && !ai->HasRealPlayerMaster())
            return true;

        if (bot->GetGuildId() == groupMaster->GetGuildId())
        {
            if (bot->GetLevel() > groupMaster->GetLevel() + 5)
            {
                if(AI_VALUE(bool, "should get money"))
                    return false;
            }
        }

        if (abs(int32(groupMaster->GetLevel() - bot->GetLevel())) > 4)
            return true;

        if (MEM_AI_VALUE(uint32, "experience")->LastChangeDelay() > 15 * MINUTE && MEM_AI_VALUE(uint32, "honor")->LastChangeDelay() > 15 * MINUTE)
            return true;

        return false;
    }
}
