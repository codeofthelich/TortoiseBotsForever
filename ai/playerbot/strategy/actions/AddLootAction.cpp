
#include <mutex>
#include <map>
#include "playerbot/playerbot.h"
#include "host/TbGuidKey.h"
#include "AddLootAction.h"

#include "TbBotMgr.h"

#include "playerbot/LootObjectStack.h"
#include "playerbot/GatherSpotPolicy.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/policy/travel/TravelInstancePolicy.h"

#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "CellImpl.h"

#include "playerbot/strategy/actions/DestroyItemAction.h"
#include "LootRollAction.h"
#include "../../policy/loot/GatherLootPolicy.h"
#include "../../policy/loot/LootWindowPolicy.h"
#include "../../policy/loot/BlockedTellPolicy.h"

using namespace ai;
using namespace MaNGOS;

using namespace ai;

bool AddLootAction::Execute(Event& event)
{
    ObjectGuid guid = event.getObject();
    if (!guid)
        return false;

    return AI_VALUE(LootObjectStack*, "available loot")->Add(guid);
}

void AddAllLootAction::TellBlocked(Player* requester, ObjectGuid objectGuid, const std::string& text)
{
    if (bot->GetMap()->IsDungeon() || bot->IsInCombat())
        return;

    // Only a whisper that will really reach a real player is recorded: a
    // masterless pool bot, a bot requester or a silent bot never touches the
    // shared map, so it cannot mute the group or crowd out real entries.
    if (!requester || PlayerbotAIStorage::Instance().GetAI(requester) ||
        ai->HasStrategy("silent", BotState::BOT_STATE_NON_COMBAT) ||
        !ai->IsTellAllowed(requester) || !ai->IsSafe(requester))
        return;

    // One record shared by every bot, keyed by the group (or the requester
    // outside a group) and the object: the first companion to notice tells
    // the group, the rest stay quiet, and nobody repeats it for 10 minutes.
    static std::mutex blockedMutex;
    static std::map<std::pair<uint64_t, uint64_t>, time_t> blockedTold;

    Group* group = requester->GetGroup();
    const uint64_t owner = BlockedTellOwner(tbhost::GuidKey(requester->GetGUID()),
        group ? tbhost::GuidKey(group->GetGUID()) : 0);

    {
        std::lock_guard<std::mutex> lock(blockedMutex);
        if (!BlockedTellAllowed(blockedTold, owner, tbhost::GuidKey(objectGuid), time(nullptr)))
            return;
    }

    ai->TellError(requester, text);
}

bool AddAllLootAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    bool added = false;
    playerOrder = IsPlayerLootOrder(event.getSource(), event.GetOwner() != nullptr);

    if (playerOrder)
        RESET_AI_VALUE(uint8, "bag space");

    // A roll this bot won whose item stayed on the corpse is the sweep's first claim: make room
    // for it (when it can) and queue the source before the ordinary near-loot scan.
    added |= ServicePendingWonLoot(ai, playerOrder);

    std::string text = event.GetParam();

    if (!text.empty())
    {
        std::list<ObjectGuid> objects = ChatHelper::parseGameobjects(text);

        for (auto& guid : objects)
            added |= AddLoot(requester, guid);
    }
    else
    {
        std::list<ObjectGuid> gos = context->GetValue<std::list<ObjectGuid>>("nearest game objects no los")->Get();
        for (std::list<ObjectGuid>::iterator i = gos.begin(); i != gos.end(); i++)
            added |= AddLoot(requester, *i);

        std::list<ObjectGuid> corpses = context->GetValue<std::list<ObjectGuid>>("nearest corpses")->Get();
        for (std::list<ObjectGuid>::iterator i = corpses.begin(); i != corpses.end(); i++)
            added |= AddLoot(requester, *i);
    }

    return added;
}

bool AddLootAction::isUseful()
{
    return true;
}

bool AddAllLootAction::isUseful()
{
    return true;
}

