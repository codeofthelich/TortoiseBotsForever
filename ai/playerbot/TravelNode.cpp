#include "host/TbCoreGlue.h"
#include "host/TbPerfGuard.h"
#include "TravelNode.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/policy/travel/TravelGraphGenPolicy.h"
#include "playerbot/policy/travel/ExploreDestinationPolicy.h"
#include "playerbot/policy/travel/TravelRoutePolicy.h"
#include "playerbot/policy/travel/TravelGraphPolicy.h"
#include "playerbot/policy/travel/TravelLinkPolicy.h"
#include "playerbot/policy/travel/TravelZonePolicy.h"
#include "playerbot/policy/travel/TravelWalkLegCachePolicy.h"
#include "playerbot/policy/travel/CreatureLevelPolicy.h"
#include "playerbot/policy/world/PoolCompositionPolicy.h"
#include "playerbot/DungeonFollowHoldPolicy.h"

#include <chrono>
#include <iomanip>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <regex>

#include "ObjectMgr.h"
#include "ConditionMgr.h"
#include "PlayerbotAI.h"
#include "SpellMgr.h"
#include "host/TbSpellHelpers.h"
#include "DB2Stores.h"
#include "MMapDefines.h"
#include "PathGenerator.h"
#include "Transport.h"
#include "strategy/values/BudgetValues.h"
#include "strategy/values/LastMovementValue.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/RandomBotFacade.h"
#include "MMapManager.h"
#include "strategy/values/HazardsValue.h"
#include "host/travel/TbTravelCore.h"
#include "host/travel/TbTravelNodeCore.h"
#include "Timer.h"

using namespace ai;
using namespace MaNGOS;

// Penqle's Singleton<> requires an explicit instantiation in a .cpp file.
INSTANTIATE_SINGLETON_1(ai::TravelNodeMap);

//TravelNodePath(float distance = 0.1f, float extraCost = 0, TravelNodePathType pathType = TravelNodePathType::walk, uint64 pathObject = 0, bool calculated = false, std::vector<uint8> maxLevelCreature = { 0,0,0 }, float swimDistance = 0)
std::string TravelNodePath::print()
{
    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    out << distance << "f,";
    out << extraCost << "f,";
    out << std::to_string(uint8(pathType)) << ",";
    out << pathObject << ",";
    out << (calculated ? "true" : "false") << ",";
    out << std::to_string(maxLevelCreature[0]) << "," << std::to_string(maxLevelCreature[1]) << "," << std::to_string(maxLevelCreature[2]) << ",";
    out << swimDistance << "f";

    return out.str().c_str();
}

//Gets the extra information needed to properly calculate the cost.
void TravelNodePath::calculateCost(bool distanceOnly)
{
    std::unordered_map<FactionTemplateEntry const*, bool> aReact, hReact;

    bool aFriend, hFriend;

    if (calculated)
        return;

    try
    {

        distance = 0.1f;
        maxLevelCreature = { 0,0,0 };
        swimDistance = 0;

        WorldPosition lastPoint = WorldPosition();
        for (auto& point : path)
        {
            if (!distanceOnly)
                for (auto& creaturePair : point.GetCreaturesNear(50)) //Agro radius + 5
                {
                    CreatureData const cData = creaturePair->second;
                    CreatureTemplate const* cInfo = sObjectMgr->GetCreatureTemplate(cData.id);

                    if (cInfo)
                    {
                        FactionTemplateEntry const* factionEntry = sFactionTemplateStore.LookupEntry(cInfo->faction);

                        if (aReact.find(factionEntry) == aReact.end())
                            aReact.insert(std::make_pair(factionEntry, PlayerbotAI::friendToAlliance(factionEntry)));
                        aFriend = aReact.find(factionEntry)->second;

                        if (hReact.find(factionEntry) == hReact.end())
                            hReact.insert(std::make_pair(factionEntry, PlayerbotAI::friendToHorde(factionEntry)));
                        hFriend = hReact.find(factionEntry)->second;

                        // The creature's classic level (0 = not rated, adds no threat).
                        ai::travel_graph::RecordCreatureLevel(maxLevelCreature,
                            ai::travel_level::ThreatLevelOf(tbhost::travel::CreatureMaxLevel(cInfo->Entry)), aFriend, hFriend);
                    }
                }

            if (lastPoint && point.GetMapId() == lastPoint.GetMapId())
            {
                if (!distanceOnly && (point.isVmapLoaded() && point.isInWater()) || (lastPoint.isVmapLoaded() && lastPoint.isInWater()))
                    swimDistance += point.distance(lastPoint);

                distance += point.distance(lastPoint);
            }

            lastPoint = point;
        }

        if (!distanceOnly)
            calculated = true;
    }
    catch (...)
    {
    }
}

TravelCostContext::TravelCostContext(Unit* unit)
{
    bot = dynamic_cast<Player*>(unit);
    if (!bot)
        return;

    ai = PlayerbotAIStorage::Instance().GetAI(bot);
    mapId = bot->GetMapId();
    instanceId = bot->GetInstanceId();
    level = bot->GetLevel();
    isAlliance = PlayerbotAI::friendToAlliance(bot->GetFactionTemplateEntry());
    taxiCheater = bot->isTaxiCheater();
    speed = bot->GetSpeed(MOVE_RUN);
    swimSpeed = bot->GetSpeed(MOVE_SWIM);

    if (bot->HasSpell(1066))
        swimSpeed *= 1.5;

    now = time(0);
    freeBotPartyLeader = ai && ai->IsFreeBotLeadingBotParty();
}

bool TravelCostContext::hasRealPlayerMaster()
{
    if (realPlayerMaster < 0)
        realPlayerMaster = ai && ai->HasRealPlayerMaster() ? 1 : 0;

    return realPlayerMaster == 1;
}

bool TravelCostContext::canUseAreaTrigger(uint32 triggerId, uint32 routeMapId)
{
    auto const cached = areaTriggerUsable.find(triggerId);
    if (cached != areaTriggerUsable.end())
        return cached->second;

    AreaTriggerTeleport const* at = ObjectMgr::instance()->GetAreaTrigger(triggerId);
    AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(triggerId);

    ai::travel_link::AreaTriggerFacts facts;
    facts.recordKnown = at != nullptr;
    facts.onRouteMap = atEntry && atEntry->ContinentID == routeMapId;
    facts.destinationIsTram = at && at->Loc.GetMapId() == MAP_DEEPRUN_TRAM;
    facts.hasRealPlayerMaster = hasRealPlayerMaster();

    if (ai)
    {
        // Closed by AreaTriggerAction after the server refused to teleport this bot.
        facts.refusedEarlier =
            ai->GetAiObjectContext()->GetValue<time_t>("manual time", "area trigger refused::" + std::to_string(triggerId))->Get() > now;
    }

    // The core checks these same non-grouped conditions when the bot crosses the trigger; asking them here skips the
    // leg while planning instead of after the bot walked to it.
    if (bot && facts.recordKnown && facts.onRouteMap)
        facts.conditionPasses = sConditionMgr->IsObjectMeetingNotGroupedConditions(
            CONDITION_SOURCE_TYPE_AREATRIGGER_CLIENT_TRIGGERED, triggerId, bot);

    bool const usable = ai::travel_link::AreaTriggerUsable(facts);
    areaTriggerUsable.emplace(triggerId, usable);
    return usable;
}

//The cost to travel this path.
float TravelNodePath::getCost(Unit* unit, uint32 cGold)
{
    TravelCostContext context(unit);
    return getCost(context, cGold);
}

float TravelNodePath::getCost(TravelCostContext& context, uint32 cGold)
{
    // Every known link type is a route candidate; an unknown one is no route.
    if (!ai::travel_graph::LinkUsableOnForever(uint8(getPathType())))
        return -1;

    // A custom vehicle is a route only when the shared allowlist names it.
    // Vanilla transports stay usable without configuration. The one exception
    // is a bot already inside an excluded zone: the A* marks that edge as the
    // way out, so an unlisted airship does not trap it there.
    if (getPathType() == TravelNodePathType::transport &&
        !ai::travel_zone::TransportAllowed(getPathObject(), sPlayerbotAIConfig.allowedCustomTransportEntries) &&
        !context.leavingExcludedZone)
        return -1;

    float modifier = 1.0f; //Global modifier
    float timeCost = 0.1f;
    float runDistance = distance - swimDistance;
    float speed = 8.0f; //default run speed
    float swimSpeed = 4.0f; //default swim speed.

    Player* bot = context.bot;
    if (bot)
    {
        //Check if we can use this area trigger.
        if (getPathType() == TravelNodePathType::areaTrigger && pathObject)
        {
            if (context.freeBotPartyLeader)
                return -1;

            uint32 const routeMapId = path.empty() ? context.mapId : path.front().GetMapId();
            if (!context.canUseAreaTrigger(getPathObject(), routeMapId))
                return -1;
        }

        if (getPathType() == TravelNodePathType::staticPortal)
        {
            if (context.freeBotPartyLeader)
                return -1;

            // The link is a spellcaster game object; the core decides whether this bot may click it. A stored link whose
            // template is gone is no route.
            GameObjectTemplate const* data = pathObject ? sObjectMgr->GetGameObjectTemplate(pathObject) : nullptr;

            if (!data || data->type != GAMEOBJECT_TYPE_SPELLCASTER)
                return -1;
        }

        if (getPathType() == TravelNodePathType::teleportSpell)
        {
            if (context.freeBotPartyLeader)
                return -1;

            if (pathObject == ai::travel_link::kHearthstoneSpell)
            {
                // An item use to the bind point: no spell-book entry, cooldown or fixed destination to ask about. The
                // edge is only added when the hearthstone action is useful.
                if (!bot->IsAlive())
                    return -1;
            }
            else
            {
                ai::travel_link::TeleportFacts facts;
                facts.alive = bot->IsAlive();
                facts.inCombat = bot->IsInCombat();
                facts.knowsSpell = pathObject && bot->HasSpell(pathObject);
                facts.spellReady = pathObject && sServerFacade.IsSpellReady(bot, pathObject);
                facts.hasDestination = pathObject && sSpellMgr->GetSpellTargetPosition(pathObject, EFFECT_0) != nullptr;

                if (context.ai)
                    facts.hasReagents = pathObject &&
                        context.ai->GetAiObjectContext()->GetValue<uint32>("has reagents for", pathObject)->Get() > 0;

                if (!ai::travel_link::TeleportUsable(facts))
                    return -1;
            }
        }

        if (getPathType() == TravelNodePathType::flightPath && pathObject)
        {
            if (context.freeBotPartyLeader)
                return -1;

            if (!bot->IsAlive())
                return -1;

            TaxiPathEntry const* taxiPath = sTaxiPathStore.LookupEntry(pathObject);

            if (!taxiPath)
                return -1;

            // A flight link carries the bot only when it knows the destination and can pay the fare (faction and classic
            // maps feed the same pure decision; the executor learns the boarding node at the flight master); the route
            // refuses the link and picks another target otherwise.
            if (!tbhost::travel::FlightLinkUsable(bot, taxiPath, cGold))
                return -1;

            TaxiNodesEntry const* startTaxiNode = sTaxiNodesStore.LookupEntry(taxiPath->FromTaxiNode);
            TaxiNodesEntry const* endTaxiNode = sTaxiNodesStore.LookupEntry(taxiPath->ToTaxiNode);

            if (!startTaxiNode || !endTaxiNode || !startTaxiNode->MountCreatureID[bot->GetTeam() == ALLIANCE ? 1 : 0] || !endTaxiNode->MountCreatureID[bot->GetTeam() == ALLIANCE ? 1 : 0])
                return -1;
        }

        speed = context.speed;
        swimSpeed = context.swimSpeed;

        if (maxLevelCreature.size() > 0)
            modifier = GetCreatureLevelRouteModifier(context.level, context.isAlliance,
                maxLevelCreature[0], maxLevelCreature[1], maxLevelCreature[2]);
    }
    else if (getPathType() == TravelNodePathType::flightPath)
        return -1;


    // The portal stub of the A* already carries the teleport leg's time (a minute for a class teleport, the hearthstone's
    // (10 - deaths) minutes); the link itself costs its baseline 0.1 s like every other non-walk link.
    if (getPathType() != TravelNodePathType::walk)
        timeCost = extraCost * modifier;
    else
        timeCost = GetWalkTravelTime(runDistance, swimDistance, speed, swimSpeed) * modifier;

    return timeCost;
}

uint32 TravelNodePath::getPrice()
{
    if (getPathType() != TravelNodePathType::flightPath)
        return 0;

    if (!pathObject)
        return 0;

    TaxiPathEntry const* taxiPath = sTaxiPathStore.LookupEntry(pathObject);

    if (!taxiPath)
        return 0;

    return taxiPath->Cost;
}


uint32 TravelNode::getAreaTriggerId()
{
    for (auto link : *getLinks())
    {
        if (link.second->getPathType() != TravelNodePathType::areaTrigger)
            continue;

        AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(link.second->getPathObject());
        if (!atEntry)
            continue;

        WorldPosition inPos = WorldPosition(atEntry->ContinentID, atEntry->Pos.X, atEntry->Pos.Y, atEntry->Pos.Z - 4.0f, 0);

        if (*getPosition() == inPos)
            return link.second->getPathObject();
    }

    return 0;
}

bool TravelNode::isAreaTriggerTarget(uint32 areaTriggerId)
{
    for (uint32 i = 0; i < sAreaTriggerStore.GetNumRows(); i++)
    {
        if (areaTriggerId && areaTriggerId != i)
            continue;

        AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(i);
        if (!atEntry)
            continue;

        AreaTriggerTeleport const* at = ObjectMgr::instance()->GetAreaTrigger(i);
        if (!at)
            continue;

        WorldPosition outPos = WorldPosition(at->Loc.GetMapId(), at->Loc.GetPositionX(), at->Loc.GetPositionY(), at->Loc.GetPositionZ(), at->Loc.GetOrientation());

        if (*getPosition() == outPos)
            return true;
    }

    return false;
}

//Creates or appends the path from one node to another. Returns if the path.
TravelNodePath* TravelNode::buildPath(TravelNode* endNode, Unit* bot, bool postProcess)
{
    if (getMapId() != endNode->GetMapId())
        return nullptr;

    TravelNodePath* returnNodePath;

    returnNodePath = getPathTo(endNode);

    if (returnNodePath->getComplete())
        return returnNodePath;

    std::vector<WorldPosition> path = returnNodePath->GetPath();

    WorldPosition startPos = *getPosition();
    WorldPosition endPos = *endNode->getPosition();

    if (path.empty())
        path = { startPos };

    path = endPos.GetPathFromPath(path, bot);
    bool canPath = endPos.isPathTo(path);

    //Cheat a little for walk -> portal/transport.
    if (!canPath && !isTransport() && !getAreaTriggerId() && (endNode->GetAreaTriggerId() || endNode->IsTransport()))
    {
        if (endPos.isPathTo(path, 20.0f))
        {
            if(path.back().distance(endPos) > 1.0f)
                path.push_back((endPos+path.back())*0.5f);
            path.push_back(endPos);
            canPath = true;
        }
    }

    if (canPath && path.size() == 2 && this->getDistance(endNode) > 5.0f) //Very small path probably bad pathfinder or flying. Stop using it.
        canPath = false;

    if (canPath && path.size() > 2) // Do not allow any walk segment to climb or drop sheerly
    {
        for (std::size_t i = 1; i < path.size(); ++i)
        {
            float vDist = fabs(path[i].getZ() - path[i - 1].getZ());
            float hDist = path[i].fDist(path[i - 1]);
            if (vDist > 10 && (hDist == 0 || vDist / hDist > 2))
            {
                canPath = false;
                break;
            }
        }
    }

    returnNodePath->setPath(path);
    returnNodePath->setComplete(canPath);

    TravelNodePath* backNodePath; //Get/Build the reverse path.

    if (!endNode->hasPathTo(this))
        backNodePath = endNode->buildPath(this, bot, postProcess);
    else
        backNodePath = endNode->GetPathTo(this);

    if (!canPath)
    {
        std::vector<WorldPosition> backPath = backNodePath->GetPath();

        if (backPath.size())
        {
            if (backNodePath->getComplete()) //Reverse works so use that.
            {
                //MANGOS_ASSERT(startPos.isPathTo(backPath));
                std::reverse(backPath.begin(), backPath.end());
                path = backPath;
                canPath = backNodePath->getComplete();
            }
            else if (!path.empty() && path.back().distance(backPath.back()) < 5.0f) //Both paths are nearly touching. Make a jump.
            {
                std::reverse(backPath.begin(), backPath.end());
                path.insert(path.end(), backPath.begin(), backPath.end());
                canPath = true;
            }
        }
    }

    returnNodePath->setPath(path);
    returnNodePath->setComplete(canPath);

    if (canPath && !hasLinkTo(endNode))
        setLinkTo(endNode);

    if (!returnNodePath->GetCalculated())
    {
        returnNodePath->calculateCost(!postProcess);
    }

    return returnNodePath;
}


//Generic routine to remove references to nodes.
void TravelNode::removeLinkTo(TravelNode* node, bool removePaths) {

    if (node) //Unlink this specific node
    {
        if (removePaths)
            paths.erase(node);

        links.erase(node);
        routes.erase(node);
    }
    else { //Remove all references to this node.
        for (auto& other : sTravelNodeMap.GetNodes())
        {
            if (other == this)
                continue;
            other->removeLinkTo(this, removePaths);
        }
        links.clear();
        paths.clear();
        routes.clear();
    }
}

std::vector<TravelNode*> TravelNode::getNodeMap(bool importantOnly, std::vector<TravelNode*> ignoreNodes, bool mapOnly)
{
    TortoiseBots::perfguard::ScopedStep perfWork("travel");
    // Reachability counts only the links the A* may take: a goal that only a zeppelin or a taxi reaches is not a route here,
    // so hasRouteTo refuses it before the A* expands the start continent's graph for nothing
    // (ai/playerbot/policy/travel/TravelGraphPolicy.h).
    return ai::travel_graph::CollectReachable<TravelNode*>(this, importantOnly, ignoreNodes, mapOnly,
        [](TravelNode* node) -> std::unordered_map<TravelNode*, TravelNodePath*> const& { return *node->GetLinks(); },
        [](TravelNode* node) { return node->GetMapId(); },
        [](TravelNode* node) { return node->IsImportant(); },
        [](TravelNodePath* path)
        {
            return ai::travel_graph::LinkUsableOnForever(uint8(path->getPathType()));
        },
        [](TravelNode* current, TravelNode* next, TravelNodePath* path)
        {
            bool const currentExcluded = current->isExcludedZone();
            bool const nextExcluded = next->isExcludedZone();
            if (!ai::travel_zone::MayEnter(currentExcluded, nextExcluded))
                return false;

            // Matching the A*: an unlisted custom vehicle is no edge, except
            // that a bot already inside an excluded zone may ride it out.
            if (path->getPathType() == TravelNodePathType::transport &&
                !ai::travel_zone::TransportAllowed(path->getPathObject(), sPlayerbotAIConfig.allowedCustomTransportEntries))
                return currentExcluded && !nextExcluded;
            return true;
        });
}

bool TravelNode::isUselessLink(TravelNode* farNode)
{
    if (getPathTo(farNode)->getPathType() != TravelNodePathType::walk)
        return false;

    float farLength;
    TravelNodePath* farPath = nullptr;
    if (hasLinkTo(farNode))
    {
        farPath = getPathTo(farNode);
        farLength = farPath->getDistance();

        if (uint32 areaTriggerId = getAreaTriggerId()) //If area triggers are linked to a nearby exit remove all other links.
        {
            bool farIsTarget = farNode->IsAreaTriggerTarget();

            for (auto& link : *getLinks())
            {
                TravelNode* nearNode = link.first;

                if (farNode == nearNode)
                    continue;

                if (farNode->GetMapId() != nearNode->GetMapId())
                    continue;

                WorldPosition nearPos = *nearNode->getPosition();
                float nearLength = link.second->getDistance();

                if (!farIsTarget && nearNode->IsAreaTriggerTarget() && nearLength < 20.0f)
                    return true;
            }
        }
    }
    else
        farLength = getDistance(farNode);

    for (auto& link : *getLinks())
    {
        TravelNode* nearNode = link.first;
        WorldPosition nearPos = *nearNode->getPosition();
        float nearLength = link.second->getDistance();

        if (farNode == nearNode)
            continue;

        if (farNode->hasLinkTo(this) && !nearNode->hasLinkTo(this))
            continue;

        if (nearNode->GetAreaTriggerId()) //This node might get removed later, can not use it as a faster route.
            continue;

        if (nearNode->hasLinkTo(farNode))
        {
            //Is it quicker to go past second node to reach first node instead of going directly?
            if (nearLength + nearNode->linkDistanceTo(farNode) < farLength * 1.1)
                return true;

            //Does the path come across the nearby node.
            if (farPath)
                if (nearPos.closestSq(farPath->GetPath()).distance(nearPos) < INTERACTION_DISTANCE)
                    return true;
        }
        else
        {
            if (!nearNode->hasRouteTo(farNode, true))
                continue;

            if (nearNode->GetAreaTriggerId()) //This node might get removed later, can not use it as a faster route.
                continue;

            TravelNodeRoute route = sTravelNodeMap.GetRoute(nearNode, farNode, nullptr);

            if (route.isEmpty())
                continue;

            if (route.hasNode(this))
                continue;

            //Is it quicker to go past second (and multiple) nodes to reach the first node instead of going directly?
            if (nearLength + route.GetTotalDistance() < farLength * 1.1)
                return true;
        }
    }

    return false;
}

