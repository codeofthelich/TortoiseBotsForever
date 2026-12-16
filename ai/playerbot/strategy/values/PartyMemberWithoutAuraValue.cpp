#include "playerbot/playerbot.h"
#include "playerbot/GroupBuffPolicy.h"
#include "playerbot/ForceRebuffPolicy.h"

#include "PartyMemberWithoutAuraValue.h"

#include "playerbot/ServerFacade.h"
using namespace ai;

extern std::vector<std::string> split(const std::string &s, char delim);

namespace
{
// ForeverCore refuses these aura effects on a pet that is not the caster while Classic.PetGearScaling is on:
// the pet's stats come from the hidden owner-scaling auras (Spell::CheckEffectTarget). A party buff whose
// spell carries any of them can never land on a pet, so offering one only repeats a refused cast.
bool PetRefusesAura(AuraType aura)
{
    switch (aura)
    {
        case SPELL_AURA_MOD_STAT:
        case SPELL_AURA_MOD_PERCENT_STAT:
        case SPELL_AURA_MOD_TOTAL_STAT_PERCENTAGE:
        case SPELL_AURA_MOD_ATTACK_POWER:
        case SPELL_AURA_MOD_RANGED_ATTACK_POWER:
        case SPELL_AURA_MOD_ATTACK_POWER_PCT:
        case SPELL_AURA_MOD_RANGED_ATTACK_POWER_PCT:
        case SPELL_AURA_MOD_DAMAGE_DONE:
        case SPELL_AURA_MOD_DAMAGE_DONE_CREATURE:
        case SPELL_AURA_MOD_DAMAGE_DONE_VERSUS:
        case SPELL_AURA_MOD_HEALING:
        case SPELL_AURA_MOD_HEALING_PCT:
        case SPELL_AURA_MOD_HEALING_DONE:
        case SPELL_AURA_MOD_HEALING_DONE_PERCENT:
        case SPELL_AURA_MOD_RESISTANCE:
        case SPELL_AURA_MOD_RESISTANCE_PCT:
        case SPELL_AURA_MOD_BASE_RESISTANCE:
        case SPELL_AURA_MOD_REGEN:
        case SPELL_AURA_MOD_POWER_REGEN:
        case SPELL_AURA_MOD_POWER_REGEN_PERCENT:
        case SPELL_AURA_MOD_HEALTH_REGEN_PERCENT:
        case SPELL_AURA_MOD_MANA_REGEN_INTERRUPT:
        case SPELL_AURA_MOD_INCREASE_HEALTH:
        case SPELL_AURA_MOD_INCREASE_HEALTH_PERCENT:
        case SPELL_AURA_MOD_INCREASE_ENERGY:
        case SPELL_AURA_MOD_INCREASE_ENERGY_PERCENT:
        case SPELL_AURA_MOD_INCREASE_SPEED:
        case SPELL_AURA_MOD_INCREASE_MOUNTED_SPEED:
        case SPELL_AURA_MOD_INCREASE_SWIM_SPEED:
        case SPELL_AURA_MOD_INCREASE_FLIGHT_SPEED:
        case SPELL_AURA_MOD_RATING:
        case SPELL_AURA_MOD_EXPERTISE:
        case SPELL_AURA_MOD_WEAPON_CRIT_PERCENT:
        case SPELL_AURA_MOD_SPELL_CRIT_CHANCE:
        case SPELL_AURA_MOD_HIT_CHANCE:
        case SPELL_AURA_MOD_SPELL_HIT_CHANCE:
        case SPELL_AURA_MOD_ARMOR_PENETRATION_PCT:
            return true;
        default:
            return false;
    }
}

// The config gates the core rule, so a server that turned pet gear scaling off still buffs pets as before.
bool PetRefusesBuff(std::string const& name)
{
    if (!sWorld->getBoolConfig(CONFIG_CLASSIC_PET_GEAR_SCALING))
        return false;

    for (uint32 id : ChatHelper::SpellIds(name))
    {
        SpellInfo const* info = sSpellMgr->GetSpellInfo(id, DIFFICULTY_NONE);
        if (!info)
            continue;

        for (SpellEffectInfo const& effect : info->GetEffects())
            if (effect.IsEffect() && PetRefusesAura(effect.ApplyAuraName))
                return true;
    }

    return false;
}

bool PetRefusesAnyBuff(std::vector<std::string> const& auras)
{
    for (std::string const& aura : auras)
        if (PetRefusesBuff(aura))
            return true;

    return false;
}
}

