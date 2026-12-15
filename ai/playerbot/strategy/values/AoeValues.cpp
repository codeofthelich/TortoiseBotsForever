
#include "playerbot/playerbot.h"
#include "playerbot/AvoidAoePolicy.h"
#include "AoeValues.h"
#include "playerbot/policy/move/FloorLevelPolicy.h"

#include <algorithm>

#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/policy/combat/AttackersAoeDensityPolicy.h"
#include "playerbot/strategy/actions/BossTacticsActions.h"
#include "host/TbAreaTriggers.h"
#include "host/TbGuidKey.h"
#include "AreaTrigger.h"
#include "DynamicObject.h"
#include "Map.h"
using namespace ai;

#include <set>


std::list<ObjectGuid> AoeCountValue::FindMaxDensity(Player* bot, float range)
{
    if (!bot)
        return std::list<ObjectGuid>();

    PlayerbotAI* botAi = PlayerbotAIStorage::Instance().GetAI(bot);
    std::list<ObjectGuid> units = *botAi->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("attackers");

    // A linked_death member the tactic holds (at or below the row's param % while another living member stands above
    // it) is left out of the density: an AoE is not aimed at a member that still has to live to the burn.
    if (sPlayerbotAIConfig.dungeonRunLinkedDeath && botAi->HasStrategy("boss tactics", BotState::BOT_STATE_COMBAT))
    {
        const BossLinkedDeathScan scan = ScanBossLinkedDeath(botAi, bot);
        if (scan.active)
        {
            std::list<ObjectGuid> kept;
            for (const ObjectGuid& guid : units)
            {
                // The group's own rule, by guid: an unrelated low-health attacker beside a healthy member is no
                // member and stays in the density.
                if (LinkedDeathHoldsMember(scan.param, scan.members, TortoiseBots::guid::Key(guid)))
                    continue;
                kept.push_back(guid);
            }
            units = kept;
        }
    }

    // Dedup, cluster scoring, tie-breaking and result ordering are the pure
    // rules in AttackersAoeDensityPolicy; lookup and distance stay here.
    return FindMaxDensityCluster<ObjectGuid, Unit>(units,
        [botAi](const ObjectGuid& guid) -> Unit*
        {
            return botAi->GetUnit(guid);
        },
        [](Unit* unit, Unit* other)
        {
            return sServerFacade.GetDistance2d(unit, other);
        },
        bot, range, sPlayerbotAIConfig.aoeRadius, sPlayerbotAIConfig.targetPosRecalcDistance);
}

WorldPosition AoePositionValue::Calculate()
{
    std::list<ObjectGuid> group = AoeCountValue::FindMaxDensity(bot);
    if (group.empty())
        return WorldPosition();

    // Note: don't know where these values come from or even used.
    float x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;
    float zSum = 0.0f;
    uint32 count = 0;
    bool first = true;
    for (std::list<ObjectGuid>::iterator i = group.begin(); i != group.end(); ++i)
    {
        Unit* unit = PlayerbotAIStorage::Instance().GetAI(bot)->GetUnit(*i);
        if (!unit)
            continue;

        if (first || x1 > unit->GetPositionX())
            x1 = unit->GetPositionX();
        if (first || x2 < unit->GetPositionX())
            x2 = unit->GetPositionX();
        if (first || y1 > unit->GetPositionY())
            y1 = unit->GetPositionY();
        if (first || y2 < unit->GetPositionY())
            y2 = unit->GetPositionY();
        zSum += unit->GetPositionZ();
        ++count;
        first = false;
    }

    if (first || count == 0)
        return WorldPosition();

    float const refZ = zSum / static_cast<float>(count);
    float x = (x1 + x2) / 2;
    float y = (y1 + y2) / 2;
    float z = refZ;
    if (!bot->IsFlying() && !bot->IsInFlight() && !bot->GetTransport() &&
        !bot->IsInWater() && !bot->IsUnderWater() && !bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING))
    {
        if (!WorldPosition::ResolveSameLevelFloorHeight(bot->GetMap(), x, y, refZ, z))
        {
            float probedZ = refZ + CONTACT_DISTANCE;
            bot->UpdateAllowedPositionZ(x, y, probedZ);
            if (!ai::FloorHeightOnSameLevel(refZ, probedZ))
                return WorldPosition();
            z = probedZ;
        }
    }
    return WorldPosition(bot->GetMapId(), x, y, z, 0);
}

uint8 AoeCountValue::Calculate()
{
    return FindMaxDensity(bot).size();
}

bool HasAreaDebuffValue::Calculate()
{
    if (!GetTarget())
        return false;

    Unit* checkTarget = GetTarget();
    if (!checkTarget)
        return false;

    std::list<ObjectGuid> nearestDynObjects = *context->GetValue<std::list<ObjectGuid> >("nearest dynamic objects no los");
    if (!nearestDynObjects.empty())
    {
        for (std::list<ObjectGuid>::iterator i = nearestDynObjects.begin(); i != nearestDynObjects.end(); ++i)
        {
            DynamicObject* go = checkTarget->GetMap()->GetDynamicObject(*i);
            if (!go)
                continue;

            // A seek_aura row's cloud is no debuff to step out of: the raid stands in it for the poison.
            if (IsSoughtCloudFor(ai, bot, go))
                continue;

            SpellInfo const* spellProto = sSpellMgr->GetSpellInfo(go->GetSpellId(), DIFFICULTY_NONE);
            if (!spellProto)
                continue;

            uint8 effIdx = TortoiseBots::hazards::DynamicObjectEffectIndex(go);
            // The legacy 3-slot view: an effect past the third is not a positive effect to it.
            if (effIdx < 3 && effIdx < spellProto->GetEffects().size() && spellProto->IsPositiveEffect(effIdx))
                continue;

            if (checkTarget->HasAura(go->GetSpellId(), go->GetCasterGUID()))
                return true;
        }
    }

    // A live ground ring's mark (a CREATE_AREATRIGGER effect, e.g. Flamestrike
    // 8422): no DynamicObject carries it, so the aura of the ring's own spell
    // from the ring's caster counts the same way. (No seek_aura exemption:
    // no listed seek cloud is an area trigger today.)
    std::list<ObjectGuid> nearestRings = *context->GetValue<std::list<ObjectGuid> >("nearest area triggers no los");
    for (std::list<ObjectGuid>::iterator i = nearestRings.begin(); i != nearestRings.end(); ++i)
    {
        TortoiseBots::hazards::LiveAreaTrigger info;
        if (!TortoiseBots::hazards::AreaTriggerInfo(bot, *i, info))
            continue;
        SpellInfo const* spellProto = sSpellMgr->GetSpellInfo(info.spellId, DIFFICULTY_NONE);
        if (!spellProto)
            continue;
        bool hurting = false;
        for (size_t e = 0, n = std::min<size_t>(3, spellProto->GetEffects().size()); e < n; ++e)
        {
            SpellEffectInfo const& eff = spellProto->GetEffects()[e];
            if (DamagingAreaTriggerEffect(int(eff.Effect), int(eff.ApplyAuraName),
                    spellProto->IsPositiveEffect(uint8(e))))
            {
                hurting = true;
                break;
            }
        }
        if (!hurting)
            continue;
        // Any caster: the ticking aura's caster guid need not match the ring's
        // (the splash and the ring apply it independently).
        if (checkTarget->HasAura(info.spellId))
            return true;
    }

    return false;
}