bool TravelNode::cropUselessLinks()
{
    bool hasRemoved = false;

    for (auto& firstLink : *getPaths())
    {
        TravelNode* farNode = firstLink.first;
        if (this->hasLinkTo(farNode) && this->IsUselessLink(farNode))
        {
            this->removeLinkTo(farNode, false);
            farNode->removeLinkTo(this, false);
            hasRemoved = true;

            if (sPlayerbotAIConfig.hasLog("crop.csv"))
            {
                std::ostringstream out;
                out << getName() << ",";
                out << farNode->GetName() << ",";
                WorldPosition().printWKT({ *getPosition(),*farNode->getPosition() },out,1);
                out << std::fixed;

                sPlayerbotAIConfig.log("crop.csv", out.str().c_str());
            }
        }
        if (farNode->hasLinkTo(this) && farNode->IsUselessLink(this))
        {
            farNode->removeLinkTo(this, false);
            this->removeLinkTo(farNode, false);
            hasRemoved = true;

            if (sPlayerbotAIConfig.hasLog("crop.csv"))
            {
                std::ostringstream out;
                out << getName() << ",";
                out << farNode->GetName() << ",";
                WorldPosition().printWKT({ *getPosition(),*farNode->getPosition() }, out,1);
                out << std::fixed;

                sPlayerbotAIConfig.log("crop.csv", out.str().c_str());
            }
        }
    }

    return hasRemoved;

    /*

    //vector<std::pair<TravelNode*, TravelNode*>> toRemove;
    for (auto& firstLink : getLinks())
    {


        TravelNode* firstNode = firstLink.first;
        float firstLength = firstLink.second.getDistance();
        for (auto& secondLink : getLinks())
        {
            TravelNode* secondNode = secondLink.first;
            float secondLength = secondLink.second.getDistance();

            if (firstNode == secondNode)
                continue;

            if (std::find(toRemove.begin(), toRemove.end(), [firstNode, secondNode](std::pair<TravelNode*, TravelNode*> pair) {return pair.first == firstNode || pair.first == secondNode;}) != toRemove.end())
                continue;

            if (firstNode->hasLinkTo(secondNode))
            {
                //Is it quicker to go past first node to reach second node instead of going directly?
                if (firstLength + firstNode->linkLengthTo(secondNode) < secondLength * 1.1)
                {
                    if (secondNode->hasLinkTo(this) && !firstNode->hasLinkTo(this))
                        continue;

                    toRemove.push_back(make_pair(this, secondNode));
                }
            }
            else
            {
                TravelNodeRoute route = sTravelNodeMap.GetRoute(firstNode, secondNode, false);

                if (route.isEmpty())
                    continue;

                if (route.hasNode(this))
                    continue;

                //Is it quicker to go past first (and multiple) nodes to reach the second node instead of going directly?
                if (firstLength + route.GetLength() < secondLength * 1.1)
                {
                    if (secondNode->hasLinkTo(this) && !firstNode->hasLinkTo(this))
                        continue;

                    toRemove.push_back(make_pair(this, secondNode));
                }
            }
        }

        //Reverse cleanup. This is needed when we add a node in an existing map.
        if (firstNode->hasLinkTo(this))
        {
            firstLength = firstNode->GetPathTo(this)->getDistance();

            for (auto& secondLink : firstNode->GetLinks())
            {
                TravelNode* secondNode = secondLink.first;
                float secondLength = secondLink.second.getDistance();

                if (this == secondNode)
                    continue;

                if (std::find(toRemove.begin(), toRemove.end(), [firstNode, secondNode](std::pair<TravelNode*, TravelNode*> pair) {return pair.first == firstNode || pair.first == secondNode; }) != toRemove.end())
                    continue;

                if (firstNode->hasLinkTo(secondNode))
                {
                    //Is it quicker to go past first node to reach second node instead of going directly?
                    if (firstLength + firstNode->linkLengthTo(secondNode) < secondLength * 1.1)
                    {
                        if (secondNode->hasLinkTo(this) && !firstNode->hasLinkTo(this))
                            continue;

                        toRemove.push_back(make_pair(this, secondNode));
                    }
                }
                else
                {
                    TravelNodeRoute route = sTravelNodeMap.GetRoute(firstNode, secondNode, false);

                    if (route.isEmpty())
                        continue;

                    if (route.hasNode(this))
                        continue;

                    //Is it quicker to go past first (and multiple) nodes to reach the second node instead of going directly?
                    if (firstLength + route.GetLength() < secondLength * 1.1)
                    {
                        if (secondNode->hasLinkTo(this) && !firstNode->hasLinkTo(this))
                            continue;

                        toRemove.push_back(make_pair(this, secondNode));
                    }
                }
            }
        }

    }

    for (auto& nodePair : toRemove)
        nodePair.first->unlinkNode(nodePair.second, false);
        */
}

bool TravelNode::isEqual(TravelNode* compareNode)
{
    if (!hasLinkTo(compareNode))
        return false;

    if (!compareNode->hasLinkTo(this))
        return false;

    for (auto& node : sTravelNodeMap.GetNodes())
    {
        if (node == this || node == compareNode)
            continue;

        if (node->hasLinkTo(this) != node->hasLinkTo(compareNode))
            return false;

        if (hasLinkTo(node) != compareNode->hasLinkTo(node))
            return false;
    }

    return true;
}

void TravelNode::print(bool printFailed)
{
    WorldPosition* startPosition = getPosition();

    uint32 mapSize = getNodeMap(true).size();

    std::ostringstream out;
    std::string name = getName();
    name.erase(remove(name.begin(), name.end(), '\"'), name.end());
    out << name.c_str() << ",";
    out << std::fixed << std::setprecision(2);
    point.printWKT(out);
    out << getZ() << ",";
    out << getO() << ",";
    out << (isImportant() ? 1 : 0) << ",";
    out << mapSize;

    sPlayerbotAIConfig.log("travelNodes.csv", out.str().c_str());

    std::vector<WorldPosition> ppath;

    for (auto& endNode : sTravelNodeMap.GetNodes())
    {
        if (endNode == this)
            continue;

        if (!hasPathTo(endNode))
            continue;

        TravelNodePath* path = getPathTo(endNode);

        if (!hasLinkTo(endNode) && urand(0, 20) && !printFailed)
            continue;

        ppath = path->GetPath();

        if (ppath.size() < 2 && hasLinkTo(endNode))
        {
            ppath.push_back(point);
            ppath.push_back(*endNode->getPosition());
        }

        if (ppath.size() > 1)
        {
            std::ostringstream out;

            uint32 pathType = 1;
            if (!hasLinkTo(endNode) && !path->getComplete())
                pathType = 0;
            else if (path->getPathType() == TravelNodePathType::transport)
                pathType = 2;
            else if (path->getPathType() == TravelNodePathType::areaTrigger && getMapId() == endNode->GetMapId())
                pathType = 3;
            else if (path->getPathType() == TravelNodePathType::areaTrigger)
                pathType = 4;
            else if (path->getPathType() == TravelNodePathType::flightPath)
                pathType = 5;
            else if (!hasLinkTo(endNode))
                pathType = 6;
            else if (path->getPathType() == TravelNodePathType::staticPortal)
                pathType = 7;

            out << pathType << ",";
            out << std::fixed << std::setprecision(2);
            point.printWKT(ppath, out, 1);
            out << path->getPathObject() << ",";
            out << path->getDistance() << ",";
            out << path->GetCost() << ",";
            out << (path->getComplete() ? 0 : 1) << ",";
            out << std::to_string(path->GetMaxLevelCreature()[0])<< ",";
            out << std::to_string(path->GetMaxLevelCreature()[1]) << ",";
            out << std::to_string(path->GetMaxLevelCreature()[2]) << ",";

            name = getName();
            name.erase(remove(name.begin(), name.end(), '\"'), name.end());
            out << name.c_str() << ",";

            name = endNode->GetName();
            name.erase(remove(name.begin(), name.end(), '\"'), name.end());
            out << name.c_str();

            sPlayerbotAIConfig.log("travelPaths.csv", out.str().c_str());
        }
    }
}

bool TravelPath::cutTo(PathNodePoint point, bool including)
{
    auto it = std::find(fullPath.begin(), fullPath.end(), point);

    if (it != fullPath.end())
    {
        auto cutIt = including ? std::next(it) : it;

        // A cut between the two points of one flight would leave half a
        // flight; the inherited ASSERT took the world server down (round 15,
        // SIGSEGV). Keep the flight whole: cut before its first point instead.
        while (cutIt != fullPath.begin() && cutIt != fullPath.end() &&
            std::prev(cutIt)->type == PathNodeType::NODE_FLIGHTPATH &&
            cutIt->type == PathNodeType::NODE_FLIGHTPATH && cutIt->entry == std::prev(cutIt)->entry)
            --cutIt;


        fullPath.erase(fullPath.begin(), cutIt);
        return true;
    }

    return false;
}

//Attempts to move ahead of the path.
void TravelPath::makeShortCut(WorldPosition startPos, float maxDist, Unit* bot)
{
    if (getPath().empty())
        return;

    float maxDistSq = maxDist * maxDist;
    float minDist = -1;
    float totalDist = fullPath.begin()->point.sqDistance(startPos);
    std::vector<PathNodePoint> newPath;
    WorldPosition firstNode;

    for (auto& p : fullPath) //cycle over the full path
    {
        //if (p.point.GetMapId() != startPos.GetMapId())
        //    continue;

        if (p.point.GetMapId() == startPos.GetMapId() && p.isWalkable())
        {
            float curDist = p.point.sqDistance(startPos);

            if (&p != &fullPath.front())
                totalDist += p.point.sqDistance(std::prev(&p)->point);

            if (curDist < sPlayerbotAIConfig.tooCloseDistance * sPlayerbotAIConfig.tooCloseDistance) //We are on the path. This is a good starting point
            {
                minDist = curDist;
                totalDist = curDist;
                newPath.clear();
            }

            if (p.type != PathNodeType::NODE_PREPATH) //Only look at the part after the first node and in the same map.
            {
                if (!firstNode)
                    firstNode = p.point;

                if (minDist == -1 || curDist < minDist || (curDist < maxDistSq && curDist < totalDist / 2)) //Start building from the last closest point or a point that is close but far on the path.
                {
                    minDist = curDist;
                    totalDist = curDist;
                    newPath.clear();
                }
            }
        }

        newPath.push_back(p);
    }

    if (newPath.empty() || minDist > maxDistSq || newPath.front().point.GetMapId() != startPos.GetMapId())
    {
        clear();
        return;
    }

    WorldPosition beginPos = newPath.begin()->point;

    //The old path seems to be the best.
    if (newPath.front() == fullPath.front() || beginPos.distance(firstNode) < sPlayerbotAIConfig.tooCloseDistance)
        return;

    //We are (nearly) on the new path. Just follow the rest.
    if (beginPos.distance(startPos) < sPlayerbotAIConfig.tooCloseDistance)
    {
        fullPath = newPath;
        return;
    }

    // The route is walked as one spline from the bot's position, so a join
    // point with no real path to it would be reached in a straight line.
    // Drop the route instead; the caller plans a new one.
    std::vector<WorldPosition> toPath = startPos.GetPathTo(beginPos, bot);
    if (!beginPos.isPathTo(toPath, 3.0f, 5.0f))
    {
        clear();
        return;
    }

    //Move to the new path and continue.
    fullPath.clear();
    addPath(toPath);
    addPath(newPath);

    return;
}

bool TravelPath::shouldMoveToNextPoint(WorldPosition startPos, std::vector<PathNodePoint>::iterator beg, std::vector<PathNodePoint>::iterator ed, std::vector<PathNodePoint>::iterator p, float& moveDist, float maxDist)
{
    if (p == ed) //We are the end. Stop now.
        return false;

    auto nextP = std::next(p);

    // Fix assertion fail due to nextP to be invalidate
    if (nextP == ed) //We are the end. Stop now.
        return false;

    //We are moving to a area trigger node and want to move to the next teleport node.
    if (p->type == PathNodeType::NODE_AREA_TRIGGER && nextP->type == PathNodeType::NODE_AREA_TRIGGER && p->entry == nextP->entry)
    {
        return false; //Move to teleport and activate area trigger.
    }

    //We are moving to a area trigger node and want to move to the next teleport node.
    if (p->type == PathNodeType::NODE_STATIC_PORTAL && nextP->type == PathNodeType::NODE_STATIC_PORTAL && p->entry == nextP->entry)
    {
        return false; //Move to teleport and activate area trigger.
    }

    //We are using a hearthstone.
    if (p->type == PathNodeType::NODE_TELEPORT && nextP->type == PathNodeType::NODE_TELEPORT && p->entry == nextP->entry)
    {
        return false; //Use the teleport
    }

    //We are almost at a transport node. Move to the node before this.
    if (nextP->type == PathNodeType::NODE_TRANSPORT && nextP->entry)
    {
        return false;
    }

    //We are moving to a transport node.
    if (p->type == PathNodeType::NODE_TRANSPORT && p->entry)
    {
        if (nextP->type != PathNodeType::NODE_TRANSPORT && p != beg && std::prev(p)->type != PathNodeType::NODE_TRANSPORT) //We are not using the transport. Skip it.
            return true;

        return false; //Teleport to exit of transport.
    }

    //We are moving to a flightpath and want to fly.
    if (p->type == PathNodeType::NODE_FLIGHTPATH && nextP->type == PathNodeType::NODE_FLIGHTPATH)
    {
        return false;
    }

    float nextMove = p->point.distance(nextP->point);

    if (p->point.GetMapId() != startPos.GetMapId() || ((moveDist + nextMove > maxDist || startPos.distance(nextP->point) > maxDist) && moveDist > 0))
    {
        return false;
    }

    moveDist += nextMove;

    return true;
}

//Next position to move to
std::vector<PathNodePoint>::iterator TravelPath::getNextPoint(WorldPosition startPos, float maxDist, bool onTransport)
{
    float minDist = FLT_MAX;
    auto startP = fullPath.begin();

    if (!onTransport)
    {
        //Get the closest point on the path to start from.
        for (auto p = startP; p != fullPath.end(); p++)
        {
            if (p->point.GetMapId() != startPos.GetMapId())
                continue;

            float curDist = p->point.distance(startPos);

            if (!p->IsWalkable())
                continue;

            if (curDist <= minDist)
            {
                minDist = curDist;
                startP = p;
            }
        }
    }

    if (startP == fullPath.end())
        return startP;

    float moveDist = startP->point.distance(startPos);

    //Move as far as we are allowed
    for (auto p = startP; p != fullPath.end(); p++)
    {
        if (shouldMoveToNextPoint(startPos, fullPath.begin(), fullPath.end(), p, moveDist, maxDist))
            continue;

        startP = p;

        break;
    }

    if (startP == fullPath.end() || !startP->IsWalkable())
        return startP;

    auto nextP = std::next(startP);

    if (nextP == fullPath.end())
        return startP;

    //If startPos is between startP and nextP we want to move to NextP instead.
    float project = startPos.projectOnSegment(startP->point, nextP->point);
    if (project > 0.0f && project < 1.0f)
        return nextP;

    return startP;
}

bool TravelPath::UpcommingSpecialMovement(WorldPosition startPos, float maxDist, bool onTransport)
{
    if (getPath().empty())
        return false;

    auto startP = getNextPoint(startPos, maxDist, onTransport);

    auto prevP = startP, nextP = startP;
    if (startP != fullPath.begin())
        prevP = std::prev(prevP);
    if (std::next(nextP) != fullPath.end())
        nextP = std::next(nextP);

    //We are moving towards a teleport. Move to portal an activate area trigger
    if (startP->type == PathNodeType::NODE_AREA_TRIGGER)
    {
        // ForeverCore has no static zone test for a DBC AreaTriggerEntry: the path keeps walking and the core teleports the
        // bot when it crosses the trigger. The trigger is no special movement point here.
        return false;
    }

    //We are moving towards a static portal. Move to portal and use it.
    if (startP->type == PathNodeType::NODE_STATIC_PORTAL && startPos.distance(startP->point) < INTERACTION_DISTANCE)
    {
        cutTo(*startP, false);

        return true;
    }

    //We are at the cast point of a hearthstone/teleport pair: keep it as the front so
    //HandleSpecialMovement sees the landing point next. Cutting to nextP here left the
    //landing point first and every tick declined the leg (live: mages stepping 50 yd per
    //10 s toward the far side of an 11,000 yd teleport route).
    if (startP->type == PathNodeType::NODE_TELEPORT && nextP->type == PathNodeType::NODE_TELEPORT && startP->entry == nextP->entry)
    {
        cutTo(*startP, false);
        return true;
    }

    //We are using a hearthstone
    if (nextP->type == PathNodeType::NODE_TELEPORT)
    {
        cutTo(*nextP, false);
        return true;
    }

    //We are moving towards a flight path. Move to flight master and activate flight path.
    if (startP->type == PathNodeType::NODE_FLIGHTPATH && startPos.distance(startP->point) < INTERACTION_DISTANCE)
    {
        cutTo(*startP, false);
        return true;
    }

    //Walk on / teleport to transport.
    if (sPlayerbotAIConfig.transportTeleportType < 2 && startP->type == PathNodeType::NODE_TRANSPORT)
    {
        uint32 entry = nextP->entry;

        if (!onTransport)
        {
            cutTo(*prevP, false); //Previous point = dock, startP = where transport will stop.
            return true;
        }

        for (auto p = startP; p != fullPath.end(); p++) //Move along the transport path to the end of the boat ride.
        {
            if (p->type != PathNodeType::NODE_TRANSPORT || (p->entry && p->entry != entry))
            {
                cutTo(*p, false); //PrevP = where transport will stop, startP = dock where we want to walk to.
                return true;
            }

            prevP = p;
        }
    }

    //Teleport to end of transport.
    if (sPlayerbotAIConfig.transportTeleportType == 2 && nextP->type == PathNodeType::NODE_TRANSPORT)
    {
        for (auto p = startP + 1; p != fullPath.end(); p++) //Move along the transport path to the end of the boat ride.
        {
            if (p->type != PathNodeType::NODE_TRANSPORT)
            {
                cutTo(*prevP, false); //PrevP = where transport will stop, startP = dock where we want to walk to.
                return true;
            }
        }
    }

    return false;
}

void TravelPath::ClipPath(PlayerbotAI* ai, Unit* mover, bool ignoreEnemyTargets, PackHoldResult* packHold)
{
    auto startP = getNextPoint(mover, 0.0f, false);

    cutTo(*startP, false);

    if (startP == fullPath.end())
        return;

    AiObjectContext* context = ai->GetAiObjectContext();
    std::list<ObjectGuid> targets;
    if (!ai->IsStateActive(BotState::BOT_STATE_COMBAT) && !ai->GetBot()->isDead() && !ignoreEnemyTargets)
        targets = AI_VALUE_LAZY(std::list<ObjectGuid>, "possible attack targets");

    std::list<HazardPosition> hazards = AI_VALUE(std::list<HazardPosition>, "hazards");

    auto endP = fullPath.end();
    auto prevP = fullPath.begin();

    for (auto p = fullPath.begin(); p != fullPath.end(); p++)
    {
        for (auto& targetGuid : targets)
        {
            if (!targetGuid.IsCreature())
                continue;

            Unit* unit = ai->GetUnit(targetGuid);
            if (!unit || unit->isDead())
                continue;

            if (unit->GetLevel() > mover->GetLevel() + 5)
                continue;

            float range = unit->GetCombatReach();
            if (WorldPosition(unit).sqDistance(p->point) > range * range)
                continue;

            if (!unit->IsHostileTo(mover) || !unit->IsWithinLOSInMap(mover))
                continue;

            endP = p;
            break;
        }

        if (endP != fullPath.end())
            break;

        for (const HazardPosition& hazard : hazards)
        {
            const WorldPosition& hazardPosition = hazard.first;
            const float hazardRange = hazard.second;
            const float distance = p->point.sqDistance(hazardPosition);
            if (distance <= hazardRange * hazardRange)
            {

                endP = p;
                break;
            }
        }

        if (endP != fullPath.end())
            break;

        if (p->point.sqDistance(fullPath.begin()->point) > sPlayerbotAIConfig.reactDistance * sPlayerbotAIConfig.reactDistance)
            endP = p;
        else if (!p->IsWalkable())
            endP = p;
        else if (prevP != fullPath.begin() && p->point.sqDistance(prevP->point) > 125)
        {
            // Navmesh legs regularly space waypoints wider than ~11 yd; only a gap
            // after the window start means a broken route. The first hop may simply
            // start sparse, and cutting there left a single point that the dispatch
            // below could not launch.
            endP = prevP;
        }


        if (endP != fullPath.end())
            break;



        prevP = p;
    }

    if (endP != fullPath.end())
        fullPath.erase(std::next(endP), fullPath.end());

    if (packHold)
        ClipBeforePack(ai, mover, ignoreEnemyTargets, *packHold);
}

// Dungeon "hold before a pack" follow (AiPlayerbot.DungeonFollowHoldBeforePacks):
// end the route just outside the aggro radius (Creature::GetAttackDistance) of the
// first unpulled hostile creature it passes. The melee-reach clip above only stops
// a bot once it is already in the pack. Reads the cached "possible targets" list
// (recalculated at most once a second by its own cache; the pull and step-out code
// read the same list), so this adds no grid search of its own.
void TravelPath::ClipBeforePack(PlayerbotAI* ai, Unit* mover, bool ignoreEnemyTargets, PackHoldResult& packHold)
{
    bool const reuseTargets = packHold.reuseTargets;
    packHold = PackHoldResult();
    packHold.reuseTargets = reuseTargets;

    if (fullPath.empty() || ignoreEnemyTargets || !mover->IsAlive())
        return;

    // A bot in the combat engine only to join its leader's fight is not in
    // core combat yet; its follow route still stops for an unpulled pack it
    // would actually pull.
    if (mover->IsInCombat())
        return;

    AiObjectContext* context = ai->GetAiObjectContext();
    // Standing at a hold point the resume check only needs the cached GUIDs
    // (dead, gone or pulled shows on the units themselves); refresh the list
    // only while walking, where a new pack can come into sight.
    std::list<ObjectGuid> nearby = reuseTargets ? AI_VALUE_LAZY(std::list<ObjectGuid>, "possible targets")
                                                : AI_VALUE(std::list<ObjectGuid>, "possible targets");
    if (nearby.empty())
        return;

    std::vector<FollowHoldPack> packs;
    std::vector<ObjectGuid> packGuids;
    for (ObjectGuid const& guid : nearby)
    {
        if (!guid.IsCreature())
            continue;

        Unit* unit = ai->GetUnit(guid);
        Creature* creature = unit ? unit->ToCreature() : nullptr;
        if (!creature || !creature->IsAlive())
            continue;

        // Already fighting someone (the leader's own fight, a pet, an escort,
        // another member: the gate keeps the bot out of combat). Not held for: in a
        // dungeon such a creature also pulls a passer-by, but that fight is
        // already on and the bot joining it is acceptable.
        if (creature->IsInCombat() || creature->GetVictim())
            continue;

        if (!creature->IsHostileTo(mover) || !creature->CanStartAttack(mover, false))
            continue;

        float const radius = creature->GetAttackDistance(mover);
        if (radius <= 0.0f)
            continue;

        // Core vertical gate: GetDistanceZ(who) > CREATURE_Z_ATTACK_RANGE, where
        // GetDistanceZ subtracts both bounding radii, so the band is 3 yd plus both.
        float const zRange = creature->CanFly() ? 0.0f :
            kDungeonFollowHoldZRangeYd + creature->GetBoundingRadius() + mover->GetBoundingRadius();
        packs.push_back(FollowHoldPack{ creature->GetPositionX(), creature->GetPositionY(), creature->GetPositionZ(),
            radius, zRange });
        packGuids.push_back(guid);
    }

    if (packs.empty())
        return;

    // route[0] is where the bot stands; route[k] is fullPath[k - 1]. Only the
    // walkable part counts (the clip above already ends the route at the first
    // special node).
    std::vector<FollowHoldPoint> route;
    route.reserve(fullPath.size() + 1);
    route.push_back(FollowHoldPoint{ mover->GetPositionX(), mover->GetPositionY(), mover->GetPositionZ() });
    for (PathNodePoint const& p : fullPath)
    {
        if (!p.IsWalkable())
            break;
        route.push_back(FollowHoldPoint{ p.point.getX(), p.point.getY(), p.point.getZ() });
    }

    FollowHoldResult const hold = FindFollowHoldPoint(route.data(), route.size(), packs.data(), packs.size(),
        kDungeonFollowHoldMarginYd);
    if (!hold.hold)
        return;

    WorldPosition const holdPoint(mover->GetMapId(), hold.point.x, hold.point.y, hold.point.z);

    packHold.hold = true;
    packHold.pack = packGuids[hold.pack];
    packHold.point = holdPoint;

    // Keep the points before the hold segment, then end on the hold point.
    // Already standing on it: leave nothing to walk.
    fullPath.erase(fullPath.begin() + hold.segment, fullPath.end());
    if (hold.segment == 0 && WorldPosition(mover).distance(holdPoint) < 1.0f)
        return;

    // The hold point can coincide with the last kept waypoint (the route turns
    // into the radius right there); a repeated point is not a step.
    if (!fullPath.empty() && fullPath.back().point.distance(holdPoint) < 0.5f)
        return;

    fullPath.push_back(PathNodePoint{ holdPoint, PathNodeType::NODE_PATH, 0 });
}

