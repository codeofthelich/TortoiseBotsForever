
#include "playerbot/GroupMembers.h"
#include "playerbot/playerbot.h"
#include "CollisionValue.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/FormationStationPolicy.h"
#include "playerbot/strategy/values/Formations.h"
#include "playerbot/strategy/values/LastMovementValue.h"

#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "CellImpl.h"
#include "host/TbGridHelpers.h"

using namespace ai;

bool CollisionValue::Calculate()
{
    Unit* target = AI_VALUE(Unit*, qualifier);
    if (!target)
        return false;

    bool stationHoldsSlot = false;
    if (Formation* formation = AI_VALUE(Formation*, "formation"))
    {
        FormationStationMemory const& station = AI_VALUE(LastMovement&, "last movement").formationStation;
        stationHoldsSlot = FormationStationHoldsSlot(station, formation->GetSerial(),
            bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY());
    }
    Unit* followTarget = stationHoldsSlot ? AI_VALUE(Unit*, "follow target") : nullptr;
    Group* group = bot->GetGroup();

    std::list<Unit*> targets;
    float range = sPlayerbotAIConfig.contactDistance;
    MaNGOS::AnyUnitInObjectRangeCheck u_check(bot, range);
    TortoiseBots::units::VisitUnits(bot, targets, u_check, range);

    for (std::list<Unit*>::iterator i = targets.begin(); i != targets.end(); ++i)
    {
        Unit* other = *i;
        if (bot == other) continue;

        if (!bot->CanSeeOrDetect(other))
            continue;

        // A pet or guardian of the bot or of a party member counts as the party (#1286:
        // a hunter's own pet stood inside her settled slot and looped collision/station).
        ObjectGuid const ownerGuid = other->GetCharmerOrOwnerGUID();
        bool const partyPet = !ownerGuid.IsEmpty() &&
            (ownerGuid == bot->GetGUID() || (group && group->IsMember(ownerGuid)));
        bool const partyOrLeader = partyPet || (group && group->IsMember(other->GetGUID())) ||
            (followTarget && followTarget->GetGUID() == other->GetGUID());
        if (!CollisionUnstackAllowed(stationHoldsSlot, partyOrLeader))
            continue;

        float dist = sServerFacade.GetDistance2d(bot, other->GetPositionX(), other->GetPositionY());
        if (sServerFacade.IsDistanceLessThan(dist, other->GetBoundingRadius())) return true;
    }

    return false;
}