bool AddAllLootAction::AddLoot(Player* requester, ObjectGuid guid)
{
    // A player's "add all loot" run builds the target as the order it is; an automatic sweep
    // keeps the common-loot pickup filter.
    LootObject loot(bot, guid, playerOrder);

    if (ai->HasStrategy("debug loot", BotState::BOT_STATE_NON_COMBAT))
        loot.Refresh(bot, guid, true);

    WorldObject* wo = loot.GetWorldObject(bot);

    if (!wo)
    {
        wo = ai->GetWorldObject(guid);

        if (!wo)
            ai->TellDebug(requester, "Trying to add loot from " + std::to_string(tbhost::GuidKey(guid)) + " but it doesn't exists.", "debug loot");
        else
            ai->TellDebug(requester, "for trying to add loot from " + ChatHelper::formatWorldobject(wo), "debug loot");

        sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%llu (no lootable WorldObject: creature corpse not this bot's to loot (round robin/tap), already looted, or wrong type)",
            (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid));
        return false;
    }
    else
    {
        ai->TellDebug(requester, "Add loot from " + ChatHelper::formatWorldobject(wo), "debug loot");
    }

    if (loot.IsEmpty())
    {
        ai->TellDebug(requester, "Loot object is empty.", "debug loot");
        sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%llu (loot object empty: nothing lootable for this bot)",
            (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid));
        return false;
    }

    if (abs(wo->GetPositionZ() - bot->GetPositionZ()) > INTERACTION_DISTANCE)
    {
        ai->TellDebug(requester, "Object too high or low.", "debug loot");
        sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%llu (z-diff %.1f > %.1f)",
            (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid), (float)fabs(wo->GetPositionZ() - bot->GetPositionZ()), (float)INTERACTION_DISTANCE);
        return false;
    }

    if (!loot.IsLootPossible(bot))
    {
        ai->TellDebug(requester, "Looting is not possible.", "debug loot");
        sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%llu (IsLootPossible=false)",
            (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid));
        return false;
    }

    float lootDistanceToUse = sPlayerbotAIConfig.lootDistance;

    Group* group = bot->GetGroup();

    bool isInGroup = group ? true : false;

    if (isInGroup)
    {
        // MASTER_LOOT and another member's loot turn are already handled centrally: the corpse
        // only reaches this action when LootObjectStack::Refresh's entitlement check let it
        // (MayLootCorpse), which covers the overworld too - the old dungeon-only check here left
        // master-looted world bosses open to whichever bot arrived first.
        if (ai->IsGroupLeader())
        {
            lootDistanceToUse = sPlayerbotAIConfig.lootDistance;
        }
        else
        {
            if (ai->HasActivePlayerMaster())
            {
                // Alt bots: use the full loot distance. Downstream safety checks
                // (the master safe range in LootObjectStack::OrderByDistance, free-move
                // range expansion) already prevent the bot from straying too far from the master.
                lootDistanceToUse = sPlayerbotAIConfig.lootDistance;
            }
            else
            {
                lootDistanceToUse = sPlayerbotAIConfig.groupMemberLootDistance;
            }
        }
    }
    else
    {
        lootDistanceToUse = sPlayerbotAIConfig.lootDistance;
    }

    float botDist = sServerFacade.GetDistance2d(bot, wo);
    float masterDist = sServerFacade.GetDistance2d(requester, wo);
    if (sServerFacade.IsDistanceGreaterThan(masterDist, lootDistanceToUse))
    {
        ai->TellDebug(requester, "Outside of loot range: " + std::to_string(lootDistanceToUse), "debug loot");
        sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%llu (range: masterDist=%.1f > cap=%.1f; botDist=%.1f)",
            (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid), masterDist, lootDistanceToUse, botDist);
        return false;
    }

    //check hostile units after distance checks, to avoid unnecessary calculations

    if (isInGroup && !ai->IsGroupLeader())
    {
        float MOB_AGGRO_DISTANCE = 10.0f;
        std::list<Unit*> hostiles = ai->GetAllHostileNPCNonPetUnitsAroundWO(wo, MOB_AGGRO_DISTANCE);

        if (hostiles.size() > 0)
        {
            std::ostringstream out;
            out << hostiles.front()->GetName() << " is blocking " << wo->GetName() << ", need to kill it or I will not loot";
            TellBlocked(requester, guid, out.str());
            sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%llu (hostile '%s' within %.0fy of corpse, count=%zu)",
                (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid), (hostiles.front()->GetName()).c_str(), MOB_AGGRO_DISTANCE, hostiles.size());
            return false;
        }
    }

    uint8 usedBagSpacePercent = AI_VALUE(uint8, "bag space");

    if (usedBagSpacePercent > 99 && !ai->CanLootSomethingFromWO(wo))
    {
        if (ai->HasQuestItemsInWOLootList(wo))
        {
            if (usedBagSpacePercent > 99 && ai->DoSpecificAction("destroy all gray"))
            {
                usedBagSpacePercent = AI_VALUE(uint8, "bag space");
            }

            if (usedBagSpacePercent > 99 && ai->DoSpecificAction("smart destroy item"))
            {
                usedBagSpacePercent = AI_VALUE(uint8, "bag space");
            }

            if (usedBagSpacePercent > 99)
            {
                ai->TellPlayer(requester, "Can not loot quest item, my bags are full", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
                sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%llu (bags full, quest item)", (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid));
                return false;
            }

        }

        if (usedBagSpacePercent > 99)
        {
            ai->TellError(requester, "There is some loot but I do not have free bag space, so not looting");
            sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%llu (bags full)", (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid));
            return false;
        }
    }

    LootObjectStack* lootStack = AI_VALUE(LootObjectStack*, "available loot");
    // A player's explicit order is never vetoed by an earlier give-up on this object
    // (an empty/refused window or three failed opens), and its window does not record
    // a new one (StoreLootAction).
    if (playerOrder)
        lootStack->NotePlayerOrder(guid);

    bool added = lootStack->Add(guid, playerOrder);
    sLog.outDebug("[BOT LOOT] %s: AddLoot queued guid=%llu (botDist=%.1f masterDist=%.1f cap=%.1f added=%d)",
        (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid), botDist, masterDist, lootDistanceToUse, added ? 1 : 0);
    return added;
}