std::ostringstream TravelPath::print()
{
    std::ostringstream out;

    out << sPlayerbotAIConfig.GetTimestampStr();
    out << "+00," << "1,";
    out << std::fixed;

    WorldPosition().printWKT(getPointPath(), out, 1);

    return out;
}

float TravelNodeRoute::getTotalDistance()
{
    float totalLength = 0;
    for (size_t i = 1; i < nodes.size(); i++)
    {
        totalLength += nodes[i - 1]->linkDistanceTo(nodes[i]);
    }

    return totalLength;
}

TravelPath TravelNodeRoute::buildPath(std::vector<WorldPosition> pathToStart, std::vector<WorldPosition> pathToEnd, Unit* bot)
{
    TravelPath travelPath;

    Unit* botForPath = bot;

    if (!pathToStart.empty()) //From start position to start of path.
    {
        travelPath.addPath(pathToStart, PathNodeType::NODE_PREPATH);
    }

    TravelNode* prevNode = nullptr;
    for (auto& node : nodes)
    {
        if (prevNode)
        {
            TravelNodePath* nodePath = nullptr;
            if (prevNode->hasPathTo(node))  //Get the path to the next node if it exists.
                nodePath = prevNode->GetPathTo(node);

            if (!nodePath || !nodePath->getComplete()) //Build the path to the next node if it doesn't exist.
            {
                if (!prevNode->IsTransport())
                    nodePath = prevNode->buildPath(node, botForPath);
                else //For transports we have no proper path since the node is in air/water. Instead we build a reverse path and follow that.
                {
                    node->buildPath(prevNode, botForPath); //Reverse build to get proper path.
                    nodePath = prevNode->GetPathTo(node);
                }
            }

            TravelNodePath returnNodePath;

            if (!nodePath || !nodePath->getComplete()) //It looks like we can't properly path to our node. Make a temporary reverse path and see if that works instead.
            {
                returnNodePath = *node->buildPath(prevNode, botForPath); //Build reverse path and save it to a temporary variable.
                std::vector<WorldPosition> path = returnNodePath.GetPath();
                reverse(path.begin(), path.end()); //Reverse the path
                returnNodePath.setPath(path);
                nodePath = &returnNodePath;
            }

            if (!nodePath || !nodePath->getComplete()) //If we can not build a path just try to move to the node.
            {
                travelPath.addPoint(*prevNode->getPosition(), PathNodeType::NODE_NODE);
            }
            else if (nodePath->getPathType() == TravelNodePathType::areaTrigger) //Teleport to next node.
            {
                travelPath.addPoint(*prevNode->getPosition(), PathNodeType::NODE_AREA_TRIGGER, nodePath->getPathObject()); //Entry point
                travelPath.addPoint(*node->getPosition(), PathNodeType::NODE_AREA_TRIGGER, nodePath->getPathObject());     //Exit point
            }
            else if (nodePath->getPathType() == TravelNodePathType::staticPortal) //Teleport to next node.
            {
                travelPath.addPoint(*prevNode->getPosition(), PathNodeType::NODE_STATIC_PORTAL, nodePath->getPathObject()); //Entry point
                travelPath.addPoint(*node->getPosition(), PathNodeType::NODE_STATIC_PORTAL, nodePath->getPathObject());     //Exit point
            }
            else if (nodePath->getPathType() == TravelNodePathType::transport) //Move onto transport
            {
                travelPath.addPath(nodePath->GetPath(), PathNodeType::NODE_TRANSPORT, nodePath->getPathObject());
                //travelPath.addPoint(*prevNode->getPosition(), PathNodeType::NODE_TRANSPORT, nodePath->getPathObject()); //Departure point
                //travelPath.addPoint(*node->getPosition(), PathNodeType::NODE_TRANSPORT, nodePath->getPathObject());     //Arrival point
            }
            else if (nodePath->getPathType() == TravelNodePathType::flightPath) //Use the flightpath
            {
                travelPath.addPath(nodePath->GetPath(), PathNodeType::NODE_FLIGHTPATH, nodePath->getPathObject());
                //travelPath.addPoint(*prevNode->getPosition(), PathNodeType::NODE_FLIGHTPATH, nodePath->getPathObject()); //Departure point
                //travelPath.addPoint(*node->getPosition(), PathNodeType::NODE_FLIGHTPATH, nodePath->getPathObject());     //Arrival point
            }
            else if (nodePath->getPathType() == TravelNodePathType::teleportSpell)
            {
                travelPath.addPoint(*prevNode->getPosition(), PathNodeType::NODE_TELEPORT, nodePath->getPathObject());
                travelPath.addPoint(*node->getPosition(), PathNodeType::NODE_TELEPORT, nodePath->getPathObject());
            }
            else
            {
                std::vector<WorldPosition> path = nodePath->GetPath();

                if (path.size() > 1 && node != nodes.back()) //Remove the last point since that will also be the start of the next path.
                    path.pop_back();

                if (path.size() > 1 && prevNode->IsPortal() && nodePath->getPathType() != TravelNodePathType::areaTrigger) //Do not move to the area trigger if we don't plan to take the portal.
                    path.erase(path.begin());

                if (path.size() > 1 && prevNode->IsTransport() && nodePath->getPathType() != TravelNodePathType::transport) //Do not move to the transport if we aren't going to take it.
                    path.erase(path.begin());

                travelPath.addPath(path, PathNodeType::NODE_PATH);
            }
        }
        prevNode = node;
    }

    if (!pathToEnd.empty())
    {
        travelPath.addPath(pathToEnd, PathNodeType::NODE_PATH);
    }

    return travelPath;
}

std::ostringstream TravelNodeRoute::print()
{
    std::ostringstream out;

    out << sPlayerbotAIConfig.GetTimestampStr();
    out << "+00" << ",0," << "\"LINESTRING(";

    for (auto& node : nodes)
    {
        out << std::fixed << node->getPosition()->GetDisplayX() << " " << node->getPosition()->GetDisplayY() << ",";
    }

    out << ")\"";

    return out;
}

TravelNodeMap::TravelNodeMap(TravelNodeMap* baseMap)
{
    TravelNode* newNode;

    baseMap->m_nMapMtx.lock_shared();

    for (auto& node : baseMap->GetNodes())
    {
        addNode(*node->getPosition(), node->GetName(), node->IsImportant(), true, node->IsTransport(), node->GetTransportId());
    }

    for (auto& node : baseMap->GetNodes())
    {
        newNode = getNode(node);

        for (auto& path : *node->GetPaths())
        {
            TravelNode* endNode = getNode(path.first);

            newNode->setPathTo(endNode, path.second);
        }
    }

    baseMap->m_nMapMtx.unlock_shared();
}

TravelNode* TravelNodeMap::addNode(WorldPosition pos, std::string preferedName, bool isImportant, bool checkDuplicate, bool transport, uint32 transportId)
{
    TravelNode* newNode;

    if (checkDuplicate)
    {
        newNode = getNode(pos, nullptr, 5.0f);
        if (newNode)
            return newNode;
    }

    std::string finalName = preferedName;

    if (!isImportant)
    {
        std::regex last_num("[[:digit:]]+$");
        finalName = std::regex_replace(finalName, last_num, "");
        uint32 nameCount = 1;

        for (auto& node : getNodes(pos))
        {
            if (node->GetName().find(preferedName + std::to_string(nameCount)) != std::string::npos)
                nameCount++;
        }

        if(nameCount)
            finalName += std::to_string(nameCount);
    }

    newNode = new TravelNode(pos, finalName, isImportant);

    m_nodes.push_back(newNode);
    m_map_nodes[pos.GetMapId()].push_back(newNode);

    // A new node can close a map's only off-map path (or add one): the isolation answers are per graph, not per map.
    {
        std::lock_guard<std::mutex> lock(m_exitMutex);
        m_mapIsolated.clear();
    }

    return newNode;
}

bool TravelNodeMap::IsMapIsolated(uint32 mapId)
{
    {
        std::lock_guard<std::mutex> lock(m_exitMutex);
        auto cached = m_mapIsolated.find(mapId);
        if (cached != m_mapIsolated.end())
            return cached->second;
    }

    bool isolated = false;
    {
        std::shared_lock<std::shared_timed_mutex> lock(m_nMapMtx);
        auto nodes = m_map_nodes.find(mapId);
        if (nodes != m_map_nodes.end() && !nodes->second.empty())
        {
            isolated = true;
            for (TravelNode* node : nodes->second)
            {
                for (auto const& link : *node->getLinks())
                {
                    if (link.first->getMapId() == mapId)
                        continue;
                    // A vehicle link only carries a bot that already has a destination on the far side; the reason a
                    // bot stands still on such a map is that its own search never offers one.
                    if (link.second->getPathType() == TravelNodePathType::transport)
                        continue;
                    isolated = false;
                    break;
                }
                if (!isolated)
                    break;
            }
        }
    }

    // The graph only grows at start-up: cache once it is complete, and recompute while generation is still planned.
    if (!gethasToGen())
    {
        std::lock_guard<std::mutex> lock(m_exitMutex);
        m_mapIsolated[mapId] = isolated;
    }
    return isolated;
}

void TravelNodeMap::buildPortalExits()
{
    // The destination depends only on the template entry, not on the spawn, so it is resolved once per entry.
    struct Destination
    {
        bool found = false;
        uint32 mapId = 0;
        float x = 0.0f, y = 0.0f, z = 0.0f, o = 0.0f;
    };

    std::unordered_map<uint32, Destination> byEntry;

    for (auto const& pair : sObjectMgr->GetAllGameObjectData())
    {
        GameObjectData const& spawn = pair.second;

        auto cached = byEntry.find(spawn.id);
        if (cached == byEntry.end())
        {
            Destination destination;

            GameObjectTemplate const* data = sObjectMgr->GetGameObjectTemplate(spawn.id);
            if (data && data->type == GAMEOBJECT_TYPE_SPELLCASTER)
            {
                SpellInfo const* spell = sSpellMgr->GetSpellInfo(data->spellCaster.spell, DIFFICULTY_NONE);
                if (spell && !spell->GetEffects().empty() && spell->GetEffects()[0].TriggerSpell)
                    spell = sSpellMgr->GetSpellInfo(spell->GetEffects()[0].TriggerSpell, DIFFICULTY_NONE);

                if (spell && spell->HasEffect(SPELL_EFFECT_TELEPORT_UNITS))
                {
                    if (SpellTargetPosition const* pos = sSpellMgr->GetSpellTargetPosition(spell->Id, EFFECT_0))
                    {
                        destination.found = true;
                        destination.mapId = pos->GetMapId();
                        destination.x = pos->GetPositionX();
                        destination.y = pos->GetPositionY();
                        destination.z = pos->GetPositionZ();
                        destination.o = pos->GetOrientation();
                    }
                }
            }

            cached = byEntry.emplace(spawn.id, destination).first;
        }

        if (!cached->second.found)
            continue;

        Destination const& destination = cached->second;

        TravelPortalExit exit;
        exit.entry = spawn.id;
        exit.mapId = spawn.mapId;
        exit.x = spawn.spawnPoint.GetPositionX();
        exit.y = spawn.spawnPoint.GetPositionY();
        exit.z = spawn.spawnPoint.GetPositionZ();
        exit.o = spawn.spawnPoint.GetOrientation();
        exit.destMapId = destination.mapId;
        exit.destX = destination.x;
        exit.destY = destination.y;
        exit.destZ = destination.z;
        exit.destO = destination.o;
        m_portalExits[spawn.mapId].push_back(exit);
    }
}

std::vector<TravelPortalExit> const& TravelNodeMap::GetPortalExits(uint32 mapId)
{
    static std::vector<TravelPortalExit> const none;

    std::lock_guard<std::mutex> lock(m_exitMutex);
    if (!m_portalExitsBuilt)
    {
        buildPortalExits();
        m_portalExitsBuilt = true;
    }

    auto exits = m_portalExits.find(mapId);
    return exits == m_portalExits.end() ? none : exits->second;
}

// Shared navmesh walk-leg cache for TravelNodeMap::getRoute (startPos -> node
// and node -> endPos, including water-surface retries and negative results).
// Node pointers are keyed directly, so removeNode() and loadNodeStore() clear
// the cache whenever nodes are deleted.
namespace
{
    std::mutex g_sharedWalkLegCacheMutex;
    ai::TravelWalkLegCache<std::vector<WorldPosition>> g_sharedWalkLegCache;

    bool LookupSharedWalkLeg(ai::TravelWalkLegKey const& key, std::int64_t nowSec,
        bool& reachableOut, std::vector<WorldPosition>& pathOut)
    {
        std::lock_guard<std::mutex> lock(g_sharedWalkLegCacheMutex);
        return g_sharedWalkLegCache.Lookup(key, nowSec, reachableOut, pathOut);
    }

    void StoreSharedWalkLeg(ai::TravelWalkLegKey const& key, bool reachable,
        std::vector<WorldPosition> path, std::int64_t nowSec)
    {
        std::lock_guard<std::mutex> lock(g_sharedWalkLegCacheMutex);
        g_sharedWalkLegCache.Store(key, reachable, std::move(path), nowSec);
    }

    void ClearSharedWalkLegCache()
    {
        std::lock_guard<std::mutex> lock(g_sharedWalkLegCacheMutex);
        g_sharedWalkLegCache.Clear();
    }
}

void TravelNodeMap::removeNode(TravelNode* node)
{
    if (!node || std::find(m_nodes.begin(), m_nodes.end(), node) == m_nodes.end())
        return;

    ClearSharedWalkLegCache();

    m_startNodes.erase(std::remove(m_startNodes.begin(), m_startNodes.end(), node), m_startNodes.end());

    node->removeLinkTo(NULL, true);

    uint32 mapId = node->GetMapId();

    for (auto& tnode : m_map_nodes[mapId])
    {
        if (tnode == node)
        {
            delete tnode;
            tnode = nullptr;
        }
    }

    for (auto& tnode : m_nodes)
    {
        if (tnode == node)
        {
            tnode = nullptr;
        }
    }

    m_nodes.erase(std::remove(m_nodes.begin(), m_nodes.end(), nullptr), m_nodes.end());
    m_map_nodes[mapId].erase(std::remove(m_map_nodes[mapId].begin(), m_map_nodes[mapId].end(), nullptr), m_map_nodes[mapId].end());
}

void TravelNodeMap::fullLinkNode(TravelNode* startNode, Unit* bot)
{
    WorldPosition* startPosition = startNode->getPosition();
    std::vector<TravelNode*> linkNodes = getNodes(*startPosition);

    for (auto& endNode : linkNodes)
    {
        if (endNode == startNode)
            continue;

        if (startNode->hasLinkTo(endNode))
            continue;

        startNode->buildPath(endNode, bot);
        endNode->buildPath(startNode, bot);
    }

    startNode->setLinked(true);
}

std::vector<TravelNode*> TravelNodeMap::getNodes(WorldPosition pos, float range, uint32 transportEntry)
{
    // Score each candidate once, then sort by the cached key. The old code
    // re-ran the portal-aware distance() (with a vector alloc per call) on
    // every comparison: O(n log n) portal-table walks instead of O(n).
    std::vector<std::pair<TravelNode*, float>> scored;
    scored.reserve(m_map_nodes[pos.GetMapId()].size());
    for (auto& node : m_map_nodes[pos.GetMapId()])
    {
        if (transportEntry && node->GetTransportId() != transportEntry)
            continue;

        float dist = node->getDistance(pos);

        if (range >= 0 && dist > range)
            continue;

        scored.emplace_back(node, dist * dist);
    }

    std::sort(scored.begin(), scored.end(), [](auto& i, auto& j) { return i.second < j.second; });

    std::vector<TravelNode*> retVec;
    retVec.reserve(scored.size());
    for (auto& [node, dist] : scored)
        retVec.push_back(node);

    return retVec;
}

TravelNode* TravelNodeMap::getNode(WorldPosition pos, std::vector<WorldPosition>& ppath, Unit* bot, float range)
{
    if (bot && !bot->IsInWorld())
        return NULL;

    uint32 c = 0;

    std::vector<TravelNode*> nodes = sTravelNodeMap.GetNodes(pos, range);
    for (auto& node : nodes)
    {
        if (!bot || pos.canPathTo(*node->getPosition(), bot))
            return node;

        c++;

        if (c > 5) //Max 5 attempts
            break;
    }

    return NULL;
}

