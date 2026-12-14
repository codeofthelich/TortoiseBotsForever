
#include "playerbot/playerbot.h"
#include "AoeHealValues.h"
#include "AoeHealReach.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/policy/heal/AoeHealReachPolicy.h"

using namespace ai;

// The value stays bot-centred: it answers "how many of my group near ME are
// hurt", which is what the group-size shield and Tranquility gates ask. The
// reach gates of the target-centred spells (Chain Heal, Wild Growth, Prayer
// of Healing) call the helper with their own centre instead.
uint8 AoeHealValue::Calculate()
{
    float range = 0;
    if (qualifier == "low")
        range = sPlayerbotAIConfig.lowHealth;
    else if (qualifier == "medium")
        range = sPlayerbotAIConfig.mediumHealth;
    else if (qualifier == "critical")
        range = sPlayerbotAIConfig.criticalHealth;
    else if (qualifier == "almost full")
        range = sPlayerbotAIConfig.almostFullHealth;

    return CountHurtGroupMembersInReach(ai, bot, 30.0f, range,
        bot->GetClass() == CLASS_PRIEST);
}

uint8 ai::CountHurtGroupMembersInReach(PlayerbotAI* ai, Unit* centre, float radiusYd,
    float maxHealthPct, bool sameSubGroupAsCentre)
{
    Player* bot = ai ? ai->GetBot() : nullptr;
    Group* group = bot ? bot->GetGroup() : nullptr;
    if (!group || !centre)
        return 0;

    Player* anchor = nullptr;
    if (sameSubGroupAsCentre)
    {
        anchor = centre->ToPlayer();
        if (!anchor)
            return 0;
    }

    uint8 hurt = 0;
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || member->GetMapId() != centre->GetMapId())
            continue;
        if (anchor && !group->SameSubGroup(anchor, member))
            continue;

        AoeAllyReach const ally{
            sServerFacade.GetDistance2d(centre, member),
            member->GetMaxHealth()
                ? static_cast<float>(member->GetHealth()) / static_cast<float>(member->GetMaxHealth()) * 100.0f
                : 100.0f,
            sServerFacade.IsAlive(member)};
        if (IsHurtInAoeReach(ally, radiusYd, maxHealthPct))
            ++hurt;
    }
    return hurt;
}
