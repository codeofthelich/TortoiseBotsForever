#pragma once
#include "Map.h"
#include "playerbot/strategy/triggers/GenericTriggers.h"
#include "runtime/policy/class/JudgementUpkeepPolicy.h"

namespace ai
{
    class NoPaladinAuraTrigger : public BuffTrigger
    {
    public:
        NoPaladinAuraTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "no paladin aura") {}
        bool IsActive() override;
    };

    class ChoiceAuraTrigger : public Trigger
    {
    public:
        ChoiceAuraTrigger(PlayerbotAI* ai) : Trigger(ai, "choice aura") {}
        bool IsActive() override;
    };

    BUFF_TRIGGER(ShadowResistanceAuraTrigger, "shadow resistance aura");
    BUFF_TRIGGER(FrostResistanceAuraTrigger, "frost resistance aura");
    BUFF_TRIGGER(FireResistanceAuraTrigger, "fire resistance aura");
    BUFF_TRIGGER(DevotionAuraTrigger, "devotion aura");
    BUFF_TRIGGER(RetributionAuraTrigger, "retribution aura");
    BUFF_TRIGGER(CrusaderAuraTrigger, "crusader aura");
    BUFF_TRIGGER(SanctityAuraTrigger, "sanctity aura");
    BUFF_TRIGGER(ConcentrationAuraTrigger, "concentration aura");

    class HolyShieldTrigger : public BuffTrigger
    {
    public:
        HolyShieldTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "holy shield") {}
        bool IsActive() override { return ai->HasSpell("holy shield") && BuffTrigger::IsActive(); }
    };

    BUFF_TRIGGER(RighteousFuryTrigger, "righteous fury");

	class SealTrigger : public BuffTrigger
	{
	public:
		SealTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "seal") {}
		bool IsActive() override;
	};

	class SealInMeleeTrigger : public SealTrigger
	{
	public:
		SealInMeleeTrigger(PlayerbotAI* ai) : SealTrigger(ai) {}
		bool IsActive() override;
	};

    // Protection seal choice (AiPlayerbot.ProtPaladinDungeonWisdom): which
    // Seal the tank wants is one decision (ProtPaladinWantedSeal); one trigger
    // per Seal fires while the wanted Seal is missing. On this core a Judgement
    // leaves the Seal up, so the Righteousness trigger must also fire when
    // another Seal is up (the tank's Wisdom swap for a judgement) - it is not
    // only an "empty slot" trigger.
    class ProtPaladinSealTrigger : public Trigger
    {
    public:
        ProtPaladinSealTrigger(PlayerbotAI* ai, std::string const& name, TortoiseBots::ProtPaladinSeal seal)
            : Trigger(ai, name, 1), seal(seal) {}
        bool IsActive() override;

    private:
        TortoiseBots::ProtPaladinSeal seal;
    };

    // Opt-in Judgement upkeep (AiPlayerbot.PaladinJudgementUpkeep): the
    // owner of Judgement of Wisdom / Light on the group's boss or elite
    // swaps to the matching Seal and judges as the debuff runs out. One
    // trigger per step; the decision lives in runtime/JudgementUpkeepPolicy.h.
    class JudgementUpkeepTrigger : public Trigger
    {
    public:
        enum class Step { SealWisdom, SealLight, Judge };

        JudgementUpkeepTrigger(PlayerbotAI* ai, std::string const& name, Step step)
            : Trigger(ai, name, 1), step(step) {}
        bool IsActive() override;

    private:
        Step step;
    };

    // judgements
    DEBUFF_TRIGGER(JudgementTrigger, "judgement");
    DEBUFF_TRIGGER(JudgementOfLightTrigger, "judgement of light");
    DEBUFF_TRIGGER(JudgementOfWisdomTrigger, "judgement of wisdom");

    class ConsecrationTrigger : public SpellNoCooldownTrigger
    {
    public:
        ConsecrationTrigger(PlayerbotAI* ai) : SpellNoCooldownTrigger(ai, "consecration") {}
        bool IsActive() override;
    };

    class ExorcismTrigger : public SpellNoCooldownTrigger
    {
    public:
        ExorcismTrigger(PlayerbotAI* ai) : SpellNoCooldownTrigger(ai, "exorcism") {}
        bool IsActive() override;
    };

    CD_TRIGGER(CrusaderStrikeTrigger, "crusader strike");
    CD_TRIGGER(HolyStrikeTrigger, "holy strike");

    // Forever Protection: Hammer of the Righteous is the class-line holy
    // threat button; Swift Judgement is the second judgement, on its own
    // cooldown and without spending the Seal. The hammer row takes the plain
    // readiness gate the other strike rows use: the action's own cast check is
    // what refuses a moment the spell cannot be cast, so the row still reaches
    // the candidate list (and the trace) while it waits.
    class HammerOfTheRighteousTrigger : public SpellNoCooldownTrigger
    {
    public:
        HammerOfTheRighteousTrigger(PlayerbotAI* ai) : SpellNoCooldownTrigger(ai, "hammer of the righteous") {}
        bool IsActive() override;
    };

    // The strike slot holds one of the two rows: they share client cooldown
    // category 2404, so the fallback refuses for the whole time the hammer is
    // known and only covers a bot whose class line has not taught it yet.
    class HolyStrikeFallbackTrigger : public SpellNoCooldownTrigger
    {
    public:
        HolyStrikeFallbackTrigger(PlayerbotAI* ai) : SpellNoCooldownTrigger(ai, "holy strike") {}
        std::string getName() override { return "holy strike fallback"; }
        bool IsActive() override;
    };

    // Swift Judgement unleashes the active Seal's judgement, so it leaves no
    // aura of its own: the cast gate (known, cooldown, mana) is what keeps the
    // row from re-queueing during its cooldown.
    class SwiftJudgementTrigger : public SpellCanBeCastedTrigger
    {
    public:
        SwiftJudgementTrigger(PlayerbotAI* ai) : SpellCanBeCastedTrigger(ai, "swift judgement") {}
        bool IsActive() override;
    };

    // Holy setup casts on the group's main tank. Light's Vigil makes the next
    // Holy Shock on that ally cooldown-free, so it is only worth casting when
    // the paladin also knows Holy Shock.
    class LightsVigilTrigger : public SpellCanBeCastedTrigger
    {
    public:
        LightsVigilTrigger(PlayerbotAI* ai) : SpellCanBeCastedTrigger(ai, "light's vigil") {}
        bool IsActive() override;
        std::string GetTargetName() override { return "main tank"; }
        std::string getName() override { return "light's vigil on tank"; }
    };

    class OathOfLightTrigger : public SpellCanBeCastedTrigger
    {
    public:
        OathOfLightTrigger(PlayerbotAI* ai) : SpellCanBeCastedTrigger(ai, "oath of light") {}
        bool IsActive() override;
        std::string GetTargetName() override { return "main tank"; }
        std::string getName() override { return "oath of light on tank"; }
    };

    // Holy melee-weave (AiPlayerbot.HolyPaladinMeleeWeave): walk in and swing
    // only while the group is healthy and the target is not a raid one.
    class HolyMeleeWeaveReachTrigger : public Trigger
    {
    public:
        HolyMeleeWeaveReachTrigger(PlayerbotAI* ai) : Trigger(ai, "holy melee weave reach", 1) {}
        bool IsActive() override;
    };

    class HolyMeleeWeaveAttackTrigger : public Trigger
    {
    public:
        HolyMeleeWeaveAttackTrigger(PlayerbotAI* ai) : Trigger(ai, "holy melee weave attack", 1) {}
        bool IsActive() override;
    };

    // repentance triggers
    INTERRUPT_HEALER_TRIGGER(RepentanceOnHealerTrigger, "repentance on enemy healer");
    SNARE_TRIGGER(RepentanceSnareTrigger, "repentance on snare target");
    // The run leader's cc mark (CastRepentanceOnCcAction), as the warlock's "seduction".
    CC_TRIGGER(RepentanceCcTrigger, "repentance");
    // The "repentance" action is shared with the "repentance or shield"
    // critical-health row, which repents the current target, so this trigger
    // stays on the current target too.
    class RepentanceInterruptTrigger : public InterruptSpellTrigger
    {
    public:
        RepentanceInterruptTrigger(PlayerbotAI* ai) : InterruptSpellTrigger(ai, "repentance") {}
        virtual Value<Unit*>* GetTargetValue() override { return context->GetValue<Unit*>("current target"); }
    };

    class BlessingOnPartyTrigger : public BuffOnPartyTrigger
    {
    public:
        BlessingOnPartyTrigger(PlayerbotAI* ai) : BuffOnPartyTrigger(ai, "blessing", 4) {}
        bool IsActive() override;
    };

    class GreaterBlessingOnPartyTrigger : public BuffOnPartyTrigger
    {
    public:
        GreaterBlessingOnPartyTrigger(PlayerbotAI* ai) : BuffOnPartyTrigger(ai, "greater blessing", 4) {}
        bool IsActive() override;
    };

    class BlessingOfMightOnPartyTrigger : public BuffOnPartyTrigger
    {
    public:
        BlessingOfMightOnPartyTrigger(PlayerbotAI* ai) : BuffOnPartyTrigger(ai, "blessing of might", 4) {}
        bool IsActive() override { return BuffOnPartyTrigger::IsActive() && !ai->HasAura("greater " + spell, GetTarget()); }

        Value<Unit*>* GetTargetValue() override
        {
            const std::string qualifier = spell + ",greater " + spell + "-" + (ignoreTanks ? "1" : "0");
            return context->GetValue<Unit*>("party member without aura", qualifier);
        }
    };

    class GreaterBlessingOfMightOnPartyTrigger : public GreaterBuffOnPartyTrigger
    {
    public:
        GreaterBlessingOfMightOnPartyTrigger(PlayerbotAI* ai) : GreaterBuffOnPartyTrigger(ai, "greater blessing of might", "blessing of might", 4) {}
        bool IsActive() override { return (bot->GetMap()->IsDungeon() || bot->GetMap()->IsBattleground()) && GreaterBuffOnPartyTrigger::IsActive(); }
    };

    class BlessingOfWisdomOnPartyTrigger : public BuffOnPartyTrigger
    {
    public:
        BlessingOfWisdomOnPartyTrigger(PlayerbotAI* ai) : BuffOnPartyTrigger(ai, "blessing of wisdom", 4) {}
        bool IsActive() override { return BuffOnPartyTrigger::IsActive() && !ai->HasAura("greater " + spell, GetTarget()); }

        Value<Unit*>* GetTargetValue() override
        {
            const std::string qualifier = spell + ",greater " + spell + "-" + (ignoreTanks ? "1" : "0");
            return context->GetValue<Unit*>("party member without aura", qualifier);
        }
    };

    class GreaterBlessingOfWisdomOnPartyTrigger : public GreaterBuffOnPartyTrigger
    {
    public:
        GreaterBlessingOfWisdomOnPartyTrigger(PlayerbotAI* ai) : GreaterBuffOnPartyTrigger(ai, "greater blessing of wisdom", "blessing of wisdom", 4) {}
        bool IsActive() override { return (bot->GetMap()->IsDungeon() || bot->GetMap()->IsBattleground()) && GreaterBuffOnPartyTrigger::IsActive(); }
    };

    class BlessingOfKingsOnPartyTrigger : public BuffOnPartyTrigger
    {
    public:
        BlessingOfKingsOnPartyTrigger(PlayerbotAI* ai) : BuffOnPartyTrigger(ai, "blessing of kings", 4) {}
        bool IsActive() override { return BuffOnPartyTrigger::IsActive() && !ai->HasAura("greater " + spell, GetTarget()); }

        Value<Unit*>* GetTargetValue() override
        {
            const std::string qualifier = spell + ",greater " + spell + "-" + (ignoreTanks ? "1" : "0");
            return context->GetValue<Unit*>("party member without aura", qualifier);
        }
    };

    class GreaterBlessingOfKingsOnPartyTrigger : public GreaterBuffOnPartyTrigger
    {
    public:
        GreaterBlessingOfKingsOnPartyTrigger(PlayerbotAI* ai) : GreaterBuffOnPartyTrigger(ai, "greater blessing of kings", "blessing of kings", 4) {}
        bool IsActive() override { return (bot->GetMap()->IsDungeon() || bot->GetMap()->IsBattleground()) && GreaterBuffOnPartyTrigger::IsActive(); }
    };

    class BlessingOfLightOnPartyTrigger : public BuffOnPartyTrigger
    {
    public:
        BlessingOfLightOnPartyTrigger(PlayerbotAI* ai) : BuffOnPartyTrigger(ai, "blessing of light", 4) {}
        bool IsActive() override { return BuffOnPartyTrigger::IsActive() && !ai->HasAura("greater " + spell, GetTarget()); }

        Value<Unit*>* GetTargetValue() override
        {
            const std::string qualifier = spell + ",greater " + spell + "-" + (ignoreTanks ? "1" : "0");
            return context->GetValue<Unit*>("party member without aura", qualifier);
        }
    };

    class GreaterBlessingOfLightOnPartyTrigger : public GreaterBuffOnPartyTrigger
    {
    public:
        GreaterBlessingOfLightOnPartyTrigger(PlayerbotAI* ai) : GreaterBuffOnPartyTrigger(ai, "greater blessing of light", "blessing of light", 4) {}
        bool IsActive() override { return (bot->GetMap()->IsDungeon() || bot->GetMap()->IsBattleground()) && GreaterBuffOnPartyTrigger::IsActive(); }
    };

    class BlessingOfSalvationOnPartyTrigger : public BuffOnPartyTrigger
    {
    public:
        BlessingOfSalvationOnPartyTrigger(PlayerbotAI* ai) : BuffOnPartyTrigger(ai, "blessing of salvation", 4, true) {}
        bool IsActive() override { return BuffOnPartyTrigger::IsActive(); }

        Value<Unit*>* GetTargetValue() override
        {
            const std::string qualifier = spell + ",greater " + spell + "-" + (ignoreTanks ? "1" : "0");
            return context->GetValue<Unit*>("party member without aura", qualifier);
        }
    };

    class GreaterBlessingOfSalvationOnPartyTrigger : public GreaterBuffOnPartyTrigger
    {
    public:
        GreaterBlessingOfSalvationOnPartyTrigger(PlayerbotAI* ai) : GreaterBuffOnPartyTrigger(ai, "greater blessing of salvation", "blessing of salvation", 4, true) {}
        bool IsActive() override { return (bot->GetMap()->IsDungeon() || bot->GetMap()->IsBattleground()) && GreaterBuffOnPartyTrigger::IsActive(); }
    };

    class BlessingOfSanctuaryOnPartyTrigger : public BuffOnPartyTrigger
    {
    public:
        BlessingOfSanctuaryOnPartyTrigger(PlayerbotAI* ai) : BuffOnPartyTrigger(ai, "blessing of sanctuary", 4) {}
        bool IsActive() override { return BuffOnPartyTrigger::IsActive() && !ai->HasAura("greater " + spell, GetTarget()); }

        Value<Unit*>* GetTargetValue() override
        {
            const std::string qualifier = spell + ",greater " + spell + "-" + (ignoreTanks ? "1" : "0");
            return context->GetValue<Unit*>("party member without aura", qualifier);
        }
    };

    class GreaterBlessingOfSanctuaryOnPartyTrigger : public GreaterBuffOnPartyTrigger
    {
    public:
        GreaterBlessingOfSanctuaryOnPartyTrigger(PlayerbotAI* ai) : GreaterBuffOnPartyTrigger(ai, "greater blessing of sanctuary", "blessing of sanctuary", 4) {}
        bool IsActive() override { return (bot->GetMap()->IsDungeon() || bot->GetMap()->IsBattleground()) && GreaterBuffOnPartyTrigger::IsActive(); }
    };

    class BlessingTrigger : public BuffTrigger
    {
    public:
        BlessingTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "blessing", 2) {}
        bool IsActive() override;
    };

    class GreaterBlessingTrigger : public BuffTrigger
    {
    public:
        GreaterBlessingTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "greater blessing", 2) {}
        bool IsActive() override;
    };

    class BlessingOfMightTrigger : public BuffTrigger
    {
    public:
        BlessingOfMightTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "blessing of might", 4) {}
        virtual bool IsActive() override { return BuffTrigger::IsActive() && !ai->HasAura("greater " + spell, GetTarget()); }
    };

    class GreaterBlessingOfMightTrigger : public BuffTrigger
    {
    public:
        GreaterBlessingOfMightTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "greater blessing of might", 4) {}

        bool IsActive() override
        {
            if (!bot->GetMap()->IsDungeon() && !bot->GetMap()->IsBattleground())
                return false;

            Unit* target = GetTarget();
            if (target && target->IsPlayer())
            {
                Player* player = (Player*)target;
                if (IsInGroup_Helper(bot, player) && ai->GetBuffedCount((Player*)GetTarget(), spell) < 4)
                {
                    return BuffTrigger::IsActive();
                }
            }

            return false;
        }
    };

    class BlessingOfWisdomTrigger : public BuffTrigger
    {
    public:
        BlessingOfWisdomTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "blessing of wisdom", 4) {}
        virtual bool IsActive() override { return BuffTrigger::IsActive() && !ai->HasAura("greater " + spell, GetTarget()); }
    };

    class GreaterBlessingOfWisdomTrigger : public BuffTrigger
    {
    public:
        GreaterBlessingOfWisdomTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "greater blessing of wisdom", 4) {}

        bool IsActive() override
        {
            if (!bot->GetMap()->IsDungeon() && !bot->GetMap()->IsBattleground())
                return false;

            Unit* target = GetTarget();
            if (target && target->IsPlayer())
            {
                Player* player = (Player*)target;
                if (IsInGroup_Helper(bot, player) && ai->GetBuffedCount((Player*)GetTarget(), spell) < 4)
                {
                    return BuffTrigger::IsActive();
                }
            }

            return false;
        }
    };

    class BlessingOfKingsTrigger : public BuffTrigger
    {
    public:
        BlessingOfKingsTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "blessing of kings", 4) {}
        virtual bool IsActive() override { return BuffTrigger::IsActive() && !ai->HasAura("greater " + spell, GetTarget()); }
    };

    class GreaterBlessingOfKingsTrigger : public BuffTrigger
    {
    public:
        GreaterBlessingOfKingsTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "greater blessing of kings", 4) {}

        bool IsActive() override
        {
            if (!bot->GetMap()->IsDungeon() && !bot->GetMap()->IsBattleground())
                return false;

            Unit* target = GetTarget();
            if (target && target->IsPlayer())
            {
                Player* player = (Player*)target;
                if (IsInGroup_Helper(bot, player) && ai->GetBuffedCount((Player*)GetTarget(), spell) < 4)
                {
                    return BuffTrigger::IsActive();
                }
            }

            return false;
        }
    };

    class BlessingOfLightTrigger : public BuffTrigger
    {
    public:
        BlessingOfLightTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "blessing of light", 4) {}
        virtual bool IsActive() override { return BuffTrigger::IsActive() && !ai->HasAura("greater " + spell, GetTarget()); }
    };

    class GreaterBlessingOfLightTrigger : public BuffTrigger
    {
    public:
        GreaterBlessingOfLightTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "greater blessing of light", 4) {}

        bool IsActive() override
        {
            if (!bot->GetMap()->IsDungeon() && !bot->GetMap()->IsBattleground())
                return false;

            Unit* target = GetTarget();
            if (target && target->IsPlayer())
            {
                Player* player = (Player*)target;
                if (IsInGroup_Helper(bot, player) && ai->GetBuffedCount((Player*)GetTarget(), spell) < 4)
                {
                    return BuffTrigger::IsActive();
                }
            }

            return false;
        }
    };

    class BlessingOfSalvationTrigger : public BuffTrigger
    {
    public:
        BlessingOfSalvationTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "blessing of salvation", 4) {}
        virtual bool IsActive() override { return BuffTrigger::IsActive() && !ai->HasAura("greater " + spell, GetTarget()); }
    };

    class GreaterBlessingOfSalvationTrigger : public BuffTrigger
    {
    public:
        GreaterBlessingOfSalvationTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "greater blessing of salvation", 4) {}

        bool IsActive() override
        {
            if (!bot->GetMap()->IsDungeon() && !bot->GetMap()->IsBattleground())
                return false;

            Unit* target = GetTarget();
            if (target && target->IsPlayer())
            {
                Player* player = (Player*)target;
                if (IsInGroup_Helper(bot, player) && ai->GetBuffedCount((Player*)GetTarget(), spell) < 4)
                {
                    return BuffTrigger::IsActive();
                }
            }

            return false;
        }
    };

    class BlessingOfSanctuaryTrigger : public BuffTrigger
    {
    public:
        BlessingOfSanctuaryTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "blessing of sanctuary", 4) {}
        virtual bool IsActive() override { return BuffTrigger::IsActive() && !ai->HasAura("greater " + spell, GetTarget()); }
    };

    class GreaterBlessingOfSanctuaryTrigger : public BuffTrigger
    {
    public:
        GreaterBlessingOfSanctuaryTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "greater blessing of sanctuary", 4) {}

        bool IsActive() override
        {
            if (!bot->GetMap()->IsDungeon() && !bot->GetMap()->IsBattleground())
                return false;

            Unit* target = GetTarget();
            if (target && target->IsPlayer())
            {
                Player* player = (Player*)target;
                if (IsInGroup_Helper(bot, player) && ai->GetBuffedCount((Player*)GetTarget(), spell) < 4)
                {
                    return BuffTrigger::IsActive();
                }
            }

            return false;
        }
    };

    class HammerOfJusticeInterruptSpellTrigger : public InterruptSpellTrigger
    {
    public:
        HammerOfJusticeInterruptSpellTrigger(PlayerbotAI* ai) : InterruptSpellTrigger(ai, "hammer of justice") {}

        // Stays on the current target: the "hammer of justice" action is
        // shared with the "hammer of justice on enemy" stun rows, which
        // stun the current target, so the trigger must not point at a
        // different mob than its action hits.
        virtual Value<Unit*>* GetTargetValue() override { return context->GetValue<Unit*>("current target"); }
    };

    class HammerOfJusticeSnareTrigger : public SnareTargetTrigger
    {
    public:
        HammerOfJusticeSnareTrigger(PlayerbotAI* ai) : SnareTargetTrigger(ai, "hammer of justice") {}
    };

    class HammerOfJusticeOnEnemyTrigger : public Trigger
    {
    public:
        HammerOfJusticeOnEnemyTrigger(PlayerbotAI* ai) : Trigger(ai, "hammer of justice on enemy") {}
        virtual bool IsActive() override;
    };

    class ArtOfWarTrigger : public HasAuraTrigger
    {
    public:
        ArtOfWarTrigger(PlayerbotAI* ai) : HasAuraTrigger(ai, "the art of war") {}
    };

    class CleanseCureDiseaseTrigger : public NeedCureTrigger
    {
    public:
        CleanseCureDiseaseTrigger(PlayerbotAI* ai) : NeedCureTrigger(ai, "cleanse", DISPEL_DISEASE) {}
    };

    class CleanseCurePartyMemberDiseaseTrigger : public PartyMemberNeedCureTrigger
    {
    public:
        CleanseCurePartyMemberDiseaseTrigger(PlayerbotAI* ai) : PartyMemberNeedCureTrigger(ai, "cleanse", DISPEL_DISEASE) {}
    };

    class CleanseCurePoisonTrigger : public NeedCureTrigger
    {
    public:
        CleanseCurePoisonTrigger(PlayerbotAI* ai) : NeedCureTrigger(ai, "cleanse", DISPEL_POISON) {}
    };

    class CleanseCurePartyMemberPoisonTrigger : public PartyMemberNeedCureTrigger
    {
    public:
        CleanseCurePartyMemberPoisonTrigger(PlayerbotAI* ai) : PartyMemberNeedCureTrigger(ai, "cleanse", DISPEL_POISON) {}
    };

    class CleanseCureMagicTrigger : public NeedCureTrigger
    {
    public:
        CleanseCureMagicTrigger(PlayerbotAI* ai) : NeedCureTrigger(ai, "cleanse", DISPEL_MAGIC) {}
    };

    class CleanseCurePartyMemberMagicTrigger : public PartyMemberNeedCureTrigger
    {
    public:
        CleanseCurePartyMemberMagicTrigger(PlayerbotAI* ai) : PartyMemberNeedCureTrigger(ai, "cleanse", DISPEL_MAGIC) {}
    };

    class HammerOfJusticeEnemyHealerTrigger : public InterruptEnemyHealerTrigger
    {
    public:
        HammerOfJusticeEnemyHealerTrigger(PlayerbotAI* ai) : InterruptEnemyHealerTrigger(ai, "hammer of justice") {}
    };

    class DivineFavorTrigger : public BuffTrigger
    {
    public:
        DivineFavorTrigger(PlayerbotAI* ai) : BuffTrigger(ai, "divine favor") {}
        bool IsActive() override { return ai->HasSpell("divine favor") && BuffTrigger::IsActive(); }
    };

    class TurnUndeadTrigger : public HasCcTargetTrigger
    {
    public:
        TurnUndeadTrigger(PlayerbotAI* ai) : HasCcTargetTrigger(ai, "turn undead") {}
    };

    class BlessingOfSacrificeTrigger : public PartyMemberLowHealthTrigger
    {
    public:
        BlessingOfSacrificeTrigger(PlayerbotAI* ai) : PartyMemberLowHealthTrigger(ai, "hand of sacrifice", sPlayerbotAIConfig.criticalHealth, 0, true) {}
    };

}