TravelNodeRoute TravelNodeMap::getRoute(TravelNode* start, TravelNode* goal, Unit* unit)
{
    float unitSpeed = unit ? unit->GetSpeed(MOVE_RUN) : 7.0f;

    if (start == goal)
        return TravelNodeRoute();

    // A goal in an excluded zone is no route from outside; a bot already in
    // one may still move within it or leave.
    if (!ai::travel_zone::GoalAllowed(start->isExcludedZone(), goal->isExcludedZone()))
    {
        sLog.outDetail("TortoiseBots: Travel route to '%s' refused: its zone is excluded", goal->getName().c_str());
        return TravelNodeRoute();
    }

    //Basic A* algoritm
    std::unordered_map<TravelNode*, TravelNodeStub> m_stubs;

    TravelNodeStub* startStub = &m_stubs.insert(std::make_pair(start, TravelNodeStub(start))).first->second;

    TravelNodeStub* currentNode, * childNode;

    float f, g, h;

    // Open list: min-heap of (f at push time, stub), smallest f popped first.
    // Keys are copied into the entry, so a stub whose f improves later gets
    // a new entry and the old one stays valid heap data until it pops and is
    // skipped as stale (its stored f no longer matches the stub).
    typedef std::pair<float, TravelNodeStub*> OpenEntry;
    std::vector<OpenEntry> open;
    auto const openLess = [](OpenEntry const& i, OpenEntry const& j)
    {
        if (i.first != j.first)
            return i.first > j.first;
        return std::less<TravelNodeStub*>()(j.second, i.second); // deterministic tie-break
    };

    std::vector<TravelNode*> portNodes;
    // Where the per-bot teleport edges land: the only nodes outside `start` they can enter the static graph through.
    std::vector<TravelNode*> teleportLandings;

    // Everything the edge costs need to know about the bot, resolved once for
    // the whole search instead of on every edge.
    TravelCostContext costContext(unit);
    Player* bot = costContext.bot;

    // Parties share the route preference of their leader.
    uint32 routeSeed = 0;
    if (bot)
    {
        routeSeed = bot->GetGUID().GetCounter();
        if (Group* group = bot->GetGroup())
            routeSeed = group->GetLeaderGUID().GetCounter();
    }

    if (bot)
    {
        PlayerbotAI* ai = costContext.ai;
        if (ai)
        {
            AiObjectContext* context = ai->GetAiObjectContext();

            if (ai->HasCheat(BotCheatMask::gold))
                startStub->currentGold = 10000000;
            else {
                startStub->currentGold = 9999999;
                for (ObjectGuid guid : AI_VALUE(std::list<ObjectGuid>, "group members"))
                {
                    Player* player = ObjectAccessor::FindPlayer(guid);

                    if (!player)
                        continue;

                    if (!ai->IsGroupLeader() && player != bot)
                        continue;

                    if (!ai->IsSafe(player))
                    {
                        startStub->currentGold = 0;
                        continue;
                    }

                    if (!PlayerbotAIStorage::Instance().GetAI(player))
                        continue;

                    startStub->currentGold = std::min(startStub->currentGold, PAI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::travel));
                }
            }
        }
        else
            startStub->currentGold = bot->GetMoney();

        // A bot close to home may as well walk; the hearthstone leg costs (10 - deaths) minutes, so it wins only for a
        // long trip. The edge starts at the bot's own node and lands at the home-bind node.
        if (ai && !costContext.freeBotPartyLeader)
        {
            AiObjectContext* context = ai->GetAiObjectContext();

            if (AI_VALUE2(bool, "action useful", "hearthstone") && bot->IsAlive())
            {
                TravelNode* homeNode = sTravelNodeMap.GetNode(AI_VALUE(WorldPosition, "home bind"), nullptr, 50.0f);
                if (homeNode && !ai::travel_zone::MayEnter(start->isExcludedZone(), homeNode->isExcludedZone()))
                    homeNode = nullptr;
                if (homeNode)
                {
                    PortalNode* portNode = new PortalNode(start);
                    portNode->SetPortal(start, homeNode, ai::travel_link::kHearthstoneSpell);

                    childNode = &m_stubs.insert(std::make_pair(portNode, TravelNodeStub(portNode))).first->second;

                    childNode->currentGold = startStub->currentGold;
                    childNode->m_g = float(ai::travel_link::HearthstoneSeconds(AI_VALUE(uint32, "death count")));
                    childNode->m_h = childNode->dataNode->fDist(goal) / unitSpeed;
                    childNode->m_f = childNode->m_g + childNode->m_h;

                    open.emplace_back(childNode->m_f, childNode);
                    std::push_heap(open.begin(), open.end(), openLess);
                    childNode->open = true;
                    portNodes.push_back(portNode);
                    teleportLandings.push_back(homeNode);
                }
            }
        }

        // A class teleport the bot knows is an edge to the node at its landing point. It costs a minute, so a short walk
        // stays on foot; the cast itself is checked per edge in getCost.
        if (!costContext.freeBotPartyLeader)
        for (uint32 spellId : ai::travel_link::kTeleportSpells)
        {
            if (!bot->IsAlive() || bot->IsInCombat())
                continue;

            if (!bot->HasSpell(spellId))
                continue;

            if (!sServerFacade.IsSpellReady(bot, spellId))
                continue;

            SpellTargetPosition const* telePos = sSpellMgr->GetSpellTargetPosition(spellId, EFFECT_0);
            if (!telePos)
                continue;

            if (ai)
            {
                AiObjectContext* context = ai->GetAiObjectContext();
                if (AI_VALUE2(uint32, "has reagents for", spellId) == 0)
                    continue;
            }

            WorldPosition telePosition(telePos);
            TravelNode* landingNode = sTravelNodeMap.GetNode(telePosition, nullptr, 10.0f);
            if (!landingNode || !ai::travel_zone::MayEnter(start->isExcludedZone(), landingNode->isExcludedZone()))
                continue;

            PortalNode* portNode = new PortalNode(start);
            portNode->SetPortal(start, landingNode, spellId);

            childNode = &m_stubs.insert(std::make_pair(portNode, TravelNodeStub(portNode))).first->second;

            childNode->currentGold = startStub->currentGold;
            childNode->m_g = float(ai::travel_link::kTeleportSpellSeconds);
            childNode->m_h = childNode->dataNode->fDist(goal) / unitSpeed;
            childNode->m_f = childNode->m_g + childNode->m_h;

            open.emplace_back(childNode->m_f, childNode);
            std::push_heap(open.begin(), open.end(), openLess);
            childNode->open = true;
            portNodes.push_back(portNode);
            teleportLandings.push_back(landingNode);
        }
    }

    // The node walk cannot see the per-bot teleport edges, so the goal counts as reachable when the static walk reaches
    // it or when one of their landing nodes does. Settling that first keeps an unreachable goal from expanding the start
    // continent's graph in the A* for nothing.
    bool reachable = start->hasRouteTo(goal);
    if (!reachable)
    {
        for (TravelNode* landing : teleportLandings)
            if (landing == goal || landing->hasRouteTo(goal))
            {
                reachable = true;
                break;
            }
    }

    if (!reachable)
    {
        sLog.outDetail("TortoiseBots: Travel route unreachable from '%s' to '%s': no connected route",
            start->getName().c_str(), goal->getName().c_str());
        for (auto node : portNodes) delete node;
        return TravelNodeRoute();
    }

    open.emplace_back(startStub->m_f, startStub);
    std::push_heap(open.begin(), open.end(), openLess);
    startStub->open = true;

    while (!open.empty())
    {
        std::pop_heap(open.begin(), open.end(), openLess); // pop the entry with minimal f
        float const poppedF = open.back().first;
        currentNode = open.back().second;
        open.pop_back();
        if (!currentNode->open || currentNode->m_f != poppedF)
            continue; // stale entry: the stub was re-queued with a better f or already expanded
        currentNode->open = false;

        currentNode->close = true;

        if (currentNode->dataNode == goal)
        {
            TravelNodeStub* parent = currentNode->parent;

            std::vector<TravelNode*> path;

            path.push_back(currentNode->dataNode);

            while (parent != nullptr)
            {
                path.push_back(parent->dataNode);
                parent = parent->parent;
            }

            std::reverse(path.begin(), path.end());

            return TravelNodeRoute(path, portNodes);
        }

        for (const auto& link : *currentNode->dataNode->GetLinks())// for each successor n' of n
        {
            TravelNode* linkNode = link.first;

            bool const currentExcluded = currentNode->dataNode->isExcludedZone();
            bool const nextExcluded = linkNode->isExcludedZone();
            if (!ai::travel_zone::MayEnter(currentExcluded, nextExcluded))
                continue;

            costContext.leavingExcludedZone = currentExcluded && !nextExcluded;
            float linkCost = link.second->getCost(costContext, currentNode->currentGold);
            costContext.leavingExcludedZone = false;

            if (linkCost <= 0)
                continue;

            if (bot)
            {
                WorldPosition const* from = currentNode->dataNode->getPosition();
                WorldPosition const* to = linkNode->getPosition();
                linkCost *= GetStableRouteCostMultiplier(routeSeed,
                    from->GetMapId(), from->getX(), from->getY(),
                    to->GetMapId(), to->getX(), to->getY());
            }

            childNode = &m_stubs.insert(std::make_pair(linkNode, TravelNodeStub(linkNode))).first->second;

            g = currentNode->m_g + linkCost; // stance from start + distance between the two nodes
            if ((childNode->open || childNode->close) && childNode->m_g <= g) // n' is already in opend or closed with a lower cost g(n')
                continue; // consider next successor
            float distance = childNode->dataNode->fDist(goal);

            if (distance == FLT_MAX)
                continue;

            h = distance / unitSpeed;
            f = g + h; // compute f(n')
            childNode->m_f = f;
            childNode->m_g = g;
            childNode->m_h = h;
            childNode->parent = currentNode;

            if (bot && !costContext.taxiCheater)
                childNode->currentGold = currentNode->currentGold - link.second->GetPrice();

            if (childNode->close)
                childNode->close = false;
            // New, reopened or improved stub: queue an entry with the new f.
            // An older entry for an already-open stub is skipped when popped.
            open.emplace_back(childNode->m_f, childNode);
            std::push_heap(open.begin(), open.end(), openLess);
            childNode->open = true;
        }
    }

    sLog.outDetail("TortoiseBots: Travel route unreachable from '%s' to '%s': open list exhausted",
        start->getName().c_str(), goal->getName().c_str());

    for (auto node : portNodes) delete node;

    return TravelNodeRoute();
}

// How close a walk leg to/from the node route must end to count as reaching it.
static float const TRAVEL_WALK_LEG_REACH_YD = 5.0f;

TravelNodeRoute TravelNodeMap::getRoute(WorldPosition startPos, WorldPosition endPos, std::vector<WorldPosition>& startPath, std::vector<WorldPosition>& endPath, Unit* unit)
{
    if (m_nodes.empty())
        return TravelNodeRoute();

    uint32 transportEntry = 0;

    if (unit && dynamic_cast<Transport*>(unit->GetTransport()))
        transportEntry = dynamic_cast<Transport*>(unit->GetTransport())->GetEntry();

    std::vector<WorldPosition> newStartPath;
    std::vector<TravelNode*> startNodes = getNodes(startPos, -1, transportEntry), endNodes = getNodes(endPos);

    if (startNodes.empty() || endNodes.empty())
    {
        LastRouteFail() = startNodes.empty() ? "nostartnode" : "noendnode";
        sLog.outDetail("TortoiseBots: Travel route unreachable from (map %u, %.1f, %.1f, %.1f) to (map %u, %.1f, %.1f, %.1f): %s",
            startPos.getMapId(), startPos.getX(), startPos.getY(), startPos.getZ(),
            endPos.getMapId(), endPos.getX(), endPos.getY(), endPos.getZ(),
            startNodes.empty() ? "no nearby start nodes" : "no nearby end nodes");
        return TravelNodeRoute();
    }

    uint32 startNr = std::min(5, (int)startNodes.size());
    uint32 endNr = std::min(5, (int)endNodes.size());

    //Partial sort to get the closest 5 nodes at the begin of the array.
    std::partial_sort(startNodes.begin(), startNodes.begin() + startNr, startNodes.end(), [startPos](TravelNode* i, TravelNode* j) {return i->getPosition()->sqDistance(startPos) < j->getPosition()->sqDistance(startPos); });
    startNodes.resize(startNr);
    std::partial_sort(endNodes.begin(), endNodes.begin() + endNr, endNodes.end(), [endPos](TravelNode* i, TravelNode* j) {return i->getPosition()->sqDistance(endPos) < j->getPosition()->sqDistance(endPos); });
    endNodes.resize(endNr);

    uint64 uid = urand(0, UINT32_MAX) * urand(0, UINT32_MAX);

    // setAtWaterSurface() reads terrain (and loads the grid when it was never
    // touched), and the same few positions are asked again for every start/end
    // combination below. The answer only depends on the position, so each
    // one is computed on its first use and reused for the rest of this call.
    // The leg checks keep their order and short-circuit: a position that
    // the original code did not ask about is still not asked about.
    struct WaterSurface
    {
        bool moved;
        WorldPosition position;
    };
    auto const toWaterSurface = [](WorldPosition const& position)
    {
        WaterSurface surface{ false, position };
        surface.moved = surface.position.setAtWaterSurface();
        return surface;
    };
    std::unordered_map<TravelNode*, WaterSurface> nodeSurfaces;
    auto const nodeSurface = [&](TravelNode* node) -> WaterSurface const&
    {
        auto found = nodeSurfaces.find(node);
        if (found == nodeSurfaces.end())
            found = nodeSurfaces.emplace(node, toWaterSurface(*node->getPosition())).first;
        return found->second;
    };
    std::optional<WaterSurface> startPosSurface, endPosSurface;

    std::vector<TravelNode*> badStartNodes, badEndNodes;
    uint32 noRouteCombos = 0;

    // Grounded bot players share the same PathGenerator filter and 512-poly
    // budget, so walk legs only depend on node, quantized point, and map/instance.
    Player const* const cachePlayer = unit ? unit->ToPlayer() : nullptr;
    WorldSession const* const cacheSession = cachePlayer ? cachePlayer->GetSession() : nullptr;
    bool const botCanCacheWalkLeg = !gethasToGen()
        && !transportEntry
        && cacheSession && cacheSession->IsBot()
        && !cachePlayer->IsFlying() && !cachePlayer->IsInFlight()
        && !cachePlayer->HasUnitState(UNIT_STATE_IGNORE_PATHFINDING);
    uint32 const cacheInstanceId = botCanCacheWalkLeg ? cachePlayer->GetInstanceId() : 0;
    std::int64_t const cacheNowSec = botCanCacheWalkLeg ? static_cast<std::int64_t>(time(nullptr)) : 0;

    //Cycle over the combinations of these 5 nodes.
    for (auto& endNode : endNodes)
    {
        endPath.clear();
        for (auto& startNode : startNodes)
        {
            if (std::find(badStartNodes.begin(), badStartNodes.end(), startNode) != badStartNodes.end())
                continue;

            WorldPosition startNodePosition = *startNode->getPosition();
            WorldPosition endNodePosition = *endNode->getPosition();

            float maxStartDistance = startNode->IsTransport() ? 20.0f : TRAVEL_WALK_LEG_REACH_YD;

            TravelNodeRoute route = getRoute(startNode, endNode, unit);

            if (transportEntry)
                return route;

            if (route.isEmpty())
            {
                ++noRouteCombos;
                continue;
            }

            if (endPath.empty())
            {
                if (endPos.mapId == startPos.mapId)
                {
                    bool const cacheEnd = botCanCacheWalkLeg && cachePlayer->GetMapId() == endPos.mapId;
                    ai::TravelWalkLegKey const endKey = cacheEnd
                        ? ai::MakeTravelWalkLegKey(
                            reinterpret_cast<std::uintptr_t>(endNode),
                            endPos.mapId, cacheInstanceId,
                            endPos.getX(), endPos.getY(), endPos.getZ(),
                            ai::TravelWalkLegDirection::NodeToEnd)
                        : ai::TravelWalkLegKey{};

                    bool hasPath = false;
                    bool cacheHit = false;
                    if (cacheEnd)
                        cacheHit = LookupSharedWalkLeg(endKey, cacheNowSec, hasPath, endPath);

                    if (!cacheHit)
                    {
                        endPath = endNodePosition.GetPathTo(endPos, unit);

                        // 5 yd, not 1: a target a step off the mesh (npc in a doorway,
                        // on a bridge) refused the whole route. 395 of 453 nopath
                        // failures were these walk legs (live 2026-10-09); arrival is
                        // judged by interaction range anyway.
                        hasPath = endPos.isPathTo(endPath, TRAVEL_WALK_LEG_REACH_YD);

                        if (!hasPath)
                        {
                            WaterSurface const& endNodeSurface = nodeSurface(endNode);
                            WorldPosition surfaceNode = endNodeSurface.position;
                            WorldPosition surfaceEnd = endPos;
                            bool moved = endNodeSurface.moved;
                            if (!moved)
                            {
                                if (!endPosSurface)
                                    endPosSurface = toWaterSurface(endPos);
                                surfaceEnd = endPosSurface->position;
                                moved = endPosSurface->moved;
                            }

                            if (moved)
                            {
                                endPath = surfaceNode.GetPathTo(surfaceEnd, unit);
                                hasPath = surfaceEnd.isPathTo(endPath, TRAVEL_WALK_LEG_REACH_YD);
                            }
                        }

                        if (cacheEnd)
                            StoreSharedWalkLeg(endKey, hasPath, hasPath ? endPath : std::vector<WorldPosition>{}, cacheNowSec);
                    }

                    if (!hasPath)
                    {
                        endPath.clear();
                        badEndNodes.push_back(endNode);
                        route.cleanTempNodes();
                        break;
                    }
                }
                else
                    endPath = {*endNode->getPosition(), endPos};
            }

            //Check if the bot can actually walk to this start position.
            newStartPath = startPath;

            bool hasPath = (startNodePosition.cropPathTo(newStartPath, maxStartDistance));

            if (!hasPath)
            {
                bool const cacheStart = botCanCacheWalkLeg && cachePlayer->GetMapId() == startPos.mapId;
                ai::TravelWalkLegKey const startKey = cacheStart
                    ? ai::MakeTravelWalkLegKey(
                        reinterpret_cast<std::uintptr_t>(startNode),
                        startPos.mapId, cacheInstanceId,
                        startPos.getX(), startPos.getY(), startPos.getZ(),
                        ai::TravelWalkLegDirection::StartToNode)
                    : ai::TravelWalkLegKey{};

                bool cacheHit = false;
                if (cacheStart)
                    cacheHit = LookupSharedWalkLeg(startKey, cacheNowSec, hasPath, newStartPath);

                if (!cacheHit)
                {
                    newStartPath = startPos.GetPathTo(startNodePosition, unit);
                    hasPath = startNodePosition.isPathTo(newStartPath, maxStartDistance);

                    if (!hasPath)
                    {
                        if (!startPosSurface)
                            startPosSurface = toWaterSurface(startPos);
                        WorldPosition surfaceStart = startPosSurface->position;
                        WorldPosition surfaceNode = startNodePosition;
                        bool moved = startPosSurface->moved;
                        if (!moved)
                        {
                            WaterSurface const& startNodeSurface = nodeSurface(startNode);
                            surfaceNode = startNodeSurface.position;
                            moved = startNodeSurface.moved;
                        }

                        if (moved)
                        {
                            newStartPath = surfaceStart.GetPathTo(surfaceNode, unit);
                            hasPath = surfaceNode.isPathTo(newStartPath, maxStartDistance);
                        }
                    }

                    if (cacheStart)
                        StoreSharedWalkLeg(startKey, hasPath, hasPath ? newStartPath : std::vector<WorldPosition>{}, cacheNowSec);
                }
            }

            if (hasPath)
            {
                startPath = newStartPath;

                if (sPlayerbotAIConfig.hasLog("deadzone.csv"))
                {
                    PathFindResult fromResult = testPathToLoop(startPos, startNodePosition, unit, uid, {startPos, startNodePosition}, "start");

                    PathFindResult toResult = testPathToLoop(endNodePosition, endPos, unit, uid, {endNodePosition, endPos}, "end");

                    std::vector<WorldPosition> routePoints;
                    for (auto& p : route.GetNodes())
                        routePoints.push_back(*p->getPosition());
                    testPathToLoop(startPos, endPos, unit, uid, routePoints, "route");
                }

                return route;
            }

            badStartNodes.push_back(startNode);
            route.cleanTempNodes();
        }
    }


    if (sPlayerbotAIConfig.hasLog("deadzone.csv"))
    {
        for (auto& startNode : badStartNodes)
        {
            PathFindResult result = testPathToLoop(startPos ,* startNode->getPosition(), unit, uid, {}, "start");
        }
        for (auto& endNode : badEndNodes)
        {
            PathFindResult result = testPathToLoop(*endNode->getPosition() , endPos, unit, uid, {}, "end");
        }
    }

    Player* bot = dynamic_cast<Player*>(unit);
    if (bot)
    {
        PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
        AiObjectContext* context = ai->GetAiObjectContext();
        if (AI_VALUE2(bool, "action useful", "hearthstone"))
        {
            startPath.clear();
            TravelNode* botNode = new TravelNode(startPos, "Bot Pos", false);
            botNode->setPoint(startPos);

            for (auto& endNode : endNodes)
            {
                TravelNodeRoute route = getRoute(botNode, endNode, bot);

                if (route.isEmpty())
                    continue;

                route.addTempNodes({botNode});

                std::vector<WorldPosition> routePoints;
                for (auto& p : route.GetNodes())
                    routePoints.push_back(*p->getPosition());
                testPathToLoop(startPos, endPos, unit, uid, routePoints, "route");
                return route;
            }

            delete botNode;
        }
    }

    // Dominant cause over the tried combinations: node graph split, the last
    // walk from an end node to the target, or the first walk to a start node.
    if (!badEndNodes.empty() && badEndNodes.size() == endNodes.size())
        LastRouteFail() = "endwalk";
    else if (noRouteCombos && badStartNodes.empty())
        LastRouteFail() = "nolink";
    else
        LastRouteFail() = "startwalk";

    sLog.outDetail("TortoiseBots: Travel route unreachable from (map %u, %.1f, %.1f, %.1f) to (map %u, %.1f, %.1f, %.1f): no navigable node combination",
        startPos.getMapId(), startPos.getX(), startPos.getY(), startPos.getZ(),
        endPos.getMapId(), endPos.getX(), endPos.getY(), endPos.getZ());

    return TravelNodeRoute();
}

TravelPath TravelNodeMap::getFullPath(WorldPosition startPos, WorldPosition endPos, Unit* unit)
{
    TortoiseBots::perfguard::ScopedStep perfWork("travel");
    TravelPath movePath;
    std::vector<WorldPosition> beginPath, endPath;
    LastRouteFail().clear();

    beginPath = endPos.GetPathFromPath({ startPos }, unit, 40);

    if (endPos.isPathTo(beginPath,sPlayerbotAIConfig.spellDistance)) //If we can get within spell distance a longer route won't help.
        return TravelPath(beginPath);

    //[[Node pathfinding system]]
                //We try to find nodes near the bot and near the end position that have a route between them.
                //Then bot has to move towards/along the route.
    std::shared_lock<std::shared_timed_mutex> lock(sTravelNodeMap.m_nMapMtx);

    // GetRoute reuses beginPath for the leg to the first node; keep the direct navmesh
    // path so a failed route falls back to it instead of an empty path.
    std::vector<WorldPosition> directPath = beginPath;

    //Find the route of nodes starting at a node closest to the start position and ending at a node closest to the endposition.
    //Also returns longPath: The path from the start position to the first node in the route.
    TravelNodeRoute route = sTravelNodeMap.GetRoute(startPos, endPos, beginPath, endPath, unit);

    if (route.isEmpty())
    {
        route.cleanTempNodes();
        return TravelPath(directPath);
    }

    movePath = route.buildPath(beginPath, endPath);

    route.cleanTempNodes();

    return movePath;
}

bool TravelNodeMap::cropUselessNode(TravelNode* startNode)
{
    if (!startNode->IsLinked() || startNode->IsImportant())
        return false;

    std::vector<TravelNode*> ignore = { startNode };

    for (auto& node : getNodes(*startNode->getPosition(), 5000))
    {
        if (startNode == node)
            continue;

        if (node->GetNodeMap(true).size() > node->GetNodeMap(true, ignore).size())
            return false;
    }

    removeNode(startNode);

    return true;
}

TravelNode* TravelNodeMap::addZoneLinkNode(TravelNode* startNode)
{
    for (auto& path : *startNode->GetPaths())
    {


        TravelNode* endNode = path.first;

        std::string zoneName = startNode->getPosition()->GetAreaName(true, true);
        for (auto& pos : path.second.GetPath())
        {
            std::string newZoneName = pos.GetAreaName(true, true);
            if (zoneName != newZoneName)
            {
                if (!getNode(pos, NULL, 100.0f))
                {
                    std::string nodeName = zoneName + " to " + newZoneName;
                    return sTravelNodeMap.addNode(pos, nodeName, false, true);
                }
                zoneName = newZoneName;
            }

        }
    }

    return NULL;
}

TravelNode* TravelNodeMap::addRandomExtNode(TravelNode* startNode)
{
    std::unordered_map<TravelNode*, TravelNodePath> paths = *startNode->GetPaths();

    if (paths.empty())
        return NULL;

    for (uint32 i = 0; i < 20; i++)
    {
        auto random_it = std::next(std::begin(paths), urand(0, paths.size() - 1));

        TravelNode* endNode = random_it->first;
        std::vector<WorldPosition> path = random_it->second.GetPath();

        if (path.empty())
            continue;

        //Prefer to skip complete links
        if (endNode->hasLinkTo(startNode) && startNode->hasLinkTo(endNode) && !urand(0, 20))
            continue;

        //Prefer to skip no links
        if (!startNode->hasLinkTo(endNode) && !urand(0, 20))
            continue;

        WorldPosition point = path[urand(0, path.size() - 1)];

        if (!getNode(point, NULL, 100.0f))
            return sTravelNodeMap.addNode(point, startNode->GetName(), false, true);
    }

    return NULL;
}

