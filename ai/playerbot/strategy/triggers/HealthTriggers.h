#pragma once
#include "playerbot/strategy/Trigger.h"
#include "playerbot/PlayerbotAIConfig.h"

namespace ai
{
    // Game-state side of HealerShouldRestBeforeTopUp (policy/heal/HealerRestPolicy.h):
    // should a healer's medium/almost-full top-up wait while the healer drinks?
    // Reads the live bot, group, drink availability and should-drink gates;
    // the decision itself stays pure and unit-tested.
    bool HealerRestDefersTopUp(PlayerbotAI* ai);

    class ValueInRangeTrigger : public Trigger
    {
    public:
        ValueInRangeTrigger(PlayerbotAI* ai, std::string name, float maxValue, float minValue) : Trigger(ai, name)
        {
            this->maxValue = maxValue;
            this->minValue = minValue;
        }

    public:
        virtual float GetValue() = 0;

        virtual bool IsActive() override
        {
            float value = GetValue();
            return value < maxValue && value >= minValue;
        }

    protected:
        float maxValue, minValue;
    };

	class HealthInRangeTrigger : public ValueInRangeTrigger
	{
	public:
		HealthInRangeTrigger(PlayerbotAI* ai, std::string name, float maxValue, float minValue = 0, bool isTankRequired = false) : ValueInRangeTrigger(ai, name, maxValue, minValue)
        {
            this->isTankRequired = isTankRequired;
        }

        bool IsActive() override;
		float GetValue() override;

    protected:
        bool isTankRequired;
	};

    class LowHealthTrigger : public HealthInRangeTrigger
    {
    public:
        LowHealthTrigger(PlayerbotAI* ai, std::string name = "low health",
            float value = sPlayerbotAIConfig.lowHealth, float minValue = sPlayerbotAIConfig.criticalHealth) :
            HealthInRangeTrigger(ai, name, value, minValue) {}

		virtual std::string GetTargetName() override { return "self target"; }
    };

    class CriticalHealthTrigger : public LowHealthTrigger
    {
    public:
        CriticalHealthTrigger(PlayerbotAI* ai) :
            LowHealthTrigger(ai, "critical health", sPlayerbotAIConfig.criticalHealth, 0) {}
    };

    class MediumHealthTrigger : public LowHealthTrigger
    {
    public:
        MediumHealthTrigger(PlayerbotAI* ai) :
            LowHealthTrigger(ai, "medium health", sPlayerbotAIConfig.mediumHealth, sPlayerbotAIConfig.lowHealth) {}

        // Out of combat, a low-mana healer rests before topping a medium band up.
        bool IsActive() override;
    };

    class AlmostFullHealthTrigger : public LowHealthTrigger
    {
    public:
        AlmostFullHealthTrigger(PlayerbotAI* ai) :
            LowHealthTrigger(ai, "almost full health", sPlayerbotAIConfig.almostFullHealth, sPlayerbotAIConfig.mediumHealth) {}

        bool IsActive() override;
    };

    class PartyMemberLowHealthTrigger : public HealthInRangeTrigger
    {
    public:
        PartyMemberLowHealthTrigger(PlayerbotAI* ai, std::string name = "party member low health", float value = sPlayerbotAIConfig.lowHealth, float minValue = sPlayerbotAIConfig.criticalHealth, bool isTankRequired = false) :
            HealthInRangeTrigger(ai, name, value, minValue, isTankRequired) {}

        virtual std::string GetTargetName() override { return "party member to heal"; }
    };

    class PartyMemberCriticalHealthTrigger : public PartyMemberLowHealthTrigger
    {
    public:
        PartyMemberCriticalHealthTrigger(PlayerbotAI* ai) :
            PartyMemberLowHealthTrigger(ai, "party member critical health", sPlayerbotAIConfig.criticalHealth, 0) {}
    };

    class PartyMemberMediumHealthTrigger : public PartyMemberLowHealthTrigger
    {
    public:
        PartyMemberMediumHealthTrigger(PlayerbotAI* ai) :
            PartyMemberLowHealthTrigger(ai, "party member medium health", sPlayerbotAIConfig.mediumHealth,sPlayerbotAIConfig.lowHealth) {}

        bool IsActive() override;
    };

    class PartyMemberAlmostFullHealthTrigger : public PartyMemberLowHealthTrigger
    {
    public:
        PartyMemberAlmostFullHealthTrigger(PlayerbotAI* ai) :
            PartyMemberLowHealthTrigger(ai, "party member almost full health", sPlayerbotAIConfig.almostFullHealth,sPlayerbotAIConfig.mediumHealth) {}