class PlayerWithoutAuraPredicate : public FindPlayerPredicate, public PlayerbotAIAware
{
public:
    PlayerWithoutAuraPredicate(PlayerbotAI* ai, std::string aura, bool playersOnly = false) :
        PlayerbotAIAware(ai), FindPlayerPredicate(), auras(split(aura, ',')), playersOnly(playersOnly) {}

public:
    virtual bool Check(Unit* unit) override
    {
        Pet* pet = dynamic_cast<Pet*>(unit);
        if (pet && (playersOnly || pet->getPetType() == SUMMON_PET || PetRefusesAnyBuff(auras)))
            return false;

        if (!sServerFacade.IsAlive(unit)) return false;

        for (std::vector<std::string>::iterator i = auras.begin(); i != auras.end(); ++i)
        {
            // Ignore mana buff spells for non mana users (ai::BuffTargetFits: display power AND a mana pool)
            if (!ai::BuffTargetFits(*i, unit->GetPowerType() == POWER_MANA, unit->GetMaxPower(POWER_MANA)))
                return false;

            // Issue #468 (donor BuffBelowRefreshTarget): a LONG aura expiring
            // inside the refresh window counts as missing, so the member is
            // picked and the buff is topped up before it drops. Short auras
            // only match on fall-off, as before.
            Aura* aura = ai->GetAura(*i, unit);
            // Force-rebuff pass (donor BuffBelowRefreshTarget party-member
            // site): while a rebuff window is pending OOC, an expiring LONG
            // buff counts as missing so the member is selectable and the
            // margin block in BuffTrigger is reachable. Outside the window
            // the normal refresh rule below applies.
            if (aura && !ai->GetBot()->IsInCombat())
            {
                AiObjectContext* rebuffContext = ai->GetAiObjectContext();
                uint32 beginMs = rebuffContext ? rebuffContext->GetValue<int32>("manual int", "force rebuff begin ms")->Get() : 0;
                uint32 nowMs = WorldTimer::getMSTime();
                if (beginMs && ai::ForceRebuffPending(beginMs, nowMs) &&
                    ai::ForceRebuffBelowTarget(true, aura->GetDuration(),
                        aura->GetMaxDuration(), beginMs, nowMs))
                    continue;
            }
            if (ai::BuffNeedsRefresh(aura != nullptr, aura ? aura->GetDuration() : 0,
                aura ? aura->GetMaxDuration() : 0))
                continue;

            return false;
        }

        return true;
    }

private:
    std::vector<std::string> auras;
    bool playersOnly;
};

Unit* FriendlyUnitWithoutAuraValue::Calculate()
{
    bool ignoreTank = false;
    std::string auras = qualifier;

    size_t paramPos = qualifier.find("-");
    if (paramPos != std::string::npos)
    {
        auras = qualifier.substr(0, paramPos);
        ignoreTank = std::stoi(qualifier.substr(paramPos + 1));
    }

    PlayerWithoutAuraPredicate predicate(ai, auras);
    return FindPartyMember(predicate, false, ignoreTank);
}

Unit* PartyMemberWithoutAuraValue::Calculate()
{
    bool ignoreTank = false;
    bool playersOnly = false;
    std::string auras = qualifier;

    size_t paramPos = qualifier.find("-");
    if (paramPos != std::string::npos)
    {
        auras = qualifier.substr(0, paramPos);
        std::string params = qualifier.substr(paramPos + 1);
        std::string const suffix(kPartyBuffPlayersOnlySuffix);
        if (params.size() > suffix.size() && params.compare(params.size() - suffix.size(), suffix.size(), suffix) == 0)
        {
            playersOnly = true;
            params.resize(params.size() - suffix.size());
        }
        ignoreTank = std::stoi(params);
    }

    PlayerWithoutAuraPredicate predicate(ai, auras, playersOnly);
    return FindPartyMember(predicate, true, ignoreTank);
}

class PlayerWithoutMyAuraPredicate : public FindPlayerPredicate, public PlayerbotAIAware
{
public:
    PlayerWithoutMyAuraPredicate(PlayerbotAI* ai, std::string aura) :
        PlayerbotAIAware(ai), FindPlayerPredicate(), auras(split(aura, ',')) {}

public:
    virtual bool Check(Unit* unit) override
    {
        Pet* pet = dynamic_cast<Pet*>(unit);
        if (pet && (pet->getPetType() == SUMMON_PET || PetRefusesAnyBuff(auras)))
            return false;

        if (!sServerFacade.IsAlive(unit)) return false;
        if (sServerFacade.GetDistance2d(unit, ai->GetBot()) > 30.0f) return false;

        for (std::vector<std::string>::iterator i = auras.begin(); i != auras.end(); ++i)
        {
            if (ai->HasMyAura(*i, unit))
                return false;
        }

        return true;
    }

private:
    std::vector<std::string> auras;
};

Unit* PartyMemberWithoutMyAuraValue::Calculate()
{
    bool ignoreTank = false;
    std::string auras = qualifier;

    size_t paramPos = qualifier.find("-");
    if (paramPos != std::string::npos)
    {
        auras = qualifier.substr(0, paramPos);
        ignoreTank = std::stoi(qualifier.substr(paramPos + 1));
    }

    PlayerWithoutMyAuraPredicate predicate(ai, auras);
    return FindPartyMember(predicate, true, ignoreTank);
}

class TankWithoutAuraPredicate : public FindPlayerPredicate, public PlayerbotAIAware
{
public:
    TankWithoutAuraPredicate(PlayerbotAI* ai, std::string aura) :
        PlayerbotAIAware(ai), FindPlayerPredicate(), auras(split(aura, ',')) {}

public:
    virtual bool Check(Unit* unit) override
    {
        if (unit && unit->IsPlayer() && sServerFacade.IsAlive(unit))
        {
            if (ai->IsTank((Player*)unit))
            {
                bool missingAura = false;
                for (std::vector<std::string>::iterator i = auras.begin(); i != auras.end(); ++i)
                {
                    if (!ai->HasAura(*i, unit))
                    {
                        missingAura = true;
                        break;
                    }
                }

                return missingAura;
            }
        }

        return false;
    }

private:
    std::vector<std::string> auras;
};

Unit* PartyTankWithoutAuraValue::Calculate()
{
    TankWithoutAuraPredicate predicate(ai, qualifier);
    return FindPartyMember(predicate, true);
}