void TravelNodeMap::manageNodes(Unit* bot, bool mapFull)
{
    bool rePrint = false;

    if (!bot->IsInWorld())
        return;

    if (m_nMapMtx.try_lock())
    {

        TravelNode* startNode;
        TravelNode* newNode;

        for (auto startNode : m_nodes)
        {
            cropUselessNode(startNode);
        }

        //Pick random Node
        for (uint32 i = 0; i < (mapFull ? (uint32)20 : (uint32)1); i++)
        {
            std::vector<TravelNode*> rnodes = getNodes(WorldPosition(bot));

            if (!rnodes.empty())
            {
                uint32 j = urand(0, rnodes.size() - 1);

                startNode = rnodes[j];
                newNode = NULL;

                bool nodeDone = false;

                if (!nodeDone)
                    nodeDone = cropUselessNode(startNode);

                if (!nodeDone && !urand(0, 20))
                    newNode = addZoneLinkNode(startNode);

                if (!nodeDone && !newNode && !urand(0, 20))
                    newNode = addRandomExtNode(startNode);

                rePrint = nodeDone || rePrint || newNode;
            }

        }

        if (rePrint && (mapFull || !urand(0, 20)))
            printMap();

        m_nMapMtx.unlock();
    }

    sTravelNodeMap.m_nMapMtx.lock_shared();

    if (!rePrint && mapFull)
        printMap();

    m_nMapMtx.unlock_shared();
}

void TravelNodeMap::LoadMaps()
{
    // Full-map node generation is disabled in the native module. Individual
    // path requests load only the required navmesh data through WorldPosition.
}

void TravelNodeMap::generateNpcNodes()
{
    std::unordered_map<uint32, GuidPosition> bossMap;

    for (auto& creaturePair : WorldPosition().GetCreaturesNear())
    {
        GuidPosition guidP(creaturePair);
        CreatureTemplate const* cInfo = sObjectMgr->GetCreatureTemplate(guidP.GetEntry());

        if (!cInfo)
            continue;

        uint64 npcFlags = uint64(cInfo->npcflag);

        if ((npcFlags & UNIT_NPC_FLAG_INNKEEPER) || (npcFlags & UNIT_NPC_FLAG_FLIGHTMASTER) ||
            (npcFlags & UNIT_NPC_FLAG_SPIRIT_HEALER))
        {
            std::string nodeName = guidP.GetAreaName(false);

            if (npcFlags & UNIT_NPC_FLAG_INNKEEPER)
                nodeName += " innkeeper";
            else if (npcFlags & UNIT_NPC_FLAG_FLIGHTMASTER)
                nodeName += " flightMaster";
            else
                nodeName += " spirithealer";

            TravelNode* node = sTravelNodeMap.addNode(guidP, nodeName, true, true);
        }
        else if (uint32(cInfo->Classification) == 3)
        {
            std::string nodeName = cInfo->Name;

            sTravelNodeMap.addNode(guidP, nodeName, true, true);
        }
        else if (uint32(cInfo->Classification) == 1 && !guidP.isOverworld())
        {
            if (bossMap.find(cInfo->Entry) == bossMap.end())
                bossMap[cInfo->Entry] = guidP;
            else if (bossMap[cInfo->Entry])
                bossMap[cInfo->Entry] = GuidPosition();
        }
    }

    for (auto boss : bossMap)
    {
        GuidPosition guidP = boss.second;

        if (!guidP)
            continue;

        CreatureTemplate const* cInfo = sObjectMgr->GetCreatureTemplate(guidP.GetEntry());

        if (!cInfo)
            continue;

        std::string nodeName = cInfo->Name;

        sTravelNodeMap.addNode(guidP, nodeName, true, true);
    }
}

void TravelNodeMap::generateStartNodes()
{
    m_startNodes.clear();

    // Every race with a character-creation row: the core's own range (custom Tortoise races included) plus every race the
    // pool can roll. The Skyborne pair is playable at 95/96 but past MAX_RACES, so a count to MAX_RACES missed it.
    for (uint32 race = 1; race < MAX_RACES || race <= TortoiseBots::world::RaceSkyborneHorde; race++)
    {
        if (race >= MAX_RACES && !TortoiseBots::world::CompositionRaceBit(uint8(race)))
            continue;

        char const* raceName = ai::TravelGenRaceStartName(race);
        std::string const nodeName = raceName ? std::string(raceName) + " start"
            : "Race " + std::to_string(race) + " start";

        for (uint32 klass = 0; klass < MAX_CLASSES; klass++)
        {
            PlayerInfo const* info = sObjectMgr->GetPlayerInfo(race, klass);

            if (!info)
                continue;

            WorldPosition pos(info->createPosition.Loc.GetMapId(), info->createPosition.Loc.GetPositionX(),
                info->createPosition.Loc.GetPositionY(), info->createPosition.Loc.GetPositionZ(),
                info->createPosition.Loc.GetOrientation());

            if (!pos.isValid())
                break;

            // Two races can share one spawn (Dwarf/Gnome, Orc/Troll, the Skyborne); addNode hands back the node the
            // earlier race made.
            TravelNode* node = addNode(pos, nodeName, true, true);

            if (node && !isStartNode(node))
                m_startNodes.push_back(node);

            break;
        }
    }
}

bool TravelNodeMap::isStartNode(TravelNode* node)
{
    return std::find(m_startNodes.begin(), m_startNodes.end(), node) != m_startNodes.end();
}

bool TravelNodeMap::isExcludedZoneNode(TravelNode* node)
{
    if (sPlayerbotAIConfig.excludedZoneIds.empty())
        return false;

    AreaTableEntry const* area = node->getPosition()->GetArea();
    if (!area)
        return false;

    uint32 const zoneId = area->ParentAreaID ? area->ParentAreaID : area->ID;
    return sPlayerbotAIConfig.IsExcludedZone(zoneId) || sPlayerbotAIConfig.IsExcludedZone(area->ID);
}

void TravelNodeMap::generateAreaTriggerNodes()
{
    //Entrance nodes

    for (uint32 i = 0; i < sAreaTriggerStore.GetNumRows(); i++)
    {
        AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(i);
        if (!atEntry)
            continue;

        AreaTriggerTeleport const* at = ObjectMgr::instance()->GetAreaTrigger(i);
        if (!at)
            continue;

        WorldPosition inPos = WorldPosition(atEntry->ContinentID, atEntry->Pos.X, atEntry->Pos.Y, atEntry->Pos.Z - 4.0f, 0);

        WorldPosition outPos = WorldPosition(at->Loc.GetMapId(), at->Loc.GetPositionX(), at->Loc.GetPositionY(), at->Loc.GetPositionZ(), at->Loc.GetOrientation());

        std::string nodeName;

        if (!outPos.isOverworld())
            nodeName = outPos.GetAreaName(false) + " entrance";
        else if (!inPos.isOverworld())
            nodeName = inPos.GetAreaName(false) + " exit";
        else
            nodeName = inPos.GetAreaName(false) + " portal";

        sTravelNodeMap.addNode(inPos, nodeName, true, true);
    }

    //Exit nodes

    for (uint32 i = 0; i < sAreaTriggerStore.GetNumRows(); i++)
    {
        AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(i);
        if (!atEntry)
            continue;

        AreaTriggerTeleport const* at = ObjectMgr::instance()->GetAreaTrigger(i);
        if (!at)
            continue;

        WorldPosition inPos = WorldPosition(atEntry->ContinentID, atEntry->Pos.X, atEntry->Pos.Y, atEntry->Pos.Z - 4.0f, 0);

        WorldPosition outPos = WorldPosition(at->Loc.GetMapId(), at->Loc.GetPositionX(), at->Loc.GetPositionY(), at->Loc.GetPositionZ(), at->Loc.GetOrientation());

        std::string nodeName;

        if (!outPos.isOverworld())
            nodeName = outPos.GetAreaName(false) + " entrance";
        else if (!inPos.isOverworld())
            nodeName = inPos.GetAreaName(false) + " exit";
        else
            nodeName = inPos.GetAreaName(false) + " portal";

        TravelNode* outNode = sTravelNodeMap.addNode(outPos, nodeName, true, true); //Exit side, portal exit.

        TravelNode* inNode = sTravelNodeMap.GetNode(inPos, nullptr, 5.0f); //Entry side, portal center.

        //Portal link from area trigger to area trigger destination.
        if (outNode && inNode)
        {
            TravelNodePath travelPath(0.1f, 3.0f, (uint8)TravelNodePathType::areaTrigger, i, true);
            travelPath.setPath({ *inNode->getPosition(), *outNode->getPosition() });
            inNode->setPathTo(outNode, travelPath);
        }
    }
}

void TravelNodeMap::generatePortalNodes()
{
    //Static portals.
    for (auto goData : WorldPosition().GetGameObjectsNear(0, 0))
    {
        GuidPosition go(goData);

        GameObjectTemplate const* data = sObjectMgr->GetGameObjectTemplate(go.GetEntry());

        if (!data)
            continue;

        if (data->type != GAMEOBJECT_TYPE_SPELLCASTER)
            continue;

        SpellInfo const* pSpellInfo = sSpellMgr->GetSpellInfo(data->spellCaster.spell, DIFFICULTY_NONE);

        if (pSpellInfo && !pSpellInfo->GetEffects().empty() && pSpellInfo->GetEffects()[0].TriggerSpell)
            pSpellInfo = sSpellMgr->GetSpellInfo(pSpellInfo->GetEffects()[0].TriggerSpell, DIFFICULTY_NONE);

        if (!pSpellInfo || !pSpellInfo->HasEffect(SPELL_EFFECT_TELEPORT_UNITS))
            continue;

        SpellTargetPosition const* pos = sSpellMgr->GetSpellTargetPosition(pSpellInfo->Id, EFFECT_0);

        if (!pos)
            continue;

        WorldPosition inPos(go);
        WorldPosition outPos(pos);

        TravelNode* inNode = sTravelNodeMap.addNode(inPos, data->name, true, true);
        TravelNode* outNode = sTravelNodeMap.addNode(outPos, data->name, true, true);

        TravelNodePath travelPath(0.1f, 3.0f, (uint8)TravelNodePathType::staticPortal, go.GetEntry(), true);
        travelPath.setPath({ *inNode->getPosition(), *outNode->getPosition() });
        inNode->setPathTo(outNode, travelPath);
    }

    //Portal spell destinations.
    sSpellMgr->ForEachSpellInfo([&](SpellInfo const* pSpellInfo)
    {
        if (!pSpellInfo || pSpellInfo->Difficulty != DIFFICULTY_NONE)
            return;

        if (!pSpellInfo->GetEffects().empty() && pSpellInfo->GetEffects()[0].TriggerSpell)
            pSpellInfo = sSpellMgr->GetSpellInfo(pSpellInfo->GetEffects()[0].TriggerSpell, DIFFICULTY_NONE);

        if (!pSpellInfo)
            return;

        if (!pSpellInfo->HasEffect(SPELL_EFFECT_TELEPORT_UNITS))
            return;

        SpellTargetPosition const* pos = sSpellMgr->GetSpellTargetPosition(pSpellInfo->Id, EFFECT_0);

        if (!pos)
            return;

        WorldPosition outPos(pos);

        if (outPos.isOverworld() && outPos.currentHeight() > 0.5f && outPos.currentHeight() < 50.0f)
        {
            sLog.outError("%s adjusting height down from %f", TbSpellHelpers::SpellName(pSpellInfo, LOCALE_enUS), outPos.currentHeight());
            outPos.setZ(outPos.getZ() - outPos.currentHeight() + 0.5f);
        }

        TravelNode* destNode = sTravelNodeMap.addNode(outPos, TbSpellHelpers::SpellName(pSpellInfo, LOCALE_enUS), true, true);
        (void)destNode;
    });
}

void TravelNodeMap::makeDockNode(TravelNode* node, WorldPosition pos, std::string dockName, uint32 transportEntry)
{
    pos.loadMapAndVMap(0);
    WorldPosition exitPos = pos;

    if (exitPos.ClosestCorrectPoint(20.0f, 1.0f, 0))
    {
        TravelNode* exitNode = getNode(exitPos, nullptr, 1.0f);

        if (!exitNode) //Only add paths if we are adding a new node or
        {
            exitNode = sTravelNodeMap.addNode(exitPos, node->GetName() + dockName, true, false);

            //The path is part of the transport. pathObject used to be hardcoded to 0,
            //which left the dock hop unable to say which vehicle it meant: UseTransport
            //was then called with entry 0 and fell into getTransports(0), scanning every
            //gameobject spawn on the map instead of resolving the one vehicle. The Deeprun
            //Tram fails exactly there - the bot reaches the platform fine and only the last
            //step cannot decide which of the six cars to board.
            TravelNodePath travelPath(exitPos.distance(pos), 0.1f, (uint8)TravelNodePathType::transport, transportEntry, true);
            travelPath.setComplete(true);
            travelPath.setPath({ exitPos, pos });
            exitNode->setPathTo(node, travelPath, true);
            travelPath.setPath({ pos, exitPos });
            node->setPathTo(exitNode, travelPath, true);
            node->setLinked(true);
        }
    }
}

void TravelNodeMap::generateTransportNodes(bool allowedCustomOnly)
{
    for (auto const& [entry, data] : sObjectMgr->GetGameObjectTemplates())
    {
        if (data.type == GAMEOBJECT_TYPE_TRANSPORT || data.type == GAMEOBJECT_TYPE_MAP_OBJ_TRANSPORT)
        {
            if (data.displayId == 808) //Remove plunger
                continue;

            // A saved graph predates later custom vehicles. Refresh only the
            // custom entries the allowlist names; vanilla stops are already
            // in the generated graph and are never touched here.
            if (allowedCustomOnly &&
                (entry < ai::travel_zone::kCustomTransportEntryBase ||
                 !ai::travel_zone::TransportAllowed(entry, sPlayerbotAIConfig.allowedCustomTransportEntries)))
                continue;

            uint32 pathId = data.moTransport.taxiPathID;
            float moveSpeed = data.moTransport.moveSpeed;
            if (pathId >= sTaxiPathNodesByPath.size())
                continue;

            TaxiPathNodeList const& path = sTaxiPathNodesByPath[pathId];

            std::vector<WorldPosition> ppath;
            TravelNode* prevNode = nullptr;

            if (path.empty())
            {
                sLog.outDebug("Skipping transport entry %u: the Tortoise core exposes no transport animation path.", entry);
                continue;
            }

            // Boats/Zepelins
            {
                //Loop over the path and connect stop locations.
                for (size_t pathIndex = 0; pathIndex < path.size(); ++pathIndex)
                {
                    if (!(pathIndex < path.size() && path[pathIndex] != nullptr))
                        continue;
                    WorldPosition pos = WorldPosition(path[pathIndex]->ContinentID, path[pathIndex]->Loc.X,
                        path[pathIndex]->Loc.Y, path[pathIndex]->Loc.Z, 0);

                    if (prevNode)
                    {
                        ppath.push_back(pos);
                    }

                    if (path[pathIndex]->Delay > 0)
                    {
                        TravelNode* node = nullptr;
                        if (allowedCustomOnly)
                        {
                            // A saved graph may already hold this stop. Reuse
                            // it so a refresh never adds a duplicate node at
                            // the same dock.
                            std::vector<TravelNode*> const existing = getNodes(pos, 5.0f, entry);
                            if (!existing.empty())
                                node = existing.front();
                        }

                        bool const newStop = node == nullptr;
                        if (newStop)
                        {
                            node = sTravelNodeMap.addNode(pos, data.name, true, !allowedCustomOnly, true, entry);
                            hasToSave = true;
                        }

                        if (!allowedCustomOnly)
                        {
                            WorldPosition exitPos = pos;

                            if (data.displayId == 3015)  //Boat
                                exitPos.setZ(exitPos.getZ() + 6.0f);
                            else if (data.displayId == 3031) //Zepelin
                                exitPos.setZ(exitPos.getZ() - 17.0f);
                            else if (data.displayId == 7087) //Moonspray
                                exitPos.setZ(exitPos.getZ() + 4.88f);

                            makeDockNode(node, exitPos, "dock", entry);
                        }

                        if (!prevNode)
                        {
                            ppath.push_back(pos);
                        }
                        else
                        {
                            TravelNodePath travelPath(0.1f, 0.0, (uint8)TravelNodePathType::transport, entry, true);
                            travelPath.setPathAndCost(ppath, moveSpeed);
                            if (!prevNode->hasCompletePathTo(node) ||
                                prevNode->getPathTo(node)->getPathType() != TravelNodePathType::transport)
                                hasToSave = true;
                            prevNode->setPathTo(node, travelPath);
                            ppath.clear();
                            ppath.push_back(pos);
                        }

                        prevNode = node;
                    }
                }

                if (prevNode)
                {
                    //Continue from start until first stop and connect to end.
                    for (size_t pathIndex = 0; pathIndex < path.size(); ++pathIndex)
                    {
                        if (!(pathIndex < path.size() && path[pathIndex] != nullptr))
                            continue;
                        WorldPosition pos = WorldPosition(path[pathIndex]->ContinentID, path[pathIndex]->Loc.X,
                            path[pathIndex]->Loc.Y, path[pathIndex]->Loc.Z, 0);

                        //if (data.displayId == 3015)
                        //    pos.setZ(pos.getZ() + 6.0f);
                        //else if (data.displayId == 3031)
                        //    pos.setZ(pos.getZ() - 17.0f);

                        ppath.push_back(pos);

                        if (path[pathIndex]->Delay > 0)
                        {
                            TravelNode* node = sTravelNodeMap.GetNode(pos, NULL, 5.0f);

                            if (node != prevNode) {
                                TravelNodePath travelPath(0.1f, 0.0, (uint8)TravelNodePathType::transport, entry, true);
                                travelPath.setPathAndCost(ppath, moveSpeed);

                                prevNode->setPathTo(node, travelPath);
                            }
                        }
                    }
                }
                ppath.clear();
            }
        }
    }
}

void TravelNodeMap::generateZoneMeanNodes()
{
    //Zone means
    for (auto& [entry, dests] :sTravelMgr.GetExploreLocs())
    {
        std::vector<WorldPosition*> points;
        for (auto& dest : dests)
        {
            std::vector<WorldPosition*> const allPoints = dest->GetPoints();
            std::vector<WorldPosition*> dryPoints;
            dryPoints.reserve(allPoints.size());
            for (WorldPosition* p : allPoints)
                if (!p->IsUnderWater())
                    dryPoints.push_back(p);

            std::vector<WorldPosition*> const& hubPoints = ExploreHubPointsFor(dryPoints, allPoints);
            points.insert(points.end(), hubPoints.begin(), hubPoints.end());
        }

        WorldPosition  pos = WorldPosition(points, WP_MEAN_CENTROID);

        TravelNode* node = sTravelNodeMap.addNode(pos, pos.GetAreaName(), true, true, false);
    }
}

void TravelNodeMap::addManualNodes()
{
    TravelNode* node;
    node = sTravelNodeMap.addNode(WorldPosition(0, -10416.45f, -3832.53f, -36.92f), "c1-Sunken Temple", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(0, -10408.70f, -3834.29f, -44.69f), "c2-Sunken Temple", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(0, -10325.23f, -3865.86f, -44.45f), "c3-Sunken Temple", true, false);
    //otherNode = sTravelNodeMap.addNode(WorldPosition(0, -10319.19f, -3868.16f, -40.90f), "c4-Sunken temple", true, false);

    node = sTravelNodeMap.addNode(WorldPosition(0, -11367.45f, 1617.10f, 71.22f), "c1-Deadmine exit", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(0, -11367.12f, 1610.48f, 76.63f), "c2-Deadmine exit", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(0, -11381.49f, 1584.11f, 82.10f), "c3-Deadmine exit", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(0, -11379.64f, 1578.79f, 87.84f), "c4-Deadmine exit", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(0, -11340.23f, 1571.61f, 94.44f), "c5-Deadmine exit", true, false);

    node = sTravelNodeMap.addNode(WorldPosition(1, -3034.70f, 144.04f, 70.87f), "c-Tauren start", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(1, -1424.04f, 2945.01f, 134.54f), "c-Maraudon", true, false);

    node = sTravelNodeMap.addNode(WorldPosition(1, 4158.01f, 877.60f, -20.68f), "c1-Blackfathom Deeps", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(1, 4156.60f, 909.89f, -20.97f), "c2-Blackfathom Deeps", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(1, 4157.46f, 916.44f, -17.40f), "c3-Blackfathom Deeps", true, false);

    node = sTravelNodeMap.addNode(WorldPosition(1, -3626.39f, 917.37f, 150.13f), "c1-Dire Maul", true, false);
    TravelNode* otherNode;
    otherNode = sTravelNodeMap.addNode(WorldPosition(1, -3628.08f, 919.55f, 137.84f), "c2-Dire Maul", true, false);
    node->setPathTo(otherNode);

    node = sTravelNodeMap.addNode(WorldPosition(1, -588.53f, -2037.69f, 57.60f), "c1-Wailing Caverns", true, false);

    node = sTravelNodeMap.addNode(WorldPosition(1, 7016.75f, -2153.84f, 595.09f), "c1-Timbermaw Hold", true, false);


}

void TravelNodeMap::generateNodes()
{
    sLog.outString("-Generating Start nodes");
    generateStartNodes();
    sLog.outString("-Generating npc nodes");
    generateNpcNodes();
    sLog.outString("-Generating area trigger nodes");
    generateAreaTriggerNodes();
    sLog.outString("-Generating transport nodes");
    generateTransportNodes();
    sLog.outString("-Generating zone mean nodes");
    generateZoneMeanNodes();
    sLog.outString("-Generating static portal nodes");
    generatePortalNodes();
    sLog.outString("-Adding manually defined nodes");
    addManualNodes();
}