        bool IsActive() override;
    };

    // Direct-heal pick by damage pace (HealPacePolicy.h): active when the
    // target's CURRENT health is in [minValue, maxValue) and incoming melee
    // damage would push it out of its band (or into critical) before the
    // class's slow direct heal lands.
    class FastDamageHealTrigger : public HealthInRangeTrigger
    {
    public:
        FastDamageHealTrigger(PlayerbotAI* ai, std::string const& name, std::string const& targetName,
            float maxValue, float minValue, float slowCastSeconds, bool checkTopUp = false)
            : HealthInRangeTrigger(ai, name, maxValue, minValue),
              targetName(targetName),
              slowCastSeconds(slowCastSeconds),
              checkTopUp(checkTopUp) {}

        std::string GetTargetName() override { return targetName; }
        bool IsActive() override;

    private:
        std::string targetName;
        float slowCastSeconds;
        bool checkTopUp;
    };

    class TargetLowHealthTrigger : public HealthInRangeTrigger
    {
    public:
        TargetLowHealthTrigger(PlayerbotAI* ai, float value, float minValue = 0) : HealthInRangeTrigger(ai, "target low health", value, minValue) {}
        virtual std::string GetTargetName() override { return "current target"; }
    };

    class TargetCriticalHealthTrigger : public TargetLowHealthTrigger
    {
    public:
        TargetCriticalHealthTrigger(PlayerbotAI* ai) : TargetLowHealthTrigger(ai, 20) {}
    };

	class PartyMemberDeadTrigger : public Trigger
    {
	public:
		PartyMemberDeadTrigger(PlayerbotAI* ai) : Trigger(ai, "resurrect", 3) {}
        virtual std::string GetTargetName() override { return "party member to resurrect"; }
		virtual bool IsActive() override;
	};

    class DeadTrigger : public Trigger
    {
    public:
        DeadTrigger(PlayerbotAI* ai) : Trigger(ai, "dead") {}
        virtual std::string GetTargetName() override { return "self target"; }
        virtual bool IsActive() override;
    };

    class AoeHealTrigger : public Trigger
    {
    public:
	AoeHealTrigger(PlayerbotAI* ai, std::string name, std::string type, int count) :
		Trigger(ai, name), type(type), count(count) {}
    public:
        virtual bool IsActive() override;

    protected:
        int count;
        std::string type;
    };
    // Group-size-scaled AoE-heal gate (mod-playerbots parity): fires when
    // enough near-group members are hurt, with the hurt threshold scaling
    // with group size (see GroupHealPolicy.h). Lets the 6 pre-existing
    // "group heal setting" / "medium group heal setting" strategy nodes
    // (resto druid, heal paladin, heal priest, resto shaman) fire.
    class AoeInGroupTrigger : public Trigger
    {
    public:
        AoeInGroupTrigger(PlayerbotAI* ai, std::string name, std::string type) :
            Trigger(ai, name), type(type) {}
    public:
        virtual bool IsActive() override;

    protected:
        std::string type;
    };

    // Fires when enough hurt allies stand inside the spell's own reach of its
    // own centre: the primary heal target for a chain or area heal-over-time
    // spell, the caster for a caster-centred one. The hurt line is the shared
    // medium band; the centre/party flags match the spell (Chain Heal jumps
    // only inside the target's party, Wild Growth takes the whole raid).
    class AoeHealInReachTrigger : public Trigger
    {
    public:
        AoeHealInReachTrigger(PlayerbotAI* ai, std::string name, float radiusYd, uint8 minHurt,
            bool aroundSelf = false, bool sameSubGroupAsCentre = false) :
            Trigger(ai, name), radiusYd(radiusYd), minHurt(minHurt),
            maxHealthPct(float(sPlayerbotAIConfig.mediumHealth)),
            aroundSelf(aroundSelf), sameSubGroupAsCentre(sameSubGroupAsCentre) {}

        virtual bool IsActive() override;

    protected:
        float radiusYd;
        uint8 minHurt;
        float maxHealthPct;
        bool aroundSelf;
        bool sameSubGroupAsCentre;
    };

    class HealTargetFullHealthTrigger : public Trigger
    {
    public:
        HealTargetFullHealthTrigger(PlayerbotAI* ai, std::string name = "heal target full health") : Trigger(ai, name) {}
        bool IsActive() override;
    };
}
