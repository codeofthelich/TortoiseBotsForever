#include "playerbot/playerbot.h"
#include "TravelValues.h"
#include "playerbot/strategy/actions/MoveToTravelTargetAction.h"
#include "playerbot/TravelMgr.h"
#include "host/TbTravelHelpers.h"
#include "host/TbHostTravelPurposes.h"
#include <cstdlib>

// The value bodies live in the both-core pair (TbCompatWL4.h + ai/cmangos-compat-wl4.h): their Turtle answers read the
// guild-order, alt/hire and trainer services of the full build, their ForeverCore answers the reduced data this core
// has. Keeping one call here means the two answers cannot drift apart.
using namespace ai;

EntryGuidps EntryGuidpsValue::Calculate()
{
    return TravelEntryGuidpsLegacyCompat();
}

EntryTravelPurposeMap EntryTravelPurposeMapValue::Calculate()
{
    return TravelEntryPurposeMapLegacyCompat();
}

bool NeedTravelPurposeValue::Calculate()
{
    // #302: the herb and ore node trips are answered by the native host (tbhost::travel::PurposeNeeded); every other
    // purpose keeps its answer below.
    uint32 const purpose = uint32(std::strtoul(getQualifier().c_str(), nullptr, 10));
    if (tbhost::travel::PurposeNeeded(ai, bot, purpose))
        return true;
    return TravelPurposeNeedCompat(ai, getQualifier(), activeNodeProbe);
}

bool ShouldTravelNamedValue::Calculate()
{
    // #302/#583: the named trips this core serves (city, guild meeting, mount, trainer class/mount/trade/pet) are answered
    // by the native host (tbhost::travel); the compat pair still answers the purposes it does not serve.
    if (tbhost::travel::NamedPurposeNeeded(ai, bot, getQualifier(), activeTrainerProbe))
        return true;
    return TravelNamedPurposeCompat(ai, bot, chat, getQualifier(), activeTrainerProbe);
}

bool ShouldLeaveOutgrownZoneValue::Calculate()
{
    return TravelLeaveOutgrownCompat(ai);
}


bool TravelTargetActiveValue::Calculate()
{
    return AI_VALUE(TravelTarget*, "travel target")->IsActive();
};

bool TravelTargetReadyValue::Calculate()
{
    return AI_VALUE(TravelTarget*, "leader travel target")->GetStatus() == TravelStatus::TRAVEL_STATUS_READY;
};

bool RidingLiftValue::Calculate()
{
    return MoveToTravelTargetAction::RidingLift(ai);
}

bool TravelTargetTravelingValue::Calculate()
{
    return AI_VALUE(TravelTarget*, "leader travel target")->GetStatus() == TravelStatus::TRAVEL_STATUS_TRAVEL;
};

bool TravelTargetWorkingValue::Calculate()
{
    return AI_VALUE(TravelTarget*, "leader travel target")->GetStatus() == TravelStatus::TRAVEL_STATUS_WORK;
};

bool QuestStageActiveValue::Calculate()
{
    return TravelQuestStageActiveCompat(bot, getQualifier());
}