namespace
{
// Startup walk-link pathfinder: Detour straight on the navmesh, no Unit, no Map. Per-pair tiles stream in via the core's
// tile load (single thread at startup). The filter matches a walking player: NAV_GROUND plus NAV_WATER; extents and the
// 3 yd ceiling mirror the core's PathGenerator nearest-poly query.
struct TravelDetourPath
{
    PathType type = PATHFIND_BLANK;
    std::vector<WorldPosition> points;
};

TravelDetourPath FindTravelWalkPath(uint32 mapId, WorldPosition const& start, WorldPosition const& end)
{
    TravelDetourPath out;

    // The corridor needs the navmesh tiles (and grid data) of both ends. PathGenerator loads them itself, but it needs a
    // WorldObject as its source and the generator has no bot at startup.
    start.loadMapAndVMaps(end, 0);

    tbhost::travel::NavMeshQueryScope navMeshHolder(mapId, 0);
    if (!navMeshHolder.Ready())
        return out;

    dtNavMesh const* navMesh = navMeshHolder.Mesh();
    dtNavMeshQuery const* query = navMeshHolder.Query();

    dtQueryFilter filter;
    filter.setIncludeFlags(NAV_GROUND | NAV_WATER);
    filter.setExcludeFlags(0);

    float startPt[VERTEX_SIZE] = { start.getY(), start.getZ(), start.getX() };
    float endPt[VERTEX_SIZE] = { end.getY(), end.getZ(), end.getX() };

    float extents[VERTEX_SIZE] = { 5.0f, 10.0f, 5.0f };
    float closestStart[VERTEX_SIZE] = { 0.0f, 0.0f, 0.0f };
    float closestEnd[VERTEX_SIZE] = { 0.0f, 0.0f, 0.0f };
    dtPolyRef startPoly = INVALID_POLYREF, endPoly = INVALID_POLYREF;
    if (dtStatusFailed(query->findNearestPoly(startPt, extents, &filter, &startPoly, closestStart)) || !startPoly)
        return out;
    if (!ai::TravelGenPolySnapAllowed(startPt[1], closestStart[1]))
        return out;
    if (dtStatusFailed(query->findNearestPoly(endPt, extents, &filter, &endPoly, closestEnd)) || !endPoly)
        return out;
    if (!ai::TravelGenPolySnapAllowed(endPt[1], closestEnd[1]))
        return out;

    // A query over a missing tile cannot find its polygon; calcTileLoc/getTileAt is the core's own tile test
    // (PathGenerator.cpp:1375-1383).
    int tx = 0, ty = 0;
    navMesh->calcTileLoc(startPt, &tx, &ty);
    if (!navMesh->getTileAt(tx, ty, 0))
        return out;
    navMesh->calcTileLoc(endPt, &tx, &ty);
    if (!navMesh->getTileAt(tx, ty, 0))
        return out;

    dtPolyRef polyPath[MAX_PATH_LENGTH];
    uint32 polyCount = 0;
    dtStatus pathStatus = query->findPath(startPoly, endPoly, closestStart, closestEnd, &filter, polyPath, (int*)&polyCount, MAX_PATH_LENGTH);
    if (dtStatusFailed(pathStatus) || !polyCount)
        return out;

    out.type = (polyPath[polyCount - 1] == endPoly) ? PATHFIND_NORMAL : PATHFIND_INCOMPLETE;

    float straight[MAX_POINT_PATH_LENGTH * VERTEX_SIZE];
    uint8 flags[MAX_POINT_PATH_LENGTH];
    dtPolyRef straightPolys[MAX_POINT_PATH_LENGTH];
    int straightCount = 0;
    if (dtStatusFailed(query->findStraightPath(closestStart, closestEnd, polyPath, polyCount, straight, flags, straightPolys, &straightCount, MAX_POINT_PATH_LENGTH)) || straightCount < 2)
        return out;

    out.points.reserve(straightCount);
    for (int i = 0; i < straightCount; ++i)
        out.points.emplace_back(mapId, straight[i * VERTEX_SIZE + 2], straight[i * VERTEX_SIZE], straight[i * VERTEX_SIZE + 1]);

    return out;
}

bool LinkTravelNodesDetour(TravelNode* startNode, TravelNode* endNode)
{
    TravelNodePath* forward = startNode->getPathTo(endNode);
    // A complete taxi or transport leg is not a walk path: the bridge and the
    // dock refresh need a real walk edge, never an existing flight edge that
    // happens to join the same pair.
    if (forward->getComplete())
        return forward->getPathType() == TravelNodePathType::walk && startNode->hasLinkTo(endNode);

    std::vector<WorldPosition> path = forward->GetPath();
    WorldPosition startPos = *startNode->getPosition();
    WorldPosition endPos = *endNode->getPosition();
    if (path.empty())
        path = { startPos };

    // A single Detour corridor is capped (MAX_PATH_LENGTH); a long leg is walked in steps toward the target.
    std::vector<WorldPosition> fullPath = path;
    WorldPosition currentPos = fullPath.back();
    for (uint8 attempt = 0; attempt < 40; ++attempt)
    {
        if (currentPos.GetMapId() != endPos.GetMapId())
        {
            fullPath.clear();
            break;
        }
        TravelDetourPath step = FindTravelWalkPath(currentPos.GetMapId(), currentPos, endPos);
        if (step.points.empty() || (step.type != PATHFIND_NORMAL && step.type != PATHFIND_INCOMPLETE))
            break;
        if (currentPos.distance(step.points.back()) < sPlayerbotAIConfig.targetPosRecalcDistance)
            break;
        fullPath.insert(fullPath.end(), std::next(step.points.begin()), step.points.end());
        if (endPos.isPathTo(step.points))
            break;
        currentPos = step.points.back();
    }
    path = fullPath;

    bool canPath = endPos.isPathTo(path);

    // Cheat a little for walk -> portal/transport.
    if (!canPath && !startNode->isTransport() && !startNode->getAreaTriggerId() && (endNode->GetAreaTriggerId() || endNode->IsTransport()))
    {
        if (endPos.isPathTo(path, 20.0f))
        {
            if (path.back().distance(endPos) > 1.0f)
                path.push_back((endPos + path.back()) * 0.5f);
            path.push_back(endPos);
            canPath = true;
        }
    }

    if (canPath && ai::TravelGenIsTwoPointJump(path.size(), startNode->getDistance(endNode)))
        canPath = false;

    if (canPath && path.size() > 2) // Do not allow any walk segment to climb or drop sheerly.
    {
        for (std::size_t i = 1; i < path.size(); ++i)
        {
            float vDist = fabsf(path[i].getZ() - path[i - 1].getZ());
            float hDist = path[i].fDist(path[i - 1]);
            if (ai::TravelGenEndpointStepTooSteep(vDist, hDist))
            {
                canPath = false;
                break;
            }
        }
    }

    forward->setPath(path);
    forward->setComplete(canPath);

    if (!endNode->hasPathTo(startNode))
    {
        TravelNodePath* back = endNode->setPathTo(startNode, TravelNodePath(), false);
        std::vector<WorldPosition> backPath = path;
        std::reverse(backPath.begin(), backPath.end());
        back->setPath(backPath);
        back->setComplete(canPath);
        if (canPath)
        {
            endNode->setLinkTo(startNode);
            // Loaded graphs skip the later calculatePathCosts pass; a bridge
            // link added after load still needs both directions priced.
            back->calculateCost(true);
        }
    }
    TravelNodePath* backNodePath = endNode->GetPathTo(startNode);

    if (!canPath)
    {
        std::vector<WorldPosition> backPath = backNodePath->GetPath();
        if (!backPath.empty())
        {
            if (backNodePath->getComplete())
            {
                std::reverse(backPath.begin(), backPath.end());
                path = backPath;
                canPath = backNodePath->getComplete();
            }
            else if (path.back().distance(backPath.back()) < 5.0f) // Both paths nearly touch: make a jump.
            {
                std::reverse(backPath.begin(), backPath.end());
                path.insert(path.end(), backPath.begin(), backPath.end());
                canPath = true;
            }
        }
    }

    forward->setPath(path);
    forward->setComplete(canPath);

    if (canPath && !startNode->hasLinkTo(endNode))
        startNode->setLinkTo(endNode);

    if (!forward->GetCalculated())
        forward->calculateCost(true);

    return canPath;
}
} // namespace

void TravelNodeMap::refreshAllowedCustomTransportNodes()
{
    std::vector<uint32> const& allowed = sPlayerbotAIConfig.allowedCustomTransportEntries;
    if (allowed.empty())
        return;

    // Add the stops a saved graph predates. The first-boot generation path
    // already added them, so this only creates rows on an older store.
    generateTransportNodes(true);

    for (uint32 entry : allowed)
    {
        if (entry < ai::travel_zone::kCustomTransportEntryBase)
            continue;

        std::vector<TravelNode*> stops;
        for (TravelNode* node : m_nodes)
            if (node->GetTransportId() == entry)
                stops.push_back(node);

        for (TravelNode* stop : stops)
        {
            bool linked = false;
            uint32 tried = 0;
            for (TravelNode* candidate : getNodes(*stop->getPosition(), 4000.0f))
            {
                if (candidate == stop || candidate->GetMapId() != stop->GetMapId() ||
                    candidate->isTransport() || candidate->isExcludedZone())
                    continue;

                if (stop->hasCompletePathTo(candidate) &&
                    stop->getPathTo(candidate)->getPathType() == TravelNodePathType::walk)
                {
                    linked = true;
                    break;
                }

                // The nearest land node is the dock's own shore; only try a
                // few when the navmesh cannot reach the first ones.
                if (++tried > 4)
                    break;

                if (LinkTravelNodesDetour(stop, candidate))
                {
                    linked = true;
                    hasToSave = true;
                    break;
                }
            }

            stop->setLinked(true);
            if (linked)
                sLog.outString("TortoiseBots: travel graph joined custom transport %u stop at map %u (%.1f, %.1f) to the walk graph",
                    entry, stop->GetMapId(), stop->getPosition()->getX(), stop->getPosition()->getY());
        }
    }

    // New walk links make every cached reachable set stale.
    for (TravelNode* node : m_nodes)
        node->clearRoutes();
}

void TravelNodeMap::classifyTravelZoneNodes()
{
    m_walkBridgeNodes.clear();
    m_walkAnchorNodes.clear();
    for (TravelNode* node : m_nodes)
        node->setExcludedZone(false);

    std::vector<uint32> const& bridgeZones = sPlayerbotAIConfig.travelWalkBridgeZones;
    std::vector<uint32> const& anchorZones = sPlayerbotAIConfig.travelWalkBridgeAnchorZones;
    if (sPlayerbotAIConfig.excludedZoneIds.empty() && bridgeZones.empty() && anchorZones.empty())
        return;

    // Only the maps that hold one of the configured zones are walked. The
    // area row supplies the continent, so a 170-node continent is a cheap
    // pass and an unrelated map is never touched.
    std::unordered_set<uint32> maps;
    auto addZoneMap = [&](uint32 zoneOrAreaId)
    {
        AreaTableEntry const* area = sAreaTableStore.LookupEntry(zoneOrAreaId);
        if (area)
            maps.insert(area->ContinentID);
        else
            sLog.outError("TortoiseBots: travel zone list names %u, but no area row exists; graph nodes are not classified for it",
                zoneOrAreaId);
    };
    for (uint32 zone : sPlayerbotAIConfig.excludedZoneIds)
        addZoneMap(zone);
    for (uint32 zone : bridgeZones)
        addZoneMap(zone);
    for (uint32 zone : anchorZones)
        addZoneMap(zone);

    // Held for the whole pass: GetArea below resolves the terrain per node (see TerrainHoldScope).
    tbhost::travel::TerrainHoldScope terrains(std::vector<uint32>(maps.begin(), maps.end()));

    for (uint32 mapId : maps)
    {
        for (TravelNode* node : m_map_nodes[mapId])
        {
            AreaTableEntry const* area = node->getPosition()->GetArea();
            if (!area)
                continue;

            uint32 const zoneId = area->ParentAreaID ? area->ParentAreaID : area->ID;
            bool const excluded = sPlayerbotAIConfig.IsExcludedZone(zoneId) ||
                sPlayerbotAIConfig.IsExcludedZone(area->ID);
            node->setExcludedZone(excluded);

            bool const bridge = ai::travel_zone::Contains(bridgeZones, zoneId) ||
                ai::travel_zone::Contains(bridgeZones, area->ID);
            if (bridge && !excluded && !node->IsTransport())
                m_walkBridgeNodes.push_back(node);

            bool const anchor = ai::travel_zone::Contains(anchorZones, zoneId) ||
                ai::travel_zone::Contains(anchorZones, area->ID);
            if (anchor && !excluded && !node->IsTransport())
                m_walkAnchorNodes.push_back(node);
        }
    }

    if (!m_walkBridgeNodes.empty())
        sLog.outString("TortoiseBots: %u travel nodes belong to a walk-bridge zone", uint32(m_walkBridgeNodes.size()));
    if (!m_walkAnchorNodes.empty())
        sLog.outString("TortoiseBots: %u travel nodes belong to a walk-bridge anchor zone", uint32(m_walkAnchorNodes.size()));

    // Generation may have cached reachable sets before the marks existed, and
    // the marks change which nodes a route may enter.
    for (TravelNode* node : m_nodes)
        node->clearRoutes();
    {
        std::lock_guard<std::mutex> lock(m_exitMutex);
        m_mapIsolated.clear();
    }
}

void TravelNodeMap::bridgeWalkZoneNodes()
{
    if (m_walkBridgeNodes.empty())
        return;

    // Walk-only components: a taxi or transport edge must not make a zone
    // look connected when no bot can walk there.
    std::unordered_map<TravelNode*, uint32> component;
    std::vector<uint32> componentSize;
    for (TravelNode* start : m_nodes)
    {
        if (component.count(start))
            continue;

        uint32 const id = uint32(componentSize.size());
        componentSize.push_back(0);
        std::vector<TravelNode*> open = { start };
        component[start] = id;
        for (std::size_t i = 0; i < open.size(); ++i)
        {
            TravelNode* current = open[i];
            ++componentSize[id];
            for (auto const& link : *current->GetLinks())
            {
                TravelNodePath* path = link.second;
                TravelNode* next = link.first;
                if (!path || path->getPathType() != TravelNodePathType::walk || !path->getComplete() ||
                    next->GetMapId() != current->GetMapId() || component.count(next))
                    continue;
                component[next] = id;
                open.push_back(next);
            }
        }
    }

    uint32 mainComponent = 0;
    for (uint32 id = 1; id < componentSize.size(); ++id)
        if (componentSize[id] > componentSize[mainComponent])
            mainComponent = id;

    // The saved walk graph is many small local components, not one continent;
    // the largest is a city block. When the config names the mainland side,
    // aim at that zone's components instead, so Riverglades joins Redridge and
    // not whichever cluster happens to be biggest. Asked per node, because a
    // successful link renumbers every component below.
    auto isAnchorComponent = [&](TravelNode* n)
    {
        uint32 const id = component[n];
        for (TravelNode* anchor : m_walkAnchorNodes)
            if (component[anchor] == id)
                return true;
        return false;
    };

    uint32 linksAdded = 0;
    for (TravelNode* node : m_walkBridgeNodes)
    {
        // A persisted bridge link puts the zone in the anchor component on the
        // next boot; do not treat that as "still isolated" and add another.
        bool const alreadyJoined = !m_walkAnchorNodes.empty()
            ? isAnchorComponent(node)
            : component[node] == mainComponent;
        if (alreadyJoined)
            continue;

        // Prefer the nearest nodes already in the main walk component; fall
        // back to any other component when the zone is an island of its own.
        // A handful are tried in distance order: the nearest node can sit
        // across a ridge with no walkable corridor to it.
        std::vector<TravelNode*> anchorCandidates;
        std::vector<TravelNode*> mainCandidates;
        std::vector<TravelNode*> otherCandidates;
        for (TravelNode* candidate : getNodes(*node->getPosition(), 10000.0f))
        {
            if (candidate == node || candidate->isTransport() || candidate->isExcludedZone() ||
                candidate->GetMapId() != node->GetMapId())
                continue;
            if (component[candidate] == component[node])
                continue;
            // A flight on the same pair is not a walk bridge; skip it instead
            // of spending an attempt that cannot add a walk edge.
            if (node->hasCompletePathTo(candidate) &&
                node->getPathTo(candidate)->getPathType() != TravelNodePathType::walk)
                continue;

            if (!m_walkAnchorNodes.empty() && isAnchorComponent(candidate))
            {
                if (anchorCandidates.size() < 12)
                    anchorCandidates.push_back(candidate);
            }
            else if (component[candidate] == mainComponent)
            {
                if (mainCandidates.size() < 6)
                    mainCandidates.push_back(candidate);
            }
            else if (otherCandidates.size() < 4)
                otherCandidates.push_back(candidate);
        }

        TravelNode* linkedTarget = nullptr;
        for (TravelNode* target : anchorCandidates)
            if (LinkTravelNodesDetour(node, target))
            {
                linkedTarget = target;
                break;
            }
        if (!linkedTarget)
            for (TravelNode* target : mainCandidates)
                if (LinkTravelNodesDetour(node, target))
                {
                    linkedTarget = target;
                    break;
                }
        if (!linkedTarget)
            for (TravelNode* target : otherCandidates)
                if (LinkTravelNodesDetour(node, target))
                {
                    linkedTarget = target;
                    break;
                }

        if (linkedTarget)
        {
            ++linksAdded;
            node->setLinked(true);
            linkedTarget->setLinked(true);
            hasToSave = true;

            // Recompute so the next zone node sees the merged component.
            component.clear();
            componentSize.clear();
            for (TravelNode* start : m_nodes)
            {
                if (component.count(start))
                    continue;
                uint32 const id = uint32(componentSize.size());
                componentSize.push_back(0);
                std::vector<TravelNode*> open = { start };
                component[start] = id;
                for (std::size_t i = 0; i < open.size(); ++i)
                {
                    TravelNode* current = open[i];
                    ++componentSize[id];
                    for (auto const& link : *current->GetLinks())
                    {
                        TravelNodePath* path = link.second;
                        TravelNode* next = link.first;
                        if (!path || path->getPathType() != TravelNodePathType::walk || !path->getComplete() ||
                            next->GetMapId() != current->GetMapId() || component.count(next))
                            continue;
                        component[next] = id;
                        open.push_back(next);
                    }
                }
            }
            mainComponent = 0;
            for (uint32 id = 1; id < componentSize.size(); ++id)
                if (componentSize[id] > componentSize[mainComponent])
                    mainComponent = id;
        }
        else
        {
            sLog.outError("TortoiseBots: could not walk-link zone node '%s' to the main walk graph",
                node->getName().c_str());
        }
    }

    if (linksAdded)
    {
        sLog.outString("TortoiseBots: joined %u walk-bridge zone nodes to the main walk graph", linksAdded);
        for (TravelNode* node : m_nodes)
            node->clearRoutes();
    }
}

void TravelNodeMap::ensureStartNodes()
{
    // A graph generated before a race had its start node (or before the start area existed) is repaired here instead of
    // needing a regeneration. Seeding first makes every start visible to the join below; addNode reuses a node already
    // within 5 yd of the spawn.
    std::size_t const nodesBefore = m_nodes.size();
    generateStartNodes();
    bool changed = m_nodes.size() != nodesBefore;

    if (changed)
        for (TravelNode* node : m_startNodes)
            node->setExcludedZone(isExcludedZoneNode(node));

    for (TravelNode* node : m_startNodes)
    {
        // The start node itself is never pending walk generation: its reachability comes from the join, not a rebuild.
        node->setLinked(true);

        if (node->GetNodeMap(true).size() >= ai::kTravelGenPruneComponentSize)
            continue;

        TravelNode* linkedTarget = nullptr;
        uint32 tried = 0;
        for (TravelNode* candidate : getNodes(*node->getPosition()))
        {
            if (tried >= ai::kTravelGenStartJoinCandidates)
                break;

            if (candidate == node || candidate->GetMapId() != node->GetMapId() || candidate->IsTransport())
                continue;

            if (!ai::travel_zone::MayEnter(node->isExcludedZone(), candidate->isExcludedZone()))
                continue;

            // Linking into another below-bound cluster would leave the spawn as unreachable as before.
            if (!ai::TravelGenStartJoinCandidateUsable(candidate->GetNodeMap(true).size()))
                continue;

            ++tried;

            if (LinkTravelNodesDetour(node, candidate))
            {
                linkedTarget = candidate;
                break;
            }
        }

        if (!linkedTarget)
        {
            sLog.outError("TortoiseBots: could not walk-link the %s node at map %u to the walk graph; it keeps the node for the next start",
                node->GetName().c_str(), node->GetMapId());
            continue;
        }

        changed = true;
        sLog.outString("TortoiseBots: travel graph joined the %s node at map %u (%.1f, %.1f) to the walk graph",
            node->GetName().c_str(), node->GetMapId(), node->getX(), node->getY());
    }

    if (changed)
        hasToSave = true;

    for (TravelNode* node : m_nodes)
        node->clearRoutes();
}

void TravelNodeMap::generateWalkPathMapSync(uint32 mapId, uint32& doneNodes, uint32 totalNodes, uint32& donePairs, uint32& linkedPairs, uint32& loggedNodes, uint32 startMs)
{
    for (auto& startNode : sTravelNodeMap.GetNodes(WorldPosition(mapId, 1, 1)))
    {
        if (startNode->IsLinked())
            continue;

        std::vector<TravelNode*> candidates = sTravelNodeMap.GetNodes(*startNode->getPosition(), ai::kTravelGenLinkRadius);
        uint32 kept = 0;
        for (auto& endNode : candidates)
        {
            if (kept >= ai::kTravelGenMaxLinksPerNode)
                break;

            if (endNode->IsTransport() && endNode->IsLinked())
                continue;

            if (startNode == endNode)
                continue;

            if (startNode->hasCompletePathTo(endNode))
                continue;

            if (startNode->GetMapId() != endNode->GetMapId())
                continue;

            if (startNode->hasLinkTo(endNode))
                continue;
            if (startNode->hasRouteTo(endNode, true))
            {
                TravelNodeRoute existing = sTravelNodeMap.GetRoute(startNode, endNode, nullptr);
                if (!existing.isEmpty() && ai::TravelGenExistingRouteSufficient(existing.GetTotalDistance(), startNode->getDistance(endNode)))
                    continue;
            }

            uint32 linksBefore = (uint32)startNode->GetLinks()->size();
            if (LinkTravelNodesDetour(startNode, endNode))
                ++kept;
            ++donePairs;
            if (startNode->GetLinks()->size() > linksBefore)
                ++linkedPairs;
        }

        startNode->setLinked(true);
        ++doneNodes;

        // Optional pace: the owner's knob lets a small box breathe between finished nodes (0 turns it off). It is not what
        // keeps memory bounded; the tile working set and the per-map release in generatePaths are.
        if (sPlayerbotAIConfig.travelGraphBuildPause && ai::TravelGenPauseDue(doneNodes))
            std::this_thread::sleep_for(std::chrono::milliseconds(sPlayerbotAIConfig.travelGraphBuildPause));

        // Progress only moves with a finished node: failed attempts are aggregated into the pair counter, so a node that
        // cannot link keeps trying and still logs at most once.
        if (!ai::TravelGenProgressDue(doneNodes, totalNodes, loggedNodes))
            continue;

        loggedNodes = doneNodes;
        uint32 const elapsedSec = (WorldTimer::getMSTime() - startMs) / 1000;
        uint32 const leftNodes = totalNodes > doneNodes ? totalNodes - doneNodes : 0;
        sLog.outString("TortoiseBots: travel walk links %u/%u nodes done, %u pairs tried, %u linked (%u min so far, about %u min left).",
            doneNodes, totalNodes, donePairs, linkedPairs, elapsedSec / 60, ai::TravelGenEtaMinutes(elapsedSec, doneNodes, leftNodes));
    }
}