bool AddGatheringLootAction::isUseful()
{
    // The operator's switch over the whole sweep (TortoiseBots.World.Professions), asked again every pass
    // so `.reload config` reaches the bots already logged in.
    if (!TortoiseBots::BotMgr::Instance().ProfessionsEnabled())
        return false;

    // The automatic node sweep stands down for a companion inside a dungeon or raid
    // (TravelInstancePolicy.h, same rule as travel #388). Map check first: the master
    // lookup is the dearer half and the open world is the common case.
    Map* map = bot->GetMap();
    bool const inInstance = map && (map->IsDungeon() || map->IsRaid());
    return !(inInstance && GatherSweepBlockedByInstance(ai->HasRealPlayerMaster(), inInstance));
}

bool AddGatheringLootAction::AddLoot(Player* requester, ObjectGuid guid)
{
    // The bot's own sweep, not an order: the common-loot pickup filter applies.
    LootObject loot(bot, guid, false);

    WorldObject* wo = loot.GetWorldObject(bot);
    Group* group = bot->GetGroup();
    // A companion walks where its master walks, so one hostile on the node ends the trip there, while
    // the bot in charge only walks away from a whole pack.
    bool const companion = group && !ai->IsGroupLeader();

    // Each fact is measured only while the ones before it hold, the dearer last.
    GatherLootFacts facts;
    facts.found = wo != nullptr && !loot.IsEmpty();
    facts.skillLock = facts.found && loot.skillId != SKILL_NONE;
    // The server opens a game object with no line-of-sight test at all (Spell::CheckEffectTarget(GameObject),
    // only the interaction range), so a node in reach is in sight. Farther out only the static map counts
    // (walls, caves), not M2 doodads nor the deposit's own dynamic model: those hid nodes at 0-3 yd (live #1261).
    facts.visible = facts.skillLock && (wo->IsWithinDistInMap(bot, INTERACTION_DISTANCE) ||
        bot->IsWithinLOSInMap(wo, LINEOFSIGHT_CHECK_VMAP, VMAP::ModelIgnoreFlags::M2));
    facts.canGather = facts.visible && loot.IsLootPossible(bot);

    float gatheringDistanceToUse = sPlayerbotAIConfig.gatheringDistance;
    if (companion)
    {
        gatheringDistanceToUse = ai->HasActivePlayerMaster()
            ? sPlayerbotAIConfig.groupMemberGatheringDistanceWithActiveMaster
            : sPlayerbotAIConfig.groupMemberGatheringDistance;
    }
    // With no master there is no one to stay near: the bot measures the node from where it stands.
    Unit* const anchor = requester ? requester : bot;
    facts.withinReach = facts.canGather &&
        !sServerFacade.IsDistanceGreaterThan(sServerFacade.GetDistance2d(anchor, wo), gatheringDistanceToUse);

    // Hostile units after the distance tests, to avoid unnecessary calculations.
    if (facts.withinReach)
    {
        TravelTarget* travelTarget = AI_VALUE(TravelTarget*, "travel target");
        bool const arrivedGatherTrip = travelTarget &&
            travelTarget->GetStatus() == TravelStatus::TRAVEL_STATUS_WORK &&
            GatherTravelDestination::AsNode(travelTarget->GetDestination()) != nullptr;
        float const hostileRadius = ai::GatherHostileCheckRadius(arrivedGatherTrip, companion);
        std::list<Unit*> hostiles = ai->GetAllHostileNPCNonPetUnitsAroundWO(wo, hostileRadius);
        Unit* blocker = nullptr;
        if (companion)
        {
            if (!hostiles.empty())
                blocker = hostiles.front();
        }
        else
        {
            std::list<Unit*> strongHostiles;
            for (Unit* hostile : hostiles)
            {
                if (!(bot->GetLevel() > hostile->GetLevel() + 7))
                    strongHostiles.push_back(hostile);
            }

            if (strongHostiles.size() > 1)
                blocker = strongHostiles.front();
        }

        facts.blockedByHostile = blocker != nullptr;
        if (blocker)
        {
            TellBlocked(requester, guid, blocker->GetName() + " is blocking " + wo->GetName() +
                ", need to kill it or I will not gather");
        }
    }

    // The bag walk comes last: a node the bot cannot harvest anyway never pays for it.
    uint8 usedBagSpacePercent = 0;
    if (DecideGatherLoot(facts) == GatherLootVerdict::Queue)
    {
        usedBagSpacePercent = AI_VALUE(uint8, "bag space");
        facts.bagSpaceFree = !(usedBagSpacePercent > 99 && !ai->CanLootSomethingFromWO(wo));
    }

    GatherLootVerdict verdict = DecideGatherLoot(facts);
    if (verdict == GatherLootVerdict::BagsFull)
    {
        // A quest item gets the bag-cleaning rows before the sweep gives the node up: grey junk first,
        // then the cheapest thing the bags allow.
        if (ai->HasQuestItemsInWOLootList(wo))
        {
            if (ai->DoSpecificAction("destroy all gray"))
                usedBagSpacePercent = AI_VALUE(uint8, "bag space");

            if (usedBagSpacePercent > 99 && ai->DoSpecificAction("smart destroy item"))
                usedBagSpacePercent = AI_VALUE(uint8, "bag space");

            if (usedBagSpacePercent > 99)
            {
                ai->TellPlayer(requester, "Can not loot quest item, my bags are full", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
                return false;
            }
        }
        else
        {
            ai->TellError(requester, "There is some loot but I do not have free bag space, so not looting");
            return false;
        }

        verdict = GatherLootVerdict::Queue;
    }

    if (verdict != GatherLootVerdict::Queue)
        return false;

    return AddAllLootAction::AddLoot(requester, guid);
}