void TravelNodeMap::generateWalkPathMap(uint32 mapId, BarGoLink* bar)
{
    for (auto& startNode : sTravelNodeMap.GetNodes(WorldPosition(mapId, 1, 1)))
    {
        if (bar)
        {
            m_nMapMtx.lock();
            bar->step();
            m_nMapMtx.unlock();
        }

        if (startNode->IsLinked())
            continue;

        for (auto& endNode : sTravelNodeMap.GetNodes(*startNode->getPosition(), 2000.0f))
        {
            if (endNode->IsTransport() && endNode->IsLinked())
                continue;

            if (startNode == endNode)
                continue;

            if (startNode->hasCompletePathTo(endNode))
                continue;

            if (startNode->GetMapId() != endNode->GetMapId())
                continue;

            startNode->buildPath(endNode, nullptr, false);
        }

        startNode->setLinked(true);
    }
}

void TravelNodeMap::generateWalkPaths()
{
    //Pathfinder
    std::vector<WorldPosition> ppath;

    std::map<uint32, bool> nodeMaps;

    uint32 nodes = 0;

    for (auto& startNode : sTravelNodeMap.GetNodes())
    {
        nodes++;
        nodeMaps[startNode->GetMapId()] = true;
    }

    BarGoLink bar(nodes);

    // Every map pass runs on the calling (world) thread: PathGenerator must query its map on that map's update thread, and
    // the graph is built in the generation boot only.
    for (auto& map : nodeMaps)
        generateWalkPathMap(map.first, &bar);

    sLog.outString(">> Generated paths for " SIZEFMTD " nodes.", sTravelNodeMap.GetNodes().size());
}

void TravelNodeMap::generateHelperNodes(uint32 mapId, BarGoLink* bar)
{
    std::vector<TravelNode*> startNodes = getNodes(WorldPosition(mapId, 1, 1));

    std::vector<std::pair<WorldPosition, std::string>> places_to_reach;

    //Find all places we might want to reach.
    for (auto& node : startNodes)
    {
        if (node->IsTransport())
            continue;

        if (node->GetAreaTriggerId())
            continue;

        if (node->GetRouteSize() > 1000)
            continue;

        places_to_reach.push_back(make_pair(GuidPosition(0, *node->getPosition()), node->GetName()));
    }

    if (places_to_reach.empty() || startNodes.empty())
        return;

    for (auto& pos : places_to_reach)
    {
        std::vector<TravelNode*> startNodes = getNodes(WorldPosition(mapId, 1, 1));
        //Find closest 5 nodes.
        std::partial_sort(startNodes.begin(), startNodes.begin() + std::min(int(startNodes.size()), 5), startNodes.end(), [pos](TravelNode* i, TravelNode* j) {return i->fDist(pos.first) < j->fDist(pos.first); });

        bool found = false;

        for (uint8 i = 0; i < std::min(int(startNodes.size()), 5); i++)
        {
            TravelNode* node = startNodes[i];

            if (node->IsTransport())
                continue;

            if (node->GetAreaTriggerId())
                continue;

            if (node->getPosition()->canPathTo(pos.first, nullptr))
                continue;

            TravelNode* otherNode = getNode(pos.first, nullptr, 1.0f);

            if (otherNode && node->hasLinkTo(otherNode))
                continue;

            for (auto& path : *node->GetPaths())
            {
                WorldPosition prevPoint;
                for (auto& ppoint : path.second.GetPath())
                {
                    if (prevPoint && ppoint.sqDistance2d(prevPoint) < 100.0f)
                        continue;

                    prevPoint = ppoint;

                    if (!ppoint.canPathTo(pos.first, nullptr))
                        continue;

                    std::string name = node->GetName() + " to " + pos.second;
                    sTravelNodeMap.addNode(ppoint, name, false, true);
                    found = true;

                    break;
                }

                if (found)
                    break;
            }

            if (found)
            {
                sTravelNodeMap.generateWalkPathMap(mapId, nullptr);
                break;
            }
        }

        if (!found) {
            std::string name = pos.second;
            sTravelNodeMap.addNode(pos.first, name, false, true);
        }

        m_nMapMtx.lock();
        bar->step();
        m_nMapMtx.unlock();
    }

    for (auto& node : startNodes)
    {
        if (!node->IsTransport())
            node->setLinked(false);
    }

    sTravelNodeMap.generateWalkPathMap(mapId, nullptr);
}

void TravelNodeMap::generateHelperNodes()
{
    //Pathfinder
    std::vector<WorldPosition> ppath;

    std::map<uint32, bool> nodeMaps;

    uint32 old = sTravelNodeMap.GetNodes().size();

    {
        BarGoLink bar(old);

        for (auto& startNode : sTravelNodeMap.GetNodes())
        {
            bar.step();
            nodeMaps[startNode->GetMapId()] = true;
        }
    }


    if (sTravelNodeMap.GetNodes().size() > old)
    {
        sLog.outString("-Calculating walkable paths for %d new nodes.", uint32(sTravelNodeMap.GetNodes().size() - old));
        generateWalkPaths();
    }

    uint32 places_to_reach = 0;

    for (auto& map : nodeMaps)
    {
        std::vector<TravelNode*> startNodes = getNodes(WorldPosition(map.first, 1, 1));
        //Find all places we might want to reach.
        for (auto& node : startNodes)
        {
            if (node->IsTransport())
                continue;

            if (node->GetAreaTriggerId())
                continue;

            if (node->GetRouteSize() > 1000)
                continue;

            places_to_reach++;
        }
    }

    sLog.outString("-Finding new nodes to reach %d nodes that can currently not be properly reached.", places_to_reach);

    BarGoLink bar(places_to_reach);

    for (auto& map : nodeMaps)
        generateHelperNodes(map.first, &bar);

    sLog.outString(">> Generated " SIZEFMTD " helpdernodes.", sTravelNodeMap.GetNodes().size()-old);
}

void TravelNodeMap::generateTaxiPaths()
{
    for (uint32 i = 0; i < sTaxiPathStore.GetNumRows(); ++i)
    {
        TaxiPathEntry const* taxiPath = sTaxiPathStore.LookupEntry(i);

        if (!taxiPath)
            continue;

        TaxiNodesEntry const* startTaxiNode = sTaxiNodesStore.LookupEntry(taxiPath->FromTaxiNode);

        if (!startTaxiNode)
            continue;

        TaxiNodesEntry const* endTaxiNode = sTaxiNodesStore.LookupEntry(taxiPath->ToTaxiNode);

        if (!endTaxiNode)
            continue;

        if (taxiPath->ID >= sTaxiPathNodesByPath.size())
            continue;
        TaxiPathNodeList const& nodes = sTaxiPathNodesByPath[taxiPath->ID];

        if (nodes.empty())
            continue;

        WorldPosition startPos(startTaxiNode->ContinentID, startTaxiNode->Pos.X, startTaxiNode->Pos.Y, startTaxiNode->Pos.Z);
        WorldPosition endPos(endTaxiNode->ContinentID, endTaxiNode->Pos.X, endTaxiNode->Pos.Y, endTaxiNode->Pos.Z);
        if (!startPos.isValid() || !endPos.isValid())
            continue;

        TravelNode* startNode = sTravelNodeMap.GetNode(startPos, nullptr, 15.0f);
        if (!startNode)
            continue;
        TravelNode* endNode = sTravelNodeMap.GetNode(endPos, nullptr, 15.0f);
        if (!endNode)
            continue;
        if (!ai::TravelGenTaxiPathEligible(taxiPath->ID, sTaxiPathNodesByPath.size(), nodes.size(),
                startPos.GetMapId(), endPos.GetMapId(), startPos.IsOverworld(), endPos.IsOverworld(),
                startNode == endNode))
            continue;

        std::vector<WorldPosition> ppath;
        ppath.reserve(nodes.size() + 2);

        if (!(0 < nodes.size() && nodes[0] != nullptr))
            continue;

        WorldPosition firstLeg(nodes[0]->ContinentID, nodes[0]->Loc.X,
            nodes[0]->Loc.Y, nodes[0]->Loc.Z, 0.0);
        if (startNode->fDist(firstLeg) > 0.1f)
            ppath.push_back(*startNode->getPosition());

        for (size_t nodeIndex = 0; nodeIndex < nodes.size(); ++nodeIndex)
        {
            if (!(nodeIndex < nodes.size() && nodes[nodeIndex] != nullptr))
                continue;
            WorldPosition leg(nodes[nodeIndex]->ContinentID, nodes[nodeIndex]->Loc.X,
                nodes[nodeIndex]->Loc.Y, nodes[nodeIndex]->Loc.Z, 0.0);
            if (!leg.isValid() || leg.GetMapId() != startPos.GetMapId())
                continue;
            ppath.push_back(leg);
        }

        if (ppath.empty())
            continue;

        if (endNode->fDist(ppath.back()) > 0.1f)
            ppath.push_back(*endNode->getPosition());

        float totalTime = GetTaxiRouteCost(startPos.GetPathLength(ppath));

        // GetNode above may have added a node at the far end: re-resolve both ends against the final graph.
        startNode = sTravelNodeMap.GetNode(startPos, nullptr, 15.0f);
        endNode = sTravelNodeMap.GetNode(endPos, nullptr, 15.0f);
        if (!startNode || !endNode || startNode == endNode)
            continue;

        TravelNodePath travelPath(0.1f, totalTime, (uint8)TravelNodePathType::flightPath, i, true);
        travelPath.setPath(ppath);

        startNode->setPathTo(endNode, travelPath);
    }
}

void TravelNodeMap::removeLowNodes()
{
    std::vector<TravelNode*> goodNodes;
    std::vector<TravelNode*> remNodes;
    for (auto& node : sTravelNodeMap.GetNodes())
    {
        if (!node->getPosition()->IsOverworld())
            continue;

        if (std::find(goodNodes.begin(), goodNodes.end(), node) != goodNodes.end())
            continue;

        if (std::find(remNodes.begin(), remNodes.end(), node) != remNodes.end())
            continue;

        std::vector<TravelNode*> nodes = node->GetNodeMap(true);

        if (nodes.size() < ai::kTravelGenPruneComponentSize)
        {
            std::vector<TravelNode*> removable = ai::TravelGenPrunableComponentMembers(nodes,
                [this](TravelNode* member) { return isStartNode(member); });
            ai::TravelGenAppendUniqueRemovals(remNodes, removable);
        }
        else
            goodNodes.insert(goodNodes.end(), nodes.begin(), nodes.end());
    }

    for (auto& node : remNodes)
        sTravelNodeMap.removeNode(node);

    sLog.outString("-Removed %d nodes had below 5 connections to other nodes.", (uint32)remNodes.size());
}

void TravelNodeMap::removeUselessPathMap(uint32 mapId)
{
    //Clean up node links
    for (auto& startNode : sTravelNodeMap.GetNodes(WorldPosition(mapId, 1, 1)))
    {
        for (auto& path : *startNode->GetPaths())
            if (path.second.getComplete() && startNode->hasLinkTo(path.first))
                ASSERT(true);
    }
    uint32 it = 0, rem = 0;
    while (true)
    {
        uint32 rem = 0;
        //Clean up node links
        for (auto& startNode : sTravelNodeMap.GetNodes(WorldPosition(mapId, 1, 1)))
        {
            if (startNode->cropUselessLinks())
                rem++;
        }

        for (auto& startNode : sTravelNodeMap.GetNodes(WorldPosition(mapId, 1, 1)))
        {
            startNode->clearRoutes();
        }

        if (!rem)
            break;

        hasToSave = true;

        it++;

        sLog.outDetail("MapId %d Iteration %d, removed %d", mapId, it, rem);
    }
}

void TravelNodeMap::removeUselessPaths()
{
    //Pathfinder
    std::vector<WorldPosition> ppath;

    std::map<uint32, bool> nodeMaps;

    for (auto& startNode : sTravelNodeMap.GetNodes())
    {
        nodeMaps[startNode->GetMapId()] = true;
    }

    BarGoLink bar(nodeMaps.size());
    for (auto& map : nodeMaps)
    {
        removeUselessPathMap(map.first);
        bar.step();
    }
}

void TravelNodeMap::calculatePathCosts()
{
    BarGoLink bar(sTravelNodeMap.GetNodes().size());

    uint32 calculated = 0;

    // The cost pass reads liquids (terrain and vmap tiles) along every stored path. It runs per map so the tiles of one map
    // are opened once, and the map's terrain is given back before the next map starts: the world's grid collector does not
    // run while the graph is built, so nothing else would free it.
    std::map<uint32, bool> nodeMaps;
    for (auto& startNode : GetNodes())
        nodeMaps[startNode->GetMapId()] = true;

    for (auto const& mapEntry : nodeMaps)
    {
        for (auto& startNode : GetNodes(WorldPosition(mapEntry.first, 1, 1)))
        {
            bar.step();

            for (auto& path : *startNode->GetLinks())
            {
                TravelNodePath* nodePath = path.second;

                if (path.second->getPathType() != TravelNodePathType::walk)
                    continue;

                if (nodePath->GetCalculated())
                    continue;

                nodePath->calculateCost();
                ++calculated;
            }
        }

        tbhost::travel::GenCollectTerrain();
    }

    sLog.outString(">> Calculated cost for %u paths.", calculated);
}

void TravelNodeMap::generatePaths(bool helpers)
{
    (void)helpers;
    if (m_nodes.empty())
        return;

    std::map<uint32, bool> nodeMaps;
    for (auto& startNode : GetNodes())
        nodeMaps[startNode->GetMapId()] = true;

    uint32 totalNodes = 0;
    for (auto& startNode : GetNodes())
        if (!startNode->IsLinked())
            ++totalNodes;

    uint32 doneNodes = 0, donePairs = 0, linkedPairs = 0, loggedNodes = 0;
    uint32 startMs = WorldTimer::getMSTime();
    sLog.outString("TortoiseBots: travel walk links started for %u nodes.", totalNodes);

    std::vector<uint32> mapIds;
    for (auto& entry : nodeMaps)
        mapIds.push_back(entry.first);
    std::sort(mapIds.begin(), mapIds.end());

    // Single-threaded: navmesh tile loading is not thread-safe. Each finished map gives back the navmesh tiles the build
    // loaded for it and the terrain/vmaps its reads opened, so memory does not grow with the number of maps.
    for (uint32 mapId : mapIds)
    {
        generateWalkPathMapSync(mapId, doneNodes, totalNodes, donePairs, linkedPairs, loggedNodes, startMs);
        WorldPosition::unloadMapAndVMaps(mapId);
        tbhost::travel::GenCollectTerrain();
    }

    sLog.outString("TortoiseBots: travel walk links done: %u of %u nodes, %u pairs tried, %u linked (%us).",
        doneNodes, totalNodes, donePairs, linkedPairs, (WorldTimer::getMSTime() - startMs) / 1000);

    // Taxi links run before removeLowNodes so flight-master nodes stay linked when components are counted.
    sLog.outString("-Generating taxi paths");
    generateTaxiPaths();

    sLog.outString("-Removing useless nodes");
    removeLowNodes();
    sLog.outString("-Removing useless paths");
    for (uint32 mapId : mapIds)
        removeUselessPathMap(mapId);

    printMap();

    sLog.outString("-Calculating path costs");
    calculatePathCosts();

    hasToGen = false;
    hasToFullGen = false;
    hasToSave = true;
}

void TravelNodeMap::generateAll()
{
    if (m_nodes.empty())
    {
        // hasToFullGen is set by loadNodeStore only when the tables were read and are empty. A missing or incomplete
        // table leaves it clear (emptyGraph): seeding from world data every boot could never be saved, so the guard's line
        // is the whole answer.
        if (!hasToFullGen)
            return;

        if (!sPlayerbotAIConfig.generateTravelNodes)
        {
            sLog.outInfo("TortoiseBots: travel-node dataset is empty and AiPlayerbot.GenerateTravelNodes=0; using direct movement.");
            return;
        }

        builtFromEmptyStore = true;
        sLog.outString("TortoiseBots: building the bot travel map; it can take several minutes, with long quiet stretches.");
        sLog.outString("TortoiseBots: do not stop the server; if you do, nothing is saved and the next start begins again.");
        sLog.outString("-Generating nodes");
        generateNodes();
        // The seeding pass read zone names, heights and liquids all over every map. The world's grid collector is not
        // running yet, so give that terrain and those vmaps back before the walk pass asks for its own.
        tbhost::travel::GenCollectTerrain();
        hasToFullGen = true;
        hasToGen = true;
        hasToSave = true;
    }
    else if (!sPlayerbotAIConfig.generateTravelNodes)
    {
        hasToGen = false;
        hasToFullGen = false;
    }

    if (hasToGen || hasToFullGen)
    {
        if (!sPlayerbotAIConfig.generateTravelNodes)
            sLog.outString("TortoiseBots: travel graph has unlinked nodes; generation is disabled, using direct movement.");
        else
            generatePaths(false);
    }

    // The saved graph can predate a custom vehicle and can predate the land
    // route into a configured zone. Add the allowed transport stops, mark the
    // excluded zone's nodes, then join configured walk zones to the main walk
    // component. All three are graph edits, so they ride on generation being
    // enabled; otherwise the graph stays exactly as loaded.
    if (sPlayerbotAIConfig.generateTravelNodes)
    {
        refreshAllowedCustomTransportNodes();
        classifyTravelZoneNodes();
        bridgeWalkZoneNodes();
        ensureStartNodes();
    }
    else
    {
        // Marking is a read-side filter; it costs nothing and keeps an
        // operator's exclusion list effective even with generation off.
        classifyTravelZoneNodes();
    }

    sLog.outString("-Calculating mapoffset");
    calcMapOffset();

    sLog.outString("-Generating maptransfers");
    sTravelMgr.LoadMapTransfers();

    // The bundled graph can use flight IDs from a different DBC layout.
    // Refresh native IDs AND geometry before coverage/route queries, not
    // only when generating walking paths. This does not dirty the SQL cache
    // or reset bots; the small native flight pass runs once per startup.
    sLog.outString("-Generating taxi paths");
    generateTaxiPaths();

    sLog.outString("-Calculating coverage"); // This prevents crashes when bots from multiple maps try to calculate this on the fly.
    for (auto& node : GetNodes())
        node->hasRouteTo(node);
}

void TravelNodeMap::printMap()
{
    if (!sPlayerbotAIConfig.hasLog("travelNodes.csv") && !sPlayerbotAIConfig.hasLog("travelPaths.csv"))
        return;

    printf("\r [Qgis] \r\x3D");
    fflush(stdout);

    sPlayerbotAIConfig.openLog("travelNodes.csv", "w");
    sPlayerbotAIConfig.openLog("travelPaths.csv", "w");

    std::vector<TravelNode*> anodes = getNodes();

    uint32 nr = 0;

    for (auto& node : anodes)
    {
        node->print(hasToSave);
    }
}

void TravelNodeMap::printNodeStore()
{
    std::string nodeStore = "TravelNodeStore.h";

    if (!sPlayerbotAIConfig.hasLog(nodeStore))
        return;

    printf("\r [Map] \r\x3D");
    fflush(stdout);

    sPlayerbotAIConfig.openLog(nodeStore, "w");

    std::unordered_map<TravelNode*, uint32> saveNodes;

    std::vector<TravelNode*> anodes = getNodes();

    sPlayerbotAIConfig.log(nodeStore, "#pragma once");
    sPlayerbotAIConfig.log(nodeStore, "#include \"TravelMgr.h\"");
    sPlayerbotAIConfig.log(nodeStore, "namespace ai");
    sPlayerbotAIConfig.log(nodeStore, "    {");
    sPlayerbotAIConfig.log(nodeStore, "    class TravelNodeStore");
    sPlayerbotAIConfig.log(nodeStore, "    {");
    sPlayerbotAIConfig.log(nodeStore, "    public:");
    sPlayerbotAIConfig.log(nodeStore, "    static void loadNodes()");
    sPlayerbotAIConfig.log(nodeStore, "    {");
    sPlayerbotAIConfig.logf(nodeStore, "        TravelNode** nodes = new TravelNode*[%d];", (int)anodes.size());

    for (uint32 i = 0; i < anodes.size(); i++)
    {
        TravelNode* node = anodes[i];

        std::ostringstream out;

        std::string name = node->GetName();
        name.erase(remove(name.begin(), name.end(), '\"'), name.end());

        //        struct addNode {uint32 node; WorldPosition point; std::string name; bool isPortal; bool isTransport; uint32 transportId; };
        out << std::fixed << std::setprecision(2) << "        addNodes.push_back(addNode{" << i << ",";
        out << "WorldPosition(" << node->GetMapId() << ", " << node->getX() << "f, " << node->getY() << "f, " << node->getZ() << "f, " << node->getO() << "f),";
        out << "\"" << name << "\"";
        if (node->IsTransport())
            out << "," << (node->IsTransport() ? "true" : "false") << "," << node->GetTransportId();
        out << "});";

        /*
                out << std::fixed << std::setprecision(2) << "        nodes[" << i << "] = sTravelNodeMap.addNode(&WorldPosition(" << node->GetMapId() << "," << node->getX() << "f," << node->getY() << "f," << node->getZ() << "f,"<< node->getO() <<"f), \""
                    << name << "\", " << (node->IsImportant() ? "true" : "false") << ", true";
                if (node->IsTransport())
                    out << "," << (node->IsTransport() ? "true" : "false") << "," << node->GetTransportId();

                out << ");";
                */
        sPlayerbotAIConfig.log(nodeStore, out.str().c_str());

        saveNodes.insert(std::make_pair(node, i));
    }

    for (uint32 i = 0; i < anodes.size(); i++)
    {
        TravelNode* node = anodes[i];

        for (auto& Link : *node->GetLinks())
        {
            std::ostringstream out;

            //        struct linkNode { uint32 node1; uint32 node2; float distance; float extraCost; bool isPortal; bool isTransport; uint32 maxLevelMob; uint32 maxLevelAlliance; uint32 maxLevelHorde; float swimDistance; };

            out << std::fixed << std::setprecision(2) << "        linkNodes3.push_back(linkNode3{" << i << "," << saveNodes.find(Link.first)->second << ",";
            out << Link.second->print() << "});";

            //out << std::fixed << std::setprecision(1) << "        nodes[" << i << "]->setPathTo(nodes[" << saveNodes.find(Link.first)->second << "],TravelNodePath(";
            //out << Link.second->print() << "), true);";
            sPlayerbotAIConfig.log(nodeStore, out.str().c_str());
        }
    }

    sPlayerbotAIConfig.log(nodeStore, "	}");
    sPlayerbotAIConfig.log(nodeStore, "};");
    sPlayerbotAIConfig.log(nodeStore, "}");

    printf("\r [Done] \r\x3D");
    fflush(stdout);
}

void TravelNodeMap::saveNodeStore(bool force)
{
    if (!hasToSave && !force)
        return;

    bool const fromEmptyStore = builtFromEmptyStore;
    builtFromEmptyStore = false;

    if (!tbhost::travel::NodeStoreWritable())
    {
        if (ai::DecideTravelGenPersistNotice(fromEmptyStore, false, 0) == ai::TravelGenPersistNotice::NotWritable)
            sLog.outInfo("TortoiseBots: the travel-node tables are missing or incomplete; nothing saved and the next start will build again.");
        else
            sLog.outInfo("TortoiseBots: the travel-node tables are missing or incomplete; nothing saved");
        return;
    }

    hasToSave = false;

    std::unordered_map<TravelNode*, uint32> saveNodes;
    std::vector<TravelNode*> anodes = sTravelNodeMap.GetNodes();

    std::sort(anodes.begin(), anodes.end(), [](TravelNode* i, TravelNode* j) {return i->GetName() + std::to_string(i->GetMapId()) + std::to_string(i->getX()) < j->GetName() + std::to_string(j->GetMapId()) + std::to_string(j->getX()); });

    tbhost::travel::DbBegin();

    tbhost::travel::NodeExecute("DELETE FROM ai_playerbot_travelnode");
    tbhost::travel::NodeExecute("DELETE FROM ai_playerbot_travelnode_link");
    tbhost::travel::NodeExecute("DELETE FROM ai_playerbot_travelnode_path");

    BarGoLink bar(anodes.size());
    for (uint32 i = 0; i < anodes.size(); i++)
    {
        TravelNode* node = anodes[i];

        std::string name = node->GetName();
        name.erase(remove(name.begin(), name.end(), '\''), name.end());

        tbhost::travel::NodeExecute("INSERT INTO `ai_playerbot_travelnode` (`id`, `name`, `map_id`, `x`, `y`, `z`, `linked`) VALUES ('%u', '%s', '%d', '%f', '%f', '%f', '%d')"
            , i, name.c_str(), node->GetMapId(), node->getX(), node->getY(), node->getZ(), (node->IsLinked() ? 1 : 0));

        saveNodes.insert(std::make_pair(node, i));

        bar.step();
    }

    sLog.outString(">> Saved " SIZEFMTD " travelNodes.", anodes.size());

    {
        uint32 paths = 0, points = 0;
        BarGoLink bar(anodes.size());

        for (uint32 i = 0; i < anodes.size(); i++)
        {
            TravelNode* node = anodes[i];

            std::vector<std::pair<TravelNode*, TravelNodePath*>> links;

            for (auto& link : *node->GetLinks())
                links.push_back(std::make_pair(link.first, link.second));

            std::sort(links.begin(), links.end(), [](std::pair<TravelNode*, TravelNodePath*> i, std::pair<TravelNode*, TravelNodePath*> j) {return i.first->GetName() + std::to_string(i.first->GetMapId()) + std::to_string(i.first->getX()) < j.first->GetName() + std::to_string(j.first->GetMapId()) + std::to_string(j.first->getX()); });

            for (auto& link : links)
            {
                TravelNodePath* path = link.second;
                auto targetIt = saveNodes.find(link.first);
                if (targetIt == saveNodes.end())
                    continue;

                tbhost::travel::NodeExecute("INSERT INTO `ai_playerbot_travelnode_link` (`node_id`, `to_node_id`,`type`,`object`,`distance`,`swim_distance`, `extra_cost`,`calculated`, `max_creature_0`,`max_creature_1`,`max_creature_2`) VALUES ('%d','%d', '%d', '%lu', '%f', '%f', '%f', '%d', '%d', '%d', '%d')"
                    , i
                    , targetIt->second
                    , uint8(path->getPathType())
                    , path->getPathObject()
                    , path->getDistance()
                    , path->GetSwimDistance()
                    , path->GetExtraCost()
                    , (path->GetCalculated() ? 1 : 0)
                    , path->GetMaxLevelCreature()[0]
                    , path->GetMaxLevelCreature()[1]
                    , path->GetMaxLevelCreature()[2]);

                paths++;

                std::vector<WorldPosition> ppath = path->GetPath();

                for (uint32 j = 0; j < ppath.size(); j++)
                {
                    WorldPosition point = ppath[j];
                    tbhost::travel::NodeExecute("INSERT INTO `ai_playerbot_travelnode_path` (`node_id`, `to_node_id`, `nr`, `map_id`, `x`, `y`, `z`) VALUES ('%d', '%d', '%d','%d', '%f', '%f', '%f')"
                        , i
                        , targetIt->second
                        , j
                        , point.GetMapId()
                        , point.getX()
                        , point.getY()
                        , point.getZ());

                    points++;
                }
            }

            bar.step();
        }

        tbhost::travel::DbCommit();

        sLog.outString(">> Saved %d travelNode Paths, %d points.", paths,points);
    }

    switch (ai::DecideTravelGenPersistNotice(fromEmptyStore, true, anodes.size()))
    {
    case ai::TravelGenPersistNotice::SavedReuseOnNextBoot:
        sLog.outString("TortoiseBots: travel map saved (" SIZEFMTD " nodes). This happens once, on the first start only; later starts just load it.",
            anodes.size());
        break;
    case ai::TravelGenPersistNotice::EmptyStoreRemains:
        sLog.outString("TortoiseBots: travel map build produced 0 nodes; the store remains empty and the next start will build again.");
        break;
    case ai::TravelGenPersistNotice::None:
    case ai::TravelGenPersistNotice::NotWritable:
        break;
    }
}

void TravelNodeMap::loadNodeStore()
{
    // The node store is optional module data: a database without the three tables (or with a missing column) reads as an empty
    // graph, one line, and travel then does nothing. The query guard asks information_schema first, because the core's
    // connection aborts the server on a missing table instead of answering null.
    if (sPlayerbotAIConfig.generateTravelNodes)
        tbhost::travel::EnsureNodeTables();

    builtFromEmptyStore = false;

    bool missing = false;

    auto const emptyGraph = [this](char const* why)
    {
        ClearSharedWalkLegCache();
        for (TravelNode* node : m_nodes)
            delete node;

        m_nodes.clear();
        m_startNodes.clear();
        m_map_nodes.clear();
        hasToGen = false;
        hasToFullGen = false;
        builtFromEmptyStore = false;
        sLog.outInfo("TortoiseBots: %s; the travel graph stays empty and travel does nothing", why);
    };

    std::string query = "SELECT `id`, `name`, `map_id`, `x`, `y`, `z`, `linked` FROM `ai_playerbot_travelnode`";

    std::unordered_map<uint32, TravelNode*> saveNodes;

    {
        auto result = tbhost::travel::NodeQuery(query.c_str(), &missing);

        if (missing)
        {
            emptyGraph("the travel-node tables are missing or incomplete");
            return;
        }

        if (result)
        {
            BarGoLink bar(result->GetRowCount());
            do
            {
                Field* fields = result->Fetch();
                bar.step();

                TravelNode* node = addNode(WorldPosition(fields[2].GetUInt32(), fields[3].GetFloat(), fields[4].GetFloat(), fields[5].GetFloat()), fields[1].GetString(), true);

                if (fields[6].GetBool())
                    node->setLinked(true);
                else
                    hasToGen = true;

                saveNodes.insert(std::make_pair(fields[0].GetUInt32(), node));

            } while (result->NextRow());

            sLog.outString(">> Loaded " SIZEFMTD " travelNodes.", saveNodes.size());
        }
        else
        {
            // Empty store: generateAll() seeds the node locations and runs the full pass below (or skips both when the
            // flag is off). No early return: the link/path loads still run, so a node-only dataset resumes cleanly.
            hasToFullGen = true;
            sLog.outInfo("TortoiseBots: travel-node dataset is empty; node seeding starts at startup, walk links follow synchronously");
        }
    }

    {
        //                     0        1          2    3      4         5              6          7          8               9             10
        std::string query = "SELECT `node_id`, `to_node_id`, `type`, `object`, `distance`, `swim_distance`, `extra_cost`, `calculated`, `max_creature_0`, `max_creature_1`, `max_creature_2` FROM `ai_playerbot_travelnode_link`";

        auto result = tbhost::travel::NodeQuery(query.c_str(), &missing);

        if (missing)
        {
            emptyGraph("the travel-node link table is missing or incomplete");
            return;
        }

        if (result)
        {
            uint32 skippedUnknownNode = 0, skippedCrossMapWalk = 0, skippedInvalidType = 0;
            BarGoLink bar(result->GetRowCount());
            do
            {
                Field* fields = result->Fetch();
                bar.step();

                auto startIt = saveNodes.find(fields[0].GetUInt32());
                auto endIt = saveNodes.find(fields[1].GetUInt32());
                if (startIt == saveNodes.end() || endIt == saveNodes.end())
                {
                    ++skippedUnknownNode;
                    continue;
                }

                TravelNode* startNode = startIt->second;
                TravelNode* endNode = endIt->second;

                // An unknown or invalid link type is no route.
                if (!ai::travel_graph::LinkTypeKnown(fields[2].GetUInt8()))
                {
                    ++skippedInvalidType;
                    continue;
                }

                // A walk link joins two nodes of one map (the loader trusts no data a walk cannot follow).
                if (!ai::travel_graph::WalkLinkMapsConsistent(fields[2].GetUInt8(), startNode->GetMapId(), endNode->GetMapId()))
                {
                    ++skippedCrossMapWalk;
                    continue;
                }

                startNode->setPathTo(endNode, TravelNodePath(fields[4].GetFloat(), fields[6].GetFloat(), fields[2].GetUInt8(), fields[3].GetUInt64(), fields[7].GetBool(), { fields[8].GetUInt8(),fields[9].GetUInt8(),fields[10].GetUInt8() }, fields[5].GetFloat()), true);

                if (!fields[7].GetBool())
                    hasToGen = true;

            } while (result->NextRow());

            sLog.outString(">> Loaded " SIZEFMTD " travelNode paths.", result->GetRowCount());
            if (skippedInvalidType)
                sLog.outString(">> Skipped %u travelNode links with an unknown or invalid link type.", skippedInvalidType);
            if (skippedUnknownNode || skippedCrossMapWalk)
                sLog.outString(">> Skipped %u travelNode links to an unknown node and %u walk links between two maps.",
                    skippedUnknownNode, skippedCrossMapWalk);
        }
        else
        {
            sLog.outString();
            sLog.outErrorDb(">> Error loading travelNode links.");
        }
    }

    {
        //                     0        1           2   3      4   5  6
        std::string query = "SELECT `node_id`, `to_node_id`, `nr`, `map_id`, `x`, `y`, `z` FROM `ai_playerbot_travelnode_path` ORDER BY `node_id`, `to_node_id`, `nr`";

        auto result = tbhost::travel::NodeQuery(query.c_str(), &missing);

        if (missing)
        {
            emptyGraph("the travel-node path table is missing or incomplete");
            return;
        }

        if (result)
        {
            uint32 droppedCrossMapPath = 0;
            BarGoLink bar(result->GetRowCount());
            do
            {
                Field* fields = result->Fetch();
                bar.step();

                auto startIt = saveNodes.find(fields[0].GetUInt32());
                auto endIt = saveNodes.find(fields[1].GetUInt32());
                if (startIt == saveNodes.end() || endIt == saveNodes.end())
                    continue;

                TravelNode* startNode = startIt->second;
                TravelNode* endNode = endIt->second;

                if (!startNode->hasPathTo(endNode))
                    continue;

                TravelNodePath* path = startNode->GetPathTo(endNode);

                // A walk link whose path leaves its map is dropped whole (its later rows then find no link): the bot would walk
                // a "path" through another map's coordinates.
                if (!ai::travel_graph::WalkPathPointOnLinkMap(uint8(path->getPathType()), startNode->GetMapId(), fields[3].GetUInt32()))
                {
                    startNode->removeLinkTo(endNode, true);
                    ++droppedCrossMapPath;
                    continue;
                }

                // The rows arrive ordered by `nr`, so each is appended once: no per-point copy of the path grown so far.
                path->appendPathPoint(WorldPosition(fields[3].GetUInt32(), fields[4].GetFloat(), fields[5].GetFloat(), fields[6].GetFloat()));

                if (path->GetCalculated())
                    path->setComplete(true);

            } while (result->NextRow());

            sLog.outString(">> Loaded " SIZEFMTD " travelNode paths points.", result->GetRowCount());
            if (droppedCrossMapPath)
                sLog.outString(">> Dropped %u walk links whose path runs through another map.", droppedCrossMapPath);
        }
        else
        {
            sLog.outString();
            sLog.outErrorDb(">> Error loading travelNode paths.");
        }

        //Hotfix inverses transport paths. No longer needed if using db data after (todo date when refreshing next nodes)

        for (auto& node : getNodes())
        {
            for (auto& [endNode, path] : *node->GetPaths())
            {
                if (path.getPathType() != TravelNodePathType::transport)
                    continue;

                if (path.GetPath().empty())
                    continue;

                if (path.GetPath().front() == *node->getPosition() || path.GetPath().back() == *endNode->getPosition())
                    continue;

                if (path.GetPath().front() != *endNode->getPosition() || path.GetPath().back() != *node->getPosition())
                    continue;

                std::vector<WorldPosition> newPath = path.GetPath();
                std::reverse(newPath.begin(), newPath.end());
                path.setPath(newPath);
            }
        }

        //Hotfix taxipaths not starting at nodes. No longer needed if using db data after (todo date when refreshing next nodes)
        for (auto& node : getNodes())
        {
            for (auto& [endNode, path] : *node->GetPaths())
            {
                if (path.getPathType() != TravelNodePathType::flightPath)
                    continue;

                if (path.GetPath().empty())
                    continue;

                if (path.GetPath().front() == *node->getPosition() || path.GetPath().back() == *endNode->getPosition())
                    continue;

                std::vector<WorldPosition> oldPath = path.GetPath();
                std::vector<WorldPosition> newPath;

                newPath.push_back(*node->getPosition());

                newPath.insert(newPath.end(), oldPath.begin(), oldPath.end());

                newPath.push_back(*endNode->getPosition());

                path.setPath(newPath);
            }
        }
    }
}

void TravelNodeMap::calcMapOffset()
{
    mapOffsets.push_back(std::make_pair(0, WorldPosition(0, 0, 0, 0, 0)));
    mapOffsets.push_back(std::make_pair(1, WorldPosition(1, -3680.0, 13670.0, 0, 0)));

    std::vector<uint32> mapIds;

    for (auto& node : m_nodes)
    {
        if (!node->getPosition()->IsOverworld())
            if (std::find(mapIds.begin(), mapIds.end(), node->GetMapId()) == mapIds.end())
                mapIds.push_back(node->GetMapId());
    }

    std::sort(mapIds.begin(), mapIds.end());

    std::vector<WorldPosition> min, max;

    for (auto& mapId : mapIds)
    {
        bool doPush = true;
        for (auto& node : m_nodes)
        {
            if (node->GetMapId() != mapId)
                continue;

            if (doPush)
            {
                min.push_back(*node->getPosition());
                max.push_back(*node->getPosition());
                doPush = false;
            }
            else
            {
                min.back().setX(std::min(min.back().getX(), node->getX()));
                min.back().setY(std::min(min.back().getY(), node->getY()));
                max.back().setX(std::max(max.back().getX(), node->getX()));
                max.back().setY(std::max(max.back().getY(), node->getY()));
            }
        }
    }

    WorldPosition curPos = WorldPosition(0, -13000, -13000, 0, 0);
    WorldPosition endPos = WorldPosition(0, 3000, -13000, 0, 0);

    uint32 i = 0;
    float maxY = 0;
    //+X -> -Y
    for (auto& mapId : mapIds)
    {
        mapOffsets.push_back(std::make_pair(mapId, WorldPosition(mapId, curPos.getX() - min[i].getX(), curPos.getY() - max[i].getY(), 0, 0)));

        maxY = std::max(maxY, (max[i].getY() - min[i].getY() + 500));
        curPos.setX(curPos.getX() + (max[i].getX() - min[i].getX() + 500));

        if (curPos.getX() > endPos.getX())
        {
            curPos.setY(curPos.getY() - maxY);
            curPos.setX(-13000);
        }
    }
}

#define PRINT_PATH(link, path)                                                                                                                                                                                                  \
    if (sPlayerbotAIConfig.hasLog("deadzone.csv"))                                                                                                                                                                              \
    {                                                                                                                                                                                                                           \
        std::ostringstream out;                                                                                                                                                                                                 \
        out << sPlayerbotAIConfig.GetTimestampStr() << "+00," << bot->GetName() << "," << type << "," << uid << "," << reason << "," << prevReason << "," << status << "," << startPos.print() << "," << endPos.print() << ","; \
        WorldPosition().printWKT(link, out, 1);                                                                                                                                                                                 \
        WorldPosition().printWKT(path, out, 1);                                                                                                                                                                                 \
        out << "type=0 points=" << route.size() << " reach=" << std::fixed << std::setprecision(1) << targetDist << " target=" << targetDist << " remain=" << endPos.distance(path.back()) << "," << path.back();               \
        sPlayerbotAIConfig.log("deadzone.csv", out.str().c_str());                                                                                                                                                              \
    }

TravelNodeMap::PathFindResult TravelNodeMap::testPathToLoop(const WorldPosition& startPos, const WorldPosition& endPos, const Unit* bot, uint64 uid, std::vector<WorldPosition> route, std::string type) const
{
    PathFindResult result = {PATHFIND_BLANK, {}};
    std::vector<WorldPosition> link = {startPos, endPos};

    if (!bot)
        return result;

    std::string reason = "none", prevReason = "none";

    Player* player = (Player*)bot;
    if (PlayerbotAIStorage::Instance().GetAI(player))
    {
        if (!PlayerbotAIStorage::Instance().GetAI(player)->GetLastEvent().getSource().empty())
            reason = PlayerbotAIStorage::Instance().GetAI(player)->GetLastEvent().getSource();

        AiObjectContext* context = PlayerbotAIStorage::Instance().GetAI(player)->GetAiObjectContext();
        if (context)
        {
            LastMovement& lastMove = context->GetValue<LastMovement&>("last movement")->Get();
            if (!(!lastMove.moveEvent) && !lastMove.moveEvent.getSource().empty())
            {
                prevReason = lastMove.moveEvent.getSource();
            }
        }
    }



    if (uid == 0)
        uid = urand(0, UINT32_MAX) * urand(0, UINT32_MAX);

    float targetDist = startPos.distance(endPos);
    std::string status = "ok";

    if (!route.empty())
    {
        if (type == "route")
            status = "route";

        PRINT_PATH(link, route)

        result.type = PATHFIND_NORMAL;
        result.path = route;

        return result;
    }

    std::vector<WorldPosition> fullPath = startPos.GetPathTo(endPos, bot);

    if (endPos.isPathTo(fullPath, 1.0f))
    {
        result.type = PATHFIND_NORMAL;
        result.path = fullPath;
        status = "ok";

        PRINT_PATH(link, fullPath)

        return result;
    }

    std::unique_ptr<PathGenerator> strictFinder = std::make_unique<PathGenerator>(bot);
    WorldPosition::ExcludeSteepSlopes(*strictFinder);
    std::unique_ptr<PathGenerator> pathfinder = std::make_unique<PathGenerator>(bot);
    Movement::PointsArray points;
    PathType pathType;
    WorldPosition currentPos = startPos;
    fullPath = {currentPos};

    for (uint8 i = 0; i < 40; i++)
    {
        strictFinder->CalculatePath(currentPos.getX(), currentPos.getY(), currentPos.getZ(), endPos.getX(), endPos.getY(), endPos.getZ(), false);
        pathType = PathType(static_cast<uint32>(strictFinder->GetPathType()));
        points = strictFinder->GetPath();
        // The flag over-marks stairs a player walks: when strict does not
        // reach, the permissive answer is graded and a climb a player could
        // take replaces the strict leg.
        if (WorldPosition::FellBackToPermissive(pathType))
        {
            pathfinder->CalculatePath(currentPos.getX(), currentPos.getY(), currentPos.getZ(), endPos.getX(), endPos.getY(), endPos.getZ(), false);
            if (WorldPosition::PermissivePathWalkable(pathfinder->GetPath()))
            {
                pathType = PathType(static_cast<uint32>(pathfinder->GetPathType()));
                points = pathfinder->GetPath();
            }
        }

        std::vector<WorldPosition> subPath = currentPos.fromPointsArray(points);

        if (!(pathType & PathType::PATHFIND_INCOMPLETE) && !(pathType & PathType::PATHFIND_NORMAL))
            break;

        if (subPath.empty() || currentPos.distance(subPath.back()) < sPlayerbotAIConfig.targetPosRecalcDistance)
            break;

        fullPath.insert(fullPath.end(), std::next(subPath.begin(), 1), subPath.end());

        currentPos = subPath.back();

        if (endPos.isPathTo(subPath))
            break;
    }

    result.type = pathType;
    result.path = fullPath;

    if (fullPath.size() < 2) //No path at all.
    {
        status = "no path";
        PRINT_PATH(link, fullPath)
        return result;
    }

    if (fullPath.size() == 2 && fullPath.front().distance(fullPath.back()) > 5.0f)
    {
        status = "no path jump";
        PRINT_PATH(link, fullPath)
        return result;
    }

    if (endPos.isPathTo(fullPath)) //We reached the end correctly but only after it failed before?
    {
        status = "ok on debug";
        PRINT_PATH(link, fullPath)
        return result;
    }

    float distRemaining = fullPath.back().distance(endPos);
    float distRatio = distRemaining / targetDist;

    if (distRatio > 0.9f)
        status = "stuck at start";
    else if (distRemaining < 5.0f)     // tune this — close in absolute terms
        status = "near miss 5y";
    else if (distRemaining < 10.0f) // tune this — close in absolute terms
        status = "near miss 10y";
    if (distRatio <= 0.1f)
        status = "near miss 10%";
    if (distRatio <= 0.2f)
        status = "near miss 20%";
    else
        status = "partial";

    PRINT_PATH(link, fullPath)

    return result;
}

WorldPosition TravelNodeMap::getMapOffset(uint32 mapId)
{
    for (auto& offset : mapOffsets)
    {
        if (offset.first == mapId)
            return offset.second;
    }

    return WorldPosition(mapId, 0, 0, 0, 0);
}
